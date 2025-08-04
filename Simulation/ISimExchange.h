#pragma once

#include <cstdint>
#include <vector>
#include <map>
#include <string>
#include <utility>
#include <functional>
#include <queue>

#include "EngineCoreBase.h"
#include "Utilities.h"
#include "Simulation/OrderBook.h"
#include "Simulation/utils.h"

namespace nblg
{
    namespace sim
    {
        class ISimExchange
        {
        public:
            virtual ~ISimExchange() = default;
            virtual void init() = 0;
            virtual void onMarketData(const engine::Data& msg) = 0;
            virtual void onOrderReq(TimeStamp ts, const nblg::Order& order) = 0;
            virtual void notifyFill(const TEOrder& teOrder, double currentPos) = 0;
            virtual void notifyCancel(const TEOrder& teOrder) = 0;
            virtual void notifyOrderConfirm(const TEOrder& teOrder) = 0;
            virtual void notifyRej(const Order& order) = 0;
            virtual TimeStamp getTimeStamp() const = 0;
        };
    }
}