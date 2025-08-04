#pragma once
#include "MarketConnection/Gateway.h"
#include "MarketConnection/OKXFutures/Utils.h"
#include "MarketConnection/Utils.h"

#include "CryptoLib/LwsClient.h"
#include "InstrUniv.h"
#include "Utilities.h"

#include <atomic>
#include <chrono>
#include <set>
#include <string_view>

namespace nblg {

namespace MarketConnection {

namespace OKXFutures {

struct InstrInfo {
  int pxPrecision = -1;
  double ctVal = NAN;
  int qtyPrecision = -1;
  double qtySz = NAN;
};

struct GatewayCTX final : public nblg::MarketConnection::GatewayCTX {
  std::string apiKeyPath;
  std::string passphrasePath;
  std::string secretKeyPath;
  bool isVIP;

  explicit GatewayCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p, std::atomic_bool& d,
                      const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::GatewayCTX(pin, i, t, w, p, d, jsonConfig.at("exchInfoPath").get<std::string>()),
        apiKeyPath(jsonConfig.at("apiKeyPath")),
        passphrasePath(jsonConfig.at("passphrasePath")),
        secretKeyPath(jsonConfig.at("secretKeyPath")),
        isVIP(jsonConfig.at("isVIP")) {
  }
};

class Gateway final : public nblg::MarketConnection::Gateway {
  public:
    static constexpr int RestPort = 443;
    static constexpr const char RestHost[] = "www.okx.com";
    static constexpr const char RestCancelAllPath[] = "/api/v5/trade/cancel-all-after";
    static constexpr const char RestCancelAllBody[] = R"({"timeOut":"10"})";
    static constexpr const char RestQueryPosPath[] = "/api/v5/account/positions";
    static constexpr const char RestSetLeveragePath[] = "/api/v5/account/set-leverage";

    static constexpr int WsPort = 8443;
    static constexpr const char WsHost[] = "ws.okx.com";
    static constexpr const char ApiBasePath[] = "/ws/v5/private";
    static constexpr const char UdsBasePath[] = "/ws/v5/private";

    static constexpr std::string_view OrderSideBuy  = "buy";
    static constexpr std::string_view OrderSideSell = "sell";
    static constexpr std::string_view OrderTimeInForceGTC = "limit";
    static constexpr std::string_view OrderTimeInForceIOC = "ioc";
    static constexpr std::string_view OrderTimeInForceFOK = "fok";
    static constexpr std::string_view OrderTimeInForceGTX = "post_only";

    static constexpr int PingIntervalSeconds = 15;

  private:
    SpinLock spinlock_;
    InstrUniv exchInstrUniv_;

    std::string apiKey_{};
    std::string passphrase_{};
    std::string secretKey_{};
    bool isVIP_ = false;

    LwsClient lwsClient_;
    HttpRequest reqSetLeverage_;
    HttpRequest reqCancelAll_;
    HttpRequest reqQueryPos_;
    WsRequest   reqWsApi_;
    WsRequest   reqWsUds_;

    // critical path of send out order: use vector to avoid hash, may well contain empty slot
    std::vector<InstrInfo> instrInfo_;

    std::size_t requestId_ = 0;
    std::unordered_map<std::size_t, nblg::Order> orderReqMp_; // requestId_ -> Order
    std::size_t initQryPosId_ = 0; // standalone requestId_, mark initQryPosRequest
    std::unordered_map<nblg::OrderHandle, nblg::Order> orderMp_; // handle -> Order
    std::unordered_map<nblg::OrderHandle, double> orderCumFilledQty_; // handle -> cumulative filled qty
    std::unordered_map<std::string, nblg::OrderHandle> ordId2clOrdId_;  // exchOrderId -> clientOrderId

    using TimePoint = std::chrono::time_point<std::chrono::system_clock>;
    TimePoint prevPing_;
    std::atomic_bool reqConnected_ = false;
    std::atomic<nblg::TimeStamp> cancelAllTs_ = std::numeric_limits<long long>::max();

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

    void setLeverage();
    void setLeverageImpl();

    void reqApiConnect();
    void reqApiLogin();
    void reqApiPing();

    void reqUdsConnect();
    void reqUdsLogin();
    void reqUdsSubscribe();
    void reqUdsPing();

    void onRestSetLeverage(const std::string& json);
    void onRestCancelAll(const std::string& json);
    void onRestQueryPos(const std::string& json);

    void onApiMsg(std::string_view json);
    void onApiLogin(std::string_view json);
    void onApiOrder(std::string_view json);

    void onUdsMsg(std::string_view json);
    void onUdsLogin(std::string_view json);
    void onUdsSubscribe(std::string_view json);
    void onChannelFills(std::string_view json);
    void onChannelOrders(std::string_view json);
    void onFill(const nblg::Order& order, OrderUpdate& ou, bool isTriggerByFill);
};

} // end namesapce OKXFutures

} // end namespace MarketConnection

} // end namespace nblg
