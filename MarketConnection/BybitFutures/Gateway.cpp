/*
 GET sign: timestamp+api_key+recv_window+queryString
POST sign: timestamp+api_key+recv_window+raw_request_body

Pong message example of private channels
{
  "req_id": "test",
  "op": "pong",
  "args": [
    "1675418560633"
  ],
  "conn_id": "cfcb4ocsvfriu23r3er0-1b"
}
*/

#include "MarketConnection/BybitFutures/Gateway.h"
#include "MarketConnection/BybitFutures/Utils.h"

#include "CryptoLib/Base64.h"
#include "CryptoLib/HmacSha256/HmacSha256.h"

#include <charconv>


namespace nblg {

namespace MarketConnection {

namespace BybitFutures {

std::unordered_map<std::string, InstrInfo> readExchangeInfo(const std::string& path) {
  std::unordered_map<std::string, InstrInfo> instrInfoMp;
  auto node = getJsonFromFile(path);

  for (const auto& obj : node.at("data").at("symbols")) {
    std::string name = obj.at("symbol");
    double tickSz = std::stod(obj.at("price_precision").get<std::string>());
    double lotSz = std::stod(obj.at("vol_precision").get<std::string>());
    double ctVal = std::stod(obj.at("ctVal").get<std::string>());
    instrInfoMp[name] = {
      .pxPrecision = static_cast<int>(std::round(std::log10(1 / tickSz))),
      .ctVal = std::stod(obj.at("contract_size").get<std::string>()),
      .qtyPrecision = static_cast<int>(std::round(std::log10(1 / lotSz))),
      .qtySz = ctVal * lotSz,
    };
  }

  return instrInfoMp;
}

void updateRequestHeaders(HttpRequest& req, const std::string& timestamp, const std::string& signature) {
  auto& headers = req.headers;
  headers[2].second = timestamp;
  headers[3].second = signature;
  if (req.method == RequestMethod::POST) {
    headers[5].second = std::to_string(req.body.size());
  }
}

Gateway::Gateway(const GatewayCTX& ctx)
  : nblg::MarketConnection::Gateway(ctx),
    lwsClient_("BybitGW", 4, 64) {
  int maxId = -1;
  for (const auto& id : ctx.instrUniv.getAllKeys()) {
    maxId = std::max(maxId, id.toInt());
  }
  instrInfo_.resize(maxId + 1);
  auto instrPrecMp = readExchangeInfo(ctx.exchInfoPath);

  // init exchInstrUniv_, fill instrInfo_
  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Gateway init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
    auto it = instrPrecMp.find(exchSym);
    if (it == instrPrecMp.end()) {
      throw std::runtime_error("Failed to find px/qty precision for " + exchSym);
    } else {
      instrInfo_[instrId.toInt()] = it->second;
      LOG_DEBUG("set {} precision px/qty {}/{}", exchSym, it->second.pxPrecision, it->second.qtyPrecision);
    }
  }

  apiKey_ = getStrFromFile(ctx.apiKeyPath);
  secretKey_ = getStrFromFile(ctx.secretKeyPath);

  initializeLwsRequest();

