#include "MarketConnection/Init.h"
#include "InstrUniv.h"
#include "EngineCoreBase.h"

using namespace nblg;

nlohmann::json EXCH_PARAM = {
  {"BinanceFutures", {
    {"symbols", {"BTCUSDT.BNF"}},
    {"nblgLogPath", "~/nblg/binance1/log/test_datasource.log"},
  }},
  {"OKXFutures", {
    {"symbols", {"BTCUSDT.OKF"}},
    {"nblgLogPath",    "~/nblg/okx1/log/test_datasource.log"},
    {"apiKeyPath",     "~/nblg/okx1/config/apiKey.txt"},
    {"passphrasePath", "~/nblg/okx1/config/passphrase.txt"},
    {"secretKeyPath",  "~/nblg/okx1/config/secretKey.txt"},
    {"isVIP",  false},
  }},
  {"BitMartFutures", {
    {"symbols", {"BTCUSDT.BMF"}},
    {"nblgLogPath",    "~/nblg/bitmart1/log/test_datasource.log"},
  }},
  {"BybitFutures", {
    {"symbols", {"BTCUSDT.BBF"}},
    {"nblgLogPath",    "~/nblg/bybit1/log/test_datasource.log"},
  }},
};

void logData(nblg::logging::Logger* logger, const engine::Data& temp) {
  auto t = temp.type;
  if (t == engine::DataType::ToB)
    QUILL_LOG_INFO(logger, "{}", temp.toB.toStr());
  else if (t == engine::DataType::Print)
    QUILL_LOG_INFO(logger, "{}", temp.print.toStr());
  else if (t == engine::DataType::BookDepth)
    QUILL_LOG_INFO(logger, "{}", temp.bookDepth.toStr());
  else
    QUILL_LOG_ERROR(logger, "unexpected data type\n");
}

