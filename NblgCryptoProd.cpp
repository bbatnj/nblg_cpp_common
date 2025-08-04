#include "NblgCryptoProd.h"

#include "EngineFactory.h"
#include "Macros.h"

#include <signal.h>
#include <time.h>

#include <mutex>
#include <set>
#include <thread>

using namespace nblg;

BBCrypto::Config BBCrypto::Config::fromJson(const nlohmann::json& node) {
  BBCrypto::Config cfg = {
    .marketDataQSize  = node.at("marketDataQSize"),
    .orderUpdateQSize = node.at("orderUpdateQSize"),
    .orderQSize       = node.at("orderQSize"),
    .pinStart         = node.at("pinStart"),
    .pinStep          = node.at("pinStep"),
    .market           = node.at("market"),
  };
  for (const auto& symbol : node["subscribeSymbols"]) {
    cfg.vSubscribeSymbol.push_back(symbol.get<std::string>());
  }
  for (const auto& symbol : node["additionalSymbols"]) {
    cfg.vAdditionalSymbol.push_back(symbol.get<std::string>());
  }
  if (cfg.pinStart <= 0 || cfg.pinStep <= 0) {
    throw std::runtime_error("Invalid pin param.");
  }

  return cfg;
}

std::string BBCrypto::getVersion() {
  return "20241116";
}

BBCrypto::BBCrypto()
    : logger_(logging::getLogger()) {
  LOG_INFO("\n\n\n==================================================================================");
  LOG_INFO("BBCrypto created version = {}", BBCrypto::getVersion());
}

BBCrypto::~BBCrypto() {
  finalize();
}

void BBCrypto::initialize(const nlohmann::json& para) {
  Config cfg = Config::fromJson(para);
  LOG_INFO("BBCrypto: engine version = {}", engine::ENGINE_VERSION);
  LOG_INFO("BBCrypto config {}", cfg.toStr());

  {
    // init instrUniv
    std::vector<std::string> allSymbol(cfg.vSubscribeSymbol);
    allSymbol.insert(allSymbol.end(), cfg.vAdditionalSymbol.begin(), cfg.vAdditionalSymbol.end());
    // std::sort(allSymbol.begin(), allSymbol.end());  // may leave the sequence order to user
    int idx = 0;
    for (const auto& sym : allSymbol) {
      InstrId instrId(idx);
      instrUniv_.add(instrId, sym);
      LOG_INFO("Init instrUniv {}={}", instrId.id, sym);
      ++idx;
    }
  }

  // init ring buffers
  marketDataQ_.setSize(cfg.marketDataQSize, engine::Data::getDefault()); // shall be large enough to accommodate few jsons bursts
  pMarketDataWriter_ = marketDataQ_.getWriter();

  orderUpdateQ_.setSize(cfg.orderUpdateQSize, engine::Data::getDefault());
  pOrderUpdateWriter_ = orderUpdateQ_.getWriter();

  pOrderQ_ = std::make_unique<nblg::OrderQueue>(cfg.orderQSize);
  pOrderQReader_ = pOrderQ_->getReader();
  LOG_INFO("Setting market data Q size={}, order update Q size={}, order Q size={}",
    cfg.marketDataQSize, cfg.orderUpdateQSize, cfg.orderQSize);

  // sim param, fill with default val
  bool simMode = false;
  std::string startDate;
  std::string endDate;
  // define engine, not started yet
  // TODO: (after shennong) use cfg to reduce parameter num
  pUCTX_ = std::make_unique<engine::UniversalContext>(
    instrUniv_, tradingStatusMgr_, globalCounter_, logger_, marketDataQ_, orderUpdateQ_, additionalQ_, simMode, startDate, endDate);
  engine::EngineConfig engineCFG;
  engineCFG.init(*pUCTX_, para);

  // connect all pipeline then update trading status
  // SN Strategy threads:
  // PrintListener       \
  //                      \
  // ...                   Engine Core 0 \
  // ToBListener         - ...           ---> MPSC OrderQ ---> processOrderQueue thread MakeOrder/CancelOrder -> SN
  // ...                   Engine Core K /
  //                      /
  // OrderUpdateListener /

  std::string nblgLibPath = para.at("nblgLibPath");
  pNblgLib_ = std::make_unique<nblg::NblgLib>(nblgLibPath.c_str());
  engine::EngineCoreContext ecc = pNblgLib_->makeEngineCores(*pUCTX_, engineCFG);
  pEngineCores_ = std::move(ecc.engineCores);

  for (auto& ecb : pEngineCores_) {
    auto pOrderWriter = pOrderQ_->getWriter();
    ecb->setOrderWriter(std::move(pOrderWriter));
  }

  TradingStatus status = TradingStatus::INVALID;
  status |= TradingStatus::MARKET_OPEN;
  tradingStatusMgr_.setStatus(status);

  initProd(cfg, para);

  LOG_INFO("Init finished.");
  fmt::print("Init finished.\n");
}

