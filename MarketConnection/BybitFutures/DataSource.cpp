/*
Pong message example of public channels
{
  "success": true,
  "ret_msg": "pong",
  "conn_id": "465772b1-7630-4fdc-a492-e003e6f0f260",
  "req_id": "",
  "op": "ping"
}
*/

#include "MarketConnection/BybitFutures/DataSource.h"
#include "MarketConnection/BybitFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace BybitFutures {

DataSource::DataSource(const DataSourceCTX& ctx)
  : nblg::MarketConnection::DataSource(ctx),
    lwsClient_("BybitDS", 16, 8) {
  if (ctx.instrUniv.size() > SymbolsSizeMax) {
    throw std::runtime_error("instrUniv.size() > SymbolsSizeMax");
  }

  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchSymbols_.emplace(exchSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Bybit DataSource init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
  }
  if (exchSymbols_.empty()) {
    throw std::runtime_error("DataSource subscribe symbol empty");
  }

  initializeLwsRequest();
}

DataSource::~DataSource() {
  stop();
}

void DataSource::initializeLwsRequest() {
  reqWsTicker_.set(WsHost, WsPort, WsPublicBasePath,
    [this]() { this->reqWsTickerSubscribe(); },
    [this]() { this->reqWsTickerConnect(); },
    [this](std::string_view json) { this->onWsTickerMsg(json); }
  );

  reqWsTrade_.set(WsHost, WsPort, WsPublicBasePath,
    [this]() { this->reqWsTradeSubscribe();  },
    [this]() { this->reqWsTradeConnect();  },
    [this](std::string_view json) { this->onWsTradeMsg(json); }
  );

  reqWsDepth_.set(WsHost, WsPort, WsPublicBasePath,
    [this]() { this->reqWsDepthSubscribe(); },
    [this]() { this->reqWsDepthConnect(); },
    [this](std::string_view json) { this->onWsDepthMsg(json); }
  );
}

void DataSource::initializeToBVec() {
  int maxInstrId = exchInstrUniv_.getKeyMaxId();
  tobVec_.resize(maxInstrId + 1);
  tobVec_.clear();

  for (const auto& [instrId, _] : exchInstrUniv_.getAllByKey()) {
    ToB toB;
    toB.bpx = -2.0;
    toB.apx = -1.0;
    toB.bq = -1.0;
    toB.aq = -1.0;
    toB.id = instrId;
    tobVec_[instrId.toInt()] = toB;
  }
}

void DataSource::initializeUpdateId() {
  int instrSz = exchInstrUniv_.getKeyMaxId() + 1;
  instrDepthUpdateId_.resize(instrSz, DefaultDepthUpdateId);
  instrDepthUpdateId_.clear();
}

void DataSource::start() {
  if (status_ != ConnectionStatus::Disconnected) return;

  LOG_INFO("Bybit DataSource starting");
  lwsClient_.startService(pinIdx_);
  initializeToBVec();
  initializeUpdateId();
  reqWsTickerConnect();
  reqWsTradeConnect();
  reqWsDepthConnect();
  status_ = ConnectionStatus::Connected;
}

void DataSource::stop() {
  if (status_ != ConnectionStatus::Connected) return;

  LOG_INFO("Bybit DataSource stopping lws client");
  lwsClient_.stopService();
  LOG_WARN("Bybit DataSource stopped");
  status_ == ConnectionStatus::Disconnected;
}

// we may miss some trade/bookticker msgs.
// but if we miss depth, it would automatically start from a new snapshot request.
void DataSource::restart() {
  LOG_INFO("Bybit DataSource restart");
  stop();
  start();
}

void DataSource::reqWsTickerConnect() {
  LOG_INFO("Bybit reqWsTickerConnect {}:{}{}", reqWsTicker_.host, reqWsTicker_.port, reqWsTicker_.path);
  lwsClient_.requestConnect(reqWsTicker_);
}

