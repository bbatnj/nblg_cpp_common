// https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

#include "CryptoLib/HmacSha256/HmacSha256.h"
#include "MarketConnection/TestFutures/Gateway.h"
#include "MarketConnection/TestFutures/Utils.h"

#include <charconv>

namespace nblg {

namespace MarketConnection {

namespace TestFutures {

Gateway::Gateway(const GatewayCTX& ctx)
  : nblg::MarketConnection::Gateway(ctx),
    lwsClient_("TestGW", 4, 64) {

  const auto& vInstrId = ctx.instrUniv.getAllKeys();
  int maxId = -1;
  for (const auto& id : vInstrId) {
    maxId = std::max(maxId, id.toInt());
  }
  instrInfo_.resize(maxId + 1);

  // init exchInstrUniv_, fill instrInfo_
  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Gateway init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
    int pxPrecision = 1;
    int qtyPrecision = 1;
    instrInfo_[instrId.toInt()] = {
      .pxPrecision = pxPrecision,
      .qtyPrecision = qtyPrecision,
    };
    LOG_INFO("set {} precision px/qty {}/{}", exchSym, pxPrecision, qtyPrecision);
  }

  initializeLwsRequest();

  prevPing_ = std::chrono::system_clock::now();
}

Gateway::~Gateway() {
  stop();
}

void Gateway::initializeLwsRequest() {
  reqCancelAll_.set(RequestMethod::DELETE, RestHost, RestPort, "", {},
    [this](const HttpRequest& req){ this->onRestCancelAll(req.response); }
  );

  reqQueryPos_.set(RequestMethod::GET, RestHost, RestPort, "", {},
    [this](const HttpRequest& req){ this->onRestQueryPos(req.response); }
  );

  reqWsApi_.set(ApiHost, WsPort, ApiBasePath,
    [this](){ this->reqApiSessionLogon(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json){ this->onApiMsg(json); }
  );

  reqWsUds_.set(UdsHost, WsPort, "",
    [this](){ this->onUdsConnected(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json){ this->onUdsMsg(json); }
  );
}

void Gateway::start() {
  if (status_ == ConnectionStatus::Connecting || status_ == ConnectionStatus::Connected) return;

  status_ = ConnectionStatus::Connecting;
  LOG_INFO("Gateway starting lws client");
  lwsClient_.startService(pinIdx_);

  //cancelAll();
  reqUdsConnect();
}

void Gateway::stop() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Disconnected) return;

  status_ = ConnectionStatus::Disconnecting;
  LOG_INFO("Gateway stoping");

  tradingStatusMgr_.stashStatus();
  lwsClient_.stopService();
  initQryPosDone_.store(false);
  posMgr_.reset();

  status_ = ConnectionStatus::Disconnected;
  LOG_WARN("Gateway stoped");
}

// to properly process unfinished orders
// some may be finished, but we miss the feedback (rej, filled)
// some may still sit on the limit book
// anyway, we cancelAll and start as fresh
// should notify EC fresh starting?
void Gateway::restart() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Connecting) return;

  LOG_INFO("Gateway restarting");
  stop();
  start();
}

void Gateway::reqApiConnect() {
  LOG_INFO("Gateway reqApiConnect {}:{}{}", reqWsApi_.host, reqWsApi_.port, reqWsApi_.path);
  lwsClient_.requestConnect(reqWsApi_);
}

void Gateway::reqApiSessionLogon() {
  if (reqWsApi_.wsi == nullptr) {
    LOG_ERROR("reqApiSessionLogon wsi nullptr");
    return;
  }

  auto timestamp = getEpochMs();
  auto query = fmt::format("apiKey={}&timestamp={}", apiKey_, timestamp);
  // fmt::print("reqApiSessionLogon query='{}'\n", query);
  // v1 Ed25519OpenSSL: can use if not version conflict
  // auto signature = signEd25519OpenSSL(query, privateKey_); // 64 bytes
  // v2 Ed25519Cmd
  // auto signature = signEd25519Cmd(query, privateKeyPath_);
  // v3 Ed25519
  auto signature = "SIGNATURE";
  auto msg = fmt::format(
    R"({{"id":"{}","method":"session.logon","params":{{"apiKey":"{}","timestamp":{},"signature":"{}"}}}})",
    ++requestId_, apiKey_, timestamp, signature);
  LOG_INFO("reqApiSessionLogon {}", msg);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
}

