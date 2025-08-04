#pragma once

#include <ctime>
#include <filesystem>
#include <iostream>
#include <optional>
#include <utility>
#include <queue>
#include <string>
#include <memory>
#include <variant>
#include <vector>

#include "Simulation/EventMgr.h"
#include "Simulation/DataReplayer.h"
#include "Simulation/SimExchange.h"
#include "Simulation/SimStrategy.h"
#include "Simulation/utils.h"
#include "Utilities.h"
#include "LogMgr.h"

namespace nblg {

namespace sim {

// assemble components together
template<typename ExchT>
class NblgCryptoSim {
 public:
  NblgCryptoSim(const Config& cfg);
  void run();
  void onTimer(TimeStamp ts);

 private:
  logging::Logger* logger_;
  const Config& cfg_;
  TradingStatusMgr tradingStatusMgr_;
  InstrUniv instrUniv_;

  TimeStamp lastInterruptTs_;

  // Capacity should be large enough to hold orders/msgs within latencyNsOneway
  // use power of 2 for efficiency
  static constexpr int SIM_Q_SIZE = 1024;
  RingBuffer<TsOrder, SIM_Q_SIZE> orderQ_;
  SimStraDataQ straDataQ_; //TODO reserve buffer for straDataQ_

  // components
  EventMgr eventMgr_;
  DataReplayer replayer_;
  ExchT exch_;
  Strategy stra_;

