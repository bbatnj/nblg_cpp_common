/*
https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

Workflow:

queryPosition
  -> onRestQueryPos
    -> reqUdsConnect
      -> reqUdsLogin
        -> onUdsLogin
          -> reqUdsSubscribe
            -> onUdsSubscribe
              connected
              -> onUdsMsg

Order Mode（Field:mode)
1=GTC (Good Till Cancel)
2=FOK (Fill or Kill)
3=IOC (Immediate or Cancel)
4=Maker Only (Good Till Crossing)

*/

#include "MarketConnection/BitMartFutures/Gateway.h"
#include "MarketConnection/BitMartFutures/Utils.h"

#include "CryptoLib/Base64.h"
#include "CryptoLib/HmacSha256/HmacSha256.h"

#include <charconv>


namespace nblg {

namespace MarketConnection {

namespace BitMartFutures {

// {"code":1000,"message":"Ok","data":{"symbols":"BTCUSDT","contract_size":"0.001","price_precision":"0.1","vol_precision":"1",
std::unordered_map<std::string, InstrInfo> readExchangeInfo(const std::string& path) {
  std::unordered_map<std::string, InstrInfo> instrInfoMp;
  auto node = getJsonFromFile(path);

  for (const auto& obj : node.at("data").at("symbols")) {
    std::string name = obj.at("symbol");
    double ctVal = std::stod(obj.at("contract_size").get<std::string>());
    double tickSz = std::stod(obj.at("price_precision").get<std::string>());
    double lotSz = std::stod(obj.at("vol_precision").get<std::string>());
    instrInfoMp[name] = {
      .ctVal = ctVal,
      .pxPrecision = static_cast<int>(std::round(std::log10(1 / tickSz))),
      .qtyPrecision = static_cast<int>(std::round(std::log10(1 / lotSz))),
    };
  }

  return instrInfoMp;
}

void updateRequestHeaders(HttpRequest& req, const std::string& timestamp, const std::string& signature) {
  auto& headers = req.headers;
  headers[1].second = timestamp;
  if (req.method == RequestMethod::POST) {
    headers[2].second = signature;
    headers[4].second = std::to_string(req.body.size());
  }
}

Gateway::Gateway(const GatewayCTX& ctx)
  : nblg::MarketConnection::Gateway(ctx),
    lwsClient_("BitMartGW", 4, 64) {

  const auto& vInstrId = ctx.instrUniv.getAllKeys();
  int maxId = -1;
  for (const auto& id : vInstrId) {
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
  posMgr2_.resize(instrInfo_.size());

  apiKey_ = getStrFromFile(ctx.apiKeyPath);
  secretKey_ = getStrFromFile(ctx.secretKeyPath);
  apiMemo_ = ctx.apiMemo;

  initializeLwsRequest();

  prevPing_ = std::chrono::system_clock::now();
}

Gateway::~Gateway() {
  stop();
}


void Gateway::initializeLwsRequest() {
  std::vector<std::pair<std::string, std::string>> headers1 = {
    {"X-BM-KEY:", apiKey_},
    {"X-BM-TIMESTAMP:", ""}
  };
  std::vector<std::pair<std::string, std::string>> headers2 = headers1;
  headers2.insert(headers2.end(), {
    {"X-BM-SIGN:", ""},
    {"Content-Type:", "application/json"},
    {"Content-Length:", ""}
  });

  reqSubmitLeverage_.set(RequestMethod::POST, RestHost, RestPort, RestSubmitLeveragePath, headers2,
    [this](const HttpRequest& req){ this->onRestSubmitLeverage(req.response); }
  );

  reqCancelAll_.set(RequestMethod::POST, RestHost, RestPort, RestCancelAllPath, headers2,
    [this](const HttpRequest& req){ this->onRestCancelAll(req.response); }
  );

  reqQueryPos_.set(RequestMethod::GET, RestHost, RestPort, RestQueryPosPath, headers1,
    [this](const HttpRequest& req){ this->onRestQueryPos(req.response); }
  );

  for (auto& reqItem : reqNewOrderArr_) {
    reqItem.request.set(RequestMethod::POST, RestHost, RestPort, RestNewOrderPath, headers2,
      [this](const HttpRequest& req){ this->onRestNewOrder(req.refId, req.response); }
    );
  }

  for (auto& reqItem : reqCancelOrderArr_) {
    reqItem.request.set(RequestMethod::POST, RestHost, RestPort, RestCancelOrderPath, headers2,
      [this](const HttpRequest& req){ this->onRestCancelOrder(req.refId, req.response); }
    );
  }

  reqWsUds_.set(WsHost, WsPort, UdsBasePath,
    [this]() { this->reqUdsLogin(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json){ this->onUdsMsg(json); }
  );
}

void Gateway::start() {
  if (status_ == ConnectionStatus::Connecting || status_ == ConnectionStatus::Connected) return;

  status_ = ConnectionStatus::Connecting;
  LOG_INFO("Gateway starting lws client");
  lwsClient_.startService(pinIdx_);

  submitLeverage();
}

void Gateway::stop() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Disconnected) return;

  status_ = ConnectionStatus::Disconnecting;
  LOG_INFO("Gateway stoping");

  tradingStatusMgr_.stashStatus();
  lwsClient_.stopService();
  initQryPosDone_.store(false);
  posMgr_.reset();
  posMgr2_.reset();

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

// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-place-order
bool Gateway::newOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("newOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);

  // int side = (order.side == SideSgn::BUY) ? OrderSideBuy : OrderSideSell;
  int side = static_cast<int>(posMgr2_.getOrderSide(order));

  int tif;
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

  auto timestamp = fmt::format("{}", getEpochMs());
  const auto& symbolInfo = instrInfo_.at(order.instrId.toInt());
  auto body = fmt::format(
    R"({{)"
    R"("symbol":"{}",)"
    R"("client_order_id":"{}",)"
    R"("side":{},)"
    R"("type":"limit",)"
    R"("mode":{},)"
    R"("open_type":"cross",)"
    R"("price":"{:.{}f}",)"
    R"("size":{:.{}f})"
    R"(}})",
    exchSymbol, order.handle, side, tif,
    order.px, symbolInfo.pxPrecision,
    order.qty / symbolInfo.ctVal, symbolInfo.qtyPrecision);
  auto msg = fmt::format("{}#{}#{}", timestamp, apiMemo_, body);
  auto signature = sign(msg);

  for (auto& reqItem : reqNewOrderArr_) {
    std::unique_lock<std::mutex> lock(reqItem.lock, std::try_to_lock);
    if (lock.owns_lock() && reqItem.request.refId < 0) {
      auto& request = reqItem.request;
      request.refId = order.handle;
      request.body = body;
      updateRequestHeaders(request, timestamp, signature);
      {
        std::scoped_lock lock(spinlock_);
        auto [it, inserted] = orderMp_.emplace(order.handle, order);
        (it->second).side = static_cast<SideSgn>(side); // revise EC order side, a little hacking here
        // std::memcpy(&((it->second).side), &side, sizeof(int));
        posMgr2_.recordPlace(order.instrId, static_cast<OrderSide>(side), order.qty);
      }
      lwsClient_.requestConnect(request);
      LOG_INFO("newOrder {}", body);
      return true;
    }
  }

  LOG_ERROR("newOrder reqNewOrderArr_ full");
  return false;
}

// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-cancel-order
bool Gateway::cancelOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("cancelOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);

  auto timestamp = fmt::format("{}", getEpochMs());
  auto body = fmt::format(
    R"({{)"
    R"("symbol":"{}",)"
    R"("client_order_id":"{}")"
    R"(}})",
    exchSymbol, order.handle);
  auto msg = fmt::format("{}#{}#{}", timestamp, apiMemo_, body);
  auto signature = sign(msg);

  for (auto& reqItem : reqCancelOrderArr_) {
    std::unique_lock<std::mutex> lock(reqItem.lock, std::try_to_lock);
    if (lock.owns_lock() && reqItem.request.refId < 0) {
      auto& request = reqItem.request;
      request.refId = order.handle;
      request.body = body;
      updateRequestHeaders(request, timestamp, signature);

      lwsClient_.requestConnect(request);
      LOG_INFO("cancelOrder {}", body);

      //orderReqMp_[requestId_] = order;
      return true;
    }
  }

  LOG_ERROR("cancelOrder reqCancelOrderArr_ full");
  return false;
}

// https://developer-pro.bitmart.com/en/futuresv2/#submit-leverage-signed
void Gateway::submitLeverage() {
  LOG_INFO("submitLeverage");

  toSymbolVec_ = exchInstrUniv_.getAllValues();
  submitLeverageImpl();
}

void Gateway::submitLeverageImpl() {
  if (toSymbolVec_.empty()) {
    cancelAll();
    return;
  }

  const auto& exchSymbol = toSymbolVec_.back();
  auto body = fmt::format(R"({{"symbol":"{}","leverage":"{}","open_type":"cross"}})", exchSymbol, leverage_);
  auto timestamp = fmt::format("{}", getEpochMs());
  auto query = fmt::format("{}#{}#{}", timestamp, apiMemo_, body);
  auto signature = sign(query);
  reqSubmitLeverage_.body = body;
  updateRequestHeaders(reqSubmitLeverage_, timestamp, signature);
  LOG_INFO("submitLeverageImpl {}", query);

  lwsClient_.requestConnect(reqSubmitLeverage_);
}

// https://developer-pro.bitmart.com/en/futuresv2/#cancel-all-orders-signed
void Gateway::cancelAll() {
  LOG_INFO("cancelAll");

  toSymbolVec_ = exchInstrUniv_.getAllValues();
  cancelAllImpl();
}

void Gateway::cancelAllImpl() {
  if (toSymbolVec_.empty()) { // all symbols have been cancelled successfully
    queryPosition();
    return;
  }

  const auto& exchSymbol = toSymbolVec_.back();
  auto timestamp = fmt::format("{}", getEpochMs());
  auto body = fmt::format(
    R"({{"symbol":"{}"}})",
    exchSymbol);
  auto query = fmt::format("{}#{}#{}", timestamp, apiMemo_, body);
  auto signature = sign(query);
  reqCancelAll_.body = body;
  updateRequestHeaders(reqCancelAll_, timestamp, signature);
  LOG_INFO("cancelAllImpl {}", query);

  lwsClient_.requestConnect(reqCancelAll_);

  // https://developer-pro.bitmart.com/en/futuresv2/#rate-limit
  // /contract/private/cancel-orders
  // 2 times/2 sec
  // std::this_thread::sleep_for(std::chrono::seconds(2));
}

// https://developer-pro.bitmart.com/en/futuresv2/#get-current-position-keyed
void Gateway::queryPosition() {
  LOG_INFO("reqApiQueryPos");

  auto timestamp = fmt::format("{}", getEpochMs());
  updateRequestHeaders(reqQueryPos_, timestamp, "");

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
    reqUdsPing();
  }
}

void Gateway::reqUdsConnect() {
  LOG_INFO("reqUdsConnect {}:{}{}", reqWsUds_.host, reqWsUds_.port, reqWsUds_.path);

  lwsClient_.requestConnect(reqWsUds_);
}

// https://developer-pro.bitmart.com/en/futuresv2/#private-login
void Gateway::reqUdsLogin() {
  if (reqWsUds_.wsi == nullptr) {
    LOG_ERROR("reqUdsLogin wsi nullptr");
    return;
  }

  auto timestamp = fmt::format("{}", getEpochMs());
  auto query = fmt::format("{}#{}#bitmart.WebSocket", timestamp, apiMemo_);
  auto signature = sign(query);
  auto msg = fmt::format(
    R"({{"action":"access","args":["{}","{}","{}","web"]}})",
    apiKey_, timestamp, signature);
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
  //LOG_INFO("reqUdsPing");
  lwsClient_.requestData(reqWsUds_.wsi, R"({"action":"ping"})");
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"code":1000,"message":"Ok","data":{"order_id":3000040967061908,"price":"95700.1"},"trace":"c31097f73be24946ae4d014633ac8889.101.17328615618247536"}
// {"trace":"c31097f73be24946ae4d014633ac8889.70.17328484738627830","code":30019,"data":{},"message":"You do not have the permissions to perform this operation. Please contact customer service or BD for assistance."}
// {"code":40012,"message":"Leverage info not synchronized, please place your order later or refresh the interface.","trace":"d73d949bbd8645f6a40c8fc7f5ae6738.72.17364082297612692"}
// {"code":40020,"message":"Your position  volume is not enough!","trace":"4cd11f83c71e4ed3b9b844790f07241e.71.17364880738381672"}
void Gateway::onRestNewOrder(int64_t refId, const std::string& json) {
  if (json.size() > 64 && json[8] == '1' && json[9] == '0' && json[10] == '0' && json[11] == '0') {
    LOG_INFO("onApiMsg onRestNewOrder {}", json);
  } else {
    LOG_ERROR("onApiMsg onRestNewOrder order {} {}", refId, json);

    std::unordered_map<nblg::OrderHandle, nblg::Order>::iterator it;
    {
      std::scoped_lock lock(spinlock_);
      it = orderMp_.find(refId);
      if (it == orderMp_.end()) [[unlikely]] {
        LOG_ERROR("onApiMsg onRestNewOrder unexpected orderId {} {}", refId, json);
        return;
      }
      const auto& order = it->second;
      posMgr2_.recordRejected(order.instrId, static_cast<OrderSide>(order.side), order.qty);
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
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// If code value is 1000, it means the order cancellation is successfully submitted, cancellation results will be pushed by websocket service.
// {"code":1000,"trace":"0cc6f4c4-8b8c-4253-8e90-8d3195aa109c","message":"Ok","data":{}}
// {"code":25600,"msg":"Forward exception"}
// {"code":40035,"message":"Order Not Exist","trace":"d73d949bbd8645f6a40c8fc7f5ae6738.99.17364955279931008"}
void Gateway::onRestCancelOrder(int64_t refId, const std::string& json) {
  const auto payload = json.c_str();
  if (!(json.size() > 64 && payload[8] == '1' && payload[9] == '0' && payload[10] == '0' && payload[11] == '0')) {
    LOG_ERROR("onApiMsg onRestCancelOrder order {} cancel rejected {}", refId, json);
    return;
  }

  LOG_INFO("onApiMsg onRestCancelOrder {}", json);
}

// {"code":1000,"message":"Ok","data":{"symbol":"ETHUSDT","leverage":"5","open_type":"cross","max_value":"100"},"trace":"13f7fda9-9543-4e11-a0ba-cbe117989988"}
void Gateway::onRestSubmitLeverage(const std::string& json) {
  if (!(json.size() > 64 && json[8] == '1' && json[9] == '0' && json[10] == '0' && json[11] == '0')) {
    LOG_ERROR("onRestSubmitLeverage error {}", json);
    return;
  }

  LOG_INFO("onRestSubmitLeverage {}", json);
  toSymbolVec_.pop_back();
  submitLeverageImpl();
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

  toSymbolVec_.pop_back();
  cancelAllImpl();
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
      auto symbol = json.substr(pos + 9, symbolEnd - pos - 9);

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
      SideSgn side = (json[pos + 15] == '1') ? SideSgn::BUY : SideSgn::SELL;
      OrderSide side2 = (json[pos + 15] == '1') ? OrderSide::BuyOpenLong : OrderSide::SellOpenShort;
      pos += 16;

      if (exchInstrUniv_.existV(symbol)) {
        const auto& instr = exchInstrUniv_.v2k(symbol);
        const auto& symbolInfo = instrInfo_.at(instr.toInt());
        double nblgPos = amount * symbolInfo.ctVal;
        auto updatedPos = posMgr_.update(instr, side, nblgPos);
        {
          std::scoped_lock lock(spinlock_);
          posMgr2_.recordTrade(instr, side2, nblgPos);
        }
      } else {
        LOG_ERROR("onRestQueryPos unexpected symbol: {}\n", symbol);
      }
    } // while
  }

  for (const auto& [instr, qty] : posMgr_.get()) {
    if (qty == 0) continue;
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(instr, qty, Pos::Source::Query)
    };
    pDataWriter_->write(data);
    LOG_INFO("Gateway init pos query {}:{}", exchInstrUniv_.k2v(instr), qty);
  }

  LOG_INFO("initQryPosDone_=true");
  initQryPosDone_.store(true);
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

// 1. If success field of return data is true, it indicates success
// 2. If the login fails, the link will be automatically disconnected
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
  // state
  int state;
  pos = json.find("state", (coidEnd - payload) + 100);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onUdsMsg state {}", json);
    return;
  }
  auto [stateEnd, stateEc]  = std::from_chars(payload + pos + 7, payload + pos + 7 + 8, state);
  if (stateEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onUdsMsg state int {}", json);
    return;
  }