void Gateway::reqApiUdsStart() {
  if (reqWsApi_.wsi == nullptr) {
    LOG_ERROR("reqApiUdsStart wsi nullptr");
    return;
  }

  auto msg = fmt::format(
    R"({{"id":"{}","method":"userDataStream.start","params":{{"apiKey":"{}"}}}})",
    ++requestId_, apiKey_);
  LOG_INFO("reqApiUdsStart {}", msg);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
}

void Gateway::reqApiUdsPing() {
  auto msg = fmt::format(
    R"({{"id":"{}","method":"userDataStream.ping","params":{{"listenKey":"{}","apiKey":"{}"}}}})",
    ++requestId_, listenKey_, apiKey_);
  LOG_INFO("Test reqApiUdsPing");
  lwsClient_.requestData(reqWsApi_.wsi, msg);
}

void Gateway::reqUdsConnect() {
  reqWsUds_.path = fmt::format("{}/{}", UdsBasePath, listenKey_);
  LOG_INFO("Gateway reqUdsConnect {}:{}{}", reqWsUds_.host, reqWsUds_.port, reqWsUds_.path);
  lwsClient_.requestConnect(reqWsUds_);
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// new order response
// {"id":"12304","status":400,"error":{"code":-5022,"msg":"Due to the order could not be executed as maker, the Post Only order will be rejected. The order will not be recorded in the order history"}}
// {"id":"6","status":400,"error":{"code":-4164,"msg":"Order's notional must be no smaller than 100 (unless you choose reduce only)."}}
// {"id":"12304","status":200,"result":{"orderId":423163300204,"symbol":"BTCUSDT","status":"NEW","clientOrderId":"1123","price":"61000.00","avgPrice":"0.00","origQty":"0.002","executedQty":"0.000","cumQty":"0.000","cumQuote":"0.00000","timeInForce":"GTX","type":"LIMIT","reduceOnly":false,"closePosition":false,"side":"SELL","positionSide":"BOTH","stopPrice":"0.00","workingType":"CONTRACT_PRICE","priceProtect":false,"origType":"LIMIT","priceMatch":"NONE","selfTradePreventionMode":"NONE","goodTillDate":0,"updateTime":1726631373480}}
// {"id":"3026","status":400,"error":{"code":-2019,"msg":"Margin is insufficient."}}
// {"id":"103604","status":400,"error":{"code":-4014,"msg":"Price not increased by tick size."}}
// cancel order response
// {"id":"12306","status":400,"error":{"code":-2011,"msg":"Unknown order sent."}}
// {"id":"12305","status":200,"result":{"orderId":423163300204,"symbol":"BTCUSDT","status":"CANCELED","clientOrderId":"1123","price":"61000.00","avgPrice":"0.00","origQty":"0.002","executedQty":"0.000","cumQty":"0.000","cumQuote":"0.00000","timeInForce":"GTX","type":"LIMIT","reduceOnly":false,"closePosition":false,"side":"SELL","positionSide":"BOTH","stopPrice":"0.00","workingType":"CONTRACT_PRICE","priceProtect":false,"origType":"LIMIT","priceMatch":"NONE","selfTradePreventionMode":"NONE","goodTillDate":0,"updateTime":1726631383485}}
// session logon response
// {"id":"c174a2b1","status":200,"result":{"apiKey":"","authorizedSince":1649729878532,"connectedSince":1649729873021,"returnRateLimits":false,"serverTime":1649729878630}}
// {"id":"c174a2b1","status":400,"error":{"code":-2028,"msg":"HMAC-SHA-256 API key is not supported."}}
// uds start response, uds ping response
// {"id":"c174a2b1","status":200,"result":{"listenKey":"xs0mRXdAKlIPDRFrlPcw0qI41Eh3ixNntmymGyhrhgqo7L6FuLaWArTD7RLP1234"}}
void Gateway::onApiMsg(std::string_view json) {
  if (json.size() < 35) [[unlikely]] {
    LOG_ERROR("onApiMsg < 35: {}", json);
    return;
  }

  LOG_INFO("onApiMsg {}", json);

  auto firstS = (const char*) std::memchr(json.data() + 11, 's', 16);
  if (firstS == nullptr) [[unlikely]] {
    LOG_ERROR("onApiMsg no status: {}", json);
    return;
  }

  int stat = 0;
  auto [statEnd, statEc] = std::from_chars(firstS + 8, firstS + 8 + 8, stat);
  if (statEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onApiMsg statEnd {}", json);
  }

  // ,"result":{"apiKey"
  // ,"result":{"listenKey"
  // ,"result":{"orderId"
  if (stat == 200) {
    switch (statEnd[12]) {
    case 'a':
      onApiSessionLogon(json);
      return;
    case 'l':
      onApiUdsStart(json, statEnd + 24);
      return;
    case 'o':
      // treat successful new/cancel order response at UDS msg
      return;
    default:
      LOG_ERROR("onApiMsg unexpected status=200: {}", json);
      return;
    }
  } else if (stat == 400) {
    onApiError(json, statEnd + 17);
    return;
  } else {
    LOG_ERROR("onApiMsg unexpected status={}: {}", stat, json);
  }
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// {"id":"c174a2b1","status":200,"result":{"apiKey":"","authorizedSince":1649729878532,"connectedSince":1649729873021,"returnRateLimits":false,"serverTime":1649729878630}}
void Gateway::onApiSessionLogon(std::string_view json) {
  LOG_INFO("onApiSessionLogon");
  reqApiUdsStart();
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// uds start response, uds ping response
// {"id":"c174a2b1","status":200,"result":{"listenKey":"xs0mRXdAKlIPDRFrlPcw0qI41Eh3ixNntmymGyhrhgqo7L6FuLaWArTD7RLP1234"}}
void Gateway::onApiUdsStart(std::string_view json, const char* listenKeyBegin) {
  if (status_ == ConnectionStatus::Connected) [[likely]] {
    // uds ping resp
    return;
  }

  auto listenKeyEnd = (const char*) std::memchr(listenKeyBegin, '"', 70);
  if (listenKeyEnd == nullptr) {
    LOG_ERROR("onApiUdsStart no listenKeyEnd: {}", json);
    return;
  }
  listenKey_ = std::string(listenKeyBegin, listenKeyEnd);
  LOG_INFO("onApiUdsStart listenKey={} size={}", listenKey_, listenKey_.size());

  queryPosition();
}

void Gateway::onApiError(std::string_view json, const char* codeBegin) {
  int code = 0;
  auto [codeEnd, codeEc] = std::from_chars(codeBegin, codeBegin + 8, code);

  switch (code)
  {
  case -5022:
    // Due to the order could not be executed as maker, the Post Only order will be rejected.
    // The order will not be recorded in the order history.
  case -4164:
    // Order's notional must be no smaller than 100 (unless you choose reduce only).
  case -4014:
    // Price not increased by tick size.
  case -2019: {
    // Margin is insufficient.
    std::size_t reqId;
    const auto payload = json.data();
    auto [reqIdEnd, reqIdEc] = std::from_chars(payload + 7, payload + 7 + 12, reqId);
    rejectByReqId(reqId);
    break;
  }
  case -2011:
    // there are 3 possibilities
    //   1. cancel invalid orderId
    //      send cancel before receiving reject. totally fine.
    //   2. cancel arrives before new, from exchange's perspective
    //      although TCP ensures sequence order, exchange is a complex distributed system
    //      we have witnessed many times receiving API rej then UDS new ack and API new ack, when send new and cancel in < 1ms
    //      EC has to resend cancel.
    //   3. order filled, too late to cancel
    //      well, fine
    // conclusion: no need to cancel again on this layer,
    //             or moving resend cancel logic into this layer to OrderMgr
    LOG_ERROR("onApiError cancel rejected: {}", json);
    break;
  default:
    LOG_ERROR("onApiError unexpected status=400 code={}: {}", code, json);
    break;
  }
}

void Gateway::onUdsConnected() {
  tradingStatusMgr_.stashPopStatus();
  status_ = ConnectionStatus::Connected;
  fmt::print("Gateway connected\n");
  LOG_INFO("Gateway connected");
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"e":"ORDER_TRADE_UPDATE","T":1726716858024,"E":1726716858024,"o":{"s":"BTCUSDT","c":"1123","S":"SELL","o":"LIMIT","f":"GTX","q":"0.002","p":"62900","ap":"0","sp":"0","x":"NEW","X":"NEW","i":423920738567,"l":"0","z":"0","L":"0","n":"0","N":"USDT","T":1726716858024,"t":0,"b":"0","a":"125.80000","m":false,"R":false,"wt":"CONTRACT_PRICE","ot":"LIMIT","ps":"BOTH","cp":false,"rp":"0","pP":false,"si":0,"ss":0,"V":"NONE","pm":"NONE","gtd":0}}
// {"e":"ORDER_TRADE_UPDATE","T":1726717049082,"E":1726717049082,"o":{"s":"BTCUSDT","c":"1123","S":"SELL","o":"LIMIT","f":"GTX","q":"0.002","p":"62900","ap":"0","sp":"0","x":"CANCELED","X":"CANCELED","i":423922333140,"l":"0","z":"0","L":"0","n":"0","N":"USDT","T":1726717049082,"t":0,"b":"0","a":"0","m":false,"R":false,"wt":"CONTRACT_PRICE","ot":"LIMIT","ps":"BOTH","cp":false,"rp":"0","pP":false,"si":0,"ss":0,"V":"NONE","pm":"NONE","gtd":0}}
// {"e":"TRADE_LITE","E":1727076287491,"T":1727076287491,"s":"BTCUSDT","q":"0.002","p":"63420.00","m":true,"c":"12306","S":"SELL","L":"63420.00","l":"0.002","t":5408121474,"i":426655177222}
// {"e":"ORDER_TRADE_UPDATE","T":1727078322141,"E":1727078322141,"o":{"s":"BTCUSDT","c":"12309","S":"BUY","o":"LIMIT","f":"GTX","q":"0.002","p":"63520","ap":"63520","sp":"0","x":"TRADE","X":"FILLED","i":426671398567,"l":"0.002","z":"0.002","L":"63520","n":"0.00003869","N":"BNB","T":1727078322141,"t":5408160911,"b":"0","a":"0","m":true,"R":false,"wt":"CONTRACT_PRICE","ot":"LIMIT","ps":"BOTH","cp":false,"rp":"-0.11000000","pP":false,"si":0,"ss":0,"V":"NONE","pm":"NONE","gtd":0}}
// {"e":"ORDER_TRADE_UPDATE","T":1733366938749,"E":1733366938750,"o":{"s":"BTCUSDT","c":"53201","S":"BUY","o":"LIMIT","f":"GTX","q":"0.004","p":"101533.60","ap":"101533.60000","sp":"0","x":"TRADE","X":"FILLED","i":502953022169,"l":"0.004","z":"0.004","L":"101533.60","n":"0.08122688","N":"USDT","T":1733366938749,"t":5678885254,"b":"0","a":"0","m":true,"R":false,"wt":"CONTRACT_PRICE","ot":"LIMIT","ps":"BOTH","cp":false,"rp":"-11.74757647","pP":false,"si":0,"ss":0,"V":"NONE","pm":"NONE","gtd":0}}
void Gateway::onUdsMsg(std::string_view json) {
  LOG_INFO("onUdsMsg {}", json);

  // e
  const auto payload = json.data();
  auto eventStart = payload + 6;
  switch (*eventStart) {
  case 'A': // ACCOUNT_UPDATE, ACCOUNT_CONFIG_UPDATE
    return;
  case 'M': // MARGIN_CALL
    return;
  case 'O': // ORDER_TRADE_UPDATE
    break;
  case 'T': // TRADE_LITE
    return;
  default:
    LOG_ERROR("onUdsMsg unexpected event {}", json);
    return;
  }

  // c
  auto coidKey = (const char*) std::memchr(payload + 72, 'c', 16);
  if (coidKey == nullptr) [[unlikely]] {
    LOG_ERROR("onUdsMsg c {}", json);
    return;
  }
  OrderHandle orderId;
  auto [coidEnd, coidEc] = std::from_chars(coidKey + 4, coidKey + 16, orderId);
  if (coidEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onUdsMsg orderId {}", json);
    return;
  }
  auto it = orderMp_.find(orderId);
  if (it == orderMp_.end()) [[unlikely]] {
    LOG_ERROR("onUdsMsg unexpected orderId {} {}", orderId, json);
    return;
  }
  const auto& order = it->second;
  OrderUpdate ou;
  ou.engineId = order.engineId;
  ou.id = order.instrId;
  ou.handle = orderId;

  // X
  auto pos = json.find(R"(X":")", coidEnd - payload + 64);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onUdsMsg X {}", json);
    return;
  }

  bool posChange = false;
  auto orderStatusVal = payload + pos + 4;
  switch (orderStatusVal[0]) {
  case 'C': // CANCELED
    ou.status = OrderUpdate::Status::Cancelled;
    break;
  case 'E': // EXPIRED, normally we don't encounter
    ou.status = OrderUpdate::Status::Cancelled;
    LOG_ERROR("onUdsMsg unexpected order status Expired {}", json);
    return;
  case 'F': // FILLED
    ou.status = OrderUpdate::Status::Filled;
    posChange = true;
    break;
  case 'N': // NEW
    ou.status = OrderUpdate::Status::New;
    break;
  case 'P': // PARTIALLY_FILLED
    ou.status = OrderUpdate::Status::PartiallyFilled;
    posChange = true;
    break;
  default:
    LOG_ERROR("onUdsMsg unexpected order status {}", json);
    return;
  }

  if (posChange) {
    // l
    auto fillQtyKey = (const char*) std::memchr(orderStatusVal + 4, 'l', 32);
    if (fillQtyKey == nullptr) [[unlikely]] {
      LOG_ERROR("onUdsMsg l {}", json);
      return;
    }
    auto [fillQtyEnd, fillQtyEc] = std::from_chars(fillQtyKey + 4, fillQtyKey + 4 + 16, ou.lastFilledQty);
    if (fillQtyEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onUdsMsg l {}", json);
      return;
    }

    // L
    auto fillPxKey = (const char*) std::memchr(fillQtyEnd + 8, 'L', 32);
    if (fillPxKey == nullptr) [[unlikely]] {
      LOG_ERROR("onUdsMsg L {}", json);
      return;
    }
    auto [fillPxEnd, fillPxEc] = std::from_chars(fillPxKey + 4, fillPxKey + 4 + 16, ou.lastFilledPx);
    if (fillPxEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onUdsMsg L {}", json);
      return;
    }

    // write Position
    auto updatedPos = posMgr_.update(ou.id, order.side, ou.lastFilledQty);
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(ou.id, updatedPos, Pos::Source::Order)
    };
    pDataWriter_->write(data);
  }

  // backward compatibility
  // ou.filledAP = ou.lastFilledPx;
  // ou.filledQty = ou.lastFilledQty;

  engine::Data data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pDataWriter_->write(data);
}

// https://developers.binance.com/docs/derivatives/usds-margined-futures/trade/websocket-api
bool Gateway::newOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("newOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);
  std::string_view side = (order.side == SideSgn::BUY) ? OrderSideBuy : OrderSideSell;
  std::string_view tif;
  switch (order.tif) {
  case nblg::Order::TimeInForce::INVALID:
    LOG_ERROR("newOrder ignore handle={} tif=INVALID", order.handle);
    return false;
  case nblg::Order::TimeInForce::IOC:
    tif = OrderTimeInForceIOC;
    break;
  case nblg::Order::TimeInForce::GTX:
    tif = OrderTimeInForceGTX;
    break;
  }
  auto timestamp = getEpochMs();

  auto& symbolInfo = instrInfo_[order.instrId.toInt()];
  auto msg = fmt::format(
    R"({{"id":"{}","method":"order.place","params":{{)"
    R"("newClientOrderId":"{}",)"
    R"("price":"{:.{}f}",)"
    R"("quantity":{:.{}f},)"
    R"("side":"{}",)"
    R"("symbol":"{}",)"
    R"("timeInForce":"{}",)"
    R"("timestamp":{},)"
    R"("type":"LIMIT")"
    R"(}}}})",
    ++requestId_, order.handle, order.px, symbolInfo.pxPrecision, order.qty, symbolInfo.qtyPrecision,
    side, exchSymbol, tif, timestamp);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("newOrder {}", msg);

  orderReqMp_[requestId_] = order;
  orderMp_[order.handle] = order;

  return true;
}

// https://developers.binance.com/docs/derivatives/usds-margined-futures/trade/websocket-api/Cancel-Order
bool Gateway::cancelOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("cancelOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);
  auto timestamp = getEpochMs();

  auto msg = fmt::format(
    R"({{"id":"{}","method":"order.cancel","params":{{)"
    R"("origClientOrderId":"{}",)"
    R"("symbol":"{}",)"
    R"("timestamp":{})"
    R"(}}}})",
    ++requestId_, order.handle, exchSymbol, timestamp);
  // orderReqMp_[requestId_] = order; // no need in cancel ??
  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("cancelOrder {}", msg);

  return true;
}

void Gateway::cancelAll() {
  LOG_INFO("cancelAll");
  toSymbolVec_ = exchInstrUniv_.getAllValues();
  cancelAllImpl();
}

// https://developers.binance.com/docs/derivatives/usds-margined-futures/trade/rest-api/Cancel-All-Open-Orders
void Gateway::cancelAllImpl() {
  if (toSymbolVec_.empty()) { // all symbols have been cancelled successfully
    reqApiConnect();
    return;
  }

  const auto& exchSymbol = toSymbolVec_.back();
  auto timestamp = getEpochMs();
  auto query = fmt::format("symbol={}&timestamp={}", exchSymbol, timestamp);

  char signature[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(
    hmacSecretKey_.c_str(), hmacSecretKey_.size(),
    query.c_str(), query.size(),
    signature);
  reqCancelAll_.path = fmt::format("{}?{}&signature={}", RestCancelAllPath, query, signature);
  LOG_INFO("cancelAllImpl {}", reqCancelAll_.path);

  lwsClient_.requestConnect(reqCancelAll_);
}

// https://developers.binance.com/docs/derivatives/usds-margined-futures/trade/rest-api/Position-Information-V3
void Gateway::queryPosition() {
  auto timestamp = getEpochMs();
  auto query = fmt::format("timestamp={}", timestamp);

  char signature[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(
    hmacSecretKey_.c_str(), hmacSecretKey_.size(),
    query.c_str(), query.size(),
    signature);
  reqQueryPos_.path = fmt::format("{}?{}&signature={}", RestQueryPosPath, query, signature);
  LOG_INFO("queryPosition {}", reqQueryPos_.path);
  lwsClient_.requestConnect(reqQueryPos_);
}

void Gateway::onIdle() {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] {
    if (status_ == ConnectionStatus::RemoteClosed) {
      restart();
    }
    return;
  }

  auto now = std::chrono::system_clock::now();
  auto dur = std::chrono::duration_cast<std::chrono::seconds>(now - prevPing_).count();
  if (dur > UdsPingIntervalSeconds) {
    prevPing_ = now;
    //reqApiUdsPing();
  }
}

// {"code":200,"msg":"The operation of cancel all open order is done."}
void Gateway::onRestCancelAll(const std::string& json) {
  const auto payload = json.c_str();
  if (payload[2] != 'c') [[unlikely]] {
    LOG_ERROR("unexpected cancelAll resp: {}", json);
    return;
  }

  if (payload[8] == '2') {
    LOG_INFO("cancelAll resp: {}", json);
    toSymbolVec_.pop_back();
    cancelAllImpl(); // recursively
  } else {
    LOG_ERROR("cancelAll error resp: {}", json);
  }
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// []
// [{"symbol":"ADAUSDT","positionSide":"BOTH","positionAmt":"30","entryPrice":"0.385","breakEvenPrice":"0.385077","markPrice":"0.41047590","unRealizedProfit":"0.76427700","liquidationPrice":"0","isolatedMargin":"0","notional":"12.31427700","marginAsset":"USDT","isolatedWallet":"0","initialMargin":"0.61571385","maintMargin":"0.08004280","positionInitialMargin":"0.61571385","openOrderInitialMargin":"0","adl":2,"bidNotional":"0","askNotional":"0","updateTime":1720736417660}]
void Gateway::onRestQueryPos(const std::string& json) {
  auto size = json.size();

  if (size == 2 && json[1] == ']') {
    LOG_INFO("Gateway init pos query POS = 0.");
  } else if (size < 128) {
    LOG_ERROR("onRestQueryPos unexpected {}", json);
    return;
  } else {
    auto braceBegin = json.c_str() + 1;
    while (braceBegin != nullptr) {
      if (braceBegin[2] != 's') {
        LOG_ERROR("onRestQueryPos s {}", json);
        return;
      }
      auto symbolStart = braceBegin + 2 + 9;
      auto symbolEnd = (const char*) std::memchr(symbolStart, '"', 10);
      auto symbol = std::string(symbolStart, symbolEnd - symbolStart);
      if (symbolEnd[3] != 'p' || symbolEnd[3 + 15] != 'B' || symbolEnd[3 + 15 + 7] != 'p') {  // positionSide=Both,positionAmt
        LOG_ERROR("onRestQueryPos positionSide/Both/positionAmt {}", json);
        return;
      }

      double posamt;
      auto posamtVal = symbolEnd + 39;
      auto [posamtEnd, posamtEc] = std::from_chars(posamtVal, posamtVal + 16, posamt);
      if (posamtEc != std::errc()) [[unlikely]] {
        LOG_ERROR("onRestQueryPos posamtEnd {}", json);
        return;
      }

      if (exchInstrUniv_.existV(symbol)) {
        const auto& instr = exchInstrUniv_.v2k(symbol);
        auto updatedPos = posMgr_.update(instr, posamt > 0? SideSgn::BUY : SideSgn::SELL, std::abs(posamt));
        engine::Data data = {
          .type = engine::DataType::Pos,
          .pos = Pos::make(instr, updatedPos, Pos::Source::Query)
        };
        pDataWriter_->write(data);
        // fmt::print("Gateway init pos query {}:{}\n", symbol, posamt);
        LOG_INFO("Gateway init pos query {}:{}", symbol, posamt);
      }

      // next braceBegin
      braceBegin = (const char*) std::memchr(posamtEnd, '{', 640);
    } // while
  }

  LOG_INFO("Init pos query done.");
  initQryPosDone_.store(true);

  reqUdsConnect();
}

void Gateway::rejectByReqId(std::size_t requestId) {
  auto it = orderReqMp_.find(requestId);
  if (it == orderReqMp_.end()) {
    LOG_ERROR("onApiMsg unexpected requestId: {}", requestId);
    return;
  }
  const auto& order = it->second;
  OrderUpdate ou;
  ou.id = order.instrId;
  ou.status = OrderUpdate::Status::Rejected;
  ou.handle = order.handle;
  ou.engineId = order.engineId;

  engine::Data data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pDataWriter_->write(data);
}

} // end namesapce TestFutures

} // end namespace MarketConnection

} // end namespace nblg
