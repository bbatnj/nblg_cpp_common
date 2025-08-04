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

namespace BitMartFutures {

enum class OrderSide : int {
  BuyOpenLong    = 1,
  BuyCloseShort  = 2,
  SellCloseLong  = 3,
  SellOpenShort  = 4,
};

// Bitmart: oneway mode is under developing
struct PosMgrTwoWay {
  struct PosTwoWay {
    double short_ = 0;
    double long_ = 0;
    double pendingCloseShort_ = 0;
    double pendingCloseLong_ = 0;
  };

  std::vector<PosTwoWay> vPos;

  OrderSide getOrderSide(const nblg::Order& order) {
    auto& pos = vPos[order.instrId.id];
    if (order.side == SideSgn::BUY) {
      return order.qty <= pos.short_ - pos.pendingCloseShort_? OrderSide::BuyCloseShort : OrderSide::BuyOpenLong;
    } else {
      return order.qty <= pos.long_ - pos.pendingCloseLong_? OrderSide::SellCloseLong : OrderSide::SellOpenShort;
    }
  }

  void recordTrade(nblg::InstrId instr, OrderSide side, double qty) {
    auto& pos = vPos[instr.id];
    switch (side) {
    case OrderSide::BuyOpenLong:
      pos.long_ += qty;
      break;
    case OrderSide::BuyCloseShort:
      pos.short_ -= qty;
      pos.pendingCloseShort_ -= qty;
      break;
    case OrderSide::SellCloseLong:
      pos.long_ -= qty;
      pos.pendingCloseLong_ -= qty;
      break;
    case OrderSide::SellOpenShort:
      pos.short_ += qty;
      break;
    }
  }

  // from the conservative perspective, we presume place.order would succeed
  // so we record on pendingClose even before exch ack
  void recordPlace(nblg::InstrId instr, OrderSide side, double qty) {
    auto& pos = vPos[instr.id];
    switch (side) { // we don't care about pendingOpen
    case OrderSide::BuyCloseShort:
      pos.pendingCloseShort_ += qty;
      break;
    case OrderSide::SellCloseLong:
      pos.pendingCloseLong_ += qty;
      break;
    }
  }

  // also from the conservative perspective, we only record pendingClose restoration after exch msg
  // rejected could be treated as cancelled
  void recordCancelled(nblg::InstrId instr, OrderSide side, double qty) {
    auto& pos = vPos[instr.id];
    switch (side) { // we don't care about pendingOpen
    case OrderSide::BuyCloseShort:
      pos.pendingCloseShort_ -= qty;
      if (pos.pendingCloseShort_ < 0) { // float precision
        fmt::print("float precision set {} to 0\n", pos.pendingCloseShort_);
        pos.pendingCloseShort_ = 0;
      }
      break;
    case OrderSide::SellCloseLong:
      pos.pendingCloseLong_ -= qty;
      if (pos.pendingCloseLong_ < 0) { // float precision
        fmt::print("float precision set {} to 0\n", pos.pendingCloseLong_);
        pos.pendingCloseLong_ = 0;
      }
      break;
    }
  }

  void recordRejected(nblg::InstrId instr, OrderSide side, double qty) {
    recordCancelled(instr, side, qty);
  }

  void resize(size_t sz) {
    vPos.resize(sz);
  }

  void reset() {
    auto sz = vPos.size();
    vPos.clear();
    vPos.resize(sz);
  }
};

struct InstrInfo {
  double ctVal = NAN;
  int pxPrecision = -1;
  int qtyPrecision = -1;
};

struct GatewayCTX final : public nblg::MarketConnection::GatewayCTX {
  std::string apiKeyPath;
  std::string secretKeyPath;
  std::string apiMemo;

  explicit GatewayCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p, std::atomic_bool& d,
                      const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::GatewayCTX(pin, i, t, w, p, d, jsonConfig.at("exchInfoPath").get<std::string>()),
        apiKeyPath(jsonConfig.at("apiKeyPath")),
        secretKeyPath(jsonConfig.at("secretKeyPath")),
        apiMemo(jsonConfig.at("apiMemo")) {
  }
};

class Gateway final : public nblg::MarketConnection::Gateway {
  public:
    static constexpr int RestPort = 443;
    static constexpr const char* RestHost = "api-cloud-v2.bitmart.com";
    static constexpr const char* RestNewOrderPath = "/contract/private/submit-order";
    static constexpr const char* RestCancelOrderPath = "/contract/private/cancel-order";
    static constexpr const char* RestSubmitLeveragePath = "/contract/private/submit-leverage";
    static constexpr const char* RestCancelAllPath = "/contract/private/cancel-orders";
    static constexpr const char* RestQueryPosPath = "/contract/private/position";

    static constexpr int WsPort = 443;
    static constexpr const char* WsHost = "openapi-ws-v2.bitmart.com";
    static constexpr const char* UdsBasePath = "/user?protocol=1.1";

    static constexpr int OrderSideBuy  = 1;
    static constexpr int OrderSideSell = 4;
    static constexpr int OrderTimeInForceGTC = 1;
    static constexpr int OrderTimeInForceFOK = 2;
    static constexpr int OrderTimeInForceIOC = 3;
    static constexpr int OrderTimeInForceGTX = 4;

    static constexpr int PingIntervalSeconds = 15;

  private:
    SpinLock spinlock_;
    InstrUniv exchInstrUniv_;

    struct HttpRequestItem {
      std::mutex lock;
      HttpRequest request;
    };

    LwsClient lwsClient_;
    HttpRequest reqSubmitLeverage_;
    HttpRequest reqCancelAll_;
    HttpRequest reqQueryPos_;
    static constexpr int NewOrderRequestMax = 64;
    static constexpr int CancelOrderRequestMax = 64;
    std::array<HttpRequestItem, NewOrderRequestMax> reqNewOrderArr_;
    std::array<HttpRequestItem, CancelOrderRequestMax> reqCancelOrderArr_;
    WsRequest reqWsUds_;

    // critical path of send out order: use vector to avoid hash, may well contain empty slot
    std::vector<InstrInfo> instrInfo_;
    PosMgrTwoWay posMgr2_;  // may discard after Bitmart finish one-way mode development

    std::string apiKey_{};
    std::string secretKey_{};
    std::string apiMemo_{};
    std::size_t requestId_ = 0;
    //std::unordered_map<std::size_t, nblg::Order> orderReqMp_; // requestId_ -> Order
    std::unordered_map<nblg::OrderHandle, nblg::Order> orderMp_; // handle -> Order

    using TimePoint = std::chrono::time_point<std::chrono::system_clock>;
    TimePoint prevPing_;
    int pinIdx_ = -1;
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

    void submitLeverage();
    void submitLeverageImpl();
    void cancelAllImpl();

    void reqUdsConnect();
    void reqUdsLogin();
    void reqUdsSubscribe();
    void reqUdsPing();

    void onRestSubmitLeverage(const std::string& json);
    void onRestCancelAll(const std::string& json);
    void onRestQueryPos(const std::string& json);
    void onRestNewOrder(int64_t refId, const std::string& json);
    void onRestCancelOrder(int64_t refId, const std::string& json);

    void onUdsMsg(std::string_view json);
    void onUdsLogin(std::string_view json);
    void onUdsSubscribe(std::string_view json);

    std::string sign(const std::string& msg) const;
};

} // end namesapce BitMartFutures

} // end namespace MarketConnection

} // end namespace nblg
