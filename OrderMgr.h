#pragma once

#include "LogMgr.h"
#include "Utilities.h"

#include <shennong/trading/common/Base.h>
#include <shennong/trading/Util.h>
#include <shennong/trading/Strategy/Strategy.h>

#include <unordered_map>
#include <unordered_set>

namespace nblg {

// keep track of each order status
// re-send cancel when EC has send cancel, while SN or exchange failed to cancel anyway
// TODO: subscribe to dataBufferQ and orderQ, run in an standalone thread?
class OrderMgr {
public:
  struct OrderDetail {
    OrderHandle handle;
    EngineId engineId;
    OrderUpdate::Status status = OrderUpdate::Status::PendingNew;
    TimeStamp cancelAt = 0;

    OrderDetail(OrderHandle hd, EngineId eid) : handle(hd), engineId(eid) {}
  };

  OrderMgr(shennong::trading::RecvResidentContext& ctx)
      : logger_(logging::getLogger()), ctx_(ctx) {
  }

  void setMaxWaitSec(int seconds) {
    maxWaitSec_ = seconds;
  }

  void insert(long snId, const Order& order) {
    orderMp_.emplace(snId, OrderDetail(order.handle, order.engineId)); // default status=PendingNew
    orderMpRev_.emplace(order.handle, snId);
  }

  long recordCancelTs(OrderHandle handle) {
    long snId = orderMpRev_.at(handle);
    auto tp = std::chrono::system_clock::now();
    orderMp_.at(snId).cancelAt = std::chrono::duration_cast<std::chrono::nanoseconds>(tp.time_since_epoch()).count();
    return snId;
  }

  bool existSNId(long snId) {
    return orderMp_.find(snId) != orderMp_.end();
  }

  void fillOrderUpdate(long snId, OrderUpdate& ou) {
    auto& detail = orderMp_.at(snId);
    ou.handle = detail.handle;
    ou.engineId = detail.engineId;
  }

  void update(long snId, OrderUpdate& ou) {
    auto& detail = orderMp_.at(snId);
    detail.status = ou.status;
    ou.handle = detail.handle;
    ou.engineId = detail.engineId;
    switch (ou.status) {
      case OrderUpdate::Status::New:
        // kepp live orders, not only the to cancel subset
        live_.insert(snId);
        break;
      case OrderUpdate::Status::Filled:
      case OrderUpdate::Status::Cancelled:
        live_.erase(snId);
        break;
      default:
        break;
    }
  }

  bool existHandle(OrderHandle handle) {
    return orderMpRev_.find(handle) != orderMpRev_.end();
  }

  void checkLiveOrders(TimeStamp nowNano) {
    if (live_.empty()) return;
    for (auto& snId : live_) {
      auto cancelAt = orderMp_.at(snId).cancelAt;
      // check fail to cancel
      if_unlikely (cancelAt && nowNano - cancelAt > maxWaitSec_ * ONE_SEC_IN_NANO) {
        // SN support cancel order in parallel
        auto ret = ctx_.CancelOrder(snId);
        auto handle = orderMp_.at(snId).handle;
        LOG_ERROR("Critical! CancelOrder waits too long. snId={} handle={}. resending.", snId, handle);
        if (!ret) {
          LOG_ERROR("resend CancelOrder failed. snId={} handle={}", snId, handle);
        } else {
          LOG_INFO("resend CancelOrder snId={} handle={}", snId, handle);
        }
      }
    }
  }

private:
  int maxWaitSec_ = 30;  // seconds
  std::unordered_map<long, OrderDetail> orderMp_;    // snId -> {handle, ...}
  std::unordered_map<OrderHandle, long> orderMpRev_; // handle -> snId
  std::unordered_set<long> live_;

  logging::Logger* logger_;
  shennong::trading::RecvResidentContext& ctx_; // to Cancel Order
};

} // end namespace nblg
