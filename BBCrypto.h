#pragma once

#include "AdminCmd/AdminCmdServer.h"
#include "CryptoLib/LwsClient.h"
#include "EngineCoreBase.h"
#include "LogMgr.h"
#include "MPSCQueue.h"
#include "MarketConnection/Init.h"
#include "NblgLib.h"
#include "OrderMgr.h"
#include "PosMgr.h"
#include "SpinLock.h"

//#include <shennong/logger/logger.h>
#include <shennong/trading/common/Base.h>
#include <shennong/trading/Util.h>
#include <shennong/trading/Strategy/Strategy.h>

#include <atomic>
#include <json/json.h>
#include <string>
#include <thread>
#include <vector>

using namespace nblg;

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
}

namespace std {
  template<>
  struct hash<nblg::NameSN> {
    std::size_t operator()(const nblg::NameSN &x) const {
      return x.toInt();
    }
  };
}

namespace shennong::trading {
  //using Logger = shennong::logging::Logger;

  class BBCrypto final : public Strategy {
  public:
    struct Config {
      int marketDataQSize;
      int orderUpdateQSize;
      int orderQSize;
      int pinStart;
      int pinStep;
      std::string market;
      std::vector<std::string> vSymbol;
      std::vector<std::string> vSubscribeSymbol;

      std::string toStr() const { return ""; };
      static Config fromJson(const nlohmann::json& node);
    };

  public:
    explicit BBCrypto(const StrategyCommonParam& comm);
    ~BBCrypto();

    bool Init(StrategyCommonParam const& comm, Json::Value const& para, std::string& err);
    void Free();

    std::string GetVersion() override;
    void GetPredictionKeyList(std::vector<std::string>& list) override;
    void OnRecvDayBegin(RecvDayBeginContext& context) override;
    void OnRecvQuote(RecvQuoteContext& context) override;
    void OnRecvTransaction(RecvTransactionContext& context) override;
    void OnRecvDepth(RecvDepthContext& context) override;
    void OnRecvOrderUpdate(RecvOrderUpdateContext& context) override;
    void OnRecvPositionUpdate(RecvPositionUpdateContext& context) override;
    void OnTimer(RecvOnTimerContext& context) override;
    bool OnModifyCmd(RecvModifyCmdContext& context) override;
    bool OnControlCmd(RecvControlCmdContext& context, std::string& errorMsg) override;

    bool onAdminCmd(const nlohmann::json& node);
    void OnTimerCheck();
    void OnRecvParquetData(const engine::Data& data);
    const InstrUniv& getInstrUniv() const;
    void fillOrderUpdate(OrderUpdate& ou, long orderId);
    void setInitQryPosDone();

  private:
    void startProcessOrderThread(MarketConnection::MarketName name, int pinIdx);
    void startAdminCmdServerThread(int pinIdx);
    void processOrderQueueSN(const nblg::Order& order);
    void processOrderInSim();
    void writePosition(const char* symbol, const Position* pos, Pos::Source source);
    void updateTradingStatus(const TradingStatusParam& tsp);
    void regSigTimerEvent(unsigned);

  private:
    nblg::MarketConnection::MarketName marketName_;
    std::unique_ptr<engine::UniversalContext> pUCTX_;
    std::unique_ptr<nblg::NblgLib> pNblgLib_;
    std::vector<std::unique_ptr<engine::EngineCoreBase>> pEngineCores_;

    TradingStatusMgr tradingStatusMgr_;
    InstrUniv instrUniv_;
    InstrUniv subscribeInstrUniv_;
    GlobalCounter globalCounter_;
    //shennong::logging::Logger& logger_;
    logging::Logger& logger_;
    RecvResidentContext& ctx_;

    std::atomic_bool processingSnapshot_ = false;

    engine::DataBuffer marketDataQ_;
    engine::DataBuffer orderUpdateQ_;
    engine::DataBuffer additionalQ_;
    std::unique_ptr<OrderQueue> pOrderQ_;

    std::unique_ptr<engine::DataBuffer::Writer> pMarketDataWriter_;
    std::unique_ptr<engine::DataBuffer::Writer> pOrderUpdateWriter_;
    std::unique_ptr<OrderQueue::Reader> pOrderQReader_;

    SpinLock spinlock_;
    nblg::OrderMgr orderMgr_;
    nblg::PosMgr posMgr_;

    std::atomic_bool orderQRunning_ = false;

    std::atomic_int positionUpdateSymbolCount = 0;
    // TimeStamp prevQryPosTime_{};
    std::atomic_bool initQryPosDone_ = false;

    bool simMode_ = false;
    bool earlyReturnSN_ = false;

    GlobalCounter tobCountTotal_;
    GlobalCounter tobCount_;

    std::unique_ptr<MarketConnection::DataSource> pDataSource_;
    std::unique_ptr<MarketConnection::Gateway> pGateway_;

    std::atomic<nblg::TimeStamp> lastTS_ {0};
    static inline TimeStamp alertThreshold_ {30}; // seconds, for market data

    std::atomic_bool adminRunning_ = false;
    std::unique_ptr<AdminCmdServer> pAdmin_;
  };

}

