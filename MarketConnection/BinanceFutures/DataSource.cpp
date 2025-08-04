#include "MarketConnection/BinanceFutures/DataSource.h"
#include "MarketConnection/BinanceFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace BinanceFutures {
// https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

DataSource::DataSource(const DataSourceCTX& ctx)
  : nblg::MarketConnection::DataSource(ctx),
    lwsClient_("BinanceDS", 16, 8) {

  if (ctx.instrUniv.size() > SymbolsSizeMax) {
    throw std::runtime_error("instrUniv.size() > SymbolsSizeMax");
  }

  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchSymbols_.emplace_back(exchSym);
    streamSymbols_.emplace_back(exchSymbolToStream(exchSym));
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Binance DataSource init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
  }
  if (exchSymbols_.empty()) {
    throw std::runtime_error("Binance DataSource subscribe symbol empty");
  }

  initializeLwsRequest();
}

DataSource::~DataSource() {
  stop();
}

void DataSource::initializeLwsRequest() {
  for (const auto& exchSym : exchSymbols_) {
    HttpRequest req;
    req.set(RequestMethod::GET, RestHost, RestPort,
      fmt::format("/fapi/v1/depth?symbol={}&limit=1000", exchSym), {},
      [this, &exchSym](const HttpRequest& req){ this->onRestQueryDepthSnapshot(exchSym, req.response); }
    );
    reqQueryDepthMap_.emplace(exchSym, req);
  }

  reqWsTicker_.set(WsHost, WsPort, RawStreamPath,
    [this]() { this->reqWsTickerSubscribe(); },
    [this]() { this->reqWsTickerConnect(); },
    [this](std::string_view json) { this->onWsTicker(json); }
  );

  reqWsTrade_.set(WsHost, WsPort, RawStreamPath,
    [this]() { this->reqWsTradeSubscribe(); },
    [this]() { this->reqWsTradeConnect(); },
    [this](std::string_view json) { this->onWsTrade(json); }
  );

  // https://developers.binance.com/docs/derivatives/change-log
  // In order to provide users with more secure and stable services, the update time of 
  // <symbol>depth@0ms and <symbol>@depth<level>@0ms is dynamically adjusted according to
  //  the total amount of data traffic and other objective conditions.
  reqWsDepth_.set(WsHost, WsPort, RawStreamPath,
    [this]() { this->reqWsDepthSubscribe(); },
    [this]() { this->reqWsDepthConnect(); },
    [this](std::string_view json) { this->onWsDepth(json); }
  );
}

void DataSource::initializeUpdateId() {
  int instrSz = exchInstrUniv_.getKeyMaxId() + 1;
  instrSnapshotUpdateId_.resize(instrSz, MaxUpdateId);
  instrSnapshotUpdateId_.clear();
  instrDepthUpdateId_.resize(instrSz, MaxUpdateId);
  instrDepthUpdateId_.clear();
}

void DataSource::start() {
  if (status_ != ConnectionStatus::Disconnected) return;

  LOG_INFO("Binance DataSource starting lws client");
  lwsClient_.startService(pinIdx_);
  initializeUpdateId();
  reqWsTickerConnect();
  reqWsTradeConnect();
  reqWsDepthConnect();
  status_ = ConnectionStatus::Connected;
}

void DataSource::stop() {
  if (status_ != ConnectionStatus::Connected) return;

  LOG_INFO("Binance DataSource stopping lws client");
  lwsClient_.stopService();
  LOG_WARN("Binance DataSource stopped");
  status_ == ConnectionStatus::Disconnected;
}

// we may miss some trade/bookticker msgs.
// but if we miss depth, it would automatically start from a new snapshot request.
void DataSource::restart() {
  LOG_INFO("Binance DataSource restarting");
  stop();
  start();
}

void DataSource::queryDepthSnapshot(const std::string& exchSymbol) {
  auto& req = reqQueryDepthMap_.at(exchSymbol);
  LOG_INFO("Binance queryDepth {}:{}{}", req.host, req.port, req.path);
  lwsClient_.requestConnect(req);
}

void DataSource::reqWsTickerConnect() {
  LOG_INFO("Binance reqWsTickerConnect {}", reqWsTicker_.path);
  lwsClient_.requestConnect(reqWsTicker_);
}

void DataSource::reqWsTradeConnect() {
  LOG_INFO("Binance reqWsTradeConnect {}", reqWsTrade_.path);
  lwsClient_.requestConnect(reqWsTrade_);
}

