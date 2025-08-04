/*
https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

Workflow:

reqApiConnect
  -> reqApiLogin
    -> onApiLogin
      -> onApiMsg 
      -> queryPosition
        -> onRestQueryPos
          -> reqUdsConnect
            -> reqUdsLogin
              -> onUdsLogin
                -> reqUdsSubscribe
                  -> onUdsSubscribe
                    connected
                    -> onUdsMsg

for the typical scenarios
1. new order reject
  1.1. format issue, like "Order quantity must be a multiple of the lot size"
    tackled in `onApiMsg` with code 1
    mark as "Rejected"
  1.2. timing issue, like "cannot be executed as maker", with cancelSource = 31.
    the ApiMsg would return code 0, and the UdsMsg would first return state = live
    then comes another UdsMsg (2ms later), which indicate that order been canceled
    we would mark and transmit "New" first, then transmit "Rejected"
2. new order, confirmed
  we receive both ApiMsg and UdsMsg
  we use ApiMsg to build bijection relationship with cliendOrderId and exchOrderId
  and transmit state = live ("New") with UdsMsg
    TODO: for efficiency we may need to process the first coming msg, but we need
    to make sure Strategy is OK with redundant New confirm, or we discard the
    later msg by keeping internal record
3. cancel order, confirmed
  we receive both ApiMsg and UdsMsg
  we only use UdsMsg to confirm order has been canceled successfully
    for the same reason as 2
4. cancel order, rejected
  too late to cancel is almost the same with to cancel an invalid order
  tackled in ApiMsg
  we don't transmit anything
5. fill
  we receive both order channel and fill channel through UdsMsg
  the latter is faster, but with only exchOrderId
  we only tackle fill channel
*/

#include "MarketConnection/OKXFutures/Gateway.h"
#include "MarketConnection/OKXFutures/Utils.h"

#include <charconv>


namespace nblg {

namespace MarketConnection {

namespace OKXFutures {

// currently we only read InstrInfo
std::unordered_map<std::string, InstrInfo> readExchangeInfo(const std::string& path) {
  std::unordered_map<std::string, InstrInfo> instrInfoMp;
  auto node = getJsonFromFile(path);

  for (const auto& obj : node.at("data")) {
    std::string name = obj.at("instId");
    double tickSz = std::stod(obj.at("tickSz").get<std::string>());
    double lotSz = std::stod(obj.at("lotSz").get<std::string>());
    double ctVal = std::stod(obj.at("ctVal").get<std::string>());
    instrInfoMp[name] = {
      .pxPrecision = static_cast<int>(std::round(std::log10(1 / tickSz))),
      .ctVal = ctVal,
      .qtyPrecision = static_cast<int>(std::round(std::log10(1 / lotSz))),
      .qtySz = ctVal * lotSz,
    };
  }

  return instrInfoMp;
}

// 2020-12-08T09:08:57.715Z
std::string getTimestampIso() {
  auto tp = std::chrono::system_clock::now();
  std::time_t tt = std::chrono::system_clock::to_time_t(tp);
  std::tm tm = *std::gmtime(&tt);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()) % 1000;

