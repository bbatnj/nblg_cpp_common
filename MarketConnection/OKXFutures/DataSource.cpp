// https://www.okx.com/docs-v5/en/#order-book-trading-market-data

#include "MarketConnection/OKXFutures/DataSource.h"
#include "MarketConnection/OKXFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace OKXFutures {

DataSource::DataSource(const DataSourceCTX& ctx)
  : nblg::MarketConnection::DataSource(ctx),
    lwsClient_("OKXDS", 16, 8) {

  if (ctx.instrUniv.size() > SymbolsSizeMax) {
    throw std::runtime_error("instrUniv.size() > SymbolsSizeMax");
  }

  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchSymbols_.emplace(exchSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("OKX DataSource init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
  }

  if (exchSymbols_.empty()) {
    throw std::runtime_error("OKX DataSource subscribe symbol empty");
  }

  apiKey_     = getStrFromFile(ctx.apiKeyPath);
  passphrase_ = getStrFromFile(ctx.passphrasePath);
  secretKey_  = getStrFromFile(ctx.secretKeyPath);
  isVIP_ = ctx.isVIP;

  initializeLwsRequest();
}

DataSource::~DataSource() {
  stop();
}

void DataSource::initializeLwsRequest() {
  reqWsTicker_.set(WsHost, WsPort, WsPublicPath,
    [this]() { this->reqWsTickerSubscribe(); },
    [this]() { this->reqWsTickerConnect(); },
    [this](std::string_view json) { this->onWsTickerMsg(json); }
  );

  reqWsTrade_.set(WsHost, WsPort, WsPublicPath,
    [this]() { this->reqWsTradeSubscribe();  },
    [this]() { this->reqWsTradeConnect();  },
    [this](std::string_view json) { this->onWsTradeMsg(json); }
  );

  if (isVIP_) {
    reqWsDepth_.set(WsHost, WsPort, WsPublicPath,
      [this]() { this->reqWsDepthLogin(); },
      [this]() { this->reqWsDepthConnect(); },
      [this](std::string_view json) { this->onWsDepthMsg(json); }
    );
  } else {
    reqWsDepth_.set(WsHost, WsPort, WsPublicPath,
      [this]() { this->reqWsDepthSubscribeBooks(); },
      [this]() { this->reqWsDepthConnect(); },
      [this](std::string_view json) { this->onWsDepthMsg(json); }
    );
  }
}

void DataSource::initializeUpdateId() {
  int instrSz = exchInstrUniv_.getKeyMaxId() + 1;
  instrDepthUpdateId_.resize(instrSz, DefaultDepthUpdateId);
  instrDepthUpdateId_.clear();
}

void DataSource::start() {
  if (status_ != ConnectionStatus::Disconnected) return;

  LOG_INFO("OKX DataSource starting lws client");
  lwsClient_.startService(pinIdx_);
  initializeUpdateId();
  reqWsTickerConnect();
  reqWsTradeConnect();
  reqWsDepthConnect();
  status_ = ConnectionStatus::Connected;
}

void DataSource::stop() {
  if (status_ != ConnectionStatus::Connected) return;

  LOG_INFO("OKX DataSource stopping lws client");
  lwsClient_.stopService();
  LOG_WARN("OKX DataSource stopped");
  status_ == ConnectionStatus::Disconnected;
}

// we may miss some trade/bookticker msgs.
// but if we miss depth, it would automatically start from a new snapshot request.
void DataSource::restart() {
  LOG_INFO("OKX DataSource restart");
  stop();
  start();
}

void DataSource::reqWsTickerConnect() {
  LOG_INFO("OKX reqWsTickerConnect {}:{}{}", reqWsTicker_.host, reqWsTicker_.port, reqWsTicker_.path);
  lwsClient_.requestConnect(reqWsTicker_);
}

void DataSource::reqWsTradeConnect() {
  LOG_INFO("OKX reqWsTradeConnect {}:{}{}", reqWsTrade_.host, reqWsTrade_.port, reqWsTrade_.path);
  lwsClient_.requestConnect(reqWsTrade_);
}

void DataSource::reqWsDepthConnect() {
  LOG_INFO("OKX reqWsDepthConnect {}:{}{}", reqWsDepth_.host, reqWsDepth_.port, reqWsDepth_.path);
  lwsClient_.requestConnect(reqWsDepth_);
}

// {"event":"login","msg":"","code":"0","connId":"c9965733"}
void DataSource::reqWsDepthLogin() {
  if (reqWsDepth_.wsi == nullptr) {
    LOG_ERROR("OKX reqWsDepthLogin wsi nullptr");
    return;
  }

  auto msg = genLoginMsg(apiKey_, passphrase_, secretKey_);
  LOG_INFO("OKX reqWsDepthLogin");
  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

// {"op":"subscribe","args":[{"channel":"bbo-tbt","instId":"BTC-USDC-SWAP"},{"channel":"tickers","instId":"BTC-USDT-SWAP"}]}
// bbo-tbt: 1 depth level snapshot will be pushed in the initial push. Snapshot data will be pushed every 10 ms when there are changes in the 1 depth level snapshot.
void DataSource::reqWsTickerSubscribe() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, R"({"channel":"bbo-tbt","instId":")", R"("})", ","));
  LOG_INFO("OKX reqWsTickerSubscribe {}", msg);

  lwsClient_.requestData(reqWsTicker_.wsi, msg);
}

