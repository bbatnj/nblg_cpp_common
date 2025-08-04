#pragma once

#include "EngineCoreBase.h"
#include "InstrUniv.h"
#include "LogMgr.h"
#include "MarketConnection/Utils.h"
#include "Utilities.h"

namespace nblg {

namespace MarketConnection {

struct DataSourceCTX {
  int pinIdx;
  const InstrUniv& instrUniv;
  TradingStatusMgr& tradingStatusMgr;
  // write into market data Q
  engine::DataBuffer::Writer* writer;
  GlobalCounter& tobCountTotal;
  GlobalCounter& tobCount;

  DataSourceCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, GlobalCounter& c1, GlobalCounter& c2)
      : pinIdx(pin), instrUniv(i), tradingStatusMgr(t), writer(w), tobCountTotal(c1), tobCount(c2) {
  }
};

class DataSource {
protected:
  int pinIdx_ = -1;
  ConnectionStatus status_ = ConnectionStatus::Disconnected;
  nblg::logging::Logger* logger_;
  TradingStatusMgr& tradingStatusMgr_;
  engine::DataBuffer::Writer* pDataWriter_;
  GlobalCounter& tobCountTotal_;
  GlobalCounter& tobCount_;
  std::atomic<nblg::TimeStamp> lastTS_ {0};
  static constexpr TimeStamp alertThreshold_ {30};

public:
  DataSource(const DataSourceCTX& ctx)
      : pinIdx_(ctx.pinIdx),
        logger_(nblg::logging::getLogger()),
        tradingStatusMgr_(ctx.tradingStatusMgr),
        pDataWriter_(ctx.writer),
        tobCountTotal_(ctx.tobCountTotal),
        tobCount_(ctx.tobCount) {
  }

  virtual ~DataSource() = default;

  virtual void start() = 0;
  virtual void stop() = 0;
  virtual void restart() = 0;

  // be sure to set lastTS before the first checkConnection()
  virtual void onMarketOpen() {
    lastTS_.store(getEpochNs());
  }

  virtual void checkConnection() { // may run in another thread !!
    bool isMarketOpen = tradingStatusMgr_.isMarketOpen();
    if_unlikely (!isMarketOpen) {
      return;
    }
    auto last = lastTS_.load();
    auto nowNano = getEpochNs();
    if (nowNano > last + alertThreshold_ * ONE_SEC_IN_NANO) {
      LOG_ERROR("Critical! No MD upate for {} secs! Market connection restarting!", alertThreshold_);
      LOG_ERROR("now {}, last {}", nowNano, last);
      restart();
    }
  }
};

} // namespace MarketConnection

} // namespace nblg
