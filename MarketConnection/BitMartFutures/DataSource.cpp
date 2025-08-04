/*
https://developer-pro.bitmart.com/en/futuresv2/#update-plan

Order Side（Field:side)
1=buy_open_long
2=buy_close_short
3=sell_close_long
4=sell_open_short

Position（Field:position_type)
1=long
2=short

*/

#include "MarketConnection/BitMartFutures/DataSource.h"
#include "MarketConnection/BitMartFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace BitMartFutures {

DataSource::DataSource(const DataSourceCTX& ctx)
  : nblg::MarketConnection::DataSource(ctx),
    lwsClient_("BitMartDS", 16, 8) {

  if (ctx.instrUniv.size() > SymbolsSizeMax) {
    throw std::runtime_error("instrUniv.size() > SymbolsSizeMax");
  }

  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchSymbols_.emplace(exchSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("BitMart DataSource init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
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
  reqWsTicker_.set(WsHost, WsPort, WsBasePath,
    [this]() { this->reqWsTickerSubscribe(); },
    [this]() { this->reqWsTickerConnect(); },
    [this](std::string_view json) { this->onWsTickerMsg(json); }
  );

  reqWsTrade_.set(WsHost, WsPort, WsBasePath,
    [this]() { this->reqWsTradeSubscribe();  },
    [this]() { this->reqWsTradeConnect();  },
    [this](std::string_view json) { this->onWsTradeMsg(json); }
  );

  reqWsDepth_.set(WsHost, WsPort, WsBasePath,
    [this]() { this->reqWsDepthSubscribe(); },
    [this]() { this->reqWsDepthConnect(); },
    [this](std::string_view json) { this->onWsDepthMsg(json); }
  );
}

void DataSource::initializeUpdateId() {
  int instrSz = exchInstrUniv_.getKeyMaxId() + 1;
  instrDepthUpdateId_.resize(instrSz, DefaultDepthUpdateId);
  instrDepthUpdateId_.clear();
}

void DataSource::start() {
  if (status_ != ConnectionStatus::Disconnected) return;

  LOG_INFO("BitMart DataSource starting lws client");
  lwsClient_.startService(pinIdx_);
  initializeUpdateId();
  reqWsTickerConnect();
  reqWsTradeConnect();
  reqWsDepthConnect();
  status_ = ConnectionStatus::Connected;
}

void DataSource::stop() {
  if (status_ != ConnectionStatus::Connected) return;

  LOG_INFO("BitMart DataSource stopping lws client");
  lwsClient_.stopService();
  LOG_WARN("BitMart DataSource stopped");
  status_ == ConnectionStatus::Disconnected;
}

// we may miss some trade/bookticker msgs.
// but if we miss depth, it would automatically start from a new snapshot request.
void DataSource::restart() {
  LOG_INFO("BitMart DataSource restart");
  stop();
  start();
}

void DataSource::reqWsTickerConnect() {
  LOG_INFO("BitMart reqWsTickerConnect {}:{}{}", reqWsTicker_.host, reqWsTicker_.port, reqWsTicker_.path);
  lwsClient_.requestConnect(reqWsTicker_);
}

void DataSource::reqWsTradeConnect() {
  LOG_INFO("BitMart reqWsTradeConnect {}:{}{}", reqWsTrade_.host, reqWsTrade_.port, reqWsTrade_.path);
  lwsClient_.requestConnect(reqWsTrade_);
}

void DataSource::reqWsDepthConnect() {
  LOG_INFO("BitMart reqWsDepthConnect {}:{}{}", reqWsDepth_.host, reqWsDepth_.port, reqWsDepth_.path);
  lwsClient_.requestConnect(reqWsDepth_);
}

// https://developer-pro.bitmart.com/en/futuresv2/#public-individual-symbol-book-ticker-channel
// Pushes any update to the best bid or ask's price or quantity in real-time for a specified symbol
// 1. No user login required
// 2. After subscribing, then the changes will be pushed
// 3. Real-time push
// {"action":"subscribe", "args":["futures/bookticker:BTCUSDT"]}
void DataSource::reqWsTickerSubscribe() {
  auto msg = fmt::format(R"({{"action":"subscribe","args":[{}]}})",
    nblg::join(exchSymbols_, R"("futures/bookticker:)", R"(")", ","));

  LOG_INFO("BitMart reqWsTickerSubscribe {}", msg);

  lwsClient_.requestData(reqWsTicker_.wsi, msg);
}

// https://developer-pro.bitmart.com/en/futuresv2/#public-trade-channel
// 1. No user login required
// 2. After subscribing, then the changes will be pushed
// {"action":"subscribe","args":["futures/trade:BTCUSDT"]}
void DataSource::reqWsTradeSubscribe() {
  auto msg = fmt::format(R"({{"action":"subscribe","args":[{}]}})",
    nblg::join(exchSymbols_, R"("futures/trade:)", R"(")", ","));
  LOG_INFO("BitMart reqWsTradeSubscribe {}", msg);

  lwsClient_.requestData(reqWsTrade_.wsi, msg);
}

// https://developer-pro.bitmart.com/en/futuresv2/#public-depth-increase-channel
// 1. No user login required
// 2. After subscribing, the current data will be returned directly, and then the changes will be pushed
// {"action":"subscribe", "args":["futures/depthIncrease50:BTCUSDT@100ms"]}
void DataSource::reqWsDepthSubscribe() {
  auto msg = fmt::format(R"({{"action":"subscribe","args":[{}]}})",
    nblg::join(exchSymbols_, R"("futures/depthIncrease50:)", R"(@100ms")", ","));
  LOG_INFO("BitMart reqWsDepthSubscribe {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

// {"action":"request","args":["futures/depthIncrease50:<symbol>"]}
void DataSource::reqWsDepthRequest(const std::string& exchSymbol) {
  auto msg = fmt::format(R"({{"action":"request","args":["futures/depthIncrease50:{}@100ms"]}})", exchSymbol);
  LOG_INFO("BitMart reqWsDepthRequest {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"action":"subscribe","args":["futures/bookticker:BTCUSDT"]}
// {"data":{"symbol":"BTCUSDT","best_bid_price":"105444.8","best_bid_vol":"432","best_ask_price":"105445.1","best_ask_vol":"278","ms_t":1734314538030},"group":"futures/bookticker:BTCUSDT"}
void DataSource::onWsTickerMsg(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 48 && payload[2] == 'a' && payload[11] == 's') [[unlikely]] {
    LOG_INFO("BitMart Ticker {}", json);
    return;
  } else if (json.size() < 128 || payload[10] != 's') [[unlikely]] {
    LOG_ERROR("{}", json);
    return;
  }

  // symbol
  auto symbolEnd = (const char*) std::memchr(payload + 19 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("BitMart Ticker {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 19, (int)(symbolEnd - payload - 19));
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    return;
  }

  ToB toB;
  toB.id = exchInstrUniv_.v2k(exchSymbol);

  // best_bid_price
  auto [bidPxEnd,  bidPxEc]  = std::from_chars(symbolEnd + 20, symbolEnd + 20 + 16, toB.bpx);
  if (symbolEnd[8] != 'b' || bidPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("BitMart Ticker bpx {}", json);
    return;
  }

  // best_bid_vol
  auto [bidQtyEnd, bidQtyEc] = std::from_chars(bidPxEnd + 18, bidPxEnd + 18 + 16, toB.bq);
  if (bidPxEnd[12] != 'v' || bidQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("BitMart Ticker bq {}", json);
    return;
  }

  // best_ask_price
  auto [askPxEnd, askPxEc]  = std::from_chars(bidQtyEnd + 20, bidQtyEnd + 20 + 16, toB.apx);
  if (bidQtyEnd[8] != 'a' || askPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("BitMart Ticker apx {}", json);
    return;
  }

  // best_ask_vol
  auto [askQtyEnd, askQtyEc] = std::from_chars(askPxEnd + 18, askPxEnd + 18 + 16, toB.aq);
  if (askPxEnd[12] != 'v' || askQtyEc != std::errc()) [[unlikely]] {
    LOG_ERROR("BitMart Ticker aq {}", json);
    return;
  }

  // ms_t
  if (askQtyEnd[3] != 'm') [[unlikely]] {
    LOG_ERROR("BitMart Ticker ts {}", json);
    return;
  }
  toB.ts = convStr13ToInt64(askQtyEnd + 9) * 1000000LL;
  // LOG_INFO("BitMart Ticker {}", toB.toStr());

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto tobCountTotal = tobCountTotal_.getCounter();
  if (tobCountTotal % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) [[unlikely]] {
    LOG_WARN("BitMart MO={} ts={} counter={} instr={} "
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
// {"action":"subscribe","group":"futures/trade:BTCUSDT","success":true,"request":{"action":"subscribe","args":["futures/trade:BTCUSDC","futures/trade:BTCUSDT"]}}
// {"data":[{"trade_id":3000000185510032,"contract_id":1,"symbol":"BTCUSDT","deal_price":"97508.2","deal_vol":"4","way":2,"create_time":1732181220,"create_time_mill":1732181220783,"created_at":"2024-11-21T09:27:00.783026781Z"}],"group":"futures/trade:BTCUSDT"}
// {"data":[{"trade_id":3000000284319335,"contract_id":1,"symbol":"BTCUSDT","deal_price":"99738","deal_vol":"4","way":2,"m":true,"create_time":1737010724,"create_time_mill":1737010724698,"created_at":"2025-01-16T06:58:44.698413578Z"}],"group":"futures/trade:BTCUSDT"}
void DataSource::onWsTradeMsg(std::string_view json) {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 64 && payload[2] == 'a' && payload[11] == 's') [[unlikely]] {
    LOG_INFO("BitMart Trade subscribe {}", json);
    return;
  } else if (json.size() < 192 || payload[11] != 't') [[unlikely]] {
    LOG_ERROR("BitMart Trade {}", json);
    return;
  }

  auto symbolColon = json.rfind(':');
  if (symbolColon == std::string::npos) [[unlikely]] {
    LOG_ERROR("BitMart Trade symbolColon {}", json);
    return;
  }
  auto exchSymbol = std::string(json.substr(symbolColon + 1, json.size() - 3 - symbolColon));
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("BitMart Trade unknown symbol {}", exchSymbol);
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  auto leftBrace = payload + 9;

  while (true) {
    Print print;
    print.id = instrId;

    // deal_price
    auto priceKey = (const char*) std::memchr(leftBrace + 55, 'p', 32);
    if (priceKey == nullptr) [[unlikely]] {
      LOG_ERROR("BitMart Trade priceKey {}", json);
      return;
    }
    auto [priceEnd, priceEc] = std::from_chars(priceKey + 8, priceKey + 8 + 16, print.px);
    if (priceEc != std::errc()) [[ unlikely]] {
      LOG_ERROR("BitMart Trade priceEnd {}", json);
      return;
    }

    // deal_vol
    auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 14, priceEnd + 14 + 16, print.qty);
    if (qtyEc != std::errc()) [[unlikely]] {
      LOG_ERROR("BitMart Trade qtyEnd {}", json);
      return;
    }

    // way
    // Trading type
    // 1=buy_open_long   sell_open_short
    // 2=buy_open_long   sell_close_long
    // 3=buy_close_short sell_open_short
    // 4=buy_close_short sell_close_long
    // 5=sell_open_short buy_open_long
    // 6=sell_open_short buy_close_short
    // 7=sell_close_long buy_open_long
    // 8=sell_close_long buy_close_short
    print.sideSgn = (qtyEnd[8] < '5') ? SideSgn::BUY : SideSgn::SELL;

    // create_time_mill
    auto tsPos = json.find("create_time_mill", qtyEnd - payload);
    if (tsPos == std::string::npos) [[unlikely]] {
      LOG_ERROR("BitMart Trade create_time_mill {}", json);
      return;
    }
    print.ts = convStr13ToInt64(payload + tsPos + 18) * 1000000LL;
    //LOG_INFO("BitMart Trade {}", print.toStr());

    engine::Data data = {
      .type = engine::DataType::Print,
      .print = print
    };
    static size_t counter = 0;
    if (counter++ % 5000 == 0)
      LOG_WARN("BitMart Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
    pDataWriter_->write(data);
    lastTS_ = print.ts;

    leftBrace = (const char*) std::memchr(payload + tsPos + 70, '{', 16);
    if (leftBrace == nullptr) [[likely]] {
      break;
    }
  }
}

// 4.1 If the field version number in the received new message is less than or equal to the version in the local cache(new version<=local version), this data can be discarded.
// 4.2 If the field version number in the new message received is equal to the version in the local cache plus 1(new version==local version+1), the quantity of the corresponding price will be updated to the local cache.
// 4.3 If the field version number in the new message received is greater than the version in the local cache plus 1(new version>local version+1), please obtain the latest depth snapshot from step 7 and overwrite the local cache.
// 7. Request through request {"action": "request", "args": ["futures/depthIncrease20:<symbol>"]} to obtain the latest depth snapshot (type=snapshot in the message), and add the depth. The content in the snapshot is overwritten to the local cache, and then the logic continues from step 2.

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"action":"subscribe","group":"futures/depthIncrease50:BTCUSDT@100ms","success":true,"request":{"action":"subscribe","args":["futures/depthIncrease50:BTCUSDT@100ms"]}}
// {"data":{"symbol":"BTCUSDT","asks":[{"price":"104557.2","vol":"0"},{"price":"104582.2","vol":"7290"},{"price":"104718","vol":"6679"}],"bids":[{"price":"104542.4","vol":"22840"},{"price":"104396","vol":"6300"},{"price":"104320.7","vol":"0"}],"ms_t":1734317777400,"version":3064135,"type":"update"},"group":"futures/depthIncrease50:BTCUSDT@100ms"}
void DataSource::onWsDepthMsg(std::string_view json) {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (unlikely(!isMarketOpen)) {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 64 && payload[2] == 'a' && payload[11] == 's') [[unlikely]] {
    LOG_INFO("BitMart Depth {}", json);
    return;
  } else if (json.size() < 128 || payload[10] != 's') [[unlikely]] {
    LOG_ERROR("BitMart Depth {}", json);
    return;
  }

  // first parse ms_t, version, type
  // ms_t
  auto tsPos = json.find("ms_t", json.size() - 128);
  if (tsPos == std::string::npos) [[unlikely]] {
    LOG_ERROR("BitMart Depth ts {}", json);
    return;
  }
  auto tsVal = payload + tsPos + 6;
  TimeStamp ts = convStr13ToInt64(tsVal) * 1000000LL;
  lastTS_ = ts;

  // version
  auto versionVal = tsVal + 13 + 11;
  int64_t version = 0;
  auto [versionEnd, versionEc] = std::from_chars(versionVal, versionVal + 16, version);
  if (tsVal[15] != 'v' || versionEnd[2] != 't' || versionEc != std::errc()) [[unlikely]] {
    LOG_ERROR("BitMart Depth version {}", json);
    return;
  }

  // type
  bool isSnapshot = (versionEnd[9] == 's');

  // symbol
  auto symbolEnd = (const char*) std::memchr(payload + 19 + 7, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("BitMart Ticker {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 19, (int)(symbolEnd - payload - 19));
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  // LOG_INFO("onWsDepthMsg isSnapshot {}, lastUpdateId {}, version {}", isSnapshot, instrDepthUpdateId_[instrId.id], version);

  if (!isSnapshot) {
    auto lastUpdateId = instrDepthUpdateId_[instrId.id];
    if (lastUpdateId == DefaultDepthUpdateId || version <= lastUpdateId) {
      // received update but snapshot is not ready, or old version / same version
      return;
    } else if (version > lastUpdateId + 1) {
      LOG_ERROR("BitMart Depth {} lastUpdateId={} version={} reqWsDepthRequest", exchSymbol, lastUpdateId, version);
      instrDepthUpdateId_[instrId.id] = DefaultDepthUpdateId;
      reqWsDepthRequest(exchSymbol);
      return;
    }
  }
  instrDepthUpdateId_[instrId.id] = version;

  // then parse from beginning
  static size_t counter = 0;
  double price, qty;
  const char* ptr = payload + 27 + exchSymbol.size(); // "asks": ':'

  if (ptr[0] == ':' && ptr[2] != ']') {
    while (ptr[1] != ']') {
      auto [priceEnd, priceEc] = std::from_chars(ptr + 12, ptr + 12 + 16, price);
      if (priceEc != std::errc()) [[ unlikely]] {
        LOG_ERROR("BitMart Depth asks {}", json);
        return;
      }

      auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 9, priceEnd + 9 + 16, qty);
      if (qtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("BitMart Depth asks {}", json);
        return;
      }

      ptr = qtyEnd + 1;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::SELL, isSnapshot}
      };
      // LOG_INFO("ask {}", data.bookDepth.toStr());
      if (counter++ % 2000000 == 0)
        LOG_WARN("BitMart Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
  }

  ptr += 9; // "bids": ':'

  if (ptr[0] == ':' && ptr[2] != ']') {
    while (ptr[1] != ']') {
      auto [priceEnd, priceEc] = std::from_chars(ptr + 12, ptr + 12 + 16, price);
      if (priceEc != std::errc()) [[ unlikely]] {
        LOG_ERROR("BitMart Depth bids {}", json);
        return;
      }

      auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 9, priceEnd + 9 + 16, qty);
      if (qtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("BitMart Depth bids {}", json);
        return;
      }

      ptr = qtyEnd + 1;

      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::BUY, isSnapshot}
      };
      // LOG_INFO("bid {}", data.bookDepth.toStr());
      if (counter++ % 2000000 == 0)
        LOG_WARN("BitMart Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
  }
}

} // end namesapce BitMartFutures

} // end namespace MarketConnection

} // end namespace nblg
