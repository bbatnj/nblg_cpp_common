#pragma once

#include "MarketConnection/Gateway.h"
#include "MarketConnection/Utils.h"
#include "MarketConnection/TestFutures/Utils.h"

#include "CryptoLib/LwsClient.h"
#include "InstrUniv.h"
#include "Utilities.h"

#include <atomic>
#include <set>
#include <chrono>
#include <string_view>
#include <optional>

namespace nblg {

namespace MarketConnection {

namespace TestFutures {

struct InstrInfo {
  int pxPrecision = -1;
  int qtyPrecision = -1;
};

struct GatewayCTX final : public nblg::MarketConnection::GatewayCTX {
  //std::string apiKeyPath;
  //std::string secretKeyPath;

  explicit GatewayCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p, std::atomic_bool& d,
                      const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::GatewayCTX(pin, i, t, w, p, d, jsonConfig.at("exchInfoPath").get<std::string>()) {
        //apiKeyPath(jsonConfig.at("apiKeyPath")),
        //secretKeyPath(jsonConfig.at("secretKeyPath")) {
  }
};

class Gateway final : public nblg::MarketConnection::Gateway {
  public:
    static constexpr int RestPort = 9910;
    static constexpr const char RestHost[] = "localhost";
    static constexpr const char RestCancelAllPath[] = "/fapi/v1/allOpenOrders";
    static constexpr const char RestQueryPosPath[] = "/fapi/v3/positionRisk";
 
    static constexpr int WsPort = 9911;
    static constexpr const char ApiHost[] = "localhost";
    static constexpr const char ApiBasePath[] = "/ws-fapi/v1?returnRateLimits=false";

    static constexpr const char UdsHost[] = "localhost";
    static constexpr const char UdsBasePath[] = "/ws";

    static constexpr std::string_view OrderSideBuy  = "BUY";
    static constexpr std::string_view OrderSideSell = "SELL";
    static constexpr std::string_view OrderTimeInForceGTC = "GTC";
    static constexpr std::string_view OrderTimeInForceIOC = "IOC";
    static constexpr std::string_view OrderTimeInForceFOK = "FOK";
    static constexpr std::string_view OrderTimeInForceGTX = "GTX";

    static constexpr int UdsPingIntervalSeconds = 60 * 20; // 20 minutes

  private:
    SpinLock spinlock_;
    InstrUniv exchInstrUniv_;

    LwsClient lwsClient_;
    HttpRequest reqCancelAll_;
    HttpRequest reqQueryPos_;
    WsRequest   reqWsApi_;
    WsRequest   reqWsUds_;

    // critical path of send out order: use vector to avoid hash, may well contain empty slot
    std::vector<InstrInfo> instrInfo_;

    std::string apiKey_{};
    std::string privateKey_{};
    std::string hmacApiKey_{};
    std::string hmacSecretKey_{};
    std::string listenKey_{};
    std::size_t requestId_ = 0;

    // requestId_ -> Order
    // since BN return only requestId for reject post only GTX, we need this mapping to know which order is rejected
    std::unordered_map<std::size_t, nblg::Order> orderReqMp_;

    // std::size_t initQryPosId_ = 0; // standalone requestId_, mark initQryPosRequest
    std::unordered_map<nblg::OrderHandle, nblg::Order> orderMp_; // handle -> Order

    using TimePoint = std::chrono::time_point<std::chrono::system_clock>;
    TimePoint prevPing_;
    std::vector<std::string> toSymbolVec_;

  public:
    Gateway(const GatewayCTX& ctx);
    ~Gateway(); 

    void start() override;
    void stop() override;
    void restart() override;
    bool newOrder(const nblg::Order& order) override;
    bool cancelOrder(const nblg::Order& order) override;
    void cancelAll() override;
    void queryPosition() override;
    void onIdle() override;

  private:
    void initializeLwsRequest();

    void cancelAllImpl();

    void reqApiConnect();
    void reqApiSessionLogon();
    void reqApiUdsStart();
    void reqApiUdsPing();
    void reqUdsConnect();
    void reqUdsRequest();

    void onApiMsg(std::string_view json);
    void onApiSessionLogon(std::string_view json);
    void onApiUdsStart(std::string_view json, const char* listenKeyBegin);
    void onApiError(std::string_view json, const char* codeBegin);

    void onUdsConnected();
    void onUdsMsg(std::string_view json);

    void onRestCancelAll(const std::string& json);
    void onRestQueryPos(const std::string& json);

    void rejectByReqId(std::size_t requestId);
};

} // end namesapce TestFutures

} // end namespace MarketConnection

} // end namespace nblg