  prevPing_ = std::chrono::system_clock::now();
}

Gateway::~Gateway() {
  stop();
}


void Gateway::initializeLwsRequest() {
  std::vector<std::pair<std::string, std::string>> headers1 = {
    {"X-BAPI-API-KEY:", apiKey_},
    {"X-BAPI-RECV-WINDOW:", std::to_string(RestRecvWindow)},
    {"X-BAPI-TIMESTAMP:", ""}
  };
  std::vector<std::pair<std::string, std::string>> headers2 = headers1;
  headers2.insert(headers2.end(), {
    {"X-BAPI-SIGN:", ""},
    {"Content-Type:", "application/json"},
    {"Content-Length:", ""}
  });

  //reqNewOrder_.set(RequestMethod::POST, RestHost, RestPort, RestNewOrderPath, headers2,
  //  [this](const HttpRequest& req){ this->onRestNewOrder(req.refId, req.response); }
  //);
  //
  //reqCancelOrder_.set(RequestMethod::POST, RestHost, RestPort, RestCancelOrderPath, headers2,
  //  [this](const HttpRequest& req){ this->onRestCancelOrder(req.refId, req.response); }
  //);

  reqCancelAll_.set(RequestMethod::POST, RestHost, RestPort, RestCancelAllPath, headers2,
    [this](const HttpRequest& req){ this->onRestCancelAll(req.response); }
  );

  reqQueryPos_.set(RequestMethod::GET, RestHost, RestPort, RestQueryPosPath, headers1,
    [this](const HttpRequest& req){ this->onRestQueryPos(req.response); }
  );

  reqWsApi_.set(WsHost, WsPort, WsApiPath,
    [this]() { this->reqApiLogin(); },
    [this](){ this->restart(); },
    [this](std::string_view json){ this->onApiMsg(json); }
  );
  reqWsUds_.set(WsHost, WsPort, WsUdsPath,
    [this]() { this->reqUdsLogin(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json){ this->onUdsMsg(json); }
  );
}

void Gateway::start() {
  if (status_ == ConnectionStatus::Connecting || status_ == ConnectionStatus::Connected) return;

  LOG_INFO("Gateway starting");
  lwsClient_.startService(pinIdx_);

  cancelAll();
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
  LOG_WARN("Gateway stopped");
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

// https://bybit-exchange.github.io/docs/v5/websocket/trade/guideline
// https://bybit-exchange.github.io/docs/v5/order/create-order#request-parameters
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

//{
//    "reqId": "test-005",
//    "header": {
//        "X-BAPI-TIMESTAMP": "1711001595207"
//    },
//    "op": "order.create",
//    "args": [
//        {
//          "category": "linear",
//          "orderLinkId": "1",
//          "symbol": "BTCUSDT",
//          "side": "Buy",
//          "orderType": "Limit",
//          "qty": "0.2",
//          "price": "2800",
//          "timeInForce": "PostOnly"
//        }
//    ]
//}
  auto timestamp = fmt::format("{}", getEpochMs());
  auto& symbolInfo = instrInfo_[order.instrId.toInt()];
  auto msg = fmt::format(
    R"({{)"
    R"("header:{{"X-BAPI-TIMESTAMP":"{}"}},)"
    R"("op":"order.create",)"
    R"("args":[{{)"
      R"("category":"linear",)"
      R"("symbol":"{}",)"
      R"("orderLinkId":"{}",)"
      R"("side":"{}",)"
      R"("qty":"{:.{}f}",)"
      R"("price":"{:.{}f}",)"
      R"("timeInForce":"{}")"
      R"(}}])"
    R"(}})",
    getEpochMs(), exchSymbol, order.handle, side,
    order.qty / symbolInfo.ctVal,
    order.px, symbolInfo.pxPrecision,
    symbolInfo.qtyPrecision,
    tif);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("newOrder {}", msg);

  // need exch accepted qty to judge FILL or PARTIAL_FILL
  auto orderCopy = order;
  orderCopy.qty = std::round(order.qty / symbolInfo.qtySz) * symbolInfo.qtySz;
  //orderReqMp_[requestId_] = orderCopy;
  orderMp_[order.handle] = orderCopy;

  return true;
}

// https://bybit-exchange.github.io/docs/v5/websocket/trade/guideline
bool Gateway::cancelOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("cancelOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);

  auto msg = fmt::format(
    R"({{)"
    R"("header:{{"X-BAPI-TIMESTAMP":"{}"}},)"
    R"("op":"order.cancel",)"
    R"("args":[{{)"
      R"("category":"linear",)"
      R"("symbol":"{}",)"
      R"("orderLinkId":"{}",)"
      R"(}}])"
    R"(}})",
    getEpochMs(), exchSymbol, order.handle);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("cancelOrder {}", msg);

  //orderReqMp_[requestId_] = order;

