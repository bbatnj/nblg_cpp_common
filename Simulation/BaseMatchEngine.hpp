#pragma once

#include <vector>
#include <string>
#include <functional>
#include <queue>

#include "Utilities.h"
#include "Simulation/utils.h"
#include "Simulation/ISimExchange.h"
#include "OrderBook/L2BookBuilder.hpp"

namespace nblg {

namespace sim {

using PX_IN_TICK = long;

class BaseMatchEngine
{
  //TODO : only suport GTX order, no partial fill,
  //not considering qpos,
  //order on the same px will NOT execute,
  //no support IOC
  struct PxOrderHandle {
    PX_IN_TICK px;
    OrderHandle orderHandle;

    PxOrderHandle(const PX_IN_TICK price, const OrderHandle handle) {
      px = price;
      orderHandle = handle;
    }

    bool operator < (const PxOrderHandle& rhs) const {
      return px < rhs.px;
    }

    bool operator > (const PxOrderHandle& rhs) const {
      return px > rhs.px;
    }
  };

  template<typename COMP1, typename COMP2> //less for ask side, and greater for bid side
  class PerSide { //this can be improved with unordermap + priority queue
  public:

    void setMatchEngine(BaseMatchEngine& me)
    {
      pMatchEngine_ = &me;
    }

    void onNewOrder(const Order &order, double sizeAhead)
    {
      if (orders_.count(order.handle))
        throw std::runtime_error("order handle already exist");

      switch(order.tif) {
        case Order::TimeInForce::GTX:
          TEOrder teOrder(order, sizeAhead);
          orders_.emplace(order.handle, teOrder);

          auto px_in_tick = pMatchEngine_->px2tick(order.px);
          auto ph = PxOrderHandle(px_in_tick, order.handle);

          pxHeap_.push(PxOrderHandle(ph));
          break;

        // case Order::TimeInForce::IOC:
        //   while (pxHeap_.size() && !comp2_(pxHeap_.top().px, pMatchEngine_->px2tick(order.px)))
        //
        //   break;
      }
    }

    void onCancelOrder(const Order &order) {
      //if (!orders_.count(order.handle))
      //  "cancelling order not exist";
      if (!orders_.count(order.handle))
      {
        throw std::runtime_error("cancelling order not found for" + std::to_string(order.handle));
      }

      pMatchEngine_->notifyCancel(orders_.at(order.handle));
      orders_.erase(order.handle);
    }

    void onUpdateOrder(const Order &order) {
      throw std::runtime_error("update order not implemented");
    }

    void fillTillInclusive(double px) {
      auto pxInTick = pMatchEngine_->px2tick(px);
      //eg. for selling order: !(100 > 99) -> ! true -> false  -> no fill
      //        selling order: !(100 > 100) -> ! false -> true ->    fill
      //        selling order: !(100 > 101) -> ! false -> true ->    fill
      while (pxHeap_.size() && !comp2_(pxHeap_.top().px, pxInTick))
      {
        auto h = pxHeap_.top().orderHandle;

        pxHeap_.pop();
        if (orders_.count(h))
        {
          pMatchEngine_->notifyFill(orders_.at(h));
          orders_.erase(h);
        }
      }
    };

  private:
    std::unordered_map<OrderHandle, TEOrder> orders_;
    std::priority_queue<PxOrderHandle, std::vector<PxOrderHandle>, COMP1> pxHeap_;
    COMP2 comp2_;

    BaseMatchEngine* pMatchEngine_;
  };

public:
  BaseMatchEngine(const std::string instr, float tickSize, double refPrice, ISimExchange& exchange)
    : instr_(instr), tickSize_(tickSize), invTickSize_(1.0 / tickSize), refPrice_(refPrice), pExchange_(&exchange) {
  }

  virtual void init() ;
  virtual void onDepth(const BookDepth& data) ;
  virtual void onPrint(const Print& data) ;
  virtual void onTob(const ToB& data) ;
  virtual void onNewOrder(const Order& order) ;
  virtual void onCancelOrder(const Order& order) ;
  virtual void onUpdateOrder(const Order& order) ;
  virtual ~BaseMatchEngine() = default;

protected:
  bool isValidNewOrder(const Order& order) const {

    if (!std::isfinite(bid0_) || !std::isfinite(ask0_) || order.qty <= 0.0)
      return false;

    //if GTX order, buy canNOT exceed ask0, sell canNOT below bid0
    if (order.tif == Order::TimeInForce::GTX) {
      bool flag = (order.side == SideSgn::BUY && order.px >= (ask0_ - tickSize_ / 2)) ||
        (order.side == SideSgn::SELL && order.px <= (bid0_ + tickSize_ / 2));
        return !flag;
    }

    //if IOC order, buy canNOT below bid0, sell canNOT above ask0
    if (order.tif == Order::TimeInForce::IOC)
    {
      bool flag = (order.side == SideSgn::BUY && order.px <= (bid0_ + tickSize_ / 2)) ||
        (order.side == SideSgn::SELL && order.px >= (ask0_ - tickSize_ / 2));
        return !flag;
    }

    return false;
  }

  PX_IN_TICK px2tick(double px) const
  {
    return std::lround(px * invTickSize_);
  }

  void notifyRej(const Order& order)
  {
    pExchange_->notifyRej(order);
  }

  void notifyFill(const TEOrder& teOrder) {
    auto side = (teOrder.order.side == SideSgn::BUY ? 1 : -1);
    position_ += side * teOrder.order.qty;
    pExchange_->notifyFill(teOrder, position_);
  }

  void notifyCancel(const TEOrder& teOrder) {
    pExchange_->notifyCancel(teOrder);
  }

  void notifyOrderConfirm(const TEOrder& teOrder)
  {
    pExchange_->notifyOrderConfirm(teOrder);
  }

  double bid0_ = NAN;
  double ask0_ = NAN;

  std::string instr_;
  const float tickSize_;
  const float invTickSize_;
  const float refPrice_;
  double position_ = 0.0;

  std::unique_ptr<L2BookBuilder> pL2BookBuilder_;

  PerSide<std::greater<PxOrderHandle>, std::greater<PX_IN_TICK> > askSide_;
  PerSide<std::less<PxOrderHandle>, std::less<PX_IN_TICK> > bidSide_;
  ISimExchange* pExchange_;
};



}}