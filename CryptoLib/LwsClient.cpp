#include <mutex>

#include "EngineCoreBase.h"
#include "CryptoLib/LwsClient.h"

using namespace nblg;

void LwsRequest::set(RequestMethod reqMethod, const char* reqHost, int reqPort, const std::string& reqPath) {
  method = reqMethod;
  host = reqHost;
  port = reqPort;
  path = reqPath;
}

void WsRequest::set(const char* reqHost, int reqPort, const std::string& reqPath,
    const EstablishedCB& ecb, const ClosedCB& ccb, const WsCB& cb) {
  LwsRequest::set(RequestMethod::WS, reqHost, reqPort, reqPath);
  establishedCallback = ecb;
  closedCallback = ccb;
  callback = cb;
}

void HttpRequest::set(RequestMethod reqMethod, const char* reqHost, int reqPort, const std::string& reqPath,
    const std::vector<std::pair<std::string, std::string>>& reqHeaders, const HttpCB& cb) {
  LwsRequest::set(reqMethod, reqHost, reqPort, reqPath);
  headers = reqHeaders;
  callback = cb;
  refId = -1;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
const lws_protocols LwsClient::protocols[] = {
  {"0", LwsClient::wsGlobalCallback, 0, 65536, 0, nullptr, 0}, // Protocol options (use 65536 for buffer size)
  {"1", LwsClient::httpGlobalCallback, 0, 65536, 0, nullptr, 0}, // Protocol options (use 65536 for buffer size)
  LWS_PROTOCOL_LIST_TERM
};

int LwsClient::wsGlobalCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len) {
  lws_context* ctx = lws_get_context(wsi);
  auto client = static_cast<LwsClient *>(lws_context_user(ctx));
  return client->wsCallback(wsi, reason, user, in, len);
}

int LwsClient::httpGlobalCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len) {
  lws_context* ctx = lws_get_context(wsi);
  auto* client = static_cast<LwsClient *>(lws_context_user(ctx));
  return client->httpCallback(wsi, reason, user, in, len);
}

LwsClient::LwsClient(const std::string& name, int lwsConnectBufSize, int lwsDataBufSize)
    : logger_(logging::getLogger()), name_(name), wsDataBufSize_(lwsDataBufSize) {
  httpConnectBuf_.setSize(lwsConnectBufSize, lws_client_connect_info{});
  httpConnectBufWriter_ = httpConnectBuf_.getWriter();
  httpConnectBufReader_ = httpConnectBuf_.getReader();
  LOG_INFO("{} httpConnectBufSize={}", name_, lwsConnectBufSize);

  wsConnectBuf_.setSize(lwsConnectBufSize, lws_client_connect_info{});
  wsConnectBufWriter_ = wsConnectBuf_.getWriter();
  wsConnectBufReader_ = wsConnectBuf_.getReader();
  LOG_INFO("{} wsConnectBufSize={} wsDataBufSize={}", name_, lwsConnectBufSize, lwsDataBufSize);

  // lws_set_log_level(LLL_ERR | LLL_WARN, nullptr); // stderr
}

LwsClient::~LwsClient()
{
  stopService();
}

void LwsClient::startService(int pinIdx) {
  std::lock_guard<SpinLock> _(spinlock_);
  if (lwsRunning_) return;
  lwsRunning_ = true;

  // libwebsockets/include/libwebsockets/lws-context-vhost.h
  LOG_INFO("{} startService create context", name_);
  lws_context_creation_info ctxInfo{};
  ctxInfo.user = this;
  ctxInfo.port = CONTEXT_PORT_NO_LISTEN;
  ctxInfo.protocols = protocols;
  ctxInfo.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT | LWS_SERVER_OPTION_H2_JUST_FIX_WINDOW_UPDATE_OVERFLOW;
  lwsContext_ = lws_create_context(&ctxInfo);
  if (lwsContext_ == nullptr) {
    LOG_ERROR("{} startService failed to create lwsContext", name_);
    return;
  }

  LOG_INFO("{} startService create thread", name_);
  lwsThread_ = std::thread(
    [this] {
      while (lwsRunning_) {
        lws_service(lwsContext_, 0);
      }
    }
  );
  if (pinIdx != -1) {
    setCPUAffinity(lwsThread_.native_handle(), pinIdx);
  }
}

void LwsClient::stopService() {
  std::lock_guard<SpinLock> _(spinlock_);
  if (!lwsRunning_) return;
  lwsRunning_ = false;

  // if (lwsContext_ != nullptr) {
  //   lws_cancel_service(lwsContext_);
  // }

  LOG_INFO("{} stopService join", name_);
  if (lwsThread_.joinable()) {
    lwsThread_.join();
  }
  LOG_INFO("{} stopService destroy", name_);
  lws_context_destroy(lwsContext_);
  lwsContext_ = nullptr;
  wsDataBufMap_.clear();
}