void DataSource::reqWsDepthConnect() {
  LOG_INFO("Binance reqWsDepthConnect {}", reqWsDepth_.path);
  lwsClient_.requestConnect(reqWsDepth_);
}

// {"id":1,"method":"SUBSCRIBE","params":["btcusdt@bookTicker","ethusdt@bookTicker"]}
void DataSource::reqWsTickerSubscribe() {
  auto msg = fmt::format(R"({{"id":{},"method":"SUBSCRIBE","params":[{}]}})",
      ++requestId_,
      nblg::join(streamSymbols_, "\"", "@bookTicker\"", ","));
  LOG_INFO("Binance reqWsTickerSubscribe {}", msg);

  lwsClient_.requestData(reqWsTicker_.wsi, msg);
}

// {"id":1,"method":"SUBSCRIBE","params":["btcusdt@trade","ethusdt@trade"]}
void DataSource::reqWsTradeSubscribe() {
  auto msg = fmt::format(R"({{"id":{},"method":"SUBSCRIBE","params":[{}]}})",
      ++requestId_,
      nblg::join(streamSymbols_, "\"", "@trade\"", ","));
  LOG_INFO("Binance reqWsTradeSubscribe {}", msg);

  lwsClient_.requestData(reqWsTrade_.wsi, msg);
}

