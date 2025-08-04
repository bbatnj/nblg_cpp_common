#pragma once

#include "Simulation/ISimExchange.h"
#include "Simulation/BaseMatchEngine.hpp"

namespace nblg {

namespace sim {

template <typename MatchEngineT>
class SimExchange : public ISimExchange
{
public:
  SimExchange(const nblg::sim::Config& cfg, logging::Logger* lg, const InstrUniv& iu, SimStraDataQ& straDataQ)
  : cfg_(cfg), logger_(lg), instrUniv_(iu), straDataQ_(straDataQ) {
  }

  void init() override
  {
    auto& symbols = cfg_.symbols;
    instrID2MatchEngine_.reserve(symbols.size() * 8);//TODO use perfect hashing

    for (unsigned i = 0; i < symbols.size(); ++i) {
      auto instr = symbols[i].name;
      auto id = instrUniv_.v2k(instr);
      instrID2MatchEngine_.emplace(id,
          std::make_unique<BaseMatchEngine>(instr, symbols[i].tickSize, symbols[i].refPx, *this));


      for (auto& e : instrID2MatchEngine_) {
        auto& id = e.first;
        auto& me = e.second;
        me->init(); //RH:TODO remove init in ME
      }
    }
  }

  void onMarketData(const engine::Data& msg) override
  {
    auto data = engine::Data(msg);
    ts_ = (ts_ > data.getTs() ? ts_ : data.getTs());
    switch (msg.type) {
      case engine::DataType::ToB:
        instrID2MatchEngine_.at(msg.toB.id)->onTob(msg.toB);
        data.adjTs(cfg_.exch2teLatency.data);
        straDataQ_.push(data);
        break;
      case engine::DataType::BookDepth:
        instrID2MatchEngine_.at(msg.bookDepth.id)->onDepth(msg.bookDepth);
        data.adjTs(cfg_.exch2teLatency.data);
        straDataQ_.push(data);
        break;
      case engine::DataType::Print:
        instrID2MatchEngine_.at(msg.print.id)->onPrint(msg.print);
        data.adjTs(cfg_.exch2teLatency.print);
        straDataQ_.push(data);
        break;
      default:
        throw std::runtime_error("unexpected message type");
    }
  }

  void onOrderReq(TimeStamp ts, const nblg::Order& order) override
  {
    ts_ = (ts_ > ts ? ts_ : ts);

    if (order.handle == 35)
    {
      int x = 0;
    }

    auto instrIdx = order.instrId;

    if (order.kind == Order::Kind::NEW_ORDER) {
      instrID2MatchEngine_.at(instrIdx)->onNewOrder(order);
    } else if (order.kind == Order::Kind::CANCEL_ORDER) {
      try
      {
        instrID2MatchEngine_.at(instrIdx)->onCancelOrder(order);
      }
      catch (const std::exception& e)
      {
        LOG_WARN("Error in canceling order handle: {} : {} ", order.handle, e.what());
      }
    } else {
      instrID2MatchEngine_.at(instrIdx)->onUpdateOrder(order);
    }
  }

  void notifyRej(const Order& order)
  {
    LOG_WARN("Rejecting order handle:{} ", order.handle);

    auto ts = ts_ + cfg_.exch2teLatency.fill;
    OrderUpdate ou(order, OrderUpdate::Status::Rejected, NAN, NAN, ts);
    auto data = engine::Data::fromOrderUpdate(ou);
    straDataQ_.push(data);
  }

  void notifyFill(const TEOrder& teOrder, double currentPos) override {
    auto px = teOrder.order.px;
    auto qty = teOrder.order.qty;
    auto ts = ts_ + cfg_.exch2teLatency.fill;

    OrderUpdate ou(teOrder.order, OrderUpdate::Status::Filled, px, qty, ts);
    auto data = engine::Data::fromOrderUpdate(ou);
    LOG_INFO("SimExchange::notifyFill - Pushing OrderUpdate: handle={}, instr={}, status=Filled, px={}, qty={}, ts={}", 
             ou.handle, teOrder.order.instrId.toInt(), px, qty, ts);
    straDataQ_.push(data);

    auto pos = Pos::make(ou.id, currentPos, Pos::Source::Order, ts);
    data = engine::Data::fromPos(pos);
    LOG_INFO("SimExchange::notifyFill - Pushing Position: handle={}, instr={}, pos={}, source=Order, ts={}",
         ou.handle, teOrder.order.instrId.toInt(), currentPos, ts);
    straDataQ_.push(data);
  }

  void notifyCancel(const TEOrder& teOrder) override
  {
    auto ts = ts_ + cfg_.exch2teLatency.cancel;
    OrderUpdate ou(teOrder.order, OrderUpdate::Status::Cancelled, NAN, NAN, ts);
    auto data = engine::Data::fromOrderUpdate(ou);
    straDataQ_.push(data);
  }

  void notifyOrderConfirm(const TEOrder& teOrder) override
  {
    auto ts = ts_ + cfg_.exch2teLatency.data;
    OrderUpdate ou(teOrder.order, OrderUpdate::Status::New, NAN, NAN, ts);
    auto data = engine::Data::fromOrderUpdate(ou);
    straDataQ_.push(data);
  }

  TimeStamp getTimeStamp() const override {
    return ts_;
  }

private:
  const nblg::sim::Config& cfg_;
  logging::Logger* logger_;
  const InstrUniv& instrUniv_;
  SimStraDataQ& straDataQ_;
  TimeStamp ts_;

  std::unordered_map<InstrId, std::unique_ptr<MatchEngineT >> instrID2MatchEngine_; // for each symbol
};


using SimExchange_v1 = SimExchange<BaseMatchEngine>;

} // end namespace sim

} // end namespace nblg
