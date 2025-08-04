#include "BBCrypto.h"
#include "EngineFactory.h"
#include "Macros.h"

#include <json/json.h>
#include <json/value.h>

#include <signal.h>
#include <time.h>

#include <mutex>
#include <set>

//#include "shennong/logger/logger.h"
//shennong::logging::Logger logger("BBCrypto", "logs/BBCrypto.log", 1048576,
//    spdlog::level::level_enum::debug, "twapConsole");

using namespace shennong::trading;

nlohmann::json toNlohmannJson(const Json::Value& jsoncppNode) {
  nlohmann::json node;

  if (jsoncppNode.isObject()) {
    for (const auto& key : jsoncppNode.getMemberNames()) {
      node[key] = toNlohmannJson(jsoncppNode[key]);
    }
  } else if (jsoncppNode.isArray()) {
    for (const auto& item : jsoncppNode) {
      node.push_back(toNlohmannJson(item));
    }
  } else if (jsoncppNode.isString()) {
    node = jsoncppNode.asString();
  } else if (jsoncppNode.isBool()) {
    node = jsoncppNode.asBool();
  } else if (jsoncppNode.isInt()) {
    node = jsoncppNode.asInt();
  } else if (jsoncppNode.isUInt()) {
    node = jsoncppNode.asUInt();
  } else if (jsoncppNode.isInt64()) {
    node = jsoncppNode.asInt64();
  } else if (jsoncppNode.isUInt64()) {
    node = jsoncppNode.asUInt64();
  } else if (jsoncppNode.isDouble()) {
    node = jsoncppNode.asDouble();
  } else if (jsoncppNode.isNull()) {
    node = nullptr;
  } else {
    throw std::runtime_error("toNlohmannJson unknown type");
  }

  return node;
}

// linux timer signal handler
void timerHandler(union sigval sv) {
  BBCrypto* pStrategy = static_cast<BBCrypto*>(sv.sival_ptr);
  pStrategy->OnTimerCheck();
}

namespace shennong::trading {
  bool GlobalInit(Json::Value const& strategiesGlobalConfigJson) {
    return true;
  }

  STRATEGY_GLOBAL_INITIALIZE_ENV_EXPORT_FUNC_DEFINE(GlobalInit)
  STRATEGY_IMPL_EXPORT_FUNC_DECLARE(CreateStrategy)

  Strategy** CreateStrategy(StrategyCommonParam const& comm, Json::Value const& para, std::string& err) {
    nblg::logging::initializeLogger(comm.ptrLogger);
    auto strategy = new BBCrypto(comm);
    if (!strategy->Init(comm, para, err)) {
      delete strategy;
      return nullptr;
    }
    //return new Strategy * [2]{ strategy, nullptr };
    return new Strategy * [1]{ strategy };
  }
}

BBCrypto::Config BBCrypto::Config::fromJson(const nlohmann::json& node) {
  BBCrypto::Config cfg = {
    .marketDataQSize  = node.at("marketDataQSize"),
    .orderUpdateQSize = node.at("orderUpdateQSize"),
    .orderQSize       = node.at("orderQSize"),
    .pinStart         = node.at("pinStart"),
    .pinStep          = node.at("pinStep"),
    .market           = node.at("market"),
  };
  for (const auto& symbol : node["symbols"]) {
    cfg.vSymbol.push_back(symbol.get<std::string>());
  }
  for (const auto& symbol : node["subscribeSymbols"]) {
    cfg.vSubscribeSymbol.push_back(symbol.get<std::string>());
  }
  if (cfg.pinStart <= 0 || cfg.pinStep <= 0) {
    throw std::runtime_error("Invalid pin param.");
  }

  return cfg;
}


BBCrypto::BBCrypto(StrategyCommonParam const& comm)
  : Strategy(*comm.ptrLogger, comm.ptrCtx),
    logger_(*nblg::logging::getLogger()),
    ctx_(*static_cast<RecvResidentContext*>(comm.ptrCtx)),
    orderMgr_(ctx_) {
  logger_.error("BBCrypto created version = {}", GetVersion());
}

