#pragma once

#include "MarketConnection/Gateway.h"
#include "MarketConnection/Utils.h"

#include "CryptoLib/LwsClient.h"
#include "InstrUniv.h"
#include "Utilities.h"

#include <atomic>
#include <chrono>
#include <set>

namespace nblg {

namespace MarketConnection {

namespace BybitFutures {

struct InstrInfo {
  int pxPrecision = -1;
  double ctVal = NAN;
  int qtyPrecision = -1;
  double qtySz = NAN;
};

struct GatewayCTX final : public nblg::MarketConnection::GatewayCTX {
  std::string apiKeyPath;
  std::string secretKeyPath;

  explicit GatewayCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p, std::atomic_bool& d,
                      const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::GatewayCTX(pin, i, t, w, p, d, jsonConfig.at("exchInfoPath").get<std::string>()),
        apiKeyPath(jsonConfig.at("apiKeyPath")),
        secretKeyPath(jsonConfig.at("secretKeyPath")) {
  }
};

class Gateway final : public nblg::MarketConnection::Gateway {
  public:
    static constexpr int RestPort = 443;
    static constexpr const char* RestHost = "api-cloud-v2.bitmart.com";
    //static constexpr const char* RestNewOrderPath = "/contract/private/submit-order";
    //static constexpr const char* RestCancelOrderPath = "/contract/private/cancel-order";
    static constexpr int RestRecvWindow = 5000; // Milliseconds
    static constexpr const char* RestCancelAllPath = "/v5/order/cancel-all";
    static constexpr const char* RestQueryPosPath = "/v5/position/list";

    static constexpr int WsPort = 443;
    static constexpr const char* WsHost = "stream.bybit.com";
    static constexpr const char* WsApiPath = "/v5/trade";
    static constexpr const char* WsUdsPath = "/v5/private";

    static constexpr std::string_view OrderSideBuy  = "Buy";
    static constexpr std::string_view OrderSideSell = "Sell";
    static constexpr std::string_view OrderTimeInForceGTC = "GTC";
    static constexpr std::string_view OrderTimeInForceFOK = "FOK";
    static constexpr std::string_view OrderTimeInForceIOC = "IOC";
    static constexpr std::string_view OrderTimeInForceGTX = "PostOnly";

    static constexpr int PingIntervalSeconds = 18;

  private:
    SpinLock spinlock_;
    InstrUniv exchInstrUniv_;

    LwsClient lwsClient_;
    HttpRequest reqCancelAll_;
    HttpRequest reqQueryPos_;
    //HttpRequest reqNewOrder_;
    //HttpRequest reqCancelOrder_;
    WsRequest   reqWsApi_;
    WsRequest   reqWsUds_;

    // critical path of send out order: use vector to avoid hash, may well contain empty slot
    std::vector<InstrInfo> instrInfo_;

    std::string apiKey_{};
    std::string secretKey_{};
    std::size_t requestId_ = 0;
    //std::unordered_map<std::size_t, nblg::Order> orderReqMp_; // requestId_ -> Order
    std::unordered_map<nblg::OrderHandle, nblg::Order> orderMp_; // handle -> Order

    using TimePoint = std::chrono::time_point<std::chrono::system_clock>;
    TimePoint prevPing_;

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

    void reqApiConnect();
    void reqApiLogin();
    void reqApiPing();

    void reqUdsConnect();
    void reqUdsLogin();
    void reqUdsSubscribe();
    void reqUdsPing();

    void onRestCancelAll(const std::string& json);
    void onRestQueryPos(const std::string& json);
    void onRestNewOrder(int64_t refId, const std::string& json);
    void onRestCancelOrder(int64_t refId, const std::string& json);

    void onApiMsg(std::string_view json);
    void onApiLogin(std::string_view json);

    void onUdsMsg(std::string_view json);
    void onUdsLogin(std::string_view json);
    void onUdsSubscribe(std::string_view json);

    std::string genLoginMsg() const;
    std::string sign(const std::string& msg) const;
};

} // end namesapce BybitFutures

} // end namespace MarketConnection

} // end namespace nblg