// {"id":1,"method":"SUBSCRIBE","params":["btcusdt@depth@0ms","ethusdt@depth@0ms"]}
void DataSource::reqWsDepthSubscribe() {
  auto msg = fmt::format(R"({{"id":{},"method":"SUBSCRIBE","params":[{}]}})",
      ++requestId_,
      nblg::join(streamSymbols_, "\"", "@depth@0ms\"", ","));
  LOG_INFO("Binance reqWsDepthSubscribe {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"stream":"btcusdt@bookTicker","data":{"e":"bookTicker","u":4426720084518,"s":"BTCUSDT","b":"62888.20","B":"5.181","a":"62888.30","A":"0.292","T":1713248477235,"E":1713248477235}}
// void DataSource::onWsCombinedFuturesBookTicker(const std::string& json) {
//   const auto payload = json.c_str();
//   if (payload[2] != 's') [[unlikely]] {
//     return;
//   }
// 
//   ToB toB;
//   auto firstAt = (const char*) std::memchr(payload + 18, '@', 16);
//   auto symbolEnd = (const char*) std::memchr(firstAt + 61 + 7, '"', 8); // 61 + at least 7 bytes
//   auto exchSymbol = std::string(firstAt + 61, (int)(symbolEnd - firstAt - 61));
//   if (unlikely(!exchInstrUniv_.existV(exchSymbol))) {
//     LOG_ERROR("Binance onWsCombinedFuturesBookTicker unknown symbol {}", exchSymbol);
//     return;
//   }
//   toB.id = exchInstrUniv_.v2k(exchSymbol);
// 
//   auto [bidPxEnd,  ec1] = std::from_chars(symbolEnd + 7, symbolEnd + 7 + 16, toB.bpx);
//   auto [bidQtyEnd, ec2] = std::from_chars(bidPxEnd  + 7, bidPxEnd  + 7 +  8, toB.bq);
//   auto [askPxEnd,  ec3] = std::from_chars(bidQtyEnd + 7, bidQtyEnd + 7 + 16, toB.apx);
//   auto [askQtyEnd, ec4] = std::from_chars(askPxEnd  + 7, askPxEnd  + 7 +  8, toB.aq);
//   toB.ts = convStr13ToInt64(askQtyEnd + 24) * 1000000LL;
// 
//   bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
//   if_unlikely (tobCountTotal_++ % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) {
//     LOG_WARN("Binance MO={} ts={} counter={}/{} instr={} "
//                  "bid-ask {}-{} bq-aq {}-{} QLag {}",
//                  isMarketOpen, toB.ts, tobCountTotal_, tobCount_, exchSymbol,
//                  toB.bpx, toB.apx, toB.bq, toB.aq, pDataWriter_->getLagStatus());
//   }
// 
//   if_unlikely (!isMarketOpen) {
//     return;
//   }
// 
//   toB.counter = tobCount_++;
//   engine::Data data = {
//     .type = engine::DataType::ToB,
//     .toB = toB
//   };
//   pDataWriter_->write(data);
//   lastTS_ = toB.ts;
// }

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"result":null,"id":1}
// {"e":"bookTicker","u":5917400350374,"s":"BTCUSDT","b":"93314.20","B":"7.565","a":"93314.30","A":"5.827","T":1732709240226,"E":1732709240226}
void DataSource::onWsTicker(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 16 && payload[2] == 'r') [[unlikely]] {
    LOG_INFO("Binance Ticker {}", json);
    return;
  } else if (json.size() < 64) [[unlikely]] {
    LOG_ERROR("Binance Ticker {}", json);
    return;
  }

  ToB toB;

  // "s"
  auto symbolEnd = (const char*) std::memchr(payload + 41, '"', 16);
  if (payload[37] != 's' || symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Binance Ticker s {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 41, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("Binance Ticker s {}", json);
    return;
  }
  toB.id = exchInstrUniv_.v2k(exchSymbol);

  // "b"
  auto [bidPxEnd, bidPxEc] = std::from_chars(symbolEnd + 7, symbolEnd + 7 + 16, toB.bpx);
  if (bidPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Ticker bidPx {}", json);
    return;
  }

  // "B"
  auto [bidQtyEnd, bidQtyEc] = std::from_chars(bidPxEnd  + 7, bidPxEnd  + 7 + 16, toB.bq);
  if (bidQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Ticker bidQty {}", json);
    return;
  }

  // "a"
  auto [askPxEnd, askPxEc] = std::from_chars(bidQtyEnd + 7, bidQtyEnd + 7 + 16, toB.apx);
  if (askPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Ticker askPx {}", json);
    return;
  }

  // "A"
  auto [askQtyEnd, askQtyEc] = std::from_chars(askPxEnd  + 7, askPxEnd  + 7 + 16, toB.aq);
  if (askQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Ticker askQty {}", json);
    return;
  }

  // "E"
  toB.ts = convStr13ToInt64(askQtyEnd + 24) * 1000000LL;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto tobCountTotal = tobCountTotal_.getCounter();
  if (tobCountTotal % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) [[unlikely]] {
    LOG_WARN("Binance MO={} ts={} counter={} instr={} "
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
// {"stream":"ethusdt@trade","data":{"e":"trade","E":1715152614973,"T":1715152614973,"s":"ETHUSDT","t":3984298536,"p":"3010.35","q":"0.008","X":"MARKET","m":true}}
// void DataSource::onWsCombinedTrade(const std::string& json) {
//   bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
//   if (!isMarketOpen) [[unlikely]] {
//     return;
//   }
// 
//   const auto payload = json.c_str();
//   if (json.size() < 64 || payload[2] != 's') [[unlikely]] {
//     LOG_ERROR("Binance onWsCombinedTrade unexpected {}", json);
//     return;
//   }
// 
//   Print print;
// 
//   auto firstAt = (const char*) std::memchr(payload + 18, '@', 16);
//   if (firstAt == nullptr || firstAt[29] != 'E') [[unlikely]] return;
//   print.ts = convStr13ToInt64(firstAt + 32) * 1000000LL;
// 
//   auto symbolKey = (const char*) std::memchr(firstAt + 32 + 13 + 5, 's', 16);
//   if (symbolKey == nullptr) [[unlikely]] return;
//   auto symbolEnd = (const char*) std::memchr(symbolKey + 4 + 6, '"', 16);
//   if (symbolEnd == nullptr) [[unlikely]] return;
//   auto exchSymbol = std::string(symbolKey + 4, symbolEnd - symbolKey - 4);
//   if (unlikely(!exchInstrUniv_.existV(exchSymbol))) {
//     LOG_ERROR("Binance onWsCombinedTrade unknown symbol {}", exchSymbol);
//     return;
//   }
//   print.id = exchInstrUniv_.v2k(exchSymbol);
// 
//   auto priceKey = (const char*) std::memchr(symbolEnd + 8, 'p', 16);
//   if (priceKey == nullptr) [[unlikely]] return;
//   auto [priceEnd, priceEc] = std::from_chars(priceKey + 4, priceKey + 16, print.px);
//   if (priceEc != std::errc()) {
//     LOG_ERROR("Binance onWsCombinedTrade price {}", json);
//     return;
//   }
// 
//   auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 7, priceEnd + 7 + 16, print.qty);
//   if (qtyEc != std::errc()) {
//     LOG_ERROR("Binance onWsCombinedTrade qty {}", json);
//     return;
//   }
// 
//   auto isBuyerMakerKey = (const char*) std::memchr(qtyEnd + 3, 'm', 32);
//   if (isBuyerMakerKey == nullptr) [[unlikely]] return;
//   print.sideSgn = (isBuyerMakerKey[3] == 'f') ? SideSgn::BUY : SideSgn::SELL;
// 
//   engine::Data data = {
//     .type = engine::DataType::Print,
//     .print = print
//   };
//   static size_t counter = 0;
//   if (counter++ % 5000 == 0)
//     LOG_WARN("Binance Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
//   pDataWriter_->write(data);
//   lastTS_ = print.ts;
// }

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"stream":"ethusdt@trade","data":{"e":"trade","E":1715152614973,"T":1715152614973,"s":"ETHUSDT","t":3984298536,"p":"3010.35","q":"0.008","X":"MARKET","m":true}}
// {"result":null,"id":1}
// {"e":"trade","E":1732709939977,"T":1732709939976,"s":"BTCUSDT","t":5653767697,"p":"93356.10","q":"0.013","X":"MARKET","m":false}
void DataSource::onWsTrade(std::string_view json) {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 16 && payload[2] == 'r') [[unlikely]] {
    LOG_INFO("Binance Trade {}", json);
    return;
  } else if (json.size() < 64) [[unlikely]] {
    LOG_ERROR("Binance Trade {}", json);
    return;
  }

  Print print;

  // "E"
  if (payload[14] != 'E') [[unlikely]] {
    LOG_ERROR("Binance Trade E {}", json);
    return;
  }
  print.ts = convStr13ToInt64(payload + 17) * 1000000LL;

  // "s"
  auto symbolEnd = (const char*) std::memchr(payload + 54, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Binance Trade s {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 54, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("Binance Trade s {}", json);
    return;
  }
  print.id = exchInstrUniv_.v2k(exchSymbol);

  // "p"
  auto priceKey = (const char*) std::memchr(symbolEnd + 8, 'p', 16);
  if (priceKey == nullptr) [[unlikely]] {
    LOG_ERROR("Binance Trade p {}", json);
    return;
  }
  auto [priceEnd, priceEc] = std::from_chars(priceKey + 4, priceKey + 16, print.px);
  if (priceEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Trade p {}", json);
    return;
  }

  // "q"
  auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 7, priceEnd + 7 + 16, print.qty);
  if (qtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Trade q {}", json);
    return;
  }

  // "m"
  if (payload[json.size() - 6] == 'f') {
    print.sideSgn = SideSgn::BUY;
  } else if (payload[json.size() - 5] == 't') {
    print.sideSgn = SideSgn::SELL;
  } else {
    LOG_ERROR("Binance Trade m {}", json);
    return;
  }

  engine::Data data = {
    .type = engine::DataType::Print,
    .print = print
  };
  static size_t counter = 0;
  if (counter++ % 5000 == 0)
    LOG_WARN("Binance Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
  pDataWriter_->write(data);
  lastTS_ = print.ts;
}

// void DataSource::onWsCombinedAggTrade(const std::string& json) {
//   bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
//   if_unlikely (!isMarketOpen) {
//     return;
//   }
// 
//   // 0         1         2         3         4         5         6         7         8         9         1         2         3         4
//   // 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
//   // {"stream":"btcusdt@aggTrade","data":{"e":"aggTrade","E":1713156507712,"a":557864883,"s":"BNBUSDT","p":"564.490","q":"1.27","f":1256174668,"l":1256174669,"T":1713156507598,"m":true}}
//   const auto payload = json.c_str();
//   if (payload[2] != 's') [[unlikely]] {
//     return;
//   }
// 
//   Print print;
//   auto firstAt = (const char*) std::memchr(payload + 18, '@', 16);
//   print.ts = convStr13ToInt64(firstAt + 38) * 1000000LL;
//   auto symbolKey = (const char*) std::memchr(firstAt + 38 + 13 + 5, 's', 16);
//   auto symbolEnd = (const char*) std::memchr(symbolKey + 4 + 6, '"', 16);
//   auto exchSymbol = std::string(symbolKey + 4, symbolEnd - symbolKey - 4);
//   if (unlikely(!exchInstrUniv_.existV(exchSymbol))) {
//     LOG_ERROR("Binance onWsCombinedAggTrade unknown symbol '{}'", exchSymbol);
//     return;
//   }
//   print.id = exchInstrUniv_.v2k(exchSymbol);
//   auto [priceEnd, ec1] = std::from_chars(symbolEnd + 7, symbolEnd + 7 + 16, print.px);
//   auto [qtyEnd,   ec2] = std::from_chars(priceEnd  + 7, priceEnd  + 7 + 16, print.qty);
//   auto isBuyerMakerKey = (const char*) std::memchr(qtyEnd + 32, 'm', 32);
//   print.sideSgn = (isBuyerMakerKey[3] == 'f') ? SideSgn::BUY : SideSgn::SELL;
// 
//   engine::Data data = {
//     .type = engine::DataType::Print,
//     .print = print
//   };
//   static size_t counter = 0;
//   if (counter++ % 5000 == 0)
//     LOG_WARN("Binance Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
//   pDataWriter_->write(data);
// }

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"stream":"btcusdt@depth@0ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[],"a":[]}}
// {"stream":"btcusdt@depth@100ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[],"a":[]}}
// {"stream":"btcusdt@depth@100ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[["518.394","0.69"]],"a":[]}}
// void DataSource::onWsCombinedDepth(const std::string& json) {
//   bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
//   if (unlikely(!isMarketOpen)) {
//     return;
//   }
// 
//   const auto payload = json.c_str();
//   if (payload[2] != 's') [[unlikely]] {
//     LOG_ERROR("Binance Depth {}", json);
//     return;
//   }
// 
//   auto firstAt = (const char*) std::memchr(payload + 18, '@', 16);
//   if (firstAt == nullptr || firstAt[39] != 'E') [[unlikely]] {
//     LOG_ERROR("Binance Depth E {}", json);
//     return;
//   }
//   TimeStamp ts = convStr13ToInt64(firstAt + 42) * 1000000LL;
//   auto symbolEnd = (const char*) std::memchr(firstAt + 42 + 37 + 7, '"', 16);
//   if (symbolEnd == nullptr) [[unlikely]] {
//     LOG_ERROR("Binance Depth ts {}", json);
//     return;
//   }
//   auto exchSymbol = std::string(firstAt + 42 + 37, symbolEnd - firstAt - 42 - 37);
//   if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
//     LOG_ERROR("Binance Depth symbol {}", exchSymbol);
//     return;
//   }
// 
//   // "U" First update ID in event
//   int64_t firstUpdateId;
//   auto [firstUpdateIdEnd, firstUpdateIdEc] = std::from_chars(symbolEnd + 6, symbolEnd + 6 + 16, firstUpdateId);
//   if (firstUpdateIdEc != std::errc()) [[unlikely]] {
//     LOG_ERROR("Binance Depth U {}", json);
//     return;
//   }
// 
//   // "u" Final update ID in event
//   int64_t updateId;
//   auto [updateIdEnd, updateIdEc] = std::from_chars(firstUpdateIdEnd + 5, firstUpdateIdEnd + 5 + 16, updateId);
//   if (updateIdEc != std::errc()) [[unlikely]] {
//     LOG_ERROR("Binance Depth u {}", json);
//     return;
//   }
// 
//   // "pu" Final update Id in last stream(ie `u` in last stream)
//   int64_t prevUpdateId;
//   auto [prevUpdateIdEnd, prevUpdateIdEc] = std::from_chars(updateIdEnd + 6, updateIdEnd + 6 + 16, prevUpdateId);
//   if (prevUpdateIdEc != std::errc()) [[unlikely]] {
//     LOG_ERROR("Binance Depth pu {}", json);
//     return;
//   }
// 
//   // https://developers.binance.com/docs/derivatives/usds-margined-futures/websocket-market-streams/How-to-manage-a-local-order-book-correctly
//   // 3. Get a depth snapshot
//   // 4. Drop any event where u is < lastUpdateId in the snapshot.
//   // 5. The first processed event should have U <= lastUpdateId **AND** u >= lastUpdateId
//   // 6. While listening to the stream, each new event's pu should be equal to the previous event's u, otherwise initialize the process from step 3.
//   InstrId instrId = exchInstrUniv_.v2k(exchSymbol);
//   auto lastUpdateId = instrDepthUpdateId_[instrId.id];
//   //LOG_INFO("Binance {} firstUpdateId={} lastUpdateId={} prevUpdateId={} updateId={}",
//   //    exchSymbol, firstUpdateId, lastUpdateId, prevUpdateId, updateId);
//   if (lastUpdateId == InvalidDepthUpdateId) {
//     LOG_WARN("drop InvalidDepthUpdateId");
//     return;
//   } else if (lastUpdateId != DefaultDepthUpdateId && !(firstUpdateId <= lastUpdateId && lastUpdateId <= updateId)) {
//     // LOG_WARN("drop not first event");
//     // return;
//   } else if (prevUpdateId != lastUpdateId) {
//     LOG_ERROR("Binance Depth {} lastUpdateId={} prevUpdateId={} queryDepth", exchSymbol, lastUpdateId, prevUpdateId);
//     instrDepthUpdateId_[instrId.id] = InvalidDepthUpdateId;
//     //queryDepthSnapshot(exchSymbol);
//     reqWsDepthSnapshot(exchSymbol);
//     return;
//   }
//   instrDepthUpdateId_[instrId.id] = updateId;
//  
//   auto bidsKey = (const char*) std::memchr(symbolEnd + 24, 'b', 64);
//   if (bidsKey == nullptr) [[unlikely]] return;
// 
//   static size_t counter = 0;
//   double price, qty;
//   const char* priceStart{};
//   const char* priceEnd{};
//   const char* qtyEnd{};
//   const char* asksKey{};
// 
//   if (bidsKey[4] == ']') {
//     asksKey = bidsKey + 7;
//   } else {
//     priceStart = bidsKey + 6;
//     qtyEnd = bidsKey + 4;
//     while (qtyEnd[2] != ']') {
//       auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
//       if (priceResult.ec != std::errc()) [[unlikely]] return;
//       priceEnd = priceResult.ptr;
//       auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
//       if (qtyResult.ec != std::errc()) [[unlikely]] return;
//       qtyEnd = qtyResult.ptr;
//       priceStart = qtyEnd + 5;
// 
//       engine::Data data = {
//         .type = engine::DataType::BookDepth,
//         .bookDepth = {ts, price, qty, instrId, SideSgn::BUY, false}
//       };
//       if (counter++ % 2000000 == 0)
//         LOG_WARN("Binance Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
//       pDataWriter_->write(data);
//     }
//     asksKey = qtyEnd + 5;
//   }
// 
//   if (asksKey[4] != ']') {
//     priceStart = asksKey + 6;
//     qtyEnd = asksKey + 4;
//     while (qtyEnd[2] != ']') { 
//       auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
//       if (priceResult.ec != std::errc()) [[unlikely]] return;
//       priceEnd = priceResult.ptr;
//       auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
//       if (qtyResult.ec != std::errc()) [[unlikely]] return;
//       qtyEnd = qtyResult.ptr;
//       priceStart = qtyEnd + 5;
// 
//       engine::Data data = {
//         .type = engine::DataType::BookDepth,
//         .bookDepth = {ts, price, qty, instrId, SideSgn::SELL, false}
//       };
//       if (counter++ % 2000000 == 0)
//         LOG_WARN("Binance Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
//       pDataWriter_->write(data);
//     }
//   }
//   lastTS_ = ts;
// }

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"stream":"btcusdt@depth@0ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[],"a":[]}}
// {"stream":"btcusdt@depth@100ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[],"a":[]}}
// {"stream":"btcusdt@depth@100ms","data":{"e":"depthUpdate","E":1713944644096,"T":1713944643083,"s":"BNBUSDT","U":36100088418,"u":36100088418,"pu":36100082478,"b":[["518.394","0.69"]],"a":[]}}

// {"result":null,"id":1}
// 0         1         2         3         4         5         6         7         8         9         0         1         2         3
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"e":"depthUpdate","E":1732712707994,"T":1732712707993,"s":"BTCUSDT","U":5917874825168,"u":5917874829727,"pu":5917874824908,"b":[["1000.00","25.529"],["93767.90","1.174"]],"a":[["93768.00","4.036"],["95083.60","0.420"]]}
// {"e":"depthUpdate","E":1732712707994,"T":1732712707993,"s":"BTCUSDT","U":5917874825168,"u":5917874829727,"pu":5917874824908,"b":[],"a":[["93768.00","4.036"],["95083.60","0.420"]]}
// {"e":"depthUpdate","E":1732712707994,"T":1732712707993,"s":"BTCUSDT","U":5917874825168,"u":5917874829727,"pu":5917874824908,"b":[],"a":[]}
void DataSource::onWsDepth(std::string_view json) {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 16 && payload[2] == 'r') [[unlikely]] {
    LOG_INFO("Binance Depth {}", json);
    return;
  } else if (json.size() < 64) [[unlikely]] {
    LOG_ERROR("Binance Depth {}", json);
    return;
  }

  // "E"
  if (payload[20] != 'E') [[unlikely]] {
    LOG_ERROR("Binance Depth E {}", json);
    return;
  }
  TimeStamp ts = convStr13ToInt64(payload + 23) * 1000000LL;

  // "s"
  auto symbolEnd = (const char*) std::memchr(payload + 60 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("Binance Depth s {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 60, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("Binance Depth s {}", json);
    return;
  }

  // "U" First update ID in event
  int64_t firstUpdateId;
  auto [firstUpdateIdEnd, firstUpdateIdEc] = std::from_chars(symbolEnd + 6, symbolEnd + 6 + 16, firstUpdateId);
  if (firstUpdateIdEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Depth U {}", json);
    return;
  }

  // "u" Final update ID in event
  int64_t updateId;
  auto [updateIdEnd, updateIdEc] = std::from_chars(firstUpdateIdEnd + 5, firstUpdateIdEnd + 5 + 16, updateId);
  if (updateIdEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Depth u {}", json);
    return;
  }

  // "pu" Final update Id in last stream(ie `u` in last stream)
  int64_t prevUpdateId;
  auto [prevUpdateIdEnd, prevUpdateIdEc] = std::from_chars(updateIdEnd + 6, updateIdEnd + 6 + 16, prevUpdateId);
  if (prevUpdateIdEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance Depth pu {}", json);
    return;
  }

  // https://developers.binance.com/docs/derivatives/usds-margined-futures/websocket-market-streams/How-to-manage-a-local-order-book-correctly
  // 3. Get a depth snapshot
  // 4. Drop any event where u is < lastUpdateId in the snapshot.
  // 5. The first processed event should have U <= lastUpdateId **AND** u >= lastUpdateId
  // 6. While listening to the stream, each new event's pu should be equal to the previous event's u, otherwise initialize the process from step 3.
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);
  auto& lastUpdateId = instrDepthUpdateId_[instrId.id];
  auto& lastSnapshotId = instrSnapshotUpdateId_[instrId.id];
  if (lastSnapshotId == MaxUpdateId) {
    if (updateId < lastUpdateId) {
      LOG_INFO("{} init depth snapshot req", exchSymbol);
      lastUpdateId = MinUpdateId;
      queryDepthSnapshot(exchSymbol);
    }
    // waiting for snapshot response
    return;
  }
  if (updateId < lastSnapshotId) { // snapshot at a future time point
    return;
  }
  // if U of the first incremental depth msg after we got snapshot > lastSnapshotId, there's data missing
  // TODO: need cache to replay
  if (lastUpdateId == MinUpdateId) { // only print once, this can be used to check whether there's depth msg missing
    LOG_INFO("Binance {} firstUpdateId=U={} updateId=u={} snapshotId={}",
        exchSymbol, firstUpdateId, updateId, lastSnapshotId);
    if (firstUpdateId > lastSnapshotId) {
      LOG_INFO("Binance {} depth: missing !! {} > {}. TO BE FIXED LATER.", exchSymbol, firstUpdateId, lastSnapshotId);
    } else {
      LOG_INFO("Binance {} depth: lucky with {} < {} < {}.", exchSymbol, firstUpdateId, lastSnapshotId, updateId);
    }
    // no need to check msg continuity for this very first msg
  } else if (lastUpdateId != prevUpdateId) {
    LOG_ERROR("Binance {} break depth continuity!! lastUpdateId={} prevUpdateId={}",
        exchSymbol, lastUpdateId, prevUpdateId);
    // directly reset
    lastSnapshotId = MaxUpdateId;
    lastUpdateId = MinUpdateId;
    queryDepthSnapshot(exchSymbol);
    return;
  }
  lastUpdateId = updateId;
 
  auto bidsKey = (const char*) std::memchr(symbolEnd + 24, 'b', 64);
  if (bidsKey == nullptr) [[unlikely]] return;

  static size_t counter = 0;
  double price, qty;
  const char* priceStart{};
  const char* priceEnd{};
  const char* qtyEnd{};
  const char* asksKey{};

  if (bidsKey[4] == ']') {
    asksKey = bidsKey + 7;
  } else {
    priceStart = bidsKey + 6;
    qtyEnd = bidsKey + 4;
    while (qtyEnd[2] != ']') {
      auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
      if (priceResult.ec != std::errc()) [[unlikely]] return;
      priceEnd = priceResult.ptr;
      auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyResult.ec != std::errc()) [[unlikely]] return;
      qtyEnd = qtyResult.ptr;
      priceStart = qtyEnd + 5;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::BUY, false}
      };
      if (counter++ % 2000000 == 0)
        LOG_WARN("Binance Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
    asksKey = qtyEnd + 5;
  }

  if (asksKey[4] != ']') {
    priceStart = asksKey + 6;
    qtyEnd = asksKey + 4;
    while (qtyEnd[2] != ']') { 
      auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
      if (priceResult.ec != std::errc()) [[unlikely]] return;
      priceEnd = priceResult.ptr;
      auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyResult.ec != std::errc()) [[unlikely]] return;
      qtyEnd = qtyResult.ptr;
      priceStart = qtyEnd + 5;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::SELL, false}
      };
      if (counter++ % 2000000 == 0)
        LOG_WARN("Binance Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
  }
  lastTS_ = ts;
}

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"lastUpdateId":4644255952701,"E":1716261411750,"T":1716261411744,"bids":[["71274.80","5.956"],["71274.40","0.588"],["71274.30","0.054"],["71274.20","0.002"],["71274.10","0.168"],["71274.00","0.119"],["71273.90","1.689"],["71273.70","0.004"],["71272.50","0.002"],["71272.40","0.027"]],"asks":[["71274.90","11.017"],["71275.00","0.016"],["71275.20","0.797"],["71275.60","0.056"],["71275.80","0.602"],["71275.90","0.002"],["71276.00","0.081"],["71276.10","0.100"],["71276.20","0.600"],["71276.40","0.056"]]}
void DataSource::onRestQueryDepthSnapshot(const std::string& exchSymbol, const std::string& json) {
  LOG_INFO("Binance onRestQueryDepth {}", exchSymbol);

  const auto payload = json.c_str();
  if (payload[2] != 'l') [[unlikely]] {
    LOG_ERROR("Binance onRestQueryDepth {} unexpected {}", exchSymbol, json.substr(0, 16));
    return;
  }
  auto instrId = exchInstrUniv_.v2k(exchSymbol);

  int64_t lastUpdateId;
  auto [lastUpdateIdEnd, lastUpdateIdEc] = std::from_chars(payload + 16, payload + 16 + 16, lastUpdateId);
  if (lastUpdateIdEc != std::errc()) [[unlikely]] {
    LOG_ERROR("Binance onRestQueryDepth {} unexpected {}", exchSymbol, json.substr(16, 32));
    return;
  }
  instrSnapshotUpdateId_[instrId.id] = lastUpdateId;
  LOG_INFO("Binance onRestQueryDepthSnapshot {} lastUpdateId={}", exchSymbol, lastUpdateId);

  TimeStamp ts = convStr13ToInt64(lastUpdateIdEnd + 5) * 1000000LL;
  auto bidsKey = lastUpdateIdEnd + 41;

  double price, qty;
  const char* priceStart{};
  const char* priceEnd{};
  const char* qtyEnd{};
  const char* asksKey{};

  if (bidsKey[4] == ']') {
    asksKey = bidsKey + 7 + 3;
  } else {
    priceStart = bidsKey + 6;
    qtyEnd = bidsKey + 4;
    while (qtyEnd[2] != ']') {
      auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
      if (priceResult.ec != std::errc()) [[unlikely]] return;
      priceEnd = priceResult.ptr;
      auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyResult.ec != std::errc()) [[unlikely]] return;
      qtyEnd = qtyResult.ptr;
      priceStart = qtyEnd + 5;
      //LOG_INFO("Binance onRestQueryDepth {} {} {} B", ts, price, qty); // DEBUG
      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::BUY, true}
      };
      pDataWriter_->write(data);
    }
    asksKey = qtyEnd + 5 + 3;
  }

  if (asksKey[4] != ']') {
    priceStart = asksKey + 6;
    qtyEnd = asksKey + 4;
    while (qtyEnd[2] != ']') {
      auto priceResult = std::from_chars(priceStart, priceStart + 16, price);
      if (priceResult.ec != std::errc()) [[unlikely]] return;
      priceEnd = priceResult.ptr;
      auto qtyResult = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyResult.ec != std::errc()) [[unlikely]] return;
      qtyEnd = qtyResult.ptr;
      priceStart = qtyEnd + 5;
      //LOG_INFO("Binance onRestQueryDepth {} {} {} S", ts, price, qty); // DEBUG
      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::SELL, true}
      };
      pDataWriter_->write(data);
    }
  }
  lastTS_ = ts;
}

} // end namesapce BinanceFutures

} // end namespace MarketConnection

} // end namespace nblg
