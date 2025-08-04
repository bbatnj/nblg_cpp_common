#pragma once

#include <utility>
#include <map>
#include <string>

#include "Simulation/utils.h"

namespace nblg {

namespace sim {

/*
implemented using std::map
since rb-tree does not hash, we are safe to use PXT as key, as long as it could be compared
TODO: increase efficiency using other implementation
*/
class OrderBook {
public:
  bool hasAsk() const {
    return mapAsks_.empty();
  }
  bool hasBid() const {
    return mapBids_.empty();
  }
  std::pair<PXT, QT> getBestAsk() const {
    return *mapAsks_.cbegin();
  }
  std::pair<PXT, QT> getBestBid() const {
    return *mapBids_.crbegin();
  }
  QT getAskQty(PXT px) const {
    return getQty(mapAsks_, px);
  }
  QT getBidQty(PXT px) const {
    return getQty(mapBids_, px);
  }
  void updateAsk(PXT px, QT qty) {
    mapAsks_[px] = qty;
  }
  void updateBid(PXT px, QT qty) {
    mapBids_[px] = qty;
  }
  void reduceAsk(PXT px, QT qty) {
    reduce(mapAsks_, px, qty);
  }
  void reduceBid(PXT px, QT qty) {
    reduce(mapBids_, px, qty);
  }
  std::string toStr() const {
    std::string s("OrderBook: {'bids': [");
    for (const auto &[px, qty] : mapBids_) {
      s += std::to_string(px) + ": " + std::to_string(qty) + ", ";
    }
    s += "], 'asks': [";
    for (const auto &[px, qty] : mapAsks_) {
      s += std::to_string(px) + ": " + std::to_string(qty) + ", ";
    }
    s += "]}";
    return s;
  }

private:
  // {px: qty}
  std::map<PXT, QT> mapBids_;
  std::map<PXT, QT> mapAsks_;
  // TODO: add bestBid, bestAsk may improve efficiency

  QT getQty(const std::map<PXT, QT> &mp, PXT px) const {
    auto it = mp.find(px);
    return it == mp.end() ? 0 : it->second;
  }

  void reduce(std::map<PXT, QT>& mp, PXT px, QT qty) {
    auto it = mp.find(px);
    if (it == mp.end()) return;
    if (it->second < qty)
      mp.erase(it);
    else
      it->second -= qty;
  }
};

} // end namespace sim

} // end namespace nblg