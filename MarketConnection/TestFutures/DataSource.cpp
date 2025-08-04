#include "MarketConnection/TestFutures/DataSource.h"
#include "MarketConnection/TestFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace TestFutures {

DataSource::DataSource(const DataSourceCTX& ctx)
  : nblg::MarketConnection::DataSource(ctx),
    lwsClient_("TestDS", 16, 8) {

  if (ctx.instrUniv.size() > SymbolsSizeMax) {
    throw std::runtime_error("instrUniv.size() > SymbolsSizeMax");
  }

  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchSymbols_.emplace_back(exchSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Test DataSource init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
  }
  if (exchSymbols_.empty()) {
    throw std::runtime_error("Test DataSource subscribe symbol empty");
  }

  initializeLwsRequest();
}

DataSource::~DataSource() {
  stop();
}

void DataSource::initializeLwsRequest() {
  reqWsTicker_.set(WsHost, WsPort, RawStreamPath,
    [this]() { this->reqWsTickerSubscribe(); },
    [this]() { this->reqWsTickerConnect(); },
    [this](std::string_view json) { this->onWsTicker(json); }
  );
}

void DataSource::start() {
  if (status_ == ConnectionStatus::Connecting || status_ == ConnectionStatus::Connected) return;

  status_ = ConnectionStatus::Connecting;
  LOG_INFO("Test DataSource starting lws client");

  lwsClient_.startService(pinIdx_);
  reqWsTickerConnect();

  status_ = ConnectionStatus::Connected;
}

void DataSource::stop() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Disconnected) return;

  status_ = ConnectionStatus::Disconnecting;
  LOG_INFO("Test DataSource stopping lws client");

  lwsClient_.stopService();

  LOG_WARN("Test DataSource stopped");
  status_ == ConnectionStatus::Disconnected;
}

// we may miss some trade/bookticker msgs.
// but if we miss depth, it would automatically start from a new snapshot request.
void DataSource::restart() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Connecting) return;

  LOG_INFO("Test DataSource restart");
  stop();
  start();
}

void DataSource::reqWsTickerConnect() {
  if (status_ != ConnectionStatus::Connecting) return;

  LOG_INFO("Test reqWsTickerConnect {}", reqWsTicker_.path);
  lwsClient_.requestConnect(reqWsTicker_);
}

// {"id":1,"method":"SUBSCRIBE","params":["btcusdt@bookTicker","ethusdt@bookTicker"]}
void DataSource::reqWsTickerSubscribe() {
  auto msg = fmt::format(
      R"({{"id":{},"method":"SUBSCRIBE","params":["BTCUSDT@bookTicker","ETHUSDT@bookTicker"]}})",
      ++requestId_);
  LOG_INFO("Test reqWsTickerSubscribe {}", msg);

  lwsClient_.requestData(reqWsTicker_.wsi, msg);
}

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"result":null,"id":1}
// {"e":"bookTicker","u":5917400350374,"s":"BTCUSDT","b":"93314.20","B":"7.565","a":"93314.30","A":"5.827","T":1732709240226,"E":1732709240226}
void DataSource::onWsTicker(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 16 && payload[2] == 'r') [[unlikely]] {
    LOG_INFO("Test Ticker {}", json);
    return;
  } else if (json.size() < 64) [[unlikely]] {
    LOG_ERROR("Test Ticker {}", json);
    return;
  }

  ToB toB;

  // "s"
  auto symbolEnd = (const char*) std::memchr(payload + 41, '"', 16);
  if (payload[37] != 's' || symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Test Ticker s {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 41, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("Test Ticker s {}", json);
    return;
  }
  toB.id = exchInstrUniv_.v2k(exchSymbol);

  // "b"
  auto [bidPxEnd, bidPxEc] = std::from_chars(symbolEnd + 7, symbolEnd + 7 + 16, toB.bpx);
  if (bidPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Test Ticker bidPx {}", json);
    return;
  }

  // "B"
  auto [bidQtyEnd, bidQtyEc] = std::from_chars(bidPxEnd  + 7, bidPxEnd  + 7 + 16, toB.bq);
  if (bidQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Test Ticker bidQty {}", json);
    return;
  }

  // "a"
  auto [askPxEnd, askPxEc] = std::from_chars(bidQtyEnd + 7, bidQtyEnd + 7 + 16, toB.apx);
  if (askPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Test Ticker askPx {}", json);
    return;
  }

  // "A"
  auto [askQtyEnd, askQtyEc] = std::from_chars(askPxEnd  + 7, askPxEnd  + 7 + 16, toB.aq);
  if (askQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Test Ticker askQty {}", json);
    return;
  }

  // "E"
  toB.ts = convStr13ToInt64(askQtyEnd + 24) * 1000000LL;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto tobCountTotal = tobCountTotal_.getCounter();
  if (tobCountTotal % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) [[unlikely]] {
    LOG_WARN("Test MO={} ts={} counter={} instr={} "
             "bid-ask {}-{} bq-aq {}-{} QLag {}",
             isMarketOpen, toB.ts, tobCountTotal, exchSymbol,
             toB.bpx, toB.apx, toB.bq, toB.aq, pDataWriter_->getLagStatus());
  }

  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  toB.counter = static_cast<size_t>(tobCount_.getCounter());
  engine::Data data = {
    .type = engine::DataType::ToB,
    .toB = toB
  };
  pDataWriter_->write(data);
  lastTS_ = toB.ts;
}

} // end namesapce TestFutures

} // end namespace MarketConnection

} // end namespace nblg
