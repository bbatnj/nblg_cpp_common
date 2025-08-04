#pragma once

#include "EngineCoreBase.h"
#include "MPSCQueue.h"
#include "NblgLib.h"
#include "PosMgr.h"

#include "AdminCmd/AdminCmdServer.h"
#include "CryptoLib/LwsClient.h"
#include "LogMgr.h"
#include "MarketConnection/Init.h"

#include <atomic>
#include <string>
#include <vector>

namespace nblg {

  class NameSN {
  public:
    explicit NameSN(const char* p) :data_(p){
    }
    size_t toInt() const {
      return hasher(data_);
    }

  private:
    static std::hash<std::string> hasher;
    std::string data_;
  };

  class BBCrypto {
  public:
    struct Config {
      int marketDataQSize;
      int orderUpdateQSize;
      int orderQSize;
      int pinStart;
      int pinStep;
      std::string market;
      std::vector<std::string> vAdditionalSymbol;
      std::vector<std::string> vSubscribeSymbol;

      std::string toStr() const { return ""; };
      static Config fromJson(const nlohmann::json& node);
    };

  public:
    static std::string getVersion();

    explicit BBCrypto();
    ~BBCrypto();

    void initialize(const nlohmann::json& para);
    void finalize();
    bool loop();

    bool onAdminCmd(const nlohmann::json& node);
    void OnTimerCheck();
    const InstrUniv& getInstrUniv() const;
    void fillOrderUpdate(OrderUpdate& ou, long orderId);

  private:
    void initProd(const Config& cfg, const nlohmann::json& para);
    void startProcessOrderThread(MarketConnection::MarketName name, int pinIdx);
    void startAdminCmdServerThread(int pinIdx);
    void startMonitorThread(int pinIdx);
    void updateTradingStatus(const TradingStatusParam& tsp);

  private:
    nblg::MarketConnection::MarketName marketName_;
    std::unique_ptr<engine::UniversalContext> pUCTX_;
    std::unique_ptr<nblg::NblgLib> pNblgLib_;
    std::vector<std::unique_ptr<engine::EngineCoreBase>> pEngineCores_;

    TradingStatusMgr tradingStatusMgr_;
    InstrUniv instrUniv_;
    GlobalCounter globalCounter_;
    logging::Logger* logger_;

    std::atomic_bool processingSnapshot_ = false;

    engine::DataBuffer marketDataQ_;
    engine::DataBuffer additionalQ_;
    engine::DataBuffer orderUpdateQ_;
    std::unique_ptr<OrderQueue> pOrderQ_;

    std::unique_ptr<engine::DataBuffer::Writer> pMarketDataWriter_;
    std::unique_ptr<engine::DataBuffer::Writer> pAdditionalQWriter_;
    std::unique_ptr<engine::DataBuffer::Writer> pOrderUpdateWriter_;
    std::unique_ptr<OrderQueue::Reader> pOrderQReader_;

    //nblg::OrderMgr orderMgr_;
    nblg::PosMgr posMgr_;

    std::atomic_bool orderQRunning_ = false;

    // TimeStamp prevQryPosTime_{};
    std::atomic_bool initQryPosDone_ = false;

    // what's the need? can eliminate?
    GlobalCounter tobCountTotal_;
    GlobalCounter tobCount_;

    std::unique_ptr<MarketConnection::DataSource> pDataSource_;
    std::unique_ptr<MarketConnection::DataSource> pAdditionalDS_;
    std::unique_ptr<MarketConnection::Gateway> pGateway_;

    std::atomic_bool adminRunning_ = false;
    std::unique_ptr<AdminCmdServer> pAdmin_;
  };

} // namespace nblg


namespace std {
  template<>
  struct hash<nblg::NameSN> {
    std::size_t operator()(const nblg::NameSN &x) const {
      return x.toInt();
    }
  };
} // namespace std

