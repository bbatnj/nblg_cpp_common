#pragma once

#include <queue>
#include "IOrderBook.hpp"
#include "Utilities.h"
#include "LogMgr.h"

namespace nblg {

class L2Book : public IL2Book {

  using QTYPE = double;

  //bids = [0 ......... refPrice-1, refPrice, refPrice+1 ......]
  //asks = [0 ......... refPrice-1, refPrice, refPrice+1 ......]

  const int nLevels_;
  const double tickSize_;
  const double inverseTickSize_;
  const int refIdx_;
  const double refPrice_;
  std::vector<QTYPE> bids_;
  std::vector<QTYPE> asks_;
  std::atomic<int> bidIndex_;
  std::atomic<int> askIndex_;
  std::priority_queue<size_t, std::vector<size_t>, std::less<size_t> > nonEmptyBidPrices_;
  std::priority_queue<size_t, std::vector<size_t>, std::greater<size_t> > nonEmptyAskPrices_;
  //nblg::logging::Logger &logger_;

public:
  static constexpr size_t DEFAULT_LEVELS = 1024 * 1024 * 2;

  L2Book(double tickSize, size_t nLevels, double refPrice)//, nblg::logging::Logger &logger)
          : nLevels_(nLevels), tickSize_(tickSize),
            inverseTickSize_(1.0 / tickSize), refIdx_(nLevels / 2),
            refPrice_(refPrice), bids_(nLevels, 0.0), asks_(nLevels),
            bidIndex_(0), askIndex_(nLevels_ - 1)
            {

    reset();
  }

  void reset() {
    //very wide bid/ask such that book is never empty
    std::fill(bids_.begin(), bids_.end(), 0.0);
    std::fill(asks_.begin(), asks_.end(), 0.0);
    bids_[0] = 1.0e-5;
    asks_[nLevels_ - 1] = 1.0e-5;
    nonEmptyBidPrices_.push(0);
    nonEmptyAskPrices_.push(nLevels_ - 1);
    bidIndex_.store(0);
    askIndex_.store(nLevels_ - 1);
  }

  bool isValid() const override {
    return bidIndex_ != 0 and askIndex_ != nLevels_ -1;
  }

  void onLevel(const BookDepth &data) override {
    auto price = data.px;
    auto idx = px2idx(price);
    auto qty = data.qty;


    if (unlikely(idx < 0 || idx >= nLevels_)) {
      return;
    }

    if (data.sideSgn == SideSgn::BUY)
      onBidLevel_(idx, qty);
    else
      onAskLevel_(idx, qty);
  }

  double getRefPrice() const override {
    return refPrice_;
  }

  double getTickSize() const override {
    return tickSize_;
  }


  double getBidQtyByPx(double px) const override {
    auto idx = px2idx(px);
    return bids_.at(idx);
  }

  double getAskQtyByPx(double px) const override {
    auto idx = px2idx(px);
    return asks_.at(idx);
  }


  double getBidQty(int offset) const override {
    const auto absIdx = bidIndex_ - offset;
    auto res = bids_.at(absIdx);
    return res;
  }

  double getAskQty(int offset) const override {
    const auto absIdx = askIndex_ + offset;
    return asks_.at(absIdx);
  }

  double getBidPx(int offset) const override {
    auto z = refIdx_ - bidIndex_.load() + offset;
    return refPrice_ - z * tickSize_;
  }

  double getAskPx(int offset) const override {
    auto z = refIdx_ - askIndex_.load() - offset;
    return refPrice_ - z * tickSize_;
  }

private:

  void onBidLevel_(size_t idx, double qty) {
    const auto old = bids_[idx];
    bids_[idx] = qty;

    if (qty == 0) { // removing
      while (bids_[nonEmptyBidPrices_.top()] == 0) {
        nonEmptyBidPrices_.pop();
      }
    } else if (old == 0.0) { //adding, qty is already nonzero guranteed
      nonEmptyBidPrices_.push(idx);
    }

    bidIndex_.store(nonEmptyBidPrices_.top(), std::memory_order_seq_cst);
  }

  void onAskLevel_(size_t idx, double qty) {
    const auto old = asks_[idx];
    asks_[idx] = qty;

    if (qty == 0) { // removing
      while (asks_[nonEmptyAskPrices_.top()] == 0) {
        nonEmptyAskPrices_.pop();
      }
    } else if (old == 0.0) { //adding, o guranteed
      nonEmptyAskPrices_.push(idx);
    }

    askIndex_.store(nonEmptyAskPrices_.top(), std::memory_order_seq_cst);
  }


  size_t px2idx(double price) const {
    auto idx = refIdx_ +
               static_cast<int>(std::round((price - refPrice_) * inverseTickSize_));
    return idx;
  }

  double idx2px(int idx) const {
    return refPrice_ + (idx - refIdx_) * tickSize_;
  }

}; //end class OrderBook

}