int main(int argc, char* argv[]) {
  if (argc != 2) {
    fmt::print("usage: TestDataSource MarketName\n");
    return 1;
  }

  bool additional = false;
  std::string marketName = argv[1];
  if (marketName.back() == '+') {
    marketName.pop_back();
    if (marketName == "BinanceFutures") {
      fmt::print("not allowed!");
      return 1;
    }
    additional = true;
  }
  if (!EXCH_PARAM.contains(marketName)) {
    fmt::print("{} not in config\n", marketName);
    return 1;
  }

  auto para = EXCH_PARAM.at(marketName);
  nblg::logging::initializeLogger(para.at("nblgLogPath"), 65536, 1);
  auto logger = logging::getLogger();
  QUILL_LOG_INFO(logger, "\n\n\n==================================================================================");

  nblg::TradingStatusMgr tsMgr_;

  auto tsDataOnly = TradingStatus::MARKET_OPEN;
  auto tsShutdown = TradingStatus::INVALID;
  tsMgr_.setStatus(tsDataOnly);

  GlobalCounter tobCountTotal_;
  GlobalCounter tobCount_;

  nblg::engine::DataBuffer dataBuffer;
  std::unique_ptr<nblg::engine::DataBuffer::Writer> pDataWriter = dataBuffer.getWriter();

  nblg::engine::DataBuffer dataBufferAdditional;
  std::unique_ptr<nblg::engine::DataBuffer::Writer> pDataWriterAdditional = dataBufferAdditional.getWriter();

  dataBuffer.setSize(65536, nblg::engine::Data::getDefault());
  dataBufferAdditional.setSize(65536, nblg::engine::Data::getDefault());

  std::atomic_bool exited = false;
  std::thread consumeMarketData([logger, &dataBuffer, &dataBufferAdditional, &additional, &exited]() {
    auto reader = dataBuffer.getReader();
    auto readerAdditional = dataBufferAdditional.getReader();
    engine::Data temp{.type = engine::DataType::INVALID};
    std::int64_t cnt0 = 0, cnt1 = 0, d0 = 0, t0 = 0, q0 = 0, d1 = 0, t1 = 0, q1 = 0;
    while (!exited.load()) {
      if (reader->read(temp)) {
        ++cnt0;
        switch (temp.type) {
        case engine::DataType::BookDepth:
          d0++;
          break;
        case engine::DataType::Print:
          t0++;
          break;
        case engine::DataType::ToB:
          q0++;
          break;
        default:
          QUILL_LOG_ERROR(logger, "unexpected data type {}\n", static_cast<int>(temp.type));
          break;
        }
        if (cnt0 % 1000 == 0) {
          QUILL_LOG_INFO(logger, "read {} market data, d {} t {} q {}\n  ", cnt0, d0, t0, q0);
          logData(logger, temp);
        }
      }
      if (additional && readerAdditional->read(temp)) {
        ++cnt1;
        switch (temp.type) {
        case engine::DataType::BookDepth:
          d1++;
          break;
        case engine::DataType::Print:
          t1++;
          break;
        case engine::DataType::ToB:
          q1++;
          break;
        default:
          QUILL_LOG_ERROR(logger, "unexpected data type {}, additional\n", static_cast<int>(temp.type));
          break;
        }
        if (cnt1 % 1000 == 0) {
          QUILL_LOG_INFO(logger, "read {} market data, d {} t {} q {}, additional\n  ", cnt1, d1, t1, q1);
          logData(logger, temp);
        }
      }
    }
  });

  std::unique_ptr<nblg::MarketConnection::DataSource> pDataSource;
  {
    auto market = MarketConnection::getMarketNameEnum(marketName);
    nblg::InstrUniv subscribeIU;
    int idx = 0;
    for (auto& s : para.at("symbols")) {
      subscribeIU.add(nblg::InstrId(idx), s);
      ++idx;
    }
    auto dataSourceCTX = createDataSourceCTX(market, -1, subscribeIU, tsMgr_, tobCountTotal_, tobCount_, pDataWriter.get(), para);
    pDataSource = std::move(MarketConnection::createDataSource(market, *dataSourceCTX));
    pDataSource->start();
  }

  std::unique_ptr<nblg::MarketConnection::DataSource> pDataSourceAdditional;
  if (additional) {
    std::string marketName("BinanceFutures");
    auto market = MarketConnection::getMarketNameEnum(marketName);
    nblg::InstrUniv subscribeIU;
    auto para = EXCH_PARAM.at(marketName);
    int idx = 0;
    for (auto& s : para.at("symbols")) {
      subscribeIU.add(nblg::InstrId(idx), s);
      ++idx;
    }
    auto dataSourceCTX = createDataSourceCTX(market, -1, subscribeIU, tsMgr_, tobCountTotal_, tobCount_, pDataWriterAdditional.get(), para);
    pDataSourceAdditional = std::move(MarketConnection::createDataSource(market, *dataSourceCTX));
    pDataSourceAdditional->start();
  }

  std::string input;
  while (true) {
    std::getline(std::cin, input);

    // Exit command
    if (input == "exit" || input == "quit") {
      break;
    }
    fmt::print("set trading status: {}\n", input);

    std::istringstream iss(input);
    std::string command;
    iss >> command;

    if (command == "data_only") {
      QUILL_LOG_ERROR(logger, "manual setStatus data_only");
      tsMgr_.setStatus(tsDataOnly);
      auto status = tsMgr_.getStatus();
      QUILL_LOG_ERROR(logger, "manual after data_only getStatus {}", static_cast<int>(status));
    } else if (command == "shutdown") {
      QUILL_LOG_ERROR(logger, "manual setStatus shutdown");
      tsMgr_.setStatus(tsShutdown);
      auto status = tsMgr_.getStatus();
      QUILL_LOG_ERROR(logger, "manual after shutdown getStatus {}", static_cast<int>(status));
    } else {
      fmt::print("Invalid command. Try 'data_only' or 'shutdown' or 'exit'.\n");
    }
  }
  exited.store(true);
  consumeMarketData.join();

  // Stop DataSource before DataWriter destroy
  pDataSource->stop();
  if (additional) {
    pDataSourceAdditional->stop();
  }

  //nblg::logging::finalizeLogger();
  return 0;
}