  LOG_INFO("onUdsMsg {}", json);
  double fillQty = 0.0;
  double fillPx = 0.0;

  if (action == 1) {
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

  OrderUpdate ou;
  int side_int = 0;
  bool posChange = false;
  bool cancelled = false;
  switch (action) {
  case 1:
    // can also use (size - deal_size) to get partially_filled or filled
    // but here we use state as a shortcut
    ou.status = state == 4? OrderUpdate::Status::Filled : OrderUpdate::Status::PartiallyFilled;
    posChange = true;
    break;
  case 2:
    ou.status = OrderUpdate::Status::New;
    break;
  case 3:
    ou.status = OrderUpdate::Status::Cancelled;
    // can not distinguish reject from cancel, yet !!
    cancelled = true;
    break;
  default:
    LOG_ERROR("onUdsMsg unexpected order status {}", json);
    return;
  }

  {
    std::scoped_lock lock(spinlock_);
    auto it = orderMp_.find(orderId);
    if (it == orderMp_.end()) [[unlikely]] {
      LOG_ERROR("onUdsMsg unexpected orderId {} {}", orderId, json);
      return;
    }
    const auto& order = it->second;
    ou.engineId = order.engineId;
    ou.id = order.instrId;
    ou.lastFilledQty = fillQty * instrInfo_[ou.id.toInt()].ctVal;

    // posMgr operation under protection of lock
    if (posChange) {
      side_int = static_cast<int>(order.side);
      posMgr2_.recordTrade(order.instrId, static_cast<OrderSide>(order.side), ou.lastFilledQty);
    }
    if (cancelled) {
      posMgr2_.recordCancelled(order.instrId, static_cast<OrderSide>(order.side), order.qty);
    }
  }

  ou.handle = orderId;
  ou.lastFilledPx = fillPx;
  // ou.filledQty = ou.lastFilledQty; // backward compatibility
  // ou.filledAP = ou.lastFilledPx;   // backward compatibility

  if (posChange) { // write Position
    SideSgn side = side_int > 2? SideSgn::SELL : SideSgn::BUY;
    auto updatedPos = posMgr_.update(ou.id, side, ou.lastFilledQty);
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(ou.id, updatedPos, Pos::Source::Order)
    };
    pDataWriter_->write(data);
  }

  engine::Data data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pDataWriter_->write(data);
}

std::string Gateway::sign(const std::string& msg) const {
  char signature[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(
    secretKey_.c_str(), secretKey_.size(),
    msg.c_str(), msg.size(),
    signature);

  return std::string(signature);
}

} // end namesapce BitMartFutures

} // end namespace MarketConnection

} // end namespace nblg