void BBCrypto::initProd(const Config& cfg, const nlohmann::json& para) {
  // market connection
  marketName_ = MarketConnection::getMarketNameEnum(cfg.market);
  LOG_INFO("market={} marketName={}", cfg.market, static_cast<int>(marketName_));

  bool subscribeToAdditional = marketName_ != MarketConnection::MarketName::BinanceFutures && !cfg.vAdditionalSymbol.empty();

  // start engines and pin
  if (cfg.pinStart + pEngineCores_.size() * cfg.pinStep >= std::thread::hardware_concurrency()) {
    throw std::runtime_error("Invalid pin param: CPU hardware_concurrency exceeded.");
  }
  int pinIdx = cfg.pinStart;
  for (auto& ec : pEngineCores_) {
    std::thread th;
    if (subscribeToAdditional)
      th = std::move(std::thread(&engine::EngineCoreBase::runProdWithAdditional, ec.get()));
    else
      th = std::move(std::thread(&engine::EngineCoreBase::runProd, ec.get()));
    setCPUAffinity(th.native_handle(), pinIdx);
    pinIdx += cfg.pinStep;
    th.detach();
  }
  LOG_INFO("all {} EC detached.", pEngineCores_.size());

  // subscribe instrument universe
  InstrUniv subscribeIU;
  for (auto& s : cfg.vSubscribeSymbol) {
    subscribeIU.add(instrUniv_.v2k(s), s);
  }

  // gateway
  auto gatewayCTX = createGatewayCTX(marketName_, pinIdx, subscribeIU, tradingStatusMgr_, pOrderUpdateWriter_.get(), posMgr_, initQryPosDone_, para);
  pGateway_ = std::move(MarketConnection::createGateway(marketName_, *gatewayCTX));
  pGateway_->start();
  pinIdx += cfg.pinStep;

  // start processOrder and pin
  startProcessOrderThread(marketName_, pinIdx);
  pinIdx += cfg.pinStep;

  // data source
  auto dataSourceCTX = createDataSourceCTX(marketName_, pinIdx, subscribeIU, tradingStatusMgr_, tobCountTotal_, tobCount_, pMarketDataWriter_.get(), para);
  pDataSource_ = std::move(MarketConnection::createDataSource(marketName_, *dataSourceCTX));
  pDataSource_->start();
  pinIdx += cfg.pinStep;
  // additional data source
  if (subscribeToAdditional) {
    InstrUniv additionalIU;
    for (auto& s : cfg.vAdditionalSymbol) {
      additionalIU.add(instrUniv_.v2k(s), s);
    }
    // additional subscription to binance futures
    additionalQ_.setSize(cfg.marketDataQSize, engine::Data::getDefault());
    pAdditionalQWriter_ = additionalQ_.getWriter();
    auto additionalMarket = MarketConnection::MarketName::BinanceFutures;
    auto additionalCTX = createDataSourceCTX(additionalMarket, pinIdx, additionalIU, tradingStatusMgr_, tobCountTotal_, tobCount_, pAdditionalQWriter_.get(), para);
    pAdditionalDS_ = std::move(MarketConnection::createDataSource(additionalMarket, *additionalCTX));
    pAdditionalDS_->start();
    pinIdx += cfg.pinStep;
  }

  // TODO: orderMgr shall be mv as a member of gateway
  // another (maybe redundant) cancel order safeguard
  //orderMgr_.setMaxWaitSec(para.value("maxOrderWaitSec", 30));

  // start AdminCmdServer thread and pin to low priority cpu
  unsigned adminCmdServerPort = para.value("adminCmdServerPort", 18888);
  auto funcOnAdminCmd = [this](const nlohmann::json& node) { return this->onAdminCmd(node); };
  LOG_INFO("Creating AdminCmdServer port={} pinIdx=-1", adminCmdServerPort);
  pAdmin_ = std::make_unique<AdminCmdServer>(adminCmdServerPort, funcOnAdminCmd);
  pAdmin_->start();
  startAdminCmdServerThread(-1);

  startMonitorThread(-1);

  std::this_thread::sleep_for(std::chrono::milliseconds(500)); //RH: give it a bit break
}

void BBCrypto::finalize() {
  fmt::print("!!!!!!!!!!!!!!!!!! BBCrypto finalize\n");
  LOG_INFO("BBCrypto finalize");

  adminRunning_.store(false); // stop AdminCmdServerThread and MonitorThread
  std::this_thread::sleep_for(std::chrono::milliseconds(1000));

  // now dataSource safe to stop
  pDataSource_->stop();
  if (pAdditionalDS_)
    pAdditionalDS_->stop();

  for (auto& ec : pEngineCores_) {
    ec->setExit();
  }

  // stop ProcessOrderThread
  orderQRunning_.store(false);
  std::this_thread::sleep_for(std::chrono::milliseconds(1000));

  // now gateway safe to stop
  pGateway_->stop();
}

