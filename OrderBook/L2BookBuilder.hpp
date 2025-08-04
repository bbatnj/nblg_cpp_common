#pragma once

#include <string>
#include <cmath>

#include "boost/date_time/posix_time/posix_time.hpp"

#include "LogMgr.h"
#include "L2Book.hpp"

namespace nblg {


class L2BookBuilder : public IL2BookBuilder {
  bool buildingInProgress_ = true;
  bool receivedFirstSnapshot_ = false;
  std::shared_ptr<IL2Book> pBook_;
  std::shared_ptr<IL2Book> pBookStaging_;
  //nblg::logging::Logger *logger_;
  //Views &views_;
  double tickSize_ = NAN;
  double refPrice_ = NAN;

  size_t buildingCounter_ = 0;
  size_t deltaCounter_ = 0;
  const std::string instr_;
  size_t counter_ = 0;


public:
  L2BookBuilder(const std::string &instr, double tickSize, double refPrice)
          : instr_(instr), tickSize_(tickSize), refPrice_(refPrice) {
    pBookStaging_ = std::make_shared<L2Book>(tickSize_, L2Book::DEFAULT_LEVELS, refPrice_);
  }

  bool isBuildingInProgress() const override {
    return buildingInProgress_;
  }

  bool onDepth(const BookDepth &depth) override {

//    if (counter++ % 100000 == 0)
//      LOG_INFO("{} OrderBook depth counter {} d {}", instr_, counter, depth.toStr());

    //RH:TODO for 2024-11-25 data, why even if counter = 4003, we set buildingInProgress_, but when we enter at
    //counter = 4004, buildingInProgress_ = true;
    ++counter_;
    if_unlikely (buildingInProgress_) {
      if (depth.isSnapShot) { //building && received snapshot
        //continue building new one
        if (buildingCounter_++ % 100 == 0) {
//          LOG_INFO("{} Book Status building counter {} recvFirstSS {} inProgress {} d {}",
//                   instr_, buildingCounter_, receivedFirstSnapshot_, bu-ildingInProgress_, depth.toStr());
        }
        buildingInProgress_ = true;
        receivedFirstSnapshot_ = true;
        pBookStaging_->onLevel(depth);
      } else { //building && received delta
//        LOG_INFO("{} Book Status Change : building->delta recvFirstSS {} b_c {} d_c {} d {}",
//                 instr_, receivedFirstSnapshot_, buildingCounter_, deltaCounter_++, depth.toStr());
        buildingCounter_ = 0;
        if (!receivedFirstSnapshot_) {
          return false;
        }
        //done building new one
        buildingInProgress_ = false;
        receivedFirstSnapshot_ = false;
        pBookStaging_->onLevel(depth);

        pBook_ = pBookStaging_;

        //prepare for the next one
        //RH: TODO replace below using object pool
        pBookStaging_ = std::make_shared<L2Book>(tickSize_, L2Book::DEFAULT_LEVELS, refPrice_);
        return true;
      }
    } else {
      if_unlikely (depth.isSnapShot) { //not building && received snapshot
        //start building new one
//        LOG_INFO("{} Book Status Change : delta->building d {} b_c {} d_c {}",
//                 instr_, depth.toStr(), buildingCounter_, deltaCounter_);
        buildingCounter_ = 0;
        deltaCounter_ = 0;

        buildingInProgress_ = true;
        receivedFirstSnapshot_ = false;
        pBookStaging_->onLevel(depth);
      } else { //not building && received delta
        //update existing one
//        if (deltaCounter++ % 100000 == 0) {
//          LOG_INFO("Book Status delta counter {} firstSnap {} inProgress {} d {}",
//                        deltaCounter, receivedFirstSnapshot_, buildingInProgress_, toStr(depth));
//        }
        ++deltaCounter_;
        pBook_->onLevel(depth);
      }
    }

    return false;
  }

  const std::shared_ptr<IL2Book> getBook() const override {
    return pBook_;
  }

};

}//end nblg namespace