void DataSource::reqWsTradeConnect() {
  LOG_INFO("Bybit reqWsTradeConnect {}:{}{}", reqWsTrade_.host, reqWsTrade_.port, reqWsTrade_.path);
  lwsClient_.requestConnect(reqWsTrade_);
}

void DataSource::reqWsDepthConnect() {
  LOG_INFO("Bybit reqWsDepthConnect {}:{}{}", reqWsDepth_.host, reqWsDepth_.port, reqWsDepth_.path);
  lwsClient_.requestConnect(reqWsDepth_);
}

// https://bybit-exchange.github.io/docs/v5/websocket/public/orderbook
// Ticker
// Push frequency: Derivatives & Options - 100ms, Spot - real-time
// {"req_id":"optional","op":"subscribe","args":["orderbook.1.BTCUSDT","publicTrade.BTCUSDT","orderbook.1.ETHUSDT"]}
// Orderbook
// Level 1 data, push frequency: 10ms
void DataSource::reqWsTickerSubscribe() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, "\"orderbook.1.", "\"", ","));
  LOG_INFO("Bybit reqWsTickerSubscribe {}", msg);

  lwsClient_.requestData(reqWsTicker_.wsi, msg);
}

// https://bybit-exchange.github.io/docs/v5/websocket/public/trade
// Trade
// After subscription, you will be pushed trade messages in real-time.
// Push frequency: real-time
void DataSource::reqWsTradeSubscribe() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, "\"publicTrade.", "\"", ","));
  LOG_INFO("Bybit reqWsTradeSubscribe {}", msg);

  lwsClient_.requestData(reqWsTrade_.wsi, msg);
}

