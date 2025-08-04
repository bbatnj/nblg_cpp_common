#pragma once

#include <atomic>
#include <vector>
#include <memory>

#include "LogMgr.h"
#include "PosMgr.h"
#include "InstrUniv.h"
#include "EngineCoreBase.h"
#include "NblgLib.h"
#include "Utilities.h"
#include "Simulation/utils.h"

namespace nblg {

namespace sim {

// encapsulation of trading engines
class Strategy {
public:
  Strategy(const Config& cfg, logging::Logger* lg, const InstrUniv& iu, const TradingStatusMgr& tsm)
      : cfg_(cfg), logger_(lg), instrUniv_(iu), tradingStatusMgr_(tsm) {
    // init dataBuffer and orderQ

    static constexpr int dataBufferSize = 65536 * 4;
    mdDataBuffer_.setSize(dataBufferSize, engine::Data::getDefault());
    pMDBufferWriter_ = mdDataBuffer_.getWriter();

    static constexpr int orderQueueSize = 32;
    pOrderQ_ = std::make_unique<nblg::OrderQueue>(orderQueueSize);
    pOrderQReader_ = pOrderQ_->getReader();

    static constexpr int orderUpdateQueueSize = 32;
    orderUpdateQ_.setSize(orderUpdateQueueSize, engine::Data::getDefault());
    pOrderUpdateWriter_ = orderUpdateQ_.getWriter();
  }

  void init() {
    // init ECs
    bool simMode = true;
    std::string startDate = cfg_.startDate;
    std::string endDate = cfg_.endDate;
    pUCTX_ = std::make_unique<engine::UniversalContext>(
      instrUniv_, tradingStatusMgr_, globalCounter_, logger_, mdDataBuffer_, orderUpdateQ_, buffer2_, simMode, startDate, endDate);
    engine::EngineConfig engineCFG;
    engineCFG.init(*pUCTX_, cfg_.nblgJson);
    pNblgLib_ = std::make_unique<nblg::NblgLib>(cfg_.nblgLibPath.c_str());
    engine::EngineCoreContext ecc = pNblgLib_->makeEngineCores(*pUCTX_, engineCFG);
    pEngineCores_ = std::move(ecc.engineCores);

    for (auto& ecb : pEngineCores_) {
      auto pOrderWriter = pOrderQ_->getWriter();
      ecb->setOrderWriter(std::move(pOrderWriter));
    }
  }

  // write into data buffer, waiting to be processed
  void onMsg(const nblg::engine::Data& d) { //RH:TODO replace this with writeAllowFail
    auto ts = d.getTs();
    ts_ = ts > ts_ ? ts : ts_;

    pMDBufferWriter_->write(d);

    // if_likely(d.isMDU()) {
    //   pMDBufferWriter_->write(d);
    // }
    // else if (d.isOrderUpdate()) {
    //   pOrderUpdateWriter_->write(d);
    // }
  }

  // process all data in buffer
  void runAllEngine() {
    // problem: how to get EC sync point of consuming data and writing order?
    for (auto& ec : pEngineCores_) {
      ec->runInSim();
    }
  }

  void onEngineUpdateThreadSafe(const EngineParamUpdate& epu) {
    for (auto& ec : pEngineCores_) {
      ec->onEngineUpdateThreadSafe(epu);
    }
  }

  std::optional<TsOrder> getOrder() {
    nblg::Order order;
    if (pOrderQReader_->read(order)) {

      switch (order.kind)
      {
      case Order::Kind::CANCEL_ORDER:
        return TsOrder(ts_ + cfg_.te2exchLatency.cancel, order);
      case Order::Kind::NEW_ORDER:
        return TsOrder(ts_ + cfg_.te2exchLatency.newOrder, order);
      default:
        throw std::runtime_error("unexpected order kind from sim stra");
      }
      //return {order};
    } else {
      return {};
    }
  }

private:
  const nblg::sim::Config& cfg_;
  logging::Logger* logger_;
  const InstrUniv& instrUniv_;
  const TradingStatusMgr& tradingStatusMgr_;
  TimeStamp ts_ = START_OF_TIME;

  GlobalCounter globalCounter_;
  std::unique_ptr<engine::UniversalContext> pUCTX_;
  std::unique_ptr<NblgLib> pNblgLib_;
  std::vector<std::unique_ptr<engine::EngineCoreBase>> pEngineCores_;
  engine::DataBuffer mdDataBuffer_;  // only use one buffer for efficiency
  engine::DataBuffer orderUpdateQ_; // placeholder
  engine::DataBuffer buffer2_; // placeholder
  std::unique_ptr<engine::DataBuffer::Writer> pMDBufferWriter_;
  std::unique_ptr<OrderQueue> pOrderQ_;
  std::unique_ptr<OrderQueue::Reader> pOrderQReader_;
  std::unique_ptr<engine::DataBuffer::Writer> pOrderUpdateWriter_;
};

} // end namespace sim

} // end namespace nblg