void LwsClient::requestConnect(const LwsRequest& req) {
  if (!lwsRunning_) [[unlikely]] {
    LOG_ERROR("{} request lwsRunning_=false return", name_);
    return;
  }

  // libwebsockets/include/libwebsockets/lws-client.h
  const char* methodStr = toCString(req.method);
  // LOG_INFO("{} request {} {}{}", name_, methodStr, req.host, req.path);
  lws_client_connect_info connectInfo{};
  connectInfo.context        = lwsContext_;
  connectInfo.address        = req.host;
  connectInfo.port           = req.port;
  connectInfo.ssl_connection = LCCSCF_USE_SSL | LCCSCF_ALLOW_SELFSIGNED | LCCSCF_SKIP_SERVER_CERT_HOSTNAME_CHECK;
  connectInfo.path           = req.path.c_str();
  connectInfo.host           = connectInfo.address;
  connectInfo.protocol       = req.method == RequestMethod::WS ? protocols[0].name : protocols[1].name;
  connectInfo.method         = req.method == RequestMethod::WS ? nullptr : methodStr;
  //connectInfo.alpn         = "h2,http/1.1"; // Not compatible with Binance WS, need more test
  connectInfo.opaque_user_data = const_cast<LwsRequest*>(&req);

  if (req.method == RequestMethod::WS) {
    wsConnectBufWriter_->write(connectInfo);
  } else {
    httpConnectBufWriter_->write(connectInfo);
  }
  lws_cancel_service(lwsContext_);
}

void LwsClient::requestData(lws* wsi, const std::string& msg) {
  auto it = wsDataBufWriterMap_.find(wsi);
  if (it == wsDataBufWriterMap_.end()) [[unlikely]] {
    LOG_ERROR("{} request wsi={} not exist !!!!!! msg={}", name_, (const void*)wsi, msg);
    return;
  }

  auto& writer = it->second;
  // fmt::print("Lws request data ts={}us, msg={}\n", std::chrono::duration_cast<std::chrono::microseconds>(
  //     std::chrono::system_clock::now().time_since_epoch()).count(), msg);
  writer->write(msg);
  // fmt::print("Lws request data ts={}us, write done\n", std::chrono::duration_cast<std::chrono::microseconds>(
  //     std::chrono::system_clock::now().time_since_epoch()).count());
  LOG_INFO("Lws request data {}", msg);
  lws_callback_on_writable(wsi);
}

// /usr/local/libwebsockets/include/libwebsockets/lws-callbacks.h
int LwsClient::wsCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len) {
  auto req = reinterpret_cast<WsRequest *>(lws_get_opaque_user_data(wsi));

  switch (reason) {
  case LWS_CALLBACK_CLIENT_CONNECTION_ERROR: { // 1
    std::string_view msg = in ? std::string((const char*)in, len) : "";
    LOG_ERROR("{} CONNECTION_ERROR {}{} {} - reconnect", name_, req->host, req->path, msg);
    (req->closedCallback)();
    break;
  }
  case LWS_CALLBACK_CLIENT_ESTABLISHED: { // 3
    LOG_INFO("{} ESTABLISHED {}{} ", name_, req->host, req->path);
    req->wsi = wsi;
    wsDataBufMap_[wsi] = std::make_unique<LwsDataBuffer>();
    auto& wsDataBuf = wsDataBufMap_.at(wsi);
    wsDataBuf->setSize(wsDataBufSize_, std::string{});
    wsDataBufWriterMap_[wsi] = wsDataBuf->getWriter();
    wsDataBufReaderMap_[wsi] = wsDataBuf->getReader();
    if (req->establishedCallback != nullptr) {
      (req->establishedCallback)();
    }
    break;
  }
  case LWS_CALLBACK_CLIENT_RECEIVE: { // 8
    std::string_view response(static_cast<const char*>(in), len);
    (req->callback)(response);
    break;
  }
  case LWS_CALLBACK_CLIENT_WRITEABLE: { // 10
    // ++writeableCnt_;
    // fmt::print("Lws writable={} ts={}us\n", writeableCnt_, std::chrono::duration_cast<std::chrono::microseconds>(
    //   std::chrono::system_clock::now().time_since_epoch()).count());
    auto lwsWakeTs = getEpochMs();
    auto it = wsDataBufReaderMap_.find(wsi);
    if (it == wsDataBufReaderMap_.end()) {
      // fmt::print("Lws writable={} unexpected wsi\n", writeableCnt_);
      break;
    }
    auto& reader = it->second;
    if (reader->read(writeMsg_)) {
      // fmt::print("Lws writable={} ts={}us, read msg={}\n", writeableCnt_, std::chrono::duration_cast<std::chrono::microseconds>(
      //   std::chrono::system_clock::now().time_since_epoch()).count(), writeMsg_);
      char buf[LWS_PRE + writeMsg_.size()]{};
      std::memcpy(buf + LWS_PRE, writeMsg_.c_str(), writeMsg_.size());
      auto readTs = getEpochMs();
      int ret = lws_write(wsi, (unsigned char *)&buf[LWS_PRE], writeMsg_.size(), LWS_WRITE_TEXT);
      LOG_INFO("wake:{} read:{} Lws write {}", lwsWakeTs, readTs, writeMsg_);
      if (reader->canRead()) // more to do for us?
        lws_callback_on_writable(wsi);
    } else {
      // fmt::print("Lws writable={} read nothing\n", writeableCnt_);
    }
    break;
  }
  case LWS_CALLBACK_EVENT_WAIT_CANCELLED: { // 71
    // req will be nullptr in this event !!!
    lws_client_connect_info connectInfo;
    while (wsConnectBufReader_->read(connectInfo)) {
      // LOG_INFO("{} connecting {}:{}{}", name_, connectInfo.address, connectInfo.port, connectInfo.path);
      lws* wsiNew = lws_client_connect_via_info(&connectInfo);
      if (!wsiNew) {
        LOG_ERROR("{} lws_client_connect_via_info fail {}:{}{}", name_, connectInfo.address, connectInfo.port, connectInfo.path);
      }
    }
    break;
  }
  case LWS_CALLBACK_CLIENT_CLOSED: { // 75
    LOG_ERROR("{} CLIENT_CLOSED {}{}", name_, req->host, req->path);
    (req->closedCallback)();
    break;
  }
  default:
    break;
  }

  return 0;
}