  return true;
}

// https://bybit-exchange.github.io/docs/v5/order/cancel-all
void Gateway::cancelAll() {
  auto timestamp = fmt::format("{}", getEpochMs());
  auto body = R"({"category":"linear"})";
  auto msg = fmt::format("{}{}{}{}", timestamp, apiKey_, RestRecvWindow, body);
  auto signature = sign(msg);
  reqCancelAll_.body = body;
  updateRequestHeaders(reqCancelAll_, timestamp, signature);
  LOG_INFO("cancelAll {}", body);

  lwsClient_.requestConnect(reqCancelAll_);
}

// https://bybit-exchange.github.io/docs/v5/position
void Gateway::queryPosition() {
  auto timestamp = fmt::format("{}", getEpochMs());
  auto query = R"(category=inverse)";
  auto msg = fmt::format("{}{}{}{}", timestamp, apiKey_, RestRecvWindow, query);
  auto signature = sign(msg);
  updateRequestHeaders(reqQueryPos_, timestamp, signature);
  LOG_INFO("queryPosition {}", query);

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
  if (dur > PingIntervalSeconds) {
    prevPing_ = now;
    reqApiPing();
    reqUdsPing();
  }
}

void Gateway::reqApiConnect() {
  LOG_INFO("reqApiConnect {}:{}{}", reqWsApi_.host, reqWsApi_.port, reqWsApi_.path);

  lwsClient_.requestConnect(reqWsApi_);
}

void Gateway::reqApiLogin() {
  if (reqWsApi_.wsi == nullptr) {
    LOG_ERROR("reqApiLogin wsi nullptr");
    return;
  }

  auto msg = genLoginMsg();
  LOG_INFO("reqApiLogin {}", msg);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
}

void Gateway::reqApiPing() {
  lwsClient_.requestData(reqWsApi_.wsi, R"({"op":"ping"})");
}


void Gateway::reqUdsConnect() {
  LOG_INFO("reqUdsConnect {}:{}{}", reqWsUds_.host, reqWsUds_.port, reqWsUds_.path);

  lwsClient_.requestConnect(reqWsUds_);
}

void Gateway::reqUdsLogin() {
  if (reqWsUds_.wsi == nullptr) {
    LOG_ERROR("reqUdsLogin wsi nullptr");
    return;
  }

  auto msg = genLoginMsg();
  LOG_INFO("reqUdsLogin {}", msg);
  lwsClient_.requestData(reqWsUds_.wsi, msg);
}

// https://developer-pro.bitmart.com/en/futuresv2/#private-order-channel
void Gateway::reqUdsSubscribe() {
  std::string msg = R"({"action":"subscribe","args":["futures/order"]})";
  LOG_INFO("reqUdsSubscribe {}", msg);

  lwsClient_.requestData(reqWsUds_.wsi, msg);
}

void Gateway::reqUdsPing() {
  lwsClient_.requestData(reqWsUds_.wsi, R"({"op":"ping"})");
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"code":1000,"message":"Ok","data":[],"trace":"c31097f73be24946ae4d014633ac8889.101.17327791754759412"}
// {"code":1000,"message":"Ok","data":[{"symbol":"BTCUSDT",...,"current_amount":"899",...,"position_type":2}],"trace":"ae96cae5-1f09-4ea5-971e-4474a6724bc8"}
void Gateway::onRestQueryPos(const std::string& json) {
  LOG_INFO("onRestQueryPos {}", json);

  const auto payload = json.c_str();
  if (!(json.size() > 35 && payload[8] == '1' && payload[9] == '0' && payload[10] == '0' && payload[11] == '0')) {
    LOG_ERROR("onRestQueryPos error {}", json);
    return;
  }

  if (payload[36] != ']') {
    std::size_t pos = 0;
    while (true) {
      pos = json.find("symbol", pos + 1);
      if (pos == std::string::npos) {
        break;
      }
      auto symbolEnd = json.find('"', pos + 12);
      if (symbolEnd == std::string::npos) {
        LOG_ERROR("onRestQueryPos symbolEnd {}", json);
        return;
      }
      auto symbol = std::string(pos + 9, symbolEnd);

      pos = json.find("current_amount", symbolEnd + 8);
      if (pos == std::string::npos) {
        LOG_ERROR("onRestQueryPos current_amount {}", json);
        return;
      }
      double amount = 0.0;
      auto [amountEnd, amountEc]  = std::from_chars(payload + pos + 17, payload + pos + 17 + 16, amount);
      if (amountEc != std::errc()) [[unlikely]] {
        LOG_ERROR("onRestQueryPos amountEnd {}", json);
        return;
      }

      // 1 = long, 2 = short
      pos = json.find("position_type", amountEnd - payload + 3);
      if (pos == std::string::npos) {
        LOG_ERROR("onRestQueryPos position_type {}", json);
        return;
      }
      SideSgn side = (json[pos + 15] == 1) ? SideSgn::BUY : SideSgn::SELL;
      pos += 16;

      if (exchInstrUniv_.existV(symbol)) {
        const auto& instr = exchInstrUniv_.v2k(symbol);
        const auto& symbolInfo = instrInfo_.at(instr.toInt());
        double nblgPos = amount * symbolInfo.ctVal;
        auto updatedPos = posMgr_.update(instr, side, nblgPos);
        engine::Data data = {
          .type = engine::DataType::Pos,
          .pos = Pos::make(instr, updatedPos, Pos::Source::Query)
        };
        pDataWriter_->write(data);
        LOG_INFO("Gateway init pos query {}:{}", symbol, amount * static_cast<int>(side));
      }
    } // while
  }

  LOG_INFO("initQryPosDone_=true");
  initQryPosDone_.store(true);
  reqApiConnect();
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"code":1000,"message":"Ok","data":{"order_id":3000040967061908,"price":"95700.1"},"trace":"c31097f73be24946ae4d014633ac8889.101.17328615618247536"}
// Reject {"trace":"c31097f73be24946ae4d014633ac8889.70.17328484738627830","code":30019,"data":{},"message":"You do not have the permissions to perform this operation. Please contact customer service or BD for assistance."}
void Gateway::onRestNewOrder(int64_t refId, const std::string& json) {
  if (!(json.size() > 64 && json[8] == '1' && json[9] == '0' && json[10] == '0' && json[11] == '0')) {
    LOG_ERROR("onRestNewOrder order {} {}", refId, json);

    auto it = orderMp_.find(refId);
    if (it == orderMp_.end()) [[unlikely]] {
      LOG_ERROR("onRestNewOrder unexpected orderId {} {}", refId, json);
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
    LOG_INFO("onRestNewOrder {}", data.orderUpdate.toStr());
    return;
  }

  LOG_INFO("onRestNewOrder {}", json);
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// If code value is 1000, it means the order cancellation is successfully submitted, cancellation results will be pushed by websocket service.
// {"code":1000,"trace":"0cc6f4c4-8b8c-4253-8e90-8d3195aa109c","message":"Ok","data":{}}
// Reject {"code":25600,"msg":"Forward exception"}
void Gateway::onRestCancelOrder(int64_t refId, const std::string& json) {
  const auto payload = json.c_str();
  if (!(json.size() > 64 && payload[8] == '1' && payload[9] == '0' && payload[10] == '0' && payload[11] == '0')) {
    LOG_ERROR("onRestCancelOrder order {} cancel rejected {}", refId, json);
    return;
  }

  LOG_INFO("onRestCancelOrder {}", json);
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// If code value is 1000, it means the order cancellation is successfully submitted, cancellation results will be pushed by websocket service.
// {"trace":"de9974b44ab745d2be015b757ffe1533.66.17327750936736521","code":30000,"data":{},"message":"Not found"}
// {"trace":"de9974b44ab745d2be015b757ffe1533.94.17327770235182668","code":30007,"data":{},"message":"Header X-BM-TIMESTAMP range. Within a minute"}
// {"code":25600,"msg":"Forward exception"}
// {"code":1000,"message":"Ok","data":{},"trace":"de9974b44ab745d2be015b757ffe1533.89.17327780968921500"}
void Gateway::onRestCancelAll(const std::string& json) {
  LOG_INFO("onRestCancelAll {}", json);

  if (!(json.size() > 64 && json[8] == '1' && json[9] == '0' && json[10] == '0' && json[11] == '0')) {
    LOG_ERROR("onRestCancelAll error: {}", json);
    return;
  }

  // TODO

  queryPosition();
}

// subscribe response
void Gateway::onApiMsg(std::string_view json) {
  if (json.size() < 32) [[unlikely]] {
    LOG_ERROR("onApiMsg unexpected {}", json);
    return;
  }
}

void Gateway::onApiLogin(std::string_view json) {
  LOG_INFO("onApiLogin {}", json);

  if (json[29] != 't') [[unlikely]] {
    LOG_ERROR("onApiLogin error {}", json);
    return;
  }

  LOG_INFO("onApiLogin successful: {}", json);
  reqUdsConnect();
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"action":"access","success":false,"error":"access failed: openapi auth: 54032b3af631d5bfa0133599ffb241cb292a71b6 invalid dev: nblg"}
// {"action":"access","success":true}
void Gateway::onUdsLogin(std::string_view json) {
  LOG_INFO("onUdsLogin {}", json);

  if (json[29] != 't') [[unlikely]] {
    LOG_ERROR("onUdsLogin error {}", json);
    return;
  }

  LOG_INFO("onUdsLogin successful: {}", json);
  reqUdsSubscribe();
}

void Gateway::onUdsSubscribe(std::string_view json) {
  LOG_INFO("onUdsSubscribe {}", json);

  tradingStatusMgr_.stashPopStatus();
  status_ = ConnectionStatus::Connected;
  LOG_INFO("Gateway connected");
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"action":"access","success":true}
// {"action":"subscribe","group":"futures/order","success":true,"request":{"action":"subscribe","args":["futures/order"]}}
// {"group":"System","data":"pong+3ebc607e-1676-4213-8b05-b4f355f76c44"}
// {"data":[{"action":2,"order":{"symbol":"BTCUSDT","order_id":"3000040967063972","client_order_id":"1002","side":1,"type":"limit","leverage":"1","open_type":"cross","deal_avg_price":"0","deal_size":"0","price":"95701.2","size":"1","state":2,"create_time":1732863419416,"update_time":1732863419416,"plan_order_id":0,"last_trade":null,"trigger_price":"","trigger_price_type":0,"execution_price":"","activation_price":"","activation_price_type":0,"callback_rate":""}}],"group":"futures/order"}
// {"data":[{"action":3,"order":{"symbol":"BTCUSDT","order_id":"3000040967063972","client_order_id":"1002","side":1,"type":"limit","leverage":"1","open_type":"cross","deal_avg_price":"0","deal_size":"0","price":"95701.2","size":"1","state":4,"create_time":1732863419416,"update_time":1732863419425,"plan_order_id":0,"last_trade":null,"trigger_price":"","trigger_price_type":0,"execution_price":"","activation_price":"","activation_price_type":0,"callback_rate":""}}],"group":"futures/order"}
void Gateway::onUdsMsg(std::string_view json) {
  if (json.size() < 32) [[unlikely]] {
    LOG_ERROR("onUdsMsg unexpected {}", json);
    return;
  }

  switch (json[15]) {
  case 'c': // subscribe
    onUdsSubscribe(json);
    return;
  case 'm': // System
    return;
  case 'o': // action
    break;
  case 's': // access
    onUdsLogin(json);
    return;
  default:
    LOG_ERROR("onUdsMsg unexpected {}", json);
    return;
  }

  // action
  // 1 = match deal
  // 2 = submit order
  // 3 = cancel order
  // 4 = liquidate cancel order
  // 5 = adl cancel order
  // 6 = part liquidate
  // 7 = bankruptcy order
  // 8 = passive adl match deal
  // 9 = active adl match deal
  const auto payload = json.data();
  int action;
  auto [actionEnd, actionEc]  = std::from_chars(payload + 19, payload + 19 + 4, action);
  if (actionEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onUdsMsg action {}", json);
    return;
  }

  // client_order_id
  auto pos = json.find("client_order_id", actionEnd - payload);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onUdsMsg client_order_id {}", json);
    return;
  }
  OrderHandle orderId;
  auto [coidEnd, coidEc]  = std::from_chars(payload + pos + 18, payload + pos + 18 + 8, orderId);
  if (coidEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onUdsMsg coid {}", json);
    return;
  }

  LOG_INFO("onUdsMsg orderId={} action={}", orderId, action);
  double fillQty = 0.0;
  double fillPx = 0.0;

  if (action != 2 && action != 3) {
    // fillQty
    pos = json.find("fillQty", coidEnd - payload + 128);
    if (pos == std::string::npos) [[unlikely]] {
      LOG_ERROR("onUdsMsg fillQty {}", json);
      return;
    }
    auto [qtyEnd, qtyEc]  = std::from_chars(payload + pos + 10, payload + pos + 10 + 16, fillQty);
    if (qtyEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onUdsMsg qty {}", json);
      return;
    }

    // fillPrice
    if (qtyEnd[7] != 'P') [[unlikely]] {
      LOG_ERROR("onUdsMsg px {}", json);
      return;
    }
    auto [pxEnd, pxEc]  = std::from_chars(qtyEnd + 15, qtyEnd + 15 + 16, fillPx);
    if (pxEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onUdsMsg px {}", json);
      return;
    }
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

  bool posChange = false;
  switch (action) {
  case 1:
    ou.status = OrderUpdate::Status::Filled;
    posChange = true;
    break;
  case 2:
    ou.status = OrderUpdate::Status::New;
    break;
  case 3:
    ou.status = OrderUpdate::Status::Cancelled;
    break;
  case 4:
    ou.status = OrderUpdate::Status::Cancelled;
    break;
  case 6:
    ou.status = OrderUpdate::Status::PartiallyFilled;
    posChange = true;
    break;
  default:
    LOG_ERROR("onUdsMsg unexpected order status {}", json);
    return;
  }

  ou.lastFilledQty = fillQty * instrInfo_[ou.id.toInt()].ctVal;
  ou.lastFilledPx = fillPx;
  // ou.filledQty = ou.lastFilledQty; // backward compatibility
  // ou.filledAP = ou.lastFilledPx;   // backward compatibility

  if (posChange) {
    // write Position
    auto updatedPos = posMgr_.update(ou.id, order.side, ou.lastFilledQty);
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(ou.id, updatedPos, Pos::Source::Order)
    };
    pDataWriter_->write(data);
    LOG_INFO("onUdsMsg {}", data.pos.toStr());
  }

  engine::Data data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pDataWriter_->write(data);
  LOG_INFO("onUdsMsg {}", data.orderUpdate.toStr());
}

// https://bybit-exchange.github.io/docs/v5/guide
// https://bybit-exchange.github.io/docs/v5/ws/connect#authentication
std::string Gateway::genLoginMsg() const {
  auto expires = getEpochMs() + RestRecvWindow;
  auto msg = fmt::format("GET/realtime{}", expires);
  auto signature = sign(msg);

  return fmt::format(
    R"({{"op":"auth","args":["{}",{},"{}"]}})",
    apiKey_, expires, signature);
} 

std::string Gateway::sign(const std::string& msg) const {
  char signature[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(
    secretKey_.c_str(), secretKey_.size(),
    msg.c_str(), msg.size(),
    signature);

  return std::string(signature);
}

} // end namesapce BybitFutures

} // end namespace MarketConnection

} // end namespace nblg
