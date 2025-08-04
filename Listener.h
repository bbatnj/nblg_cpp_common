#pragma once

#include <memory>
#include <vector>
#include <unordered_map>

#include <boost/lockfree/queue.hpp>
#include <boost/lockfree/spsc_queue.hpp>

#include "Utilities.h"
#include "InstrUniv.h"

namespace nblg {

namespace Listener {

template<typename DataType>
class QListener {
public:
  using Type = DataType;
  using QType = boost::lockfree::spsc_queue<DataType>;

  QListener(size_t n) :
          q_(n) {
  }

  virtual ~QListener() = default;

  class QWriter {
  public:
    using Type = DataType;

    void write(const DataType &data) {
      q_->push(data);
    }

    QWriter(QListener &listener) :
            q_(&listener.q_) {
      if (listener.writerGenerated) {
        throw std::runtime_error("QWriter already generated");
      }
      listener.writerGenerated = true;
    }

  private:
    QType *q_;
  };

  std::unique_ptr<QWriter> getWriter() {
    return std::make_unique<QWriter>(*this);
  }

  void push(const DataType &data) { // this will be deprecated. Use QWriter instead
    q_.push(data);
  }

  void processAll() {
    while (q_.pop(temp_)) {
      process(temp_);
    }
  }

  void processOne() {
    if (q_.pop(temp_))
      process(temp_);
  }

protected:
  virtual void process(const DataType &data) {}

  bool writerGenerated = false;

private:
  QType q_;
  DataType temp_;
};

using OrderQ = QListener<Order>;

}// end namespace Listener

using POrderWriter = std::unique_ptr<Listener::OrderQ::QWriter>;

template<typename... Cs>
class ECBase : public Cs ... {
public:
  ECBase(const UCTX& ctx, EngineId id, size_t sz...) :
    Cs(sz)...,
    engineId_(id), univ_(ctx.instrUniv),
    orderIdMgr_(ctx.orderIdMgr), logger_(ctx.logger)
    {}

  void setOrderWriter(POrderWriter &&pOrderWriter) {
    pOrderWriter_ = std::move(pOrderWriter);
  }

  template<int N>
  void run() {
    constexpr bool forever = (N == 0) ? true : false;

    for (size_t i = 0; i < N || forever; ++i) {
      (Cs::processAll(), ...);
      onProcessed();
    }
  }

  template<typename T>
  T &as() {
    return *static_cast<T *>(this);
  }

  void onTradingStatusUpdate(TradingStatus tradingStatus)  {
    currTradingStatus_.store(tradingStatus);
  }

  virtual ~ECBase() = default;

protected:
  virtual void onProcessed() {};
  EngineId engineId_;
  const InstrUniv &univ_;
  const GlobalCounter &orderIdMgr_;

  std::atomic<TradingStatus> currTradingStatus_;
  POrderWriter pOrderWriter_;
  shennong::logging::Logger &logger_;
};

using ToBListener = Listener::QListener<ToB>;
using PrintListener = Listener::QListener<Print>;
using BookDepthListener = Listener::QListener<BookDepth>;
using PosListener = Listener::QListener<Pos>;
using OrderUpdateListener = Listener::QListener<OrderUpdate>;

using EC_Standard = ECBase<PrintListener, ToBListener,  PosListener, OrderUpdateListener>;
using EC_TypeB    = ECBase<PrintListener, ToBListener,  PosListener, OrderUpdateListener, BookDepthListener>;

//RH:QListener is now OBSOLETE

}// end namespace nblg