BBCrypto::~BBCrypto() {
  Free();
}

bool BBCrypto::Init(StrategyCommonParam const& comm, Json::Value const& jsoncppPara, std::string& err) {
  auto para = toNlohmannJson(jsoncppPara);
  simMode_ = para.value("simMode", true);
  logger_.error("BBCrypto: engine version = {}, SIM_MODE = {}", engine::ENGINE_VERSION, simMode_);
  // this is the only place we depend on `comm`, which is defined in job.json (SN)
  logger_.info("start={} end={}", comm.startTime, comm.endTime);

  Config cfg = Config::fromJson(para);
  logger_.debug("BBCrypto config {}", cfg.toStr());

  { // init instrUniv
    std::sort(cfg.vSymbol.begin(), cfg.vSymbol.end());
    int idx = 0;
    for (const auto& sym : cfg.vSymbol) {
      InstrId instrId(idx);
      instrUniv_.add(instrId, sym);
      logger_.info("Init instrUniv {}={}", instrId.id, sym);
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
  logger_.info("Setting market data Q size={}, order update Q size={}, order Q size={}",
    cfg.marketDataQSize, cfg.orderUpdateQSize, cfg.orderQSize);

  // define engine, not started yet
  std::string startDate = para.value("startDate", "");
  std::string endDate = para.value("endDate", "");
  pUCTX_ = std::make_unique<engine::UniversalContext>(
    instrUniv_, tradingStatusMgr_, globalCounter_, logger_, marketDataQ_, orderUpdateQ_, additionalQ_, simMode_, startDate, endDate);

  engine::EngineConfig engineCFG;
  engineCFG.init(*pUCTX_, para);

  // auto orderQueueSize = para["orderQueueSize"].asUInt64();
  // logger_.info("orderQueueSize={}", orderQueueSize);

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

  if (simMode_) {

  } else {
    // start engines and pin
    if (cfg.pinStart + pEngineCores_.size() * cfg.pinStep >= std::thread::hardware_concurrency()) {
      throw std::runtime_error("Invalid pin param: CPU hardware_concurrency exceeded.");
    }
    int pinIdx = cfg.pinStart;
    for (auto& ec : pEngineCores_) {
      std::thread th(&engine::EngineCoreBase::runProd, ec.get());
      setCPUAffinity(th.native_handle(), pinIdx);
      pinIdx += cfg.pinStep;
      th.detach();
    }
    logger_.info("all {} EC detached.", pEngineCores_.size());

    // set market connection
    marketName_ = MarketConnection::getMarketNameEnum(cfg.market);
    logger_.info("market={} marketName={}", cfg.market, static_cast<int>(marketName_));

    // subscribe may be subset of all symbol universe
    for (auto& subSymbol : cfg.vSubscribeSymbol) {
      subscribeInstrUniv_.add(instrUniv_.v2k(subSymbol), subSymbol);
    }

    // define data source, not subscribed yet
    auto dataSourceCTX = createDataSourceCTX(marketName_, -1, subscribeInstrUniv_, tradingStatusMgr_,  tobCountTotal_, tobCount_, pMarketDataWriter_.get(), para);
    pDataSource_ = std::move(MarketConnection::createDataSource(marketName_, *dataSourceCTX));

    // define gateway, connect and init
    auto gatewayCTX = createGatewayCTX(marketName_, -1, subscribeInstrUniv_, tradingStatusMgr_, pOrderUpdateWriter_.get(), posMgr_, initQryPosDone_, para);
    pGateway_ = std::move(MarketConnection::createGateway(marketName_, *gatewayCTX));

    // start processOrder and pin
    startProcessOrderThread(marketName_, pinIdx);
    pinIdx += cfg.pinStep;

    // start market connection(subscription)
    if (marketName_ == MarketConnection::MarketName::SN) {
      // we may stop SN calling OnRecv* functions by setting `symbol_list` and `sub_type_list` empty
      //     in /opt/yr_system/yr_system/market/0.0.3/config/input/binance_future.json
      // if that is allowed, we could proceed to discard `earlyReturnSN`
      // TODO: check with Henry
      earlyReturnSN_ = false;
    } else {
      earlyReturnSN_ = true;
      pDataSource_->start();
    }

    // check market data disconnection
    alertThreshold_ = para.value("alertThreshold", 30);
    unsigned interval = para.value("timerInterval", 30);
    regSigTimerEvent(interval);

    // another (maybe redundant) cancel order safeguard
    orderMgr_.setMaxWaitSec(para.value("maxOrderWaitSec", 30));

    // start AdminCmdServer thread and pin to low priority cpu
    unsigned adminCmdServerPort = para.value("adminCmdServerPort", 18888);
    auto funcOnAdminCmd = [this](const nlohmann::json& node) { return this->onAdminCmd(node); };
    logger_.info("Creating AdminCmdServer port={} pinIdx=-1", adminCmdServerPort);
    pAdmin_ = std::make_unique<AdminCmdServer>(adminCmdServerPort, funcOnAdminCmd);
    pAdmin_->start();
    startAdminCmdServerThread(-1);

    std::this_thread::sleep_for(std::chrono::milliseconds(500)); //RH: give it a bit break
  }

  logger_.info("Init finished.");
  return true;
}

void BBCrypto::Free() {
  logger_.info("BBCrypto Free");

  orderQRunning_.store(false);
  adminRunning_.store(false);
  // for (auto& ec : pEngineCores_) {
  //   if (ec) {
  //     ec->onTradingStatusUpdate(nblg::TradingStatus::INVALID);
  //   }
  // }
}

std::string BBCrypto::GetVersion() {
  return "2024-11-11";
}

void BBCrypto::GetPredictionKeyList(std::vector<std::string>& list) {
  return;
}

const InstrUniv& BBCrypto::getInstrUniv() const {
  return instrUniv_;
}

// help runSim
void BBCrypto::fillOrderUpdate(OrderUpdate& ou, long orderId) {
  orderMgr_.fillOrderUpdate(orderId, ou);
}

void BBCrypto::setInitQryPosDone() {
  initQryPosDone_.store(true);
}

void BBCrypto::OnRecvDayBegin(RecvDayBeginContext& context) {
  if (!earlyReturnSN_) {
    ctx_.QueryAccountPosition();
  }
}

void BBCrypto::OnRecvQuote(RecvQuoteContext& context) {
  if (earlyReturnSN_) return;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto symbol = context.GetSymbolName();
  auto quote = context.GetQuoteData();
  const auto& dt = quote->exchange_datetime;
  const auto bq = quote->bid_volume.get_double();
  const auto aq = quote->ask_volume.get_double();

  auto tobCountTotal = tobCountTotal_.getCounter();
  if_unlikely (tobCountTotal % 50000 == 0 || bq < 0.0 || aq < 0.0) {
    logger.warn("BBCrypto MO={} ts={} exch_date={} exch_time={} counter={} instr={} "
                "bid-ask {}-{} bq-aq {}-{} Qlag {}",
                isMarketOpen, dt.timestamp, dt.date, dt.time, tobCountTotal, symbol,
                quote->bid_price.get_double(), quote->ask_price.get_double(),
                bq, aq, pMarketDataWriter_->getLagStatus());
  }

  if_unlikely (!isMarketOpen) {
    return;
  }

//  static size_t now = 0;
//  if (dt.timestamp < now){
//    static size_t goingBackCounter = 0;
//    logger.error("ReceivedQuote that goes back in time ts {} vs now {}, counter {}",
//                 dt.timestamp, now, goingBackCounter++);
//    logger.flush();
//    //return;
//  }
//  now = dt.timestamp;

  engine::Data data = {
    .type = engine::DataType::ToB,
    .toB = {
      dt.timestamp,
      quote->bid_price.get_double(),
      quote->ask_price.get_double(),
      quote->bid_volume.get_double(),
      quote->ask_volume.get_double(),
      instrUniv_.v2k(symbol),
      static_cast<size_t>(tobCount_.getCounter())
    }
  };
  pMarketDataWriter_->write(data);
  lastTS_ = dt.timestamp;
  processOrderInSim();
}

void BBCrypto::OnRecvTransaction(RecvTransactionContext& context) {
  if (earlyReturnSN_) return;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (unlikely(!isMarketOpen)) {
    return;
  }

  auto symbol = context.GetSymbolName();
  auto trans = context.GetTransactionData();
  const auto& dt = trans->exchange_datetime;

  engine::Data data = {
    .type = engine::DataType::Print,
    .print = {
      dt.timestamp,
      trans->price.get_double(),
      trans->volume.get_double(),
      instrUniv_.v2k(symbol),
      trans->side == Side::kBuy ? SideSgn::BUY : SideSgn::SELL,
    }
  };

  static size_t counter = 0;
  if (counter++ % 5000 == 0)
    logger_.warn("BBCrypto Trx data c {} Qlag {} detail {}",
                 counter, pMarketDataWriter_->getLagStatus(), data.print.toStr());

  pMarketDataWriter_->write(data);
  lastTS_ = dt.timestamp;
  processOrderInSim();
}

void BBCrypto::OnRecvDepth(RecvDepthContext& context) {
  if (earlyReturnSN_) return;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (unlikely(!isMarketOpen)) {
    return;
  }

  auto symbol = context.GetSymbolName();
  auto depth = context.GetDepthData();

  // not used: depth->update_id
  engine::Data data = {
    .type = engine::DataType::BookDepth,
    .bookDepth = {
      depth->exchange_datetime.timestamp,
      depth->price.get_double(),
      depth->volume.get_double(),
      instrUniv_.v2k(symbol),
      depth->side == Side::kBuy ? SideSgn::BUY : SideSgn::SELL,
      static_cast<bool>(depth->is_snapshot),
    }
  };

  static size_t counter = 0;
  if (counter++ % 2000000 == 0) {
    logger_.warn("BBCrypto Depth data c {} Qlag {} detail {}",
                 counter, pMarketDataWriter_->getLagStatus(), data.bookDepth.toStr());
  }

  pMarketDataWriter_->write(data);
  lastTS_ = depth->exchange_datetime.timestamp;
  processOrderInSim();
}


void BBCrypto::OnRecvParquetData(const engine::Data& data) {
  pMarketDataWriter_->write(data);
  processOrderInSim();
}

void BBCrypto::OnRecvOrderUpdate(RecvOrderUpdateContext& context) {
  if (earlyReturnSN_) return;

  static size_t counter = 0;
  ++counter;

  OrderUpdate ou;
  auto order = context.GetOrder();
  auto orderId = order->GetOrderId();
  ou.id = instrUniv_.v2k(context.GetSymbolName());

  ORDERSTATUS status = order->GetState();
  switch (status) {
  case ORDERSTATUS_INVALID:
  case ORDERSTATUS_INVALIDINTERNAL:
    ou.status = OrderUpdate::Status::Rejected;
    break;
  case ORDERSTATUS_CANCELLED:
    ou.status = OrderUpdate::Status::Cancelled;
    break;
  case ORDERSTATUS_FILLED: {
    ou.status = OrderUpdate::Status::Filled;
    writePosition(context.GetSymbolName(), context.GetPosition(), Pos::Source::Order);
    break;
  }
  case ORDERSTATUS_UNKNOWN:
    break;//RH: fix all the cases, can not just break as status and etc are not set.
  case ORDERSTATUS_UNACK:
    break;//RH: fix all the cases, can not just break as status and etc are not set.
  case ORDERSTATUS_TOBEREPORTED:
    break;//RH: fix all the cases, can not just break as status and etc are not set.
  case ORDERSTATUS_REPORTED:
    ou.status = OrderUpdate::Status::New;
    break;
  case ORDERSTATUS_PARTFILLED:
    ou.status = OrderUpdate::Status::PartiallyFilled;
    writePosition(context.GetSymbolName(), context.GetPosition(), Pos::Source::Order);
    break;
  case ORDERSTATUS_CANCELING:
    ou.status = OrderUpdate::Status::Rejected;
    break; //RH: fix all the cases, can not just break as status and etc are not set.
  default:
    throw std::runtime_error("Unknown order status");
  }

  {
    std::scoped_lock lock(spinlock_);
    if (likely(orderMgr_.existSNId(orderId))) {
      orderMgr_.update(orderId, ou);
    } else {
      logger_.error("OnRecvOrderUpdate orderId={} not found", orderId);
      return;
    }
  }

  ou.filledQty = order->GetDealtVolume(); //RH: shall we move this to Filled/Paritial case only?
  ou.filledAP = order->GetAverageDealtPrice();

  if (ou.status == OrderUpdate::Status::INVALID) {
    logger_.warn("OnRecvOrderUpdate NOT PROCESSED! orig_status={} Eng={} instr={} orderId={} handle={} status={} filledQty={}",
                 status, ou.engineId.toInt(), ou.id.toStr(), orderId, ou.handle, static_cast<int>(ou.status), ou.filledQty);
    return;
  }

  engine::Data data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pOrderUpdateWriter_->write(data);

  logger_.info("OnRecvOrderUpdate Eng={} instr={} orderId={} handle={} status={} filledQty={} filledAP={}",
    ou.engineId.toInt(), ou.id.toStr(), orderId, ou.handle, static_cast<int>(ou.status), ou.filledQty, ou.filledAP);
  processOrderInSim();
}

void BBCrypto::OnRecvPositionUpdate(RecvPositionUpdateContext& context) {
  if (earlyReturnSN_) return;

  positionUpdateSymbolCount.fetch_add(1);
  auto symbol = context.GetSymbolName();
  auto totalSymbol = context.GetTotalSymbol();
  auto pos = context.GetPosition();
  logger_.info("OnRecvPositionUpdate symbol={} {}/{}", symbol, positionUpdateSymbolCount, totalSymbol);

  if (totalSymbol > 0 && pos != nullptr) {
    writePosition(symbol, pos, Pos::Source::Query);
  }

  if (positionUpdateSymbolCount >= totalSymbol) {
    positionUpdateSymbolCount.store(0);
    if (!initQryPosDone_) {
      initQryPosDone_.store(true);
      logger_.info("OnRecvPositionUpdate initQryPosDone=true");
    }
  }
}

// check `onTimerInteval` in SN trading_config.json, current value=15
void BBCrypto::OnTimer(RecvOnTimerContext& context) {
  // if (now - prevQryPosTime_ > 60'000'000'000LL) {
  //   prevQryPosTime_ = now;
  //   QueryAccountPosition();
  // }
}

bool BBCrypto::OnModifyCmd(RecvModifyCmdContext& context) {
  const ModifyCmd::ModifyCmdType type = context.GetModifyCmdType();
  const ModifyCmd::ModifyCommand* cmd = context.GetModifyCommand();

  if (type == ModifyCmd::ModifyCmdType::MODIFY_STOP_TASK) {
    auto cmd_stop = (const ModifyCmd::StopTask*)cmd;
    logger_.error("OnModifyCmd::StopTask, close: {}", cmd_stop->close);
    TradingStatus status = TradingStatus::INVALID;
    tradingStatusMgr_.setStatus(status);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    context.Exit();
  }

  return true;
}

bool BBCrypto::OnControlCmd(RecvControlCmdContext& context, std::string& errorMsg) {
  Json::Value jsoncppNode = context.GetCmdJson();
  auto node = toNlohmannJson(jsoncppNode);
  onAdminCmd(node);

  bool finished = node.value("FINISHED", false);
  if (finished) {
    logger.info("BBCrypto::OnControlCmd FINISHED");
    for (auto& ec : pEngineCores_) {
      ec->setExit();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    ctx_.Exit();
  }

  return true;
}

void BBCrypto::startProcessOrderThread(MarketConnection::MarketName market, int pinIdx) {
  std::thread processOrderThread;
  if (market == MarketConnection::MarketName::SN) {
    processOrderThread = std::move(std::thread([this]{
      orderQRunning_.store(true);
      while (orderQRunning_) {
        nblg::Order order;
        if (pOrderQReader_->read(order)) {
          // can we make SN as a type of pGateway?
          // then we could get rid of market if/else
          processOrderQueueSN(order);
        }
      }
    }));
  } else {
    processOrderThread = std::move(std::thread([this]{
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
  }
  setCPUAffinity(processOrderThread.native_handle(), pinIdx);
  processOrderThread.detach();
  logger_.info("processOrderQueue detached.");
}

void BBCrypto::startAdminCmdServerThread(int pinIdx) {
  std::thread adminThread;
  adminThread = std::move(std::thread([this]{
    adminRunning_.store(true);
    while (adminRunning_) {
      pAdmin_->loop();
    }
  }));
  if (pinIdx >= 0) {
    setCPUAffinity(adminThread.native_handle(), pinIdx);
  }
  adminThread.detach();
  logger_.info("adminCmdServer thread detached.");
}

void BBCrypto::processOrderQueueSN(const nblg::Order& order) {
  switch (order.kind) {
  case nblg::Order::Kind::NEW_ORDER: {
    if (unlikely(orderMgr_.existHandle(order.handle))) {
      //logger_.error("MakeOrder duplicate handle={}", order.handle);
      throw std::runtime_error("MakeOrder duplicate order handle = " + to_string(order.handle));
    }

    StrategyMakeOrder smo;
    const auto& symbol = instrUniv_.k2v(order.instrId);
    smo.ticker = Ticker(symbol);
    smo.direction = (order.side == SideSgn::BUY) ? DIRECTION::DIRECTION_BUY : DIRECTION::DIRECTION_SELL;
    smo.offset = OFFSET::OFFSET_OPEN;
    switch (order.tif) {
    case nblg::Order::TimeInForce::INVALID:
      logger_.error("ignore handle={} tif=INVALID", order.handle);
      return;
    case nblg::Order::TimeInForce::IOC:
      smo.timeInForce = TIMEINFORCE_IOC;
      break;
    case nblg::Order::TimeInForce::GTX:
      smo.timeInForce = TIMEINFORCE_GTX;
      break;
    }
    smo.volume = order.qty;
    smo.priceType = (order.type == nblg::Order::Type::LIMIT) ? ORDERTYPE_LIMIT : ORDERTYPE_LIMIT_MAKER;
    smo.price = order.px;

#ifdef BENCHMARK_LATENCY_ENABLED
    auto tp = std::chrono::system_clock::now();
    auto nowNano = std::chrono::duration_cast<std::chrono::nanoseconds>(tp.time_since_epoch()).count();
    auto t2e = order.bufferTime - order.recvTime;
    auto t2o = nowNano - order.recvTime;
    logger_.info("MakeOrder tick2engine={} tick2order={}", t2e, t2o);
#endif

    long orderId;
    {
      std::scoped_lock lock(spinlock_);
      orderId = ctx_.MakeOrder(smo);
      if (unlikely(orderId < 0)) {
        logger_.error("MakeOrder failed orderId={} handle={}", orderId, order.handle);
        return;
      }
      orderMgr_.insert(orderId, order);
    }
    logger_.info("MakeOrder Eng={} instr={} orderId={} handle={} side={} px={} qty={} tif={}",
      order.engineId.toInt(), order.instrId.toInt(), orderId, order.handle,
      (order.side == SideSgn::BUY) ? 'B' : 'S', order.px, order.qty, static_cast<int>(order.tif));
    break;
  }

  case nblg::Order::Kind::CANCEL_ORDER: {
    long orderId;
    {
      std::scoped_lock lock(spinlock_);
      orderId = orderMgr_.recordCancelTs(order.handle);
    }

#ifdef BENCHMARK_LATENCY_ENABLED
    auto tp = std::chrono::system_clock::now();
    auto nowNano = std::chrono::duration_cast<std::chrono::nanoseconds>(tp.time_since_epoch()).count();
    auto t2e = order.bufferTime - order.recvTime;
    auto t2o = nowNano - order.recvTime;
    logger_.info("CalcelOrder tick2engine={} tick2order={}", t2e, t2o);
#endif

    auto ret = ctx_.CancelOrder(orderId);
    if (!ret) {
      logger_.error("CancelOrder failed orderId={} handle={}", orderId, order.handle);
    } else {
      logger_.info("CancelOrder orderId={} handle={}", orderId, order.handle);
    }
    break;
  }

  default:
    logger_.error("Unknown kind handle={}", order.handle);
    break;
  }
}

void BBCrypto::processOrderInSim() {
#ifdef SIM_MODE_ENABLED
  for (auto& ec : pEngineCores_) {
    ec->runInSim();
  }
  nblg::Order order;
  while (pOrderQReader_->read(order)) {
    processOrderQueueSN(order);
  }
#endif
}

void BBCrypto::writePosition(const char* symbol, const Position* pos, Pos::Source source) {
  const auto& symbols = instrUniv_.getAllByName();
  auto it = symbols.find(symbol);
  if (it != symbols.end()) {
    double qty = pos->GetVolume().get_double();
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(it->second, qty, source)
    };
    logger_.info("writePosition {} {} {}", symbol, qty, source == Pos::Source::Order ? "Order" : "Query");
    pOrderUpdateWriter_->write(data);
    processOrderInSim();
  }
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
    logger_.error("initQryPosDone_=false not allow trading");
  }

  TradingStatus status = TradingStatus::INVALID;
  status |= marketOpen ? TradingStatus::MARKET_OPEN : TradingStatus::INVALID;
  status |= allowTrading ? TradingStatus::ALLOW_TRADING : TradingStatus::INVALID;
  status |= allowOpenPosition ? TradingStatus::ALLOW_OPEN_POSITION : TradingStatus::INVALID;
  status |= allowEvent ? TradingStatus::ALLOW_EVENT : TradingStatus::INVALID;

  bool oldMarketOpen = tradingStatusMgr_.isMarketOpen();
  bool newMarketOpen = static_cast<bool>(status & TradingStatus::MARKET_OPEN);
  if (!oldMarketOpen && newMarketOpen) {
    // set lastTS to now, in case linux timer signal before any market data received
    // this should happen before setStatus()
    lastTS_ = getEpochNs();
  }
  logger_.info("updateTradingStatus {}", static_cast<int>(status));
  tradingStatusMgr_.setStatus(status);

  if (!oldMarketOpen && newMarketOpen) {
    //std::this_thread::sleep_for(std::chrono::milliseconds(500)); // damon: temp solution sleep after status change
    if (!earlyReturnSN_) {
      ctx_.ReqDepthSnapshot();
    }
  }
}

bool BBCrypto::onAdminCmd(const nlohmann::json& root) {
  if (!root.contains("strategy")) {
    logger_.error("no strategy node in json");
    return false;
  }
  auto& node = root.at("strategy");

  if (node.value("ENGINE_UPDATE", false)) {
    EngineParamUpdate epu(node);
    logger_.warn("sending EngineParamUpdate : {} ", epu.toString());
    for (auto& ec : pEngineCores_) {
      ec->onEngineUpdateThreadSafe(epu);
    }
    return true;
  }

  TradingStatusParam tsp(node);
  updateTradingStatus(tsp);
  return true;
}

void BBCrypto::OnTimerCheck() {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if_unlikely (!isMarketOpen) {
    return;
  }

  auto nowNano = getEpochNs();
  auto last = lastTS_.load();
  if (nowNano > last + alertThreshold_ * ONE_SEC_IN_NANO) {
    // alert on slack through python script, checking log files
    logger_.error("Critical! No MD upate for {} secs! Market connection restarting!", alertThreshold_);
    logger_.error("now {}, last {}", nowNano, last);

    if (marketName_ == nblg::MarketConnection::MarketName::SN) {
      // switch all engines to data only so that dev can still investigate
      // note we don't recover tradingStatus for SN
      TradingStatus status = TradingStatus::INVALID;
      status |= TradingStatus::MARKET_OPEN;
      tradingStatusMgr_.setStatus(status);
    } else {
      pDataSource_->restart();
      pGateway_->restart(); // would stashStatus and stashPopStatus
    }
  }
  // TODO: besides market data, check (unfinished) order status

  {
    // try cancel again if order waits too long
    std::scoped_lock lock(spinlock_); // may reduce lock scope
    orderMgr_.checkLiveOrders(nowNano);
  }
}

void BBCrypto::regSigTimerEvent(unsigned interval) {
  if (interval < 1)
    throw std::runtime_error("timer interval too small.");
  sigevent sev;
  timer_t timerid;

  sev.sigev_notify = SIGEV_THREAD;
  sev.sigev_value.sival_ptr = this;
  sev.sigev_notify_function = timerHandler;
  sev.sigev_notify_attributes = nullptr;

  if (timer_create(CLOCK_REALTIME, &sev, &timerid) == -1) {
    perror("timer_create");
    throw std::runtime_error("failed in timer_create.");
  }

  itimerspec its;
  its.it_value.tv_sec = interval;
  its.it_value.tv_nsec = 0;
  its.it_interval.tv_sec = interval;
  its.it_interval.tv_nsec = 0;

  if (timer_settime(timerid, 0, &its, nullptr) == -1) {
    perror("timer_settime");
    throw std::runtime_error("failed in timer_settime.");
  }
}

// void OnHanlde(RecvDataContext& context, const char* symbol, long long yyyymmdd, long long hhmmss, long long hhmmssfff) {
//   auto target = _target[symbol];
//   auto executed = context.GetPosition()->GetExpectedVolume();
//   if (abs(executed.value) >= abs(target.value))
//   {
//       return;
//   }
//
//   _nextSyncs[symbol] = now + _sync;
//
//   auto exposure = Volume(exposure_i64, target.ratio);
//   LOG_INFO("symbol {}, target {}, executed {}, exposure {}, showhand {}", \
//       symbol, target, executed, exposure, showhand);
//   LOG_INFO("data_type={}, {}, {}", (int)context.GetDataType(), yyyymmdd, hhmmss);
//   
//   // vol  abs
//   auto vol = Volume(abs(exposure.value), exposure.ratio);
//
//   // 计算委托价
//   std::string price_msg;
//   auto calc_price = PricingFormula(symbol, target > 0, price_msg); // 定价公式
//   
//   // 暂时都用对手价
//   auto price = target < 0 ? _last_bid_price[symbol] : _last_ask_price[symbol];
//   if (price.value == 0)
//   {




//       price = _last_trade_price[symbol];
//   }
//   
//   if (vol.get_double() * price.get_double() < _minAmt.get_double())
//   {
//       LOG_INFO("orderAmt too small: symbol={} volume={}, price={}, minAmt={}", symbol, vol, price, _minAmt);
//       return;
//   }
//
//   long long cancelTime = now + (showhand ? (_sync / 2) : (_sync - 1));  // 不成交撤单时间
//
//   LOG_INFO("MakeOrder: symbol={} volume={}, price={}, reserve={}",\
//       symbol, vol, price, std::to_string(cancelTime));
//   
//   StrategyMakeOrder sOrder = {
//       Ticker(symbol),
//       (target > 0) ? DIRECTION::DIRECTION_BUY : DIRECTION::DIRECTION_SELL,
//       (target > 0) ? OFFSET::OFFSET_OPEN : OFFSET::OFFSET_CLOSE,
//       TIMEINFORCE_None,
//       false,
//       false,
//       -1,
//       -1,
//       vol,
//       ORDERTYPE_LIMIT,
//       price,
//       false,
//       price_msg,
//       (long)cancelTime,   // 秒数时间戳用long 就可以存下来
//       (long)hhmmssfff,
//       0
//   };
//   
//   // auto id = context.MakeOrder(sOrder); // 两个同步周期去撤单
//   auto id = MakeOrder(sOrder); // 两个同步周期去撤单
//   if (id < 0)
//   {
//       LOG_ERROR("MakeOrder failed: {}", id);
//       return;
//   }
//   LOG_INFO("MakeOrder symbol: {} orderId: {}, cancel_timestamp: {}", symbol, id, cancelTime);
// }

