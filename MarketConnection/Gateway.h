#pragma once

#include "EngineCoreBase.h"
#include "LogMgr.h"
#include "MarketConnection/Utils.h"
#include "PosMgr.h"

namespace nblg {

namespace MarketConnection {

struct GatewayCTX {
  int pinIdx;
  const InstrUniv& instrUniv;
  TradingStatusMgr& tradingStatusMgr;
  engine::DataBuffer::Writer* pDataWriter;  // write into order update Q
  PosMgr& posMgr;
  std::atomic_bool& initQryPosDone;
  std::string exchInfoPath;
  int leverage = 5;

  GatewayCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p, std::atomic_bool& d, const std::string& ei)
      : pinIdx(pin), instrUniv(i), tradingStatusMgr(t), pDataWriter(w), posMgr(p), initQryPosDone(d), exchInfoPath(ei) {
  }
};

class Gateway {
protected:
  int pinIdx_ = -1;
  ConnectionStatus status_ = ConnectionStatus::Disconnected;
  nblg::logging::Logger* logger_;
  TradingStatusMgr& tradingStatusMgr_;
  engine::DataBuffer::Writer* pDataWriter_;
  PosMgr& posMgr_;
  std::atomic_bool& initQryPosDone_;
  SpinLock spinlock_;
  int leverage_;

public:
  Gateway(const GatewayCTX& ctx)
    : pinIdx_(ctx.pinIdx),
      logger_(nblg::logging::getLogger()),
      tradingStatusMgr_(ctx.tradingStatusMgr),
      pDataWriter_(ctx.pDataWriter),
      posMgr_(ctx.posMgr),
      initQryPosDone_(ctx.initQryPosDone),
      leverage_(ctx.leverage) {
  }

  virtual ~Gateway() = default;

  virtual void start() = 0;
  virtual void stop() = 0;
  virtual void restart() = 0;

  virtual bool newOrder(const nblg::Order& order) = 0;
  virtual bool cancelOrder(const nblg::Order& order) = 0;
  virtual void cancelAll() = 0;
  virtual void queryPosition() = 0;
  virtual void onIdle() = 0; // sporadically check some other stuff, like keep-alive

  virtual void setRemoteClosed() {
    status_ = ConnectionStatus::RemoteClosed;
  }

  virtual void processOrder(const nblg::Order& order) {
    switch (order.kind) {
    case nblg::Order::Kind::NEW_ORDER: {
      newOrder(order);
      break;
    }
    case nblg::Order::Kind::CANCEL_ORDER: {
      cancelOrder(order);
      break;
    }
    default:
      LOG_ERROR("Unknown kind handle={}", order.handle);
      break;
    }
  }
};

} // namespace MarketConnection

} // namespace nblg