bool BBCrypto::loop() {
  std::string line;
  std::getline(std::cin, line);
  if (line == "quit") {
    LOG_INFO("BBCrypto recv quit cmd");
    return false;
  }

  return true;
}

const InstrUniv& BBCrypto::getInstrUniv() const {
  return instrUniv_;
}

void BBCrypto::startProcessOrderThread(MarketConnection::MarketName market, int pinIdx) {
  std::thread processOrderThread = std::move(std::thread([this]{
    orderQRunning_.store(true);
    while (orderQRunning_) {
      nblg::Order order;
      if (pOrderQReader_->read(order)) {
        pGateway_->processOrder(order);
      } else {
        pGateway_->onIdle();
      }
    }
  }));
  setCPUAffinity(processOrderThread.native_handle(), pinIdx);
  processOrderThread.detach();
  LOG_INFO("processOrderQueue detached.");
}

void BBCrypto::startAdminCmdServerThread(int pinIdx) {
  std::thread adminThread = std::move(std::thread([this]{
    adminRunning_.store(true);
    while (adminRunning_) {
      pAdmin_->loop();
    }
  }));
  if (pinIdx >= 0) {
    setCPUAffinity(adminThread.native_handle(), pinIdx);
  }
  adminThread.detach();
  LOG_INFO("adminCmdServer thread detached.");
}

// we do periodic checking in this thread
// perhaps we could do onIdle here, too? to make critical path branchless
void BBCrypto::startMonitorThread(int pinIdx) {
  std::thread monitorThread = std::move(std::thread([this]{
    std::this_thread::sleep_for(std::chrono::seconds(10));
    while (adminRunning_) {
      //
      pDataSource_->checkConnection();
      if (pAdditionalDS_)
        pAdditionalDS_->checkConnection();

      // TODO: gateway check conncection

      // TODO: gateway check unexpected order status

      std::this_thread::sleep_for(std::chrono::seconds(30));
    }
  }));
  if (pinIdx >= 0) {
    setCPUAffinity(monitorThread.native_handle(), pinIdx);
  }
  monitorThread.detach();
  LOG_INFO("monitor thread detached.");
}

void BBCrypto::updateTradingStatus(const TradingStatusParam& tsp) {
  bool marketOpen        = tsp.marketOpen;
  bool allowTrading      = tsp.allowTrading;
  bool allowOpenPosition = tsp.allowOpenPosition;
  bool allowEvent        = tsp.allowEvent;

  if (!initQryPosDone_) {
    allowTrading = false;
    allowOpenPosition = false;
    allowEvent = false;
    LOG_ERROR("initQryPosDone_=false not allow trading");
  }

  TradingStatus status = TradingStatus::INVALID;
  status |= marketOpen ? TradingStatus::MARKET_OPEN : TradingStatus::INVALID;
  status |= allowTrading ? TradingStatus::ALLOW_TRADING : TradingStatus::INVALID;
  status |= allowOpenPosition ? TradingStatus::ALLOW_OPEN_POSITION : TradingStatus::INVALID;
  status |= allowEvent ? TradingStatus::ALLOW_EVENT : TradingStatus::INVALID;

  bool oldMarketOpen = tradingStatusMgr_.isMarketOpen();
  bool newMarketOpen = static_cast<bool>(status & TradingStatus::MARKET_OPEN);
  if (!oldMarketOpen && newMarketOpen) {
    // lastTS: init before check
    pDataSource_->onMarketOpen();
    if (pAdditionalDS_)
      pAdditionalDS_->onMarketOpen();
  }
  LOG_INFO("updateTradingStatus {}", static_cast<int>(status));
  tradingStatusMgr_.setStatus(status);
}

bool BBCrypto::onAdminCmd(const nlohmann::json& root) {
  if (!root.contains("strategy")) {
    LOG_ERROR("no strategy node in json");
    return false;
  }
  auto& node = root.at("strategy");

  if (node.value("ENGINE_UPDATE", false)) {
    EngineParamUpdate epu(node);
    LOG_WARN("sending EngineParamUpdate : {} ", epu.toString());
    for (auto& ec : pEngineCores_) {
      ec->onEngineUpdateThreadSafe(epu);
    }
    return true;
  }

  TradingStatusParam tsp(node);
  updateTradingStatus(tsp);
  return true;
}

int main(int argc, char* argv[]) {
  if (argc != 2) {
    fmt::print("usage: NblgCryptoProd JSON_PATH\n");
    return 1;
  }

  std::string jsonPath = argv[1];
  auto para = getJsonFromFile(jsonPath);
  auto logPath = expandLogPath(expandHomePath(para.at("nblgLogPath")));
  nblg::logging::initializeLogger(logPath, 64);

  {
    BBCrypto bbCrypto;
    bbCrypto.initialize(para);

    while (bbCrypto.loop()) {
      std::this_thread::yield();
    }
  }

  nblg::logging::finalizeLogger();
  return 0;
}