  // Tracking last seen ToB prices for logging
  //std::unordered_map<int, std::pair<double, double>> lastToBPrices_;
};

template<typename T>
NblgCryptoSim<T>::NblgCryptoSim(const Config& cfg)
    : logger_(logging::getLogger()), cfg_(cfg),
      orderQ_({0, Order()}), straDataQ_(),
      replayer_(cfg, logger_, instrUniv_),
      exch_(cfg, logger_, instrUniv_, straDataQ_),
      stra_(cfg, logger_, instrUniv_, tradingStatusMgr_) {

  // init main data source instrUniv_
  int idx = 0;
  for (const auto& sym : cfg.symbols) {
    instrUniv_.add(InstrId(idx), sym.name);
    LOG_INFO("Init instrUniv {}={}", idx, sym.name);
    ++idx;
  }
  // init additional instrUniv_
  for (const auto& ds : cfg.additional) {
    for (const auto& sym : ds.symbols) {
      instrUniv_.add(InstrId(idx), sym.name);
      LOG_INFO("Init instrUniv {}={}", idx, sym.name);
      ++idx;
    }
  }

  // after instrUniv
  replayer_.init();
  exch_.init();
  stra_.init();

  //initial zero pos
  for (auto& item : instrUniv_.getAllByKey()) {
    auto& instrId = item.first;
    engine::Data data = {
      .type = engine::DataType::Pos,
      .pos = Pos::make(instrId, 0, Pos::Source::Query)
    };
    stra_.onMsg(data);
  }

  TradingStatus status =  TradingStatus::MARKET_OPEN | TradingStatus::ALLOW_TRADING | TradingStatus::ALLOW_OPEN_POSITION;
  LOG_INFO("set TradingStatus {}", static_cast<int>(status));
  tradingStatusMgr_.setStatus(status);

  auto nowTp = StringToTimePoint(cfg_.startDate);
  TimeStamp now = std::chrono::duration_cast<std::chrono::nanoseconds>(nowTp.time_since_epoch()).count();
  eventMgr_.loadFromCSV(cfg_.eventsCSVPath, now);
}

template<typename exchT>
void NblgCryptoSim<exchT>::run()
{
  auto dataIncoming = replayer_.get();
  if (!dataIncoming.has_value()) [[unlikely]]
    throw std::runtime_error("No Data Found");

  //incomingTs from exchange's point of view. it shall be exchange Timestamp
  while (true)
  {
    auto exchTimestamp = exch_.getTimeStamp();
    auto incomingTs = dataIncoming.value().data.getTs();

    //FIX ME, this needs to be on the strategy side
    if_unlikely(incomingTs >= cfg_.timerInteval + lastInterruptTs_)
    {
      onTimer(exchTimestamp);
      lastInterruptTs_ = exchTimestamp;
    }

    //process orders, and run stra till incomingTs
    while (orderQ_.size() || straDataQ_.size())
    {
      auto orderQSize = orderQ_.size();
      auto straDataQSize = straDataQ_.size();

      auto orderQts = orderQ_.size() ? orderQ_.front().first : END_OF_TIME;
      auto straDataQts = straDataQ_.size() ? straDataQ_.top().getTs() : END_OF_TIME;



      //time from exchange point view not yet reached order Q and stra Data Q
      if (orderQts >= incomingTs and straDataQts >= incomingTs)
        break;

      if (orderQts < straDataQts)
      {
        //Exch processing an order
        auto& x = orderQ_.front().second;
        exch_.onOrderReq(orderQts, x);
        orderQ_.pop();
      }
      else
      {
        //Stra processing all data on same timestamp
        while (straDataQ_.size() && straDataQts == straDataQ_.top().getTs())
        {
          auto& x = straDataQ_.top();
          
          // Log fill events (OrderUpdate)
          if (x.isOrderUpdate()) {
            LOG_INFO("NblgCryptoSim - Processing OrderUpdate: handle={}, instr={}, status={}, px={}, qty={}, ts={}",
                    x.orderUpdate.id.toInt(), x.orderUpdate.id.toInt(),
                    static_cast<int>(x.orderUpdate.status), // Converting enum to int for logging
                    x.orderUpdate.lastFilledPx, x.orderUpdate.lastFilledQty, x.orderUpdate.ts);
          }
          
          // Log ToB changes with price differences
          // if (x.type == engine::DataType::ToB) {
          //   InstrId instrId = x.toB.id;
          //   double bidPx = x.toB.bpx;
          //   double askPx = x.toB.apx;
            
            // auto it = lastToBPrices_.find(instrId.toInt());
            // if (it == lastToBPrices_.end() ||
            //     it->second.first != bidPx ||
            //     it->second.second != askPx) {
            //
            //   LOG_INFO("NblgCryptoSim - Processing ToB change: instr={}, bid={}, ask={}, bidQty={}, askQty={}, ts={}",
            //           instrId.toInt(), bidPx, askPx, x.toB.bq, x.toB.aq, x.toB.ts);
            //
            //   // Update last seen prices
            //   lastToBPrices_[instrId.toInt()] = {bidPx, askPx};
            // }
          // }

          // if (x.isPosUpdate())
          // {
          //   LOG_INFO("Pos Data ts:{} pos:{}", nano2str(x.getTs()), x.pos.position);
          // }

          stra_.onMsg(x);
          straDataQ_.pop();
        }

        //run stra
        stra_.runAllEngine();

        //get orders from stra
        do
        {
          auto order = stra_.getOrder();

          if (not order.has_value())
            break;

          orderQ_.push(order.value());
        } while (true);

      }
    }

    //now we exhausted feasible data in orderQ and dataQ,
    //exch process new data
    //
    //int batchOffset = 0;
    do {
      auto& d = dataIncoming.value().data;
      //d.adjTs(batchOffset++);
      exch_.onMarketData(d);

      dataIncoming = replayer_.get(); //prepare for next one
      if_unlikely (!dataIncoming.has_value()) //no more data
        return;

      incomingTs = dataIncoming.value().data.getTs();

    } while (incomingTs == exch_.getTimeStamp()); //continue for same batch of data
  }
}

template<typename T>
void NblgCryptoSim<T>::onTimer(TimeStamp now) {

  if (eventMgr_.hasAvailEvent(now)) {
    const auto [first, last] = eventMgr_.getAvailEvents(now);
    for (auto it = first; it != last; ++it) {
      LOG_INFO("eventMgr: {}", it->toString());
      if (it->key == "tradingStatus") {
        auto& status = std::get<std::string>(it->value);
        LOG_WARN("eventMgr set TradingStatus {}", status);
        tradingStatusMgr_.onEventUpdate(status);
      } else if (it->key == "engineUpdate") {
        auto& filepath = std::get<std::string>(it->value);
        auto content = getJsonFromFile(filepath);
        EngineParamUpdate epu(content.at("strategy"));
        LOG_WARN("eventMgr set EngineParamUpdate {}", epu.toString());
        stra_.onEngineUpdateThreadSafe(epu);
      } else {
        LOG_INFO("unexpected event key!");
      }
    }
    eventMgr_.erase(first, last);
  }

}

} // end namespace sim

} // end namespace nblg
