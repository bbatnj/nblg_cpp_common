#include <gtest/gtest.h>
#include <thread>
#include "Listerner.h"

using namespace nblg;

TEST(testECBase, Test_base) {
    constexpr static int N = 128;
    auto instrId = InstrId(0);

    //!Test Engine Core (EC)
    class EC_Test : public EC_ToB_Pos {
    public:
      EC_Test(double x) : EC_ToB_Pos(16, 16) {
      }

      virtual void process(const ToB &data) override {
        std::cout << data.bpx << std::endl;
      }

      virtual void process(const Pos &data) override {
        std::cout << data.position << std::endl;
      }
    };

  EC_Test exampleCore(1.0);

  //add data
  exampleCore.as<Listerner::QListener<Pos>>().push(Pos::make(instrId, 0.0));

  auto fv = 2e4;
  auto t0 = 1;
  exampleCore.as<Listerner::QListener<ToB>>().push(ToB::makeFromFv(instrId, t0, fv, 0.1));
  auto t1 = 1000 * 1e9;
  exampleCore.as<Listerner::QListener<ToB>>().push(ToB::makeFromFv(instrId, t1, fv, 0.1));

  //run it for 3 times
  exampleCore.run<3>();


  //!Test SN Strategy
  using ToBListener = Listerner::QListener<ToB>;
  using PosListener = Listerner::QListener<Pos>;

  class DemoSNStrategy {
  public:
    void addToBListerner(ToBListener* listerner) {
      toBListeners.push_back(listerner);
    }

    void addPosListerner(PosListener* listerner) {
      posListeners.push_back(listerner);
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

x.addToBListerner(&exampleCore.as<ToBListener>());
x.addPosListerner(&exampleCore.as<PosListener>());


std::thread thread(&EC_Test::run<0>, &exampleCore);
//now engine core is running in a separate thread forever
std::this_thread::sleep_for(std::chrono::seconds(1));
thread.detach();

//TODO. now we can push data via DemoSNStrategy like this
//x.onPosContext();
//x.onToBContext();

}