// {"op":"subscribe","args":[{"channel":"trades","instId":"BTC-USDC-SWAP"},{"channel":"trades","instId":"BTC-USDT-SWAP"}]}
// {"event":"subscribe","arg":{"channel":"trades","instId":"BTC-USDT"},"connId":"accb8e21"}
void DataSource::reqWsTradeSubscribe() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, R"({"channel":"trades","instId":")", R"("})", ","));
  LOG_INFO("OKX reqWsTradeSubscribe {}", msg);

  lwsClient_.requestData(reqWsTrade_.wsi, msg);
}

// books: 400 depth levels will be pushed in the initial full snapshot. Incremental data will be pushed every 100 ms for the changes in the order book during that period of time.
// books5: 5 depth levels snapshot will be pushed in the initial push. Snapshot data will be pushed every 100 ms when there are changes in the 5 depth levels snapshot.
// bbo-tbt: 1 depth level snapshot will be pushed in the initial push. Snapshot data will be pushed every 10 ms when there are changes in the 1 depth level snapshot.
// books-l2-tbt: 400 depth levels will be pushed in the initial full snapshot. Incremental data will be pushed every 10 ms for the changes in the order book during that period of time.
// books50-l2-tbt: 50 depth levels will be pushed in the initial full snapshot. Incremental data will be pushed every 10 ms for the changes in the order book during that period of time.
// The push sequence for order book channels within the same connection and trading symbols is fixed as: bbo-tbt -> books-l2-tbt -> books50-l2-tbt -> books -> books5.
// Users can not simultaneously subscribe to books-l2-tbt and books50-l2-tbt/books channels for the same trading symbol.
// {"event":"subscribe","arg":{"channel":"books-l2-tbt","instId":"BTC-USDT"},"connId":"accb8e21"}
void DataSource::reqWsDepthSubscribeBooksL2Tbt() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, R"({"channel":"books-l2-tbt","instId":")", R"("})", ","));
  LOG_INFO("OKX reqWsDepthSubscribeBooksL2Tbt {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

void DataSource::reqWsDepthSubscribeBooksL2Tbt(const std::string& exchSymbol) {
  auto msg = fmt::format(
    R"({{"op":"subscribe","args":[{{"channel":"books-l2-tbt","instId":"{}"}}]}})",
    exchSymbol);
  LOG_INFO("OKX reqWsDepthSubscribeBooksL2Tbt {} {}", exchSymbol, msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

void DataSource::reqWsDepthUnsubscribeBooksL2Tbt(const std::string& exchSymbol) {
  auto msg = fmt::format(
    R"({{"op":"unsubscribe","args":[{{"channel":"books-l2-tbt","instId":"{}"}}]}})",
    exchSymbol);
  LOG_INFO("OKX reqWsDepthUnsubscribeBooksL2Tbt {} {}", exchSymbol, msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

void DataSource::reqWsDepthSubscribeBooks() {
  auto msg = fmt::format(R"({{"op":"subscribe","args":[{}]}})",
      nblg::join(exchSymbols_, R"({"channel":"books","instId":")", R"("})", ","));
  LOG_INFO("OKX reqWsDepthSubscribeBooks {}", msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

void DataSource::reqWsDepthSubscribeBooks(const std::string& exchSymbol) {
  auto msg = fmt::format(
    R"({{"op":"subscribe","args":[{{"channel":"books","instId":"{}"}}]}})",
    exchSymbol);
  LOG_INFO("OKX reqWsDepthSubscribeBooks {} {}", exchSymbol, msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}

void DataSource::reqWsDepthUnsubscribeBooks(const std::string& exchSymbol) {
  auto msg = fmt::format(
    R"({{"op":"unsubscribe","args":[{{"channel":"books","instId":"{}"}}]}})",
    exchSymbol);
  LOG_INFO("OKX reqWsDepthUnsubscribeBooks {} {}", exchSymbol, msg);

  lwsClient_.requestData(reqWsDepth_.wsi, msg);
}


// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// {"event":"login","msg":"","code":"0","connId":"8630debe"}
// {"event":"error","msg":"Your IP 23.248.191.116 is not in linking trusted IP addresses.","code":"50110","connId":"478cd006"}
// {"event":"error","msg":"Invalid sign","code":"60007","connId":"bfb8a861"}
void DataSource::onWsDepthLogin(std::string_view json) {
  if (json.size() < 48 || json[10] != 'l' || json[34] != '0') [[unlikely]] {
    LOG_ERROR("OKX onWsDepthLogin {}", json);
    return;
  }

  LOG_INFO("OKX onWsDepthLogin successful: {}", json);
  reqWsDepthSubscribeBooksL2Tbt();
}

// bbo-tbt: 1 depth level snapshot will be pushed in the initial push. Snapshot data will be pushed every 10 ms when there are changes in the 1 depth level snapshot.
// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"event":"subscribe","arg":{"channel":"bbo-tbt","instId":"BTC-USDT-SWAP"},"connId":"80ae536e"}
// {"arg":{"channel":"bbo-tbt","instId":"BTC-USDT-SWAP"},"data":[{"asks":[["96232.5","494.6","0","20"]],"bids":[["96232.4","769.5","0","15"]],"ts":"1732760043301","seqId":186695710352}]}
// bbo-tbt: 1 depth level snapshot will be pushed in the initial push. Snapshot data will be pushed every 10 ms when there are changes in the 1 depth level snapshot.
void DataSource::onWsTickerMsg(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 32 && payload[10] == 's') [[unlikely]] {
    LOG_INFO("OKX Ticker {}", json);
    return;
  } else if (json.size() < 128 || payload[25] != 't') [[unlikely]] {
    LOG_ERROR("OKX Ticker {}", json);
    return;
  }

  ToB toB;

  auto symbolEnd = (const char*) std::memchr(payload + 38 + 13, '"', 8);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker s {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 38, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("OKX Ticker s {}", json);
    return;
  }
  toB.id = exchInstrUniv_.v2k(exchSymbol);

  auto [askPxEnd, askPx] = std::from_chars(symbolEnd + 22, symbolEnd + 22 + 16, toB.apx);
  if (symbolEnd[21] != '"' || askPxEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker askPx {}", json);
    return;
  }

  auto [askQtyEnd, askQty] = std::from_chars(askPxEnd + 3, askPxEnd + 3 + 16, toB.aq);
  if (askPxEnd[2] != '"' || askQtyEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker askQty {}", json);
    return;
  }

  auto asksEnd = (const char*) std::memchr(askQtyEnd + 8, ']', 8);
  if (asksEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker asks {}", json);
    return;
  }

  auto [bidPxEnd, bidPx] = std::from_chars(asksEnd + 13, asksEnd + 13 + 16, toB.bpx);
  if (asksEnd[12] != '"' || bidPxEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker bidPx {}", json);
    return;
  }

  auto [bidQtyEnd, bidQty] = std::from_chars(bidPxEnd + 3, bidPxEnd + 3 + 16, toB.bq);
  if (bidQtyEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Ticker bidQty {}", json);
    return;
  }

  auto bidsEnd = (const char*) std::memchr(bidQtyEnd + 8, ']', 8);
  if (bidsEnd == nullptr || bidsEnd[8] != '"') [[unlikely]] {
    LOG_ERROR("OKX Ticker bids {}", json);
    return;
  }
  toB.ts = convStr13ToInt64(bidsEnd + 9) * 1000000LL;

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  auto tobCountTotal = tobCountTotal_.getCounter();
  if (tobCountTotal % 5000 == 0 || toB.bq < 0.0 || toB.aq < 0.0) [[unlikely]] {
    LOG_WARN("OKX MO={} ts={} counter={} instr={} "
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

// WS / Trades channel
// Data will be pushed whenever there is a trade. Every update may aggregate multiple trades.  // The message is sent only once per taker order, per filled price. The count field is used to represent the number of aggregated matches.
// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"arg":{"channel":"trades","instId":"BTC-USDT-SWAP"},"data":[{"instId":"BTC-USDT-SWAP","tradeId":"1130411401","px":"87533.5","sz":"0.3","side":"sell","ts":"1731658255275","count":"1"}]}

// TODO
// https://www.okx.com/docs-v5/en/#order-book-trading-market-data-ws-all-trades-channel
// WS / All trades channel
// Retrieve the recent trades data. Data will be pushed whenever there is a trade. Every update contain only one trade.
// /ws/v5/business
void DataSource::onWsTradeMsg(std::string_view json) {
  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if_unlikely (!isMarketOpen) {
    return;
  }

  const auto payload = json.data();
  if (json.size() > 32 && payload[10] == 's') [[unlikely]] {
    LOG_INFO("OKX Trade {}", json);
    return;
  } else if (json.size() < 128 || payload[19] != 't') [[unlikely]] {
    LOG_ERROR("OKX Trade {}", json);
    return;
  }

  auto symbolEnd = (const char*) std::memchr(payload + 37 + 8, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] return;
  auto exchSymbol = std::string(payload + 37, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("OKX Trade unknown symbol {}", exchSymbol);
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  auto leftSquareBracket = symbolEnd + 10;
  while (true) {
    Print print;
    print.id = instrId;

    // px
    auto priceKey = (const char*) std::memchr(leftSquareBracket + 32, 'p', 32);
    if (priceKey == nullptr) [[unlikely]] return;
    auto [priceEnd, priceEc] = std::from_chars(priceKey + 5, priceKey + 16, print.px);
    if (priceEc != std::errc()) [[ unlikely]] {
      LOG_ERROR("OKX Trade price {}", json);
      return;
    }

    // sz
    auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 8, priceEnd + 8 + 16, print.qty);
    if (qtyEc != std::errc()) [[unlikely]] {
      LOG_ERROR("OKX Trade qty {}", json);
      return;
    }

    // buy / sell
    print.sideSgn = (qtyEnd[10] == 'b') ? SideSgn::BUY : SideSgn::SELL;

    // ts
    if (qtyEnd[17] != 't') [[unlikely]] return;
    print.ts = convStr13ToInt64(qtyEnd + 22) * 1000000LL;
    //fmt::print("{} side={}{} ts={}\n", print.toStr(), qtyEnd[10], qtyEnd[11], print.ts); // DEBUG

    engine::Data data = {
      .type = engine::DataType::Print,
      .print = print
    };
    static size_t counter = 0;
    if (counter++ % 5000 == 0)
      LOG_WARN("OKX Trx data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.print.toStr());
    pDataWriter_->write(data);
    lastTS_ = print.ts;

    auto rightCurlyBracket = (const char*) std::memchr(qtyEnd + 22 + 13, '}', 32);
    if (rightCurlyBracket[1] == ']')
      break;
  }
}

// 1. If there are no updates to the depth for an extended period,
//   OKX will send a message with 'asks': [], 'bids': [] to inform users that the connection is still active.
//   seqId is the same as the last sent message and prevSeqId equals to seqId.
// 2. The sequence number may be reset due to maintenance, and in this case,
//   users will receive an incremental message with seqId smaller than prevSeqId.
//   However, subsequent messages will follow the regular sequencing rule.
//   Example
//   Snapshot message: prevSeqId = -1, seqId = 10
//   Incremental message 1 (normal update): prevSeqId = 10, seqId = 15
//   Incremental message 2 (no update): prevSeqId = 15, seqId = 15
//   Incremental message 3 (sequence reset): prevSeqId = 15, seqId = 3
//   Incremental message 4 (normal update): prevSeqId = 3, seqId = 5
// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"arg":{"channel":"books-l2-tbt","instId":"BTC-USDC-SWAP"},"action":"snapshot","data":[{"asks":[["91840","44","0","1"],["92685.8","10","0","1"]],"bids":[["91833.3","1","0","1"],["90850","24","0","3"]],"ts":"1732011758700","checksum":1196764996,"seqId":8700804374,"prevSeqId":-1}]}
// {"arg":{"channel":"books-l2-tbt","instId":"BTC-USDC-SWAP"},"action":"update","data":[{"asks":[["91783.9","1475","0","2"],["91871.4","0","0","0"],["92635","1","0","1"]],"bids":[],"ts":"1732015016714","checksum":2031330036,"seqId":8701375057,"prevSeqId":8701375054}]}

// {"arg":{"channel":"books","instId":"BTC-USDT"},"action":"snapshot","data":[{
// "asks":[["8476.98","415","0","13"],["8506.96","100","0","2"]],
// "bids":[["8476.97","256","0","12"],["8446","95","0","3"]],"ts":"1597026383085","checksum":-855196043,"prevSeqId":-1,"seqId":123456}]}

// {"arg":{"channel":"books","instId":"BTC-USDT"},"action":"update","data":[{
// "asks":[["8476.98","415","0","13"],["8506.96","100","0","2"]],
// "bids":[["8476.97","256","0","12"],["8446","95","0","3"]],"ts":"1597026383085","checksum":-855196043,"prevSeqId":123456,"seqId":123457}]}

// {"event":"login","msg":"","code":"0","connId":"8630debe"}
// {"event":"error","msg":"Your IP 23.248.191.116 is not in linking trusted IP addresses.","code":"50110","connId":"478cd006"}
// {"event":"error","msg":"Invalid sign","code":"60007","connId":"bfb8a861"}
// {"event":"subscribe","arg":{"channel":"books-l2-tbt","instId":"BTC-USDT"},"connId":"accb8e21"}
// {"event":"unsubscribe","arg":{"channel":"books-l2-tbt","instId":"BTC-USDT"},"connId":"d0b44253"}
void DataSource::onWsDepthMsg(std::string_view json) {
  const auto payload = json.data();
  if (json.size() > 32 && payload[2] == 'e') {
    switch (payload[10]) {
    case 'l': // login
      LOG_INFO("OKX Depth {}", json);
      reqWsDepthSubscribeBooksL2Tbt();
      return;
    case 's': // subscribe
      LOG_INFO("OKX Depth {}", json);
      return;
    case 'u': // unsubscribe
      LOG_INFO("OKX Depth {}", json);
      onWsDepthUnsubscribe(json);
      return;
    default:
      LOG_ERROR("OKX Depth error {}", json);
      return;
    }
  }

  bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
  if (!isMarketOpen) [[unlikely]] {
    return;
  }

  if (json.size() < 128 || payload[19] != 'b') [[unlikely]] {
    LOG_ERROR("OKX Depth error {}", json);
    return;
  }

  // first process: ts, prevSeqId, seqId
  size_t tsKeyIt = json.rfind(R"(ts":")");
  if (tsKeyIt == std::string::npos) [[unlikely]] {
    LOG_ERROR("OKX Depth ts {}", json);
    return;
  }
  const char* tsVal = payload + tsKeyIt + 5;
  TimeStamp ts = convStr13ToInt64(tsVal) * 1000000LL;

  auto seqIdKey = (const char*) std::memchr(tsVal + 13 + 14, 'I', 32);
  if (seqIdKey == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Depth I {}", json);
    return;
  }
  int64_t seqId = -1;
  auto [seqIdEnd, seqIdEc] = std::from_chars(seqIdKey + 4, seqIdKey + 4 + 16, seqId);
  if (seqIdEc != std::errc()) [[ unlikely]] {
    LOG_ERROR("OKX Depth seqId {}", json);
    return;
  }

  int64_t prevSeqId = -1;
  auto [prevSeqIdEnd, prevSeqIdEc] = std::from_chars(seqIdEnd + 13, seqIdEnd + 13 + 16, prevSeqId);
  if (prevSeqIdEc != std::errc()) [[ unlikely]] {
    LOG_ERROR("OKX Depth prevSeqId {}", json);
    return;
  }

  // then process from beginning
  auto symbolEnd = (const char*) std::memchr(payload + 43, '"', 16); // works for both books-l2-tbt and books channel
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX Depth symbol1 {}", json);
    return;
  }
  auto symbolStartPos = json.rfind('"', symbolEnd - payload - 1);
  if (symbolStartPos == std::string::npos) [[unlikely]] {
    LOG_ERROR("OKX Depth symbol2 {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + symbolStartPos + 1, symbolEnd);
  if (!exchInstrUniv_.existV(exchSymbol)) [[unlikely]] {
    LOG_ERROR("OKX Depth symbol3 {} {}", exchSymbol, json);
    return;
  }
  InstrId instrId = exchInstrUniv_.v2k(exchSymbol);

  // action: snapshot or update
  bool isSnapshot;
  const char* asksKey; 
  if (symbolEnd[13] == 's') {
    isSnapshot = true;
    asksKey = symbolEnd + 13 + 20;
  } else {
    isSnapshot = false;
    asksKey = symbolEnd + 13 + 18;
  }

  if (!isSnapshot) {
    auto lastUpdateId = instrDepthUpdateId_[instrId.id];
    if (lastUpdateId == DefaultDepthUpdateId || seqId == prevSeqId) {
      // received update but snapshot is not ready, or no update
      return;
    } else if (prevSeqId != lastUpdateId) {
      LOG_ERROR("OKX Depth {} lastUpdateId={} prevSeqId={} seqId={} reqWsDepthRequest", exchSymbol, lastUpdateId, prevSeqId, seqId);
      instrDepthUpdateId_[instrId.id] = DefaultDepthUpdateId;
      if (isVIP_)
        reqWsDepthUnsubscribeBooksL2Tbt(exchSymbol);
      else
        reqWsDepthUnsubscribeBooks(exchSymbol);
      return;
    }
  }
  instrDepthUpdateId_[instrId.id] = seqId;

  static size_t counter = 0;
  double price, qty;
  const char* ptr = asksKey + 5; // asks ':'

  if (asksKey[0] == 'a' && ptr[2] != ']') {
    while (ptr[1] != ']') {
      auto [priceEnd, priceEc] = std::from_chars(ptr + 4, ptr + 4 + 16, price);
      if (priceEc != std::errc()) [[ unlikely]] {
        LOG_ERROR("OKX Depth asks {}", json);
        return;
      }

      auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("OKX Depth asks {}", json);
        return;
      }

      ptr = (const char*) std::memchr(qtyEnd + 5, ']', 16);
      if (ptr == nullptr) [[unlikely]] return;
      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::SELL, isSnapshot}
      };
      if (counter++ % 2000000 == 0)
      //if (counter++ % 1000 == 0)
        LOG_WARN("OKX Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
    ptr += 1;
  }

  // bids
  auto bidsKey = ptr + 3;
  ptr += 3 + 5; // ':'

  if (bidsKey[0] == 'b' && ptr[2] != ']') {
    while (ptr[1] != ']') {
      auto [priceEnd, priceEc] = std::from_chars(ptr + 4, ptr + 4 + 16, price);
      if (priceEc != std::errc()) [[ unlikely]] {
        LOG_ERROR("OKX Depth bids {}", json);
        return;
      }

      auto [qtyEnd, qtyEc] = std::from_chars(priceEnd + 3, priceEnd + 3 + 16, qty);
      if (qtyEc != std::errc()) [[unlikely]] {
        LOG_ERROR("OKX Depth bids {}", json);
        return;
      }

      ptr = (char*) std::memchr(qtyEnd + 5, ']', 16);
      if (ptr == nullptr) [[unlikely]] return;
      engine::Data data = {
        .type = engine::DataType::BookDepth,
        .bookDepth = {ts, price, qty, instrId, SideSgn::BUY, isSnapshot}
      };
      if (counter++ % 2000000 == 0)
      //if (counter++ % 1000 == 0)
        LOG_WARN("OKX Depth data c {} Qlag {} detail {}", counter, pDataWriter_->getLagStatus(), data.bookDepth.toStr());
      pDataWriter_->write(data);
    }
  }

  lastTS_ = ts;
}

// 0         1         2         3         4         5         6         7         8         9         1         2         3         4
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"event":"unsubscribe","arg":{"channel":"books-l2-tbt","instId":"BTC-USDT"},"connId":"d0b44253"}
void DataSource::onWsDepthUnsubscribe(std::string_view json) {
  const auto payload = json.data();
  if (json.size() < 75 || payload[41] != 'b' || payload[64] != '"') [[unlikely]] {
    LOG_ERROR("OKX onWsDepthUnsubscribe {}", json);
    return;
  }

  auto symbolEnd = (const char*) std::memchr(payload + 65, '"', 16);
  if (symbolEnd == nullptr) [[unlikely]] {
    LOG_ERROR("OKX onWsDepthUnsubscribe {}", json);
    return;
  }
  auto exchSymbol = std::string(payload + 65, symbolEnd);
  if (isVIP_)
    reqWsDepthSubscribeBooksL2Tbt(exchSymbol);
  else
    reqWsDepthSubscribeBooks(exchSymbol);
}

} // end namesapce OKXFutures

} // end namespace MarketConnection

} // end namespace nblg