  std::ostringstream oss;
  oss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S")
      << '.' << std::setw(3) << std::setfill('0') << ms.count() << 'Z';
  return oss.str();
}

void updateRequestHeaders(HttpRequest& req, const std::string& tsIso, const std::string& signature) {
  auto& headers = req.headers;
  headers[2].second = tsIso;
  headers[3].second = signature;
  if (req.method == RequestMethod::POST) {
    headers[5].second = std::to_string(req.body.size());
  }
}

Gateway::Gateway(const GatewayCTX& ctx)
  : nblg::MarketConnection::Gateway(ctx),
    lwsClient_("OKXGW", 4, 64) {

  const auto& vInstrId = ctx.instrUniv.getAllKeys();
  int maxId = -1;
  for (const auto& id : vInstrId) {
    maxId = std::max(maxId, id.toInt());
  }
  instrInfo_.resize(maxId + 1);
  auto instrInfoMp = readExchangeInfo(ctx.exchInfoPath);

  // init exchInstrUniv_, fill instrInfo_
  for (const auto& [instrId, snSym] : ctx.instrUniv.getAllByKey()) {
    auto exchSym = snSymbolToExch(snSym);
    exchInstrUniv_.add(instrId, exchSym);
    LOG_INFO("Gateway init exchInstrUniv {}={}={}", instrId.id, snSym, exchSym);
    auto it = instrInfoMp.find(exchSym);
    if (it == instrInfoMp.end()) {
      throw std::runtime_error("Failed to find px/qty precision for " + exchSym);
    } else {
      instrInfo_[instrId.toInt()] = it->second;
      LOG_INFO("set {} precision px/qty {}/{}", exchSym, it->second.pxPrecision, it->second.qtyPrecision);
    }
  }

  apiKey_ = getStrFromFile(ctx.apiKeyPath);
  passphrase_ = getStrFromFile(ctx.passphrasePath);
  secretKey_ = getStrFromFile(ctx.secretKeyPath);
  isVIP_ = ctx.isVIP;

  initializeLwsRequest();

  prevPing_ = std::chrono::system_clock::now();
}

Gateway::~Gateway() {
  stop();
}

void Gateway::initializeLwsRequest() {
  std::vector<std::pair<std::string, std::string>> headers1 = {
    {"OK-ACCESS-KEY:", apiKey_},
    {"OK-ACCESS-PASSPHRASE:", passphrase_},
    {"OK-ACCESS-TIMESTAMP:", ""},
    {"OK-ACCESS-SIGN:", ""}
  };
  std::vector<std::pair<std::string, std::string>> headers2 = headers1;
  headers2.insert(headers2.end(), {
    {"Content-Type:", "application/json"},
    {"Content-Length:", ""}
  });

  reqSetLeverage_.set(RequestMethod::POST, RestHost, RestPort, RestSetLeveragePath, headers2,
    [this](const HttpRequest& req){ this->onRestSetLeverage(req.response); }
  );

  reqCancelAll_.set(RequestMethod::POST, RestHost, RestPort, RestCancelAllPath, headers2,
    [this](const HttpRequest& req){ this->onRestCancelAll(req.response); }
  );

  reqQueryPos_.set(RequestMethod::GET, RestHost, RestPort, RestQueryPosPath, headers1,
    [this](const HttpRequest& req){ this->onRestQueryPos(req.response); }
  );

  reqWsApi_.set(WsHost, WsPort, ApiBasePath,
    [this](){ this->reqApiLogin(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json) { this->onApiMsg(json); }
  );

  reqWsUds_.set(WsHost, WsPort, UdsBasePath,
    [this](){ this->reqUdsLogin(); },
    [this](){ this->setRemoteClosed(); },
    [this](std::string_view json) { this->onUdsMsg(json); }
  );
}

void Gateway::start() {
  if (status_ == ConnectionStatus::Connecting || status_ == ConnectionStatus::Connected) return;

  status_ = ConnectionStatus::Connecting;
  fmt::print("Gateway starting lws client\n");
  LOG_INFO("Gateway starting lws client");
  lwsClient_.startService(pinIdx_);

  setLeverage();
}

void Gateway::stop() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Disconnected) return;

  status_ = ConnectionStatus::Disconnecting;
  fmt::print("Gateway stoping\n");
  LOG_INFO("Gateway stoping");

