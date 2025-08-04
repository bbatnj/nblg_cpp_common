#include "Listener.h"
#include <catch2/catch_test_macros.hpp>
#include <thread>
#include <iostream>

using namespace nblg;


TEST_CASE("testECBase") {
  constexpr static int N = 128;
  auto instrId = InstrId(0);
  auto engineId = EngineId(0);

  //!Test Engine Core (EC)
  class EC_Test : public EC_ToB_Pos {
  public:
    EC_Test(EngineId engineId, double x) : EC_ToB_Pos(engineId, 16, 16) {
    }

    virtual void process(const ToB &data) override {
      std::cout << data.bpx << std::endl;
    }

    virtual void process(const Pos &data) override {
      std::cout << data.position << std::endl;
    }
  };

  EC_Test exampleCore(engineId, 1.0);
  Listener::OrderQ orderQ(8);
  exampleCore.setOrderWriter(orderQ.getWriter());

  SECTION("exampleCore push and run 3 times") {
    exampleCore.PosListener::getWriter()->write(Pos::make(instrId, 0.0));
    auto fv = 2e4;
    auto t0 = 1;
    exampleCore.ToBListener::getWriter()->write(ToB::makeFromFv(instrId, t0, fv, 0.1));
    auto t1 = 1000 * 1e9;
    exampleCore.ToBListener::getWriter()->write(ToB::makeFromFv(instrId, t1, fv, 0.1));
    exampleCore.run<3>();
  }


  //!Test SN Strategy
  class DemoSNStrategy {
  public:
    void addToBListener(ToBListener* listener) {
      toBListeners.push_back(listener);
    }

    void addPosListener(PosListener* listener) {
      posListeners.push_back(listener);
    }

    virtual void onToBContext() {
      for(auto& l : toBListeners) {
        //convert formate here
        //l->push(data);
      }
    }

    virtual void onPosContext() {
      for(auto& l : posListeners) {
        //convert formate here
        //l->push(data);
      }
    }
  private:
    std::vector<ToBListener*> toBListeners;
    std::vector<PosListener*> posListeners;
  };

  DemoSNStrategy x;
  x.addToBListener(&exampleCore);
  x.addPosListener(&exampleCore);

  std::thread thread(&EC_Test::run<1000>, &exampleCore);
  //now engine core is running in a separate thread forever
  std::this_thread::sleep_for(std::chrono::seconds(1));
  thread.detach();

  std::cout << "END\n";

  //TODO. now we can push data via DemoSNStrategy like this
  //x.onPosContext();
  //x.onToBContext();

}

