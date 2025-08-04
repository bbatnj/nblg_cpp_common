#include <string>

#include "MarketConnection/Init.h"
#include "InstrUniv.h"
// #include "OrderMgr.h"

using namespace nblg;

nlohmann::json GatewayParams = {
  {"TestFutures", {
    {"market", "TestFutures"},
    {"symbol", "BTCUSDT.OKF"},
    {"nblgLogPath",    "~/nblg/test1/log/testGatewayTest.log"},
    {"exchInfoPath",   ""},
    {"apiKeyPath",     ""},
    {"secretKeyPath",  ""},
  }},
  {"OKXFutures", {
    {"market", "OKXFutures"},
    {"symbol", "BTCUSDT.OKF"},
    {"nblgLogPath",    "~/nblg/okx1/log/testGatewayOKX.log"},
    {"exchInfoPath",   "~/nblg/okx1/config/instrumentsSwap"},
    {"apiKeyPath",     "~/nblg/okx1/config/apiKey.txt"},
    {"passphrasePath", "~/nblg/okx1/config/passphrase.txt"},
    {"secretKeyPath",  "~/nblg/okx1/config/secretKey.txt"},
    {"isVIP",          false},
  }},
  {"BitMartFutures", {
    {"market", "BitMartFutures"},
    {"symbol", "BTCUSDT.BMF"},
    {"nblgLogPath",    "~/nblg/bitmart1/log/testGatewayBitMart.log"},
    {"exchInfoPath",   "~/nblg/bitmart1/config/BitMartFuturesExchangeInfo.json"},
    {"apiKeyPath",     "~/nblg/bitmart1/config/apiKey.txt"},
    {"secretKeyPath",  "~/nblg/bitmart1/config/secretKey.txt"},
    {"apiMemo",        "NBLG"},
  }}
};

void submitOrder(nblg::MarketConnection::Gateway* trader, int orderId, double price, double quantity, char direction, const std::string& tif) {
  nblg::Order::TimeInForce t;
  if (tif == "ioc")
    t = nblg::Order::TimeInForce::IOC;
  else if (tif == "gtx")
    t = nblg::Order::TimeInForce::GTX;
  nblg::SideSgn d;
  if (direction == 's')
    d = nblg::SideSgn::SELL;
  else
    d = nblg::SideSgn::BUY;
  nblg::Order order( nblg::EngineId(1), t, d, orderId, price, quantity );
  order.instrId = nblg::InstrId(0);
  std::cout << "submit order " << order.toStr() << '\n';
  trader->newOrder(order);
}

void cancelOrder(nblg::MarketConnection::Gateway* trader, int orderId) {
  nblg::Order order;
  order.handle = orderId;
  order.instrId = nblg::InstrId(0);
  std::cout << "cancel order " << orderId << '\n';
  trader->cancelOrder(order);
}

int main(int argc, char* argv[]) {
  if (argc != 2) {
    fmt::print("usage: TestGateway MarketName\n");
    return 1;
  }

  std::string marketName = argv[1];
  if (!GatewayParams.contains(marketName)) {
    fmt::print("{} not in config\n", marketName);
    return 1;
  }

  const auto& para = GatewayParams.at(marketName);
  nblg::InstrUniv subscribeInstrUniv_;
  nblg::engine::DataBuffer dataBuffer;
  dataBuffer.setSize(65536, nblg::engine::Data::getDefault());
  std::unique_ptr<nblg::engine::DataBuffer::Writer> pDataWriter_ = dataBuffer.getWriter();
  nblg::PosMgr posMgr_;
  std::atomic_bool initQryPosDone_;
  nblg::TradingStatusMgr tsMgr_;

  nblg::logging::initializeLogger(para.at("nblgLogPath"), 65536, 1);
  auto logger = logging::getLogger();
  QUILL_LOG_INFO(logger, "\n\n\n==================================================================================");

  std::string marketNameString{};
  subscribeInstrUniv_.add(nblg::InstrId(0), para.at("symbol"));

  auto market_ = MarketConnection::getMarketNameEnum(para.at("market"));
  auto gatewayCTX = createGatewayCTX(market_, -1, subscribeInstrUniv_, tsMgr_, pDataWriter_.get(), posMgr_, initQryPosDone_, para);
  auto pGateway_ = std::move(MarketConnection::createGateway(market_, *gatewayCTX));
  pGateway_->start();

  std::atomic_bool exited = false;
  std::thread keepAlive([&pGateway_, &exited]() {
    while (!exited.load()) {
      pGateway_->onIdle();
      std::this_thread::sleep_for(std::chrono::seconds(5));
      fmt::print("keep alive.\n");
    }
  });

  std::thread consumeQ([&exited, &dataBuffer]() {
    std::unique_ptr<nblg::engine::DataBuffer::Reader> pDataReader_ = dataBuffer.getReader();
    engine::Data data = engine::Data::getDefault();
    while (!exited.load()) {
      if (pDataReader_->read(data)) {
        fmt::print("EC receive {}\n", data.toStr());
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
      }
    }
  });

  std::string input;
  std::cout << "sumbit/cancel/exit: \n";
  while (true) {
    std::cout << "Enter command:\n";
    std::getline(std::cin, input);

    // Exit command
    if (input == "exit" || input == "quit") {
      break;
    }

    std::istringstream iss(input);
    std::string command;
    iss >> command;

    if (command == "new") {
      // Parsing new order: "new 12306 59600 0.002 s gtx"
      int orderId;
      double price, quantity;
      char direction;
      std::string tif;

      iss >> orderId >> price >> quantity >> direction >> tif;

      submitOrder(pGateway_.get(), orderId, price, quantity, direction, tif);
    }
    else if (command == "cancel") {
      // Parsing cancel command: "cancel 12306"
      int orderId;
      iss >> orderId;

      cancelOrder(pGateway_.get(), orderId);
    }
    else if (command == "cancelAll") {
      pGateway_->cancelAll();
    }
    else {
      std::cout << "Invalid command. Try 'new' or 'cancel' or 'exit'.\n";
    }
  }

  fmt::print("exiting...");
  exited.store(true);
  keepAlive.join();
  consumeQ.join();

  // Stop Gateway before DataWriter destroy
  pGateway_->stop();

  return 0;
}
// new 13545 94520 0.001 s gtx
// new 13937 99710 0.001023 b gtx
// cancel 13937