// https://bybit-exchange.github.io/docs/v5/websocket/public/orderbook
// Orderbook
// Linear & inverse:
// Level 1 data, push frequency: 10ms
// Level 50 data, push frequency: 20ms
// Level 200 data, push frequency: 100ms
// Level 500 data, push frequency: 100ms
void DataSource::reqWsDepthSubscribe() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, "\"orderbook.500.", "\"", ","));
  LOG_INFO("Bybit reqWsDepthSubscribe {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"success":true,"ret_msg":"","conn_id":"0be25393-bbfa-4dbc-a39c-afe5403e5fb6","req_id":"","op":"subscribe"}
// {"success":false,"ret_msg":"error:invalid op","conn_id":"7d0b2cc2-8e8b-4e6b-bd7c-408c8c2efdb1","req_id":"","op":""}
// {"topic":"orderbook.1.BTCUSDT","type":"snapshot","ts":1733283007084,"data":{"s":"BTCUSDT","b":[["95881.30","7.451"]],"a":[["95881.40","2.475"]],"u":75709134,"seq":286626081004},"cts":1733283007072}
// {"topic":"orderbook.1.BTCUSDT","type":"delta","ts":1733221949745,"data":{"s":"BTCUSDT","b":[["95414.80","2.984"]],"a":[],"u":73620672,"seq":286086680508},"cts":1733221949733}
// {"topic":"orderbook.1.BTCUSDT","type":"delta","ts":1733221950634,"data":{"s":"BTCUSDT","b":[],"a":[["95414.90","3.877"]],"u":73620684,"seq":286086681194},"cts":1733221950632}
// {"topic":"orderbook.1.BTCUSDT","type":"delta","ts":1733242782114,"data":{"s":"BTCUSDT","b":[["95857.90","0"],["95857.20","0.001"]],"a":[["95857.30","4.493"],["95858.00","0"]],"u":74518573,"seq":286299684325},"cts":1733242782112}
// {"topic":"orderbook.1.BTCUSDT","type":"delta","ts":1733242633394,"data":{"s":"BTCUSDT","b":[["95735.20","1.665"],["95734.20","0"]],"a":[["95734.30","0"],["95735.30","0.040"]],"u":74512056,"seq":286298345576},"cts":1733242633392}
void DataSource::onWsTickerMsg(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 64 && payload[11] == 't') [[unlikely]] {
    // success true
    LOG_INFO("Bybit Ticker {}", json);
    return;
  } else if (json.size() < 128 || payload[21] != '.') [[unlikely]] {
    LOG_ERROR("{}", json);
    return;
  }

  auto symbolEnd = (const char*) std::memchr(payload + 22 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Bybit Ticker {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 22, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    return;
  }

  ToB toB;
  toB.bq = 0;
  toB.aq = 0;
  toB.id = exchInstrUniv_.v2k(exchSymbol);

  // type first letter, snapshot or delta
  const char* tsVal;
  auto typeVal = symbolEnd + 10;
  if (typeVal[0] == 'd' && typeVal[8] == 't') {
    tsVal = typeVal + 8 + 4;
  } else if (typeVal[0] == 's' && typeVal[11] == 't') {
    tsVal = typeVal + 11 + 4;
  } else {
    LOG_ERROR("Bybit Ticker type ts {}", json);
    return;
  }
  toB.ts = convStr13ToInt64(tsVal) * 1000000LL;

  // b
  const char* askKey;
  auto bidKey = tsVal + 13 + 17 + exchSymbol.size();

  if (bidKey[0] == 'b' && bidKey[4] != ']') {
    double bpx{}, bq{};
    auto tmp = bidKey + 1; // " after b
    while (tmp[2] != ']') {
      auto [bidPxEnd,  bidPxEc] = std::from_chars(tmp + 5, tmp + 5 + 16, bpx);
      if (bidPxEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Ticker b {}", json);
        return;
      }
      auto [bidQtyEnd, bidQtyEc] = std::from_chars(bidPxEnd + 3, bidPxEnd + 3 + 16, bq);
      if (bidQtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Ticker b {}", json);
        return;
      }
      tmp = bidQtyEnd;
      if (bq > 1e-8) {
        toB.bpx = bpx;
        toB.bq  = bq;
      }
    }
    askKey = tmp + 5;
  } else {
    askKey = bidKey + 7;
  }

  // a
  if (askKey[0] == 'a' && askKey[4] != ']') {
    double apx{}, aq{};
    auto tmp = askKey + 1; // " after a
    while (tmp[2] != ']') {
      auto [askPxEnd,  askPxEc] = std::from_chars(tmp + 5, tmp + 5 + 16, apx);
      if (askPxEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Ticker a {}", json);
        return;
      }
      auto [askQtyEnd, askQtyEc] = std::from_chars(askPxEnd + 3, askPxEnd + 3 + 16, aq);
      if (askQtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Ticker a {}", json);
        return;
      }
      tmp = askQtyEnd;
      if (aq > 1e-8) {
        toB.apx = apx;
        toB.aq  = aq;
      }
    }
  }

  auto& prevToB = tobVec_[toB.id.toInt()];
  if (toB.bq < 1e-8) {
    toB.bpx = prevToB.bpx;
    toB.bq  = prevToB.bq;
  } else {
    prevToB.bpx = toB.bpx;
    prevToB.bq  = toB.bq;
  }

  if (toB.aq < 1e-8) {
    toB.apx = prevToB.apx;
    toB.aq  = prevToB.aq;
  } else {
    prevToB.apx = toB.apx;
    prevToB.aq  = toB.aq;
  }

  //fmt::print("== {}\n{}\n", json, toB.toStr()); // DEBUG
  if (!(toB.bq > 1e-8 && toB.aq > 1e-8 && toB.bpx < toB.apx)) [[unlikely]] {
    //fmt::print("Bybit Ticker bq aq {}\n", json); // DEBUG
    LOG_ERROR("Bybit Ticker bq aq {}", json);
    return;
  }

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto tobCountTotal = tobCountTotal_.getCounter();
  if (tobCountTotal % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) [[unlikely]] {
    LOG_WARN("Bybit MO={} ts={} counter={} instr={} "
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

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"success":true,"ret_msg":"","conn_id":"0be25393-bbfa-4dbc-a39c-afe5403e5fb6","req_id":"","op":"subscribe"}
// {"success":false,"ret_msg":"error:invalid op","conn_id":"7d0b2cc2-8e8b-4e6b-bd7c-408c8c2efdb1","req_id":"","op":""}
// {"topic":"publicTrade.BTCUSDT","type":"snapshot","ts":1733221952294,"data":[{"T":1733221952292,"s":"BTCUSDT","S":"Buy","v":"0.002","p":"95414.90","L":"PlusTick","i":"0ac5a497-6ceb-5346-b7d4-ebb39785d8f3","BT":false}]}
void DataSource::onWsTradeMsg(std::string_view json) {
  //fmt::print("\n== {}\n", json); // DEBUG
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 64 && payload[11] == 't') [[unlikely]] {
    // success true
    LOG_INFO("Bybit Trade {}", json);
    return;
  } else if (json.size() < 128 || payload[21] != '.') [[unlikely]] {
    LOG_ERROR("{}", json);
    return;
  }

  auto symbolEnd = (const char*) std::memchr(payload + 22 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Bybit Trade {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 22, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  // ts
  auto tsVal = symbolEnd + 25;
  TimeStamp ts = convStr13ToInt64(tsVal) * 1000000LL;
  lastTS_ = ts;

  size_t leftBracePos = tsVal + 22 - payload;

  while (leftBracePos != std::string::npos) {
    Print print;
    print.ts = ts;
    print.id = instrId;

    // S side
    const char* qtyKey;
    auto sideVal = payload + leftBracePos + 31 + exchSymbol.size();
    if (sideVal[0] == 'B') {
      print.sideSgn = SideSgn::BUY;
      qtyKey = sideVal + 6;
    } else if (sideVal[0] == 'S') {
      print.sideSgn = SideSgn::SELL;
      qtyKey = sideVal + 7;
    } else {
      LOG_ERROR("Bybit Trade S {}", json);
      return;
    }

    // v qty
    auto [qtyEnd, qtyEc] = std::from_chars(qtyKey + 4, qtyKey + 4 + 16, print.qty);
    if (qtyKey[0] != 'v' || qtyEc != std::errc()) [[unlikely]] {
      LOG_ERROR("Bybit Trade v {}", json);
      return;
    }

    // p px
    auto pxKey = qtyEnd + 3;
    auto [pxEnd, pxEc] = std::from_chars(pxKey + 4, pxKey + 4 + 16, print.px);
    if (pxKey[0] != 'p' || pxEc != std::errc()) [[ unlikely]] {
      LOG_ERROR("Bybit Trade p {}", json);
      return;
    }

    leftBracePos = json.find('{', pxEnd + 16 - payload);

    //fmt::print("{}\n", print.toStr()); // DEBUG

    engine::Data data = {
      .type = engine::DataType::Print,
      .print = print
    };
    static size_t counter = 0;
    if (counter++ % 5000 == 0)
      LOG_WARN("Bybit Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
    pDataWriter_->write(data);
  }
}

// 4.1 If the field version number in the received new message is less than or equal to the version in the local cache(new version<=local version), this data can be discarded.
// 4.2 If the field version number in the new message received is equal to the version in the local cache plus 1(new version==local version+1), the quantity of the corresponding price will be updated to the local cache.
// 4.3 If the field version number in the new message received is greater than the version in the local cache plus 1(new version>local version+1), please obtain the latest depth snapshot from step 7 and overwrite the local cache.
// 7. Request through request {"action": "request", "args": ["futures/depthIncrease20:<symbol>"]} to obtain the latest depth snapshot (type=snapshot in the message), and add the depth. The content in the snapshot is overwritten to the local cache, and then the logic continues from step 2.

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"success":true,"ret_msg":"","conn_id":"0be25393-bbfa-4dbc-a39c-afe5403e5fb6","req_id":"","op":"subscribe"}
// {"success":false,"ret_msg":"error:invalid op","conn_id":"7d0b2cc2-8e8b-4e6b-bd7c-408c8c2efdb1","req_id":"","op":""}
// {"topic":"orderbook.1.BTCUSDT","type":"delta","ts":1733242633394,"data":{"s":"BTCUSDT","b":[["95735.20","1.665"],["95734.20","0"]],"a":[["95734.30","0"],["95735.30","0.040"]],"u":74512056,"seq":286298345576},"cts":1733242633392}
// {"topic":"orderbook.500.BTCUSDT","type":"snapshot","ts":1672304484978,"data":{"s":"BTCUSDT","b":[["16493.00","0.100"]],"a":[["16611.00","0.029"],],"u":18521288,"seq":7961638724}"cts":1672304484976}
void DataSource::onWsDepthMsg(std::string_view json) {
  //fmt::print("{}\n", json); // DEBUG
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 64 && payload[11] == 't') [[unlikely]] {
    // success true
    LOG_INFO("Bybit Depth {}", json);
    return;
  } else if (json.size() < 128 || payload[23] != '.') [[unlikely]] {
    LOG_ERROR("{}", json);
    return;
  }

  auto symbolEnd = (const char*) std::memchr(payload + 24 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Bybit Depth {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 24, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  // type: snapshot or delta
  bool isSnapshot;
  const char* tsVal;
  auto typeVal = symbolEnd + 10;
  if (typeVal[0] == 'd' && typeVal[8] == 't') {
    isSnapshot = false;
    tsVal = typeVal + 8 + 4;
  } else if (typeVal[0] == 's' && typeVal[11] == 't') {
    isSnapshot = true;
    tsVal = typeVal + 11 + 4;
  } else {
    LOG_ERROR("Bybit Depth type ts {}", json);
    return;
  }
  TimeStamp ts = convStr13ToInt64(tsVal) * 1000000LL;

  // b
  static size_t counter = 0;
  const char* askKey;
  auto bidKey = tsVal + 13 + 17 + exchSymbol.size();

  if (bidKey[0] == 'b' && bidKey[4] != ']') {
    double bpx{}, bq{};
    auto tmp = bidKey + 1; // " after b
    while (tmp[2] != ']') {
      auto [bidPxEnd,  bidPxEc] = std::from_chars(tmp + 5, tmp + 5 + 16, bpx);
      if (bidPxEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Depth b {}", json);
        return;
      }
      auto [bidQtyEnd, bidQtyEc] = std::from_chars(bidPxEnd + 3, bidPxEnd + 3 + 16, bq);
      if (bidQtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Depth b {}", json);
        return;
      }
      tmp = bidQtyEnd;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, bpx, bq, instrId, SideSgn::BUY, isSnapshot}
      };
      //fmt::print("b {}\n", data.bookDepth.toStr()); // DEBUG
      if (counter++ % 2000000 == 0)
        LOG_WARN("OKX Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
    askKey = tmp + 5;
  } else {
    askKey = bidKey + 7;
  }

  // a
  if (askKey[0] == 'a' && askKey[4] != ']') {
    double apx{}, aq{};
    auto tmp = askKey + 1; // " after a
    while (tmp[2] != ']') {
      auto [askPxEnd,  askPxEc] = std::from_chars(tmp + 5, tmp + 5 + 16, apx);
      if (askPxEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Depth a {}", json);
        return;
      }
      auto [askQtyEnd, askQtyEc] = std::from_chars(askPxEnd + 3, askPxEnd + 3 + 16, aq);
      if (askQtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("Bybit Depth a {}", json);
        return;
      }
      tmp = askQtyEnd;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, apx, aq, instrId, SideSgn::SELL, isSnapshot}
      };
      //fmt::print("a {}\n", data.bookDepth.toStr()); // DEBUG
      if (counter++ % 2000000 == 0)
        LOG_WARN("OKX Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
  }
}

} // end namesapce BybitFutures

} // end namespace MarketConnection

} // end namespace nblg
