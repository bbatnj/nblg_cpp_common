#pragma once

#include "LogMgr.h"
#include "SpinLock.h"
#include "Utilities.h"

#include <libwebsockets.h>

#include <atomic>
#include <thread>
#include <vector>
#include <functional>


namespace nblg {

  enum class RequestMethod : uint8_t {
    WS = 0,
    GET,
    POST,
    DELETE
  };

  inline const char* toCString(RequestMethod method) {
    switch (method) {
    case RequestMethod::WS:     return "WS";
    case RequestMethod::GET:    return "GET";
    case RequestMethod::POST:   return "POST";
    case RequestMethod::DELETE: return "DELETE";
    default:                    return "";
    }
  }

  struct HttpRequest;
  using EstablishedCB = std::function<void()>;
  using ClosedCB = std::function<void()>;
  using WsCB = std::function<void(std::string_view json)>;
  using HttpCB = std::function<void(const HttpRequest& req)>;

  struct LwsRequest {
    RequestMethod method;
    lws* wsi{};
    const char* host;
    int port;
    std::string path;

    void set(RequestMethod reqMethod, const char* reqHost, int reqPort, const std::string& reqPath);
  };

  struct WsRequest final : public LwsRequest {
    EstablishedCB establishedCallback;
    ClosedCB closedCallback;
    WsCB callback;

    void set(const char* reqHost, int reqPort, const std::string& reqPath,
        const EstablishedCB& ecb, const ClosedCB& ccb, const WsCB& cb);
  };

  struct HttpRequest final : public LwsRequest {
    std::string body;
    std::vector<std::pair<std::string, std::string>> headers;
    HttpCB callback;
    int64_t refId;
    std::string response;

    void set(RequestMethod reqMethod, const char* reqHost, int reqPort, const std::string& reqPath,
        const std::vector<std::pair<std::string, std::string>>& reqHeaders, const HttpCB& cb);
  };

  class LwsClient {
  private:
    logging::Logger* logger_;

    std::string name_;
    static const lws_protocols protocols[];

    const int wsDataBufSize_;

    SpinLock spinlock_;
    std::thread lwsThread_{};
    lws_context* lwsContext_{};

    // TODO: maybe replace below 2 SIMRBuffer with SPSC queue
    using LwsConnectBuffer = SIMRBuffer<lws_client_connect_info>;
    LwsConnectBuffer httpConnectBuf_;
    std::unique_ptr<LwsConnectBuffer::Writer> httpConnectBufWriter_;
    std::unique_ptr<LwsConnectBuffer::Reader> httpConnectBufReader_;

    LwsConnectBuffer wsConnectBuf_;
    std::unique_ptr<LwsConnectBuffer::Writer> wsConnectBufWriter_;
    std::unique_ptr<LwsConnectBuffer::Reader> wsConnectBufReader_;

    using LwsDataBuffer = SIMRBuffer<std::string>;
    std::unordered_map<lws*, std::unique_ptr<LwsDataBuffer>> wsDataBufMap_;
    std::unordered_map<lws*, std::unique_ptr<LwsDataBuffer::Writer>> wsDataBufWriterMap_;
    std::unordered_map<lws*, std::unique_ptr<LwsDataBuffer::Reader>> wsDataBufReaderMap_;

    std::int64_t writeableCnt_ = 0;
    std::string writeMsg_;

  public:
    std::atomic_bool lwsRunning_ = false;

  public:
    static int wsGlobalCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len);
    static int httpGlobalCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len);

    LwsClient(const std::string& name, int wsConnectBufSize, int wsDataBufSize);
    ~LwsClient();
    void startService(int pinIdx = -1);
    void stopService();
    void requestConnect(const LwsRequest& req);
    void requestData(lws* wsi, const std::string& msg);

  private:
    int wsCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len);
    int httpCallback(lws* wsi, lws_callback_reasons reason, void* user, void* in, size_t len);
  };

}

