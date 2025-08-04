#include "BaseMatchEngine.hpp"
#include <stdexcept>
#include <memory>

namespace nblg {
namespace sim {

// PxOrderHandle implementation (inline is fine for small ctors/operators)

void BaseMatchEngine::init() {
    askSide_.setMatchEngine(*this);
    bidSide_.setMatchEngine(*this);
    pL2BookBuilder_ = std::make_unique<L2BookBuilder>(instr_, tickSize_, refPrice_);
}

void BaseMatchEngine::onDepth(const BookDepth& data) {
    pL2BookBuilder_->onDepth(data);
}

void BaseMatchEngine::onPrint(const Print& data) {
    if (data.sideSgn == SideSgn::BUY) {
        askSide_.fillTillInclusive(data.px - tickSize_);
    } else {
        bidSide_.fillTillInclusive(data.px + tickSize_);
    }
}

void BaseMatchEngine::onTob(const ToB& data) {
    bid0_ = data.bpx;
    ask0_ = data.apx;

    bidSide_.fillTillInclusive(data.apx);
    askSide_.fillTillInclusive(data.bpx);
}

void BaseMatchEngine::onNewOrder(const Order& order) {
    if (!isValidNewOrder(order))
    {
        pExchange_->notifyRej(order);
        return;
    }

    auto pBook = pL2BookBuilder_->getBook();
    auto isBuy = order.side == SideSgn::BUY;
    auto px = order.px;
    auto sizeAhead = isBuy ? pBook->getBidQtyByPx(px) : pBook->getAskQtyByPx(px);

    if (order.side == SideSgn::BUY)
        bidSide_.onNewOrder(order, sizeAhead);
    else
        askSide_.onNewOrder(order, sizeAhead);
}

void BaseMatchEngine::onCancelOrder(const Order& order) {
    if (order.side == SideSgn::BUY)
        bidSide_.onCancelOrder(order);
    else
        askSide_.onCancelOrder(order);
}

void BaseMatchEngine::onUpdateOrder(const Order& /*order*/) {
    throw std::runtime_error("not implemented!");
}

// Implementation of PerSide methods
// Because it's a template, most should remain in the header, unless all instantiations are known and you use explicit instantiation.

} // namespace sim
} // namespace nblg