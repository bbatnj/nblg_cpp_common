#pragma once

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/lockfree/spsc_queue.hpp>

#ifndef USE_COUTLOGGER
#define USE_COUTLOGGER
#endif
#include "agarchive/agarchive_processeddatareader.h"

#include "LogMgr.h"
#include "Utilities.h"                
#include "EngineCoreBase.h"           
#include "InstrUniv.h"
#include "Simulation/utils.h"         
#include "Simulation/DataReplayer.h"  

namespace nblg { namespace sim {

namespace detail {
  using mdn = illuminati::md;

  inline bool isTrade(const illuminati::md::MarketUpdateNew& md) {
    const auto t = md.m_updateType;
    return t == mdn::MDUPDTYPE_TRADE
        || t == mdn::MDUPDTYPE_TRADE_INFO
        || t == mdn::MDUPDTYPE_TRADE_IMPLIED
        || t == mdn::MDUPDTYPE_OFFBOOK_TRADE;
  }

  inline bool isBookChange(const illuminati::md::MarketUpdateNew& md) {
    switch (md.m_updateType) {
      case mdn::MDUPDTYPE_ADD: case mdn::MDUPDTYPE_MODIFY: case mdn::MDUPDTYPE_DELETE:
      case mdn::MDUPDTYPE_INTERNAL_DELETE: case mdn::MDUPDTYPE_BOOKRESET:
      case mdn::MDUPDTYPE_DELETEFROM: case mdn::MDUPDTYPE_DELETETHRU:
      case mdn::MDUPDTYPE_OVERLAY: case mdn::MDUPDTYPE_SMART_BEGIN:
      case mdn::MDUPDTYPE_AGG_INFO: case mdn::MDUPDTYPE_TOP_PRICE_QTYS:
        return true;
      default: return false;
    }
  }

  inline engine::Data makePrint(const illuminati::md::MarketUpdateNew& md) {
    engine::Data d = engine::Data::getDefault();
    d.type = engine::DataType::Print;
    d.print = Print{
      md.exchangeTs(),
      md.m_lastTradedPrice,
      static_cast<double>(md.m_lastTradedQuantity),
      InstrId{md.m_tokenId},
      static_cast<SideSgn>(md.getUpdateSide())
    };
    return d;
  }

  inline std::optional<engine::Data> makeBookDepth(const illuminati::md::MarketUpdateNew& md) {
    if (!isBookChange(md)) return std::nullopt;
    const int lvl = md.m_updateLevel;
    if (lvl < 0) return std::nullopt;

    const bool isBid = (md.m_side == 'B');
    double px = std::numeric_limits<double>::quiet_NaN();
    double qty = 0.0;

    if (isBid) {
      if (md.m_validBids <= lvl) return std::nullopt;
      px  = md.m_bidUpdates[lvl].price;
      qty = static_cast<double>(md.m_bidUpdates[lvl].quantity);
    } else {
      if (md.m_validAsks <= lvl) return std::nullopt;
      px  = md.m_askUpdates[lvl].price;
      qty = static_cast<double>(md.m_askUpdates[lvl].quantity);
    }

    engine::Data d = engine::Data::getDefault();
    d.type = engine::DataType::BookDepth;
    d.bookDepth = BookDepth{
      md.exchangeTs(),
      px,
      qty,
      InstrId{md.m_tokenId},
      (isBid ? static_cast<SideSgn>(+1) : static_cast<SideSgn>(-1)),
      (md.m_feedType == mdn::FEED_SNAPSHOT)
    };
    return d;
  }