  reqConnected_.store(false);
  cancelAllTs_.store(std::numeric_limits<long long>::max());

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
// TODO: we could implement a full-fledged OrderMgr to query about dubious order status
void Gateway::restart() {
  if (status_ == ConnectionStatus::Disconnecting || status_ == ConnectionStatus::Connecting) return;

  fmt::print("Gateway restarting\n");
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

  auto& symbolInfo = instrInfo_[order.instrId.toInt()];
  auto msg = fmt::format(
    R"({{"id":"{}","op":"order","args":[{{)"
    R"("clOrdId":"{}",)"
    R"("px":"{:.{}f}",)"
    R"("sz":"{:.{}f}",)"
    R"("side":"{}",)"
    R"("instId":"{}",)"
    R"("ordType":"{}",)"
    R"("tdMode":"cross")"
    R"(}}]}})",
    ++requestId_, order.handle, order.px, symbolInfo.pxPrecision,
    order.qty / symbolInfo.ctVal, symbolInfo.qtyPrecision,
    side, exchSymbol, tif);

  // need exch accepted qty to judge FILL or PARTIAL_FILL
  auto orderCopy = order;
  orderCopy.qty = std::round(order.qty / symbolInfo.qtySz) * symbolInfo.qtySz;
  {
    std::scoped_lock lock(spinlock_);
    orderReqMp_[requestId_] = orderCopy;
    orderMp_[order.handle] = orderCopy;
  }

  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("newOrder {}", msg);
  return true;
}

// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-cancel-order
bool Gateway::cancelOrder(const nblg::Order& order) {
  if (status_ != ConnectionStatus::Connected) [[unlikely]] return false;

  if (!exchInstrUniv_.existK(order.instrId)) [[unlikely]] {
    LOG_ERROR("cancelOrder unknown instrId={}", order.instrId.id);
    return false;
  }
  const auto& exchSymbol = exchInstrUniv_.k2v(order.instrId);

  auto msg = fmt::format(
    R"({{"id":"{}","op":"cancel-order","args":[{{)"
    R"("clOrdId":"{}",)"
    R"("instId":"{}")"
    R"(}}]}})",
    ++requestId_, order.handle, exchSymbol);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
  LOG_INFO("cancelOrder {}", msg);

  {
    std::scoped_lock lock(spinlock_);
    orderReqMp_[requestId_] = order;
  }

  return true;
}

void Gateway::setLeverage() {
  LOG_INFO("setLeverage leverage={}", leverage_);
  toSymbolVec_ = exchInstrUniv_.getAllValues();
  setLeverageImpl();
}

void Gateway::setLeverageImpl() {
  if (toSymbolVec_.empty()) {
    cancelAll();
    return;
  }

  const auto& exchSymbol = toSymbolVec_.back();
  reqSetLeverage_.body = fmt::format(R"({{"instId":"{}","lever":"{}","mgnMode":"cross"}})", exchSymbol, leverage_);

  auto tsIso = getTimestampIso();
  auto query = fmt::format("{}POST{}{}", tsIso, RestSetLeveragePath, reqSetLeverage_.body);
  auto signature = sign(secretKey_, query);
  updateRequestHeaders(reqSetLeverage_, tsIso, signature);

  LOG_INFO("setLeverageImpl {}", query);
  lwsClient_.requestConnect(reqSetLeverage_);
}

void Gateway::cancelAll() {
  cancelAllTs_.store(std::numeric_limits<long long>::max()); // reset

  auto tsIso = getTimestampIso();
  auto query = fmt::format("{}POST{}{}", tsIso, RestCancelAllPath, RestCancelAllBody);
  auto signature = sign(secretKey_, query);
  reqCancelAll_.body = RestCancelAllBody;
  updateRequestHeaders(reqCancelAll_, tsIso, signature);
  LOG_INFO("cancelAll {}", query);

  lwsClient_.requestConnect(reqCancelAll_);
}

// https://www.okx.com/docs-v5/en/#overview-rest-authentication
// https://www.okx.com/docs-v5/en/#trading-account-rest-api-get-balance
// All private REST requests must contain the following headers:
// OK-ACCESS-KEY The API Key as a String.
// OK-ACCESS-SIGN The Base64-encoded signature (see Signing Messages subsection for details).
//   sign=CryptoJS.enc.Base64.stringify(CryptoJS.HmacSHA256(timestamp + 'GET' + '/api/v5/account/balance?ccy=BTC', SecretKey))
// OK-ACCESS-TIMESTAMP The UTC timestamp of your request .e.g : 2020-12-08T09:08:57.715Z
// OK-ACCESS-PASSPHRASE The passphrase you specified when creating the APIKey.
// Request bodies should have content type application/json and be in valid JSON format.
void Gateway::queryPosition() {
  auto tsIso = getTimestampIso();
  auto query = fmt::format("{}GET{}", tsIso, RestQueryPosPath);
  auto signature = sign(secretKey_, query);
  updateRequestHeaders(reqQueryPos_, tsIso, signature);
  LOG_INFO("queryPosition query {}, signature {}", query, signature);

  initQryPosId_ = requestId_;
  lwsClient_.requestConnect(reqQueryPos_);
}

void Gateway::onIdle() {
  if (status_ == ConnectionStatus::RemoteClosed) [[unlikely]] {
    restart();
    return;
  }

  auto now = std::chrono::system_clock::now();
  // start after cancelAll
  if (status_ == ConnectionStatus::Connecting) [[unlikely]] {
    if (!reqConnected_.load()) {
      auto nowNanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
      if (nowNanoseconds > cancelAllTs_) {
        reqApiConnect();
        reqConnected_.store(true);
      }
      return;
    }
  }

  // periodic ping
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

  auto msg = genLoginMsg(apiKey_, passphrase_, secretKey_);
  LOG_INFO("reqApiLogin {}", msg);
  lwsClient_.requestData(reqWsApi_.wsi, msg);
}

void Gateway::reqApiPing() {
  if (reqWsApi_.wsi == nullptr) {
    LOG_ERROR("reqApiPing wsi nullptr");
    return;
  }

  lwsClient_.requestData(reqWsApi_.wsi, "ping");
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

  auto msg = genLoginMsg(apiKey_, passphrase_, secretKey_);
  LOG_INFO("reqUdsLogin {}", msg);
  lwsClient_.requestData(reqWsUds_.wsi, msg);
}

// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-order-channel
// {"op":"subscribe","args":[{"channel":"fills","instId":"BTC-USDT-SWAP"}]}
// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-fills-channel
// {"op":"subscribe","args":[{"channel":"fills"}]}
void Gateway::reqUdsSubscribe() {
  std::string msg;
  if (isVIP_) {
    msg = R"({"op":"subscribe","args":[{"channel":"orders","instType":"SWAP"},{"channel":"fills"}]})";
  } else {
    msg = R"({"op":"subscribe","args":[{"channel":"orders","instType":"SWAP"}]})";
  }
  LOG_INFO("reqUdsSubscribe {}", msg);
  lwsClient_.requestData(reqWsUds_.wsi, msg);
}

void Gateway::reqUdsPing() {
  if (reqWsUds_.wsi == nullptr) {
    LOG_ERROR("reqUdsPing wsi nullptr");
    return;
  }

  lwsClient_.requestData(reqWsUds_.wsi, "ping");
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"event":"login","msg":"","code":"0","connId":"61c9db07"}
// {"event":"error","msg":"Invalid sign","code":"60007","connId":"b8aa9513"}
void Gateway::onApiLogin(std::string_view json) {
  if (json.size() < 48 || json[10] != 'l' || json[34] != '0') [[unlikely]] {
    LOG_ERROR("onApiLogin error: {}", json);
    return;
  }

  LOG_INFO("onApiLogin successful: {}", json);
  queryPosition();
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// new order response
// {"id":"1","op":"order","code":"0","msg":"","data":[{"tag":"","ts":"1732249232772","ordId":"2004771037489823744","clOrdId":"12306","sCode":"0","sMsg":"Order successfully placed."}],"inTime":"1732249232772911","outTime":"1732249232774498"}
// {"id":"1","op":"order","code":"1","msg":"","data":[{"tag":"","ts":"1732247031710","ordId":"","clOrdId":"12306","sCode":"51121","sMsg":"Order quantity must be a multiple of the lot size."}],"inTime":"1732247031710042","outTime":"1732247031710340"}
// {"id":"1512","op":"order","data":[{"clOrdId":"","ordId":"","tag":"","ts":"1695190491421","sCode":"5XXXX","sMsg":"not exist"}],"code":"1","msg":"","inTime":"1695190491421339","outTime":"1695190491423240"}
// {"id":"1512","op":"order","data":[],"code":"60013","msg":"Invalid args","inTime":"1695190491421339","outTime":"1695190491423240"}
// cancel order response
// {"id":"1514","op":"cancel-order","data":[{"clOrdId":"","ordId":"2510789768709120","ts":"1695190491421","sCode":"0","sMsg":""}],"code":"0","msg":"","inTime":"1695190491421339","outTime":"1695190491423240"}
// {"id":"1514","op":"cancel-order","data":[{"clOrdId":"","ordId":"2510789768709120","ts":"1695190491421","sCode":"5XXXX","sMsg":"Order not exist"}],"code":"1","msg":"","inTime":"1695190491421339","outTime":"1695190491423240"}
// {"id":"1514","op":"cancel-order","data":[],"code":"60013","msg":"Invalid args","inTime":"1695190491421339","outTime":"1695190491423240"}
// 51400 200 Cancellation failed as the order has been filled, canceled or does not exist.
// {"event":"login","msg":"","code":"0","connId":"61c9db07"}
// {"event":"error","msg":"Invalid sign","code":"60007","connId":"b8aa9513"}
// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
void Gateway::onApiMsg(std::string_view json) {
  auto size = json.size();

  if (size == 4 && json[0] == 'p') {
    // pong
  } else if (json.size() > 32) {
    LOG_INFO("onApiMsg {}", json);
    if (json[2] == 'i') [[likely]] {
      // id
      onApiOrder(json);
    } else {
      // event
      onApiLogin(json);
    }
  } else {
    LOG_ERROR("onApiMsg unexpected {}", json);
  }
}

void Gateway::onApiOrder(std::string_view json) {
  const auto payload = json.data();

  std::size_t requestId;
  auto [idEnd, idEc] = std::from_chars(payload + 7, payload + 7 + 12, requestId);
  if (idEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onApiMsg id error: {}", json);
    return;
  }

  bool isNew = idEnd[8] == 'o';
  auto pos = json.find("\"code\"", idEnd - payload + 15);
  int code = 0;
  auto [codeEnd, codeEc] = std::from_chars(payload + pos + 8, payload + pos + 16, code);
  if (codeEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onApiMsg code error: {}", json);
    return;
  }

  if (code != 0) {
    if (isNew) {
      // okx only reject invalid parameter ?
      // we may rm all the update and find of orderReqMp_ and only keep log
      std::unordered_map<std::size_t, nblg::Order>::iterator it;
      {
        std::scoped_lock lock(spinlock_);
        it = orderReqMp_.find(requestId);
        if (it == orderReqMp_.end()) {
          LOG_ERROR("onApiMsg unexpected requestId: {}", json);
          return;
        }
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
    } else {
      // there are 3 possibilities
      //   1. cancel invalid orderId
      //      send cancel before receiving reject. totally fine.
      //   2. cancel arrives before new, from exchange's perspective
      //      although TCP ensures sequence order, exchange is a complex distributed system
      //      we have witnessed many times receiving API rej then UDS new ack and API new ack, when send new and cancel in < 1ms
      //      EC has to resend cancel.
      //   3. order filled, too late to cancel
      //      well, fine
      // conclusion: no need to cancel again
      LOG_ERROR("onApiMsg cancel rejected: {}", json);
    }
  } else {
    // build exchOrderId -> clientOrderId mapping
    // okx fills channel msg does not have `clientOrderId`

    auto ordIdPos = json.find("\"ordId\"", 60);
    auto ordIdEnd = (const char*) std::memchr(payload + ordIdPos + 9, '"', 30);
    std::size_t ordIdSize = ordIdEnd - (payload + ordIdPos + 9);

    pos = json.find("\"clOrdId\"", int(ordIdEnd - payload) + 2);
    nblg::OrderHandle handle;
    auto [clOrdIdEnd, clOrdIdEc] = std::from_chars(payload + pos + 11, payload + pos + 11 + 12, handle);
    if (clOrdIdEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onApiOrder clOrdIdEnd {}", json);
      return;
    }
    ordId2clOrdId_.emplace(std::string(json.substr(ordIdPos + 9, ordIdSize)), handle);
  }
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"event":"login","msg":"","code":"0","connId":"e3f36bf8"}
// {"event":"error","code":"60009","msg":"Login failed.","connId":"a4d3ae55"}
void Gateway::onUdsLogin(std::string_view json) {
  if (json.size() < 48 || json[10] != 'l' || json[34] != '0') [[unlikely]] {
    LOG_ERROR("onUdsLogin error: {}", json);
    return;
  }

  LOG_INFO("onUdsLogin successful: {}", json);
  reqUdsSubscribe();
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4
// 012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890
// {"event":"subscribe","arg":{"channel":"orders","instType":"SWAP",},"connId":"a4d3ae55"}
// {"event":"subscribe","arg":{"channel":"fills"},"connId":"680cf1e8"}
// {"event":"error","code":"60012","msg":"Invalid request:{\"op\":\"subscribe\",\"argss\":[{\"channel\":\"orders\",\"instType\":\"SWAP\"}]}","connId":"a4d3ae55"}
void Gateway::onUdsSubscribe(std::string_view json) {
  if (json.size() < 64 || json[10] != 's') [[unlikely]] {
    LOG_ERROR("onUdsSubscribe error: {}", json);
    return;
  }

  if (!isVIP_ || json[39] == 'f') {
    tradingStatusMgr_.stashPopStatus();
    status_ = ConnectionStatus::Connected;
    fmt::print("Gateway connected\n");
    LOG_INFO("Gateway connected");
  }
}

// 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         8         9         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"arg":{"channel":"orders","instType":"SWAP","uid":"589778989741727891"},"data":[{"instType":"SWAP","instId":"BTC-USDT-SWAP","tgtCcy":"","ccy":"","ordId":"2004960444574498816","clOrdId":"12306","algoClOrdId":"","algoId":"","tag":"","px":"97000","sz":"0.2","notionalUsd":"194.13192","ordType":"post_only","side":"buy","posSide":"net","tdMode":"cross","accFillSz":"0","fillNotionalUsd":"","avgPx":"0","state":"live","lever":"1","pnl":"0","feeCcy":"USDT","fee":"0","rebateCcy":"USDT","rebate":"0","category":"normal","uTime":"1732254877543","cTime":"1732254877543","source":"","reduceOnly":"false","cancelSource":"","quickMgnType":"","stpId":"","stpMode":"cancel_maker","attachAlgoClOrdId":"","lastPx":"98888.6","isTpLimit":"false","slTriggerPx":"","slTriggerPxType":"","tpOrdPx":"","tpTriggerPx":"","tpTriggerPxType":"","slOrdPx":"","fillPx":"","tradeId":"","fillSz":"0","fillTime":"","fillPnl":"0","fillFee":"0","fillFeeCcy":"","execType":"","fillPxVol":"","fillPxUsd":"","fillMarkVol":"","fillFwdPx":"","fillMarkPx":"","amendSource":"","reqId":"","amendResult":"","code":"0","msg":"","pxType":"","pxUsd":"","pxVol":"","linkedAlgoOrd":{"algoId":""},"attachAlgoOrds":[]}]}
// {"arg":{"channel":"orders","instType":"SWAP","uid":"589778989741727891"},"data":[{"instType":"SWAP","instId":"BTC-USDT-SWAP","tgtCcy":"","ccy":"","ordId":"2065465378369347584","clOrdId":"603003","algoClOrdId":"","algoId":"","tag":"","px":"99588.2","sz":"0.3","notionalUsd":"298.797464106","ordType":"post_only","side":"sell","posSide":"net","tdMode":"cross","accFillSz":"0","fillNotionalUsd":"","avgPx":"0","state":"canceled","lever":"5","pnl":"0","feeCcy":"USDT","fee":"0","rebateCcy":"USDT","rebate":"0","category":"normal","uTime":"1734058065087","cTime":"1734058065086","source":"","reduceOnly":"false","cancelSource":"31","quickMgnType":"","stpId":"","stpMode":"cancel_maker","attachAlgoClOrdId":"","lastPx":"99578.7","isTpLimit":"false","slTriggerPx":"","slTriggerPxType":"","tpOrdPx":"","tpTriggerPx":"","tpTriggerPxType":"","slOrdPx":"","fillPx":"","tradeId":"","fillSz":"0","fillTime":"","fillPnl":"0","fillFee":"0","fillFeeCcy":"","execType":"","fillPxVol":"","fillPxUsd":"","fillMarkVol":"","fillFwdPx":"","fillMarkPx":"","amendSource":"","reqId":"","amendResult":"","code":"0","msg":"","pxType":"","pxUsd":"","pxVol":"","linkedAlgoOrd":{"algoId":""},"attachAlgoOrds":[]}]}
// {"arg":{"channel":"fills","uid":"589778989741727891"},"data":[{"instId":"BTC-USDT-SWAP","fillSz":"0.1","fillPx":"99150","side":"sell","ordId":"2005266479449276416","tradeId":"1145068702","execType":"M","count":"1","ts":"1732264145273"}]}
// pong
// {"event":"login","msg":"","code":"0","connId":"e3f36bf8"}
// {"event":"error","code":"60009","msg":"Login failed.","connId":"a4d3ae55"}
// {"event":"subscribe","arg":{"channel":"orders","instType":"SWAP"},"connId":"680cf1e8"}
// {"event":"subscribe","arg":{"channel":"fills"},"connId":"680cf1e8"}
// {"event":"channel-conn-count","channel":"orders","connCount":"3","connId":"4ffc7c43"}
// {"event":"error","code":"60012","msg":"Invalid request:{\"op\":\"subscribe\",\"argss\":[{\"channel\":\"orders\",\"instType\":\"SWAP\"}]}","connId":"a4d3ae55"}
void Gateway::onUdsMsg(std::string_view json) {
  auto size = json.size();

  if (size == 4 && json[0] == 'p') {
    // pong
    return;
  } else if (json.size() > 32) {
    switch (json[2]) {
    case 'a': // arg
      switch (json[19]) {
      case 'f': // fills
        onChannelFills(json);
        return;
      case 'o': // orders
        onChannelOrders(json);
        return;
      }
    case 'e': // event
      switch (json[10]) {
      case 'c': // channel-conn-count
        LOG_INFO("onUdsMsg {}", json);
        return;
      case 'l': // login
        onUdsLogin(json);
        return;
      case 's': // subscribe
        onUdsSubscribe(json);
        return;
      }
    }
  }

  LOG_ERROR("onUdsMsg unexpected {}", json);
}

void Gateway::onFill(const nblg::Order& order, OrderUpdate& ou, bool isTriggerByFill) {
  // adjust ou.lastFilledQty based on ctVal
  ou.lastFilledQty *= instrInfo_[ou.id.toInt()].ctVal;

  // assign order status, compare with original order qty
  if (isTriggerByFill) {
    auto it = orderCumFilledQty_.find(ou.handle);
    double cumFilledQty = 0;
    if (it == orderCumFilledQty_.end()) {
      orderCumFilledQty_.emplace(ou.handle, ou.lastFilledQty);
      cumFilledQty = ou.lastFilledQty;
    } else {
      it->second += ou.lastFilledQty;
      cumFilledQty = it->second;
    }
    if (abs(cumFilledQty < order.qty) < 1e-8)
      ou.status = OrderUpdate::Status::Filled;
    else
      ou.status = OrderUpdate::Status::PartiallyFilled;
  }

  // write Position
  auto updatedPos = posMgr_.update(ou.id, order.side, ou.lastFilledQty);
  engine::Data data = {
    .type = engine::DataType::Pos,
    .pos = Pos::make(ou.id, updatedPos, Pos::Source::Order)
  };
  pDataWriter_->write(data);

  // backward compatibility
  // ou.filledAP = ou.lastFilledPx;
  // ou.filledQty = ou.lastFilledQty;

  // write OrderUpdate
  data = {
    .type = engine::DataType::OrderUpdate,
    .orderUpdate = ou,
  };
  pDataWriter_->write(data);
}

void Gateway::onChannelFills(std::string_view json) {
  LOG_INFO("onUdsMsg {}", json);

  OrderUpdate ou;

  // fillSz
  auto pos = json.find("\"fillSz\"", 60);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onChannelFills no fillSz: {}", json);
    return;
  }
  // note this is only lotSz, from OKX perspective
  // need * contract_value_by_symbol (ctVal) later
  const auto payload = json.data();
  auto [fillSzEnd, fillSzEc] = std::from_chars(payload + pos + 10, payload + pos + 10 + 16, ou.lastFilledQty);
  if (fillSzEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onChannelFills fillSz: {}", json);
    return;
  }

  // fillPx
  pos = json.find("\"fillPx\"", fillSzEnd + 2 - payload);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onChannelFills fillPx: {}", json);
    return;
  }
  auto [fillPxEnd, fillPxEc] = std::from_chars(payload + pos + 10, payload + pos + 10 + 16, ou.lastFilledPx);
  if (fillPxEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onChannelFills fillPx: {}", json);
    return;
  }

  // ordId(exchOrderId)
  pos = json.find("\"ordId\"", fillPxEnd + 15 - payload);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onChannelFills no ordId: {}", json);
    return;
  }
  auto ordIdEnd = json.find('"', pos + 9);
  if (ordIdEnd == std::string::npos) [[unlikely]] {
    LOG_ERROR("onChannelFills no ordIdEnd: {}", json);
    return;
  }
  auto orderId = std::string(json.substr(pos + 9, ordIdEnd - pos - 9));

  // orderId(exchOrderId) -> handle(clientOrderId)
  auto jt = ordId2clOrdId_.find(orderId);
  if (jt == ordId2clOrdId_.end()) [[unlikely]] {
    LOG_ERROR("onChannelFills ordId not found in ordId2clOrdId: {}", json);
    return;
  }
  ou.handle = jt->second;

  // find order
  std::unordered_map<nblg::OrderHandle, nblg::Order>::iterator it;
  {
    std::scoped_lock lock(spinlock_);
    it = orderMp_.find(ou.handle);
    if (it == orderMp_.end()) [[unlikely]] {
      LOG_ERROR("onChannelFills unexpected order handle: {}", ou.handle);
      return;
    }
  }
  const auto& order = it->second;
  ou.id = order.instrId;
  ou.engineId = order.engineId;

  onFill(order, ou, true);
}

void Gateway::onChannelOrders(std::string_view json) {
  LOG_INFO("onUdsMsg {}", json);

  OrderUpdate ou;

  // clOrdId
  auto pos = json.find("\"clOrdId\"", 128);
  if (pos == std::string::npos) [[unlikely]] {
    LOG_ERROR("onChannelOrders clOrdId: {}", json);
    return;
  }
  const auto payload = json.data();
  auto [clOrdIdEnd, clOrdIdEc] = std::from_chars(payload + pos + 11, payload + pos + 11 + 16, ou.handle);
  if (clOrdIdEc != std::errc()) [[unlikely]] {
    LOG_ERROR("onChannelOrders clOrdId: {}", json);
    return;
  }

  std::unordered_map<nblg::OrderHandle, nblg::Order>::iterator it;
  {
    std::scoped_lock lock(spinlock_);
    it = orderMp_.find(ou.handle);
    if (it == orderMp_.end()) [[unlikely]] {
      LOG_ERROR("onChannelOrders unexpected orderId {}", json);
      return;
    }
  }
  const auto& order = it->second;
  ou.id = order.instrId;
  ou.engineId = order.engineId;

  bool isFill = false;

  // state
  pos = json.find("\"state\"", clOrdIdEnd + 64 - payload);
  char state = json[pos + 9];
  bool posChange = false;
  switch (state) {
  case 'c': { // canceled
    pos = json.find("\"cancelSource\"", pos + 9);
    if (json[pos + 16] == '"') {
      ou.status = OrderUpdate::Status::Cancelled;
    } else {
      int cancelSourceCode = -1;
      auto [posEnd, posEc] = std::from_chars(payload + pos + 16, payload + pos + 16 + 4, cancelSourceCode);
      if (posEc != std::errc()) [[unlikely]] {
        LOG_ERROR("onChannelOrders cancelSource invalid pos {}", json);
        return;
      }
      switch (cancelSourceCode) {
      case 31: // The post-only order will take liquidity in taker orders
      case 32: // Self trade prevention
        ou.status = OrderUpdate::Status::Rejected;
        break;
      case 1:  // Order canceled by user
      default:
        ou.status = OrderUpdate::Status::Cancelled;
        break;
      }
    }
    break;
  }
  case 'f': // Filled
    ou.status = OrderUpdate::Status::Filled;
    isFill = true;
    break;
  case 'l': // live
    ou.status = OrderUpdate::Status::New;
    break;
  case 'm': // mmp_canceled: Order canceled automatically due to Market Maker Protection. (Option only?)
    ou.status = OrderUpdate::Status::Rejected;
    break;
  case 'p': // PartiallyFilled
    ou.status = OrderUpdate::Status::PartiallyFilled;
    isFill = true;
    break;
  default:
    LOG_ERROR("onChannelOrders unexpected order status {}", json);
    return;
  }

  if (isFill) {
    if (isVIP_) {
      // processed in channel fills: filled
      return;
    }

    // fillPx
    pos = json.find("\"fillPx\"", pos + 32);
    auto [fillPxEnd, fillPxEc] = std::from_chars(payload + pos + 10, payload + pos + 10 + 16, ou.lastFilledPx);
    if (fillPxEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onChannelOrders fillPx {}", json);
      return;
    }

    // fillSz
    pos = json.find("\"fillSz\"", pos);
    auto [fillSzEnd, fillSzEc] = std::from_chars(payload + pos + 10, payload + pos + 10 + 16, ou.lastFilledQty);
    if (fillSzEc != std::errc()) [[unlikely]] {
      LOG_ERROR("onChannelOrders fillSz {}", json);
      return;
    }

    onFill(order, ou, false);
  } else {
    engine::Data data = {
      .type = engine::DataType::OrderUpdate,
      .orderUpdate = ou,
    };
    pDataWriter_->write(data);
  }
}

// {"code":"0","msg":"","data":[{"lever":"1","mgnMode":"cross"}]}
void Gateway::onRestSetLeverage(const std::string& json) {
  if (json.size() < 48 || json[9] != '0') [[unlikely]] {
    fmt::print("onRestSetLeverage error {}\n", json);
    LOG_ERROR("onRestSetLeverage error {}", json);
    return;
  }

  LOG_INFO("onRestSetLeverage {}", json);
  cancelAll(); // set cancelAllTs_ on cb. then reqApiConnect() would be called on time in OnIdle()
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"code":"0","data":[{"tag":"","triggerTime":"1732433113312","ts":"1732433103312"}],"msg":""}
// {"msg":"Invalid Sign","code":"50113"}
void Gateway::onRestCancelAll(const std::string& json) {
  const auto payload = json.c_str();
  if (json.size() < 64 || payload[9] != '0') [[unlikely]] {
    fmt::print("onRestCancelAll error {}\n", json);
    LOG_ERROR("onRestCancelAll error {}", json);
    return;
  }

  LOG_INFO("onRestCancelAll {}", json);
  auto pos = json.find("\"triggerTime\":", 30);
  nblg::TimeStamp triggerTs;
  auto [posEnd, posEc] = std::from_chars(payload + pos + 15, payload + pos + 15 + 15, triggerTs);
  triggerTs *= ONE_MS_IN_NANO;
  triggerTs += 5 * ONE_SEC_IN_NANO; // wait another 5 seconds
  cancelAllTs_.store(triggerTs);
}

// 0         1         2         3         4         5         6         7         
// 01234567890123456789012345678901234567890123456789012345678901234567890123456789
// {"code":"0","data":[],"msg":""}
// {"code":"0","data":[{"adl":"1","availPos":"","avgPx":"99112.5","baseBal":"","baseBorrowed":"","baseInterest":"","bePx":"99171.67730722859","bizRefId":"","bizRefType":"","cTime":"1732261681051","ccy":"USDT","clSpotInUseAmt":"","closeOrderAlgo":[],"deltaBS":"","deltaPA":"","fee":"0.03966","fundingFee":"-0.0668662225299817","gammaBS":"","gammaPA":"","idxPx":"98392.8000000000000000","imr":"393.7356","instId":"BTC-USDT-SWAP","instType":"SWAP","interest":"","last":"98431.7","lever":"1","liab":"","liabCcy":"","liqPenalty":"0","liqPx":"","margin":"","markPx":"98433.9","maxSpotInUseAmt":"","mgnMode":"cross","mgnRatio":"610.4935073594002","mmr":"1.5749423999999999","notionalUsd":"393.94034251200003","optVal":"","pendingCloseOrdLiabVal":"","pnl":"-0.15","pos":"0.4","posCcy":"","posId":"2005074491592572928","posSide":"net","quoteBal":"","quoteBorrowed":"","quoteInterest":"","realizedPnl":"-0.1772062225299817","spotInUseAmt":"","spotInUseCcy":"","thetaBS":"","thetaPA":"","tradeId":"1145076615","uTime":"1732264740884","upl":"-2.7144000000000235","uplLastPx":"-2.723200000000012","uplRatio":"-0.0068467650397276","uplRatioLastPx":"-0.0068689620380881","usdPx":"","vegaBS":"","vegaPA":""}],"msg":""}
void Gateway::onRestQueryPos(const std::string& json) {
  // LOG_INFO("Gateway onRestQueryPos {}", json);

  const auto payload = json.c_str();
  if (json.size() < 16 || payload[9] != '0') {
    LOG_ERROR("onRestQueryPos invalid");
    return;
  }

  if (payload[20] != ']') {
    std::size_t tmp = 0;
    while (true) {
      tmp = json.find("\"instId\":", tmp + 32);
      if (tmp == std::string::npos) {
        break;
      }
      auto symbolEnd = json.find('"', tmp + 10);
      if (symbolEnd == std::string::npos) [[unlikely]] {
        LOG_ERROR("onRestQueryPos no symbolEnd");
        return;
      }
      auto symbol = json.substr(tmp + 10, symbolEnd - tmp - 10);
      tmp = json.find("\"pos\":", tmp + 32);
      if (tmp == std::string::npos) [[unlikely]] {
        LOG_ERROR("onRestQueryPos no pos");
        return;
      }
      double pos = 0.0;
      auto [posEnd, posEc] = std::from_chars(payload + tmp + 7, payload + tmp + 7 + 16, pos);
      if (posEc != std::errc()) [[unlikely]] {
        LOG_ERROR("onRestQueryPos invalid pos");
        return;
      }

      if (exchInstrUniv_.existV(symbol)) { // filter unknown symbol position
        const auto& instr = exchInstrUniv_.v2k(symbol);
        const auto& symbolInfo = instrInfo_.at(instr.toInt());
        double nblgPos = pos * symbolInfo.ctVal;
        auto updatedPos = posMgr_.update(instr, nblgPos > 0 ? SideSgn::BUY : SideSgn::SELL, abs(nblgPos));
        engine::Data data = {
          .type = engine::DataType::Pos,
          .pos = Pos::make(instr, updatedPos, Pos::Source::Query)
        };
        pDataWriter_->write(data);
        fmt::print("Gateway init pos query {}:{}\n", symbol, nblgPos);
        LOG_INFO("Gateway init pos query {}:{}", symbol, nblgPos);
      }
    } // while
  } else {
    LOG_INFO("AccountPosition: 0");
  }

  initQryPosDone_.store(true);
  reqUdsConnect();
}

} // end namesapce OKXFutures

} // end namespace MarketConnection

} // end namespace nblg