// /usr/local/libwebsockets/include/libwebsockets/lws-callbacks.h
int LwsClient::httpCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len) {
  auto req = reinterpret_cast<HttpRequest *>(lws_get_opaque_user_data(wsi));

  switch (reason) {
  case LWS_CALLBACK_CLIENT_CONNECTION_ERROR: { // 1
    std::string_view msg = in ? std::string((const char*)in, len) : "";
    LOG_ERROR("{} CONNECTION_ERROR {}{} {}", name_, req->host, req->path, msg);
    break;
  }
  case LWS_CALLBACK_CLIENT_ESTABLISHED: { // 3
    LOG_INFO("{} ESTABLISHED {}", name_, req->host);
    break;
  }
  case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER: { // 24
    LOG_INFO("Lws write {} refId={}", req->path, req->refId);
    if (!req->headers.empty()) {
      unsigned char **p = (unsigned char **)in, *end = (*p) + len;
      for (const auto& [headerName, headerVal] : req->headers) {
        if (lws_add_http_header_by_name(wsi, (const unsigned char*)headerName.c_str(), (const unsigned char*)headerVal.c_str(), headerVal.size(), p, end)) {
          LOG_ERROR("{} HANDSHAKE headerName={} headerVal={}", name_, headerName, headerVal);
          return 0;
        }
      }
    }
    if (!req->body.empty()) {
      lws_client_http_body_pending(wsi, 1);
      lws_callback_on_writable(wsi);
    }
    break;
  }
  case LWS_CALLBACK_COMPLETED_CLIENT_HTTP: { // 47 HTTP
    // LOG_INFO("Lws write {} refId={}", req->path, req->refId);
    (req->callback)(*req);
    req->refId = -1;
    req->response.clear();
    break;
  }
  case LWS_CALLBACK_RECEIVE_CLIENT_HTTP: { // 46 HTTP
    char buffer[1024 + LWS_PRE];
    char *px = buffer + LWS_PRE;
    int lenx = sizeof(buffer) - LWS_PRE;
    if (lws_fi_user_wsi_fi(wsi, "user_reject_at_rx"))
      break;
    if (lws_http_client_read(wsi, &px, &lenx) < 0)
      break;
    break;
  }
  case LWS_CALLBACK_RECEIVE_CLIENT_HTTP_READ: { // 48 HTTP
    if (len > 0) {
      req->response.append(static_cast<const char*>(in), len);
    }
    break;
  }
  case LWS_CALLBACK_CLIENT_HTTP_WRITEABLE: { // 57
    auto bodyPtr = req->body.c_str();
    auto bodySize = req->body.size();
    // LOG_INFO("{} POST {} {}B", name_, req->path, bodySize);
    char buf[LWS_PRE + bodySize]{};
    std::memcpy(buf + LWS_PRE, bodyPtr, bodySize);
    int ret = lws_write(wsi, (unsigned char *)&buf[LWS_PRE], bodySize, LWS_WRITE_HTTP);
    lws_client_http_body_pending(wsi, 0); break;
  }
  case LWS_CALLBACK_EVENT_WAIT_CANCELLED: { // 71
    // req is nullptr in this event !!!
    lws_client_connect_info connectInfo;
    while (httpConnectBufReader_->read(connectInfo)) {
      // LOG_INFO("{} connecting {}{}", name_, connectInfo.address, connectInfo.path);
      lws* wsiNew = lws_client_connect_via_info(&connectInfo);
      if (!wsiNew) {
        LOG_INFO("{} lws_client_connect_via_info fail {}:{}{}", name_, connectInfo.address, connectInfo.port, connectInfo.path);
      }
    }
    break;
  }
  default:
    break;
  }

  return 0;
}