  inline std::optional<engine::Data> makeToB(const illuminati::md::MarketUpdateNew& md) {
    const bool hasBid = (md.m_validBids > 0);
    const bool hasAsk = (md.m_validAsks > 0);
    if (!hasBid && !hasAsk) return std::nullopt;

    engine::Data d = engine::Data::getDefault();
    d.type = engine::DataType::ToB;
    d.toB = ToB{
      md.exchangeTs(),
      hasBid ? md.m_bidUpdates[0].price    : std::numeric_limits<double>::quiet_NaN(),
      hasAsk ? md.m_askUpdates[0].price    : std::numeric_limits<double>::quiet_NaN(),
      hasBid ? static_cast<double>(md.m_bidUpdates[0].quantity) : 0.0,
      hasAsk ? static_cast<double>(md.m_askUpdates[0].quantity) : 0.0,
      InstrId{md.m_tokenId},
      0
    };
    return d;
  }

  inline TimeStamp dataTs(const engine::Data& d) {
    switch (d.type) {
      case engine::DataType::ToB:       return d.toB.ts;
      case engine::DataType::BookDepth: return d.bookDepth.ts;
      case engine::DataType::Print:     return d.print.ts;
      default:                          return END_OF_TIME;
    }
  }
} // namespace detail


class DataReplayerAgArchive {
 public:
  struct Options {
    std::vector<std::string> argv; // full argv for StartSequenced (custom args start at index 6)
    bool     isAdditional{false};
    int64_t  latencyNs{0};         // per-source latency
  };

  DataReplayerAgArchive(const Config& cfg,
                        logging::Logger* lg,
                        const InstrUniv& iu,
                        Options opts)
      : cfg_(cfg), logger_(lg), instrUniv_(iu), opts_(std::move(opts)) {
    argvPtrs_.reserve(opts_.argv.size());
    for (auto& s : opts_.argv) argvStore_.push_back(s);
    for (auto& s : argvStore_) argvPtrs_.push_back(const_cast<char*>(s.c_str()));
    start_();
  }

  bool hasNext() {
    fillLookahead_();
    return lookahead_.has_value();
  }

  TimeStamp peekNextTs() {
    fillLookahead_();
    if (!lookahead_) return END_OF_TIME;
    return detail::dataTs(lookahead_->data);
  }

  std::optional<ReplayData> popNext() {
    fillLookahead_();
    if (!lookahead_) return std::nullopt;
    auto out = std::move(*lookahead_);
    lookahead_.reset();
    return out;
  }

  ~DataReplayerAgArchive() {
    if (worker_.joinable()) worker_.join();
  }

 private:
  using Ring = boost::lockfree::spsc_queue<ReplayData, boost::lockfree::capacity<(8192)>>;

  void start_() {
    if (started_.exchange(true)) return;

    worker_ = std::thread([this] {
      auto pushSpin = [this](engine::Data&& d) {
        if (opts_.latencyNs) d.adjTs(opts_.latencyNs);
        ReplayData rd;
        rd.isAdditional = opts_.isAdditional;
        rd.data = std::move(d);
        while (!ring_.push(rd)) { }
      };

      auto visitor = [this, &pushSpin](const illuminati::md::MarketUpdateNew* md) {
        if (detail::isTrade(*md))                 pushSpin(detail::makePrint(*md));
        if (auto bd = detail::makeBookDepth(*md)) pushSpin(std::move(*bd));
        if (auto tb = detail::makeToB(*md))       pushSpin(std::move(*tb));
      };

      (void) alphagrep::agarchive::processeddatareader::StartSequenced(
        static_cast<int>(argvPtrs_.size()), argvPtrs_.data(), visitor);

      done_.store(true, std::memory_order_release);
    });
  }

  void fillLookahead_() {
    if (lookahead_) return;
    ReplayData tmp;
    if (ring_.pop(tmp)) {
      lookahead_ = std::move(tmp);
      return;
    }
    if (done_.load(std::memory_order_acquire)) {
      lookahead_.reset();
    }
  }

  const Config& cfg_;
  logging::Logger* logger_;
  const InstrUniv& instrUniv_;
  const Options opts_;

  std::atomic<bool> started_{false};
  std::atomic<bool> done_{false};
  std::thread worker_;

  Ring ring_;
  std::optional<ReplayData> lookahead_;

  std::vector<std::string> argvStore_;
  std::vector<char*> argvPtrs_;
};

}} // namespace nblg::sim
