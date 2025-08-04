#include "EngineCoreBase.h"
#include "EngineFactory.h"

namespace nblg {

namespace engine {

class EngineDemo : public EngineCoreBase {
public:
  EngineDemo(UniversalContext &ctx, EngineId eid) : EngineCoreBase(ctx, eid) {}



protected:

  void onEngineUpdateThreadSafe(const EngineParamUpdate value) override {}

  void process(const ToB& tob) override {
    if (tobCnt_ % 1000 == 0)
      logger_.info("e={} {}", engineId_.id, tob.toStr());

    ++tobCnt_;
  }

  void process(const Print& print) override {
    if (printCnt_ % 1000 == 0)
      logger_.info("e={} {}", engineId_.id, print.toStr());

    ++printCnt_;
  }

  void process(const BookDepth& bookDepth) override {
    if (bookDepthCnt_ % 10000 == 0)
      logger_.info("e={} {}", engineId_.id, bookDepth.toStr());

    ++bookDepthCnt_;
  }

  void process(const OrderUpdate& ou) override {

  }

  void process(const Pos& pos) override {

  }

  void onProcessed() override {
    if (processCnt_ % 50000 == 0) {
      auto total = tobCnt_ + printCnt_ + bookDepthCnt_;
      logger_.info("e={} processed {} times, msg total {}", engineId_.id, processCnt_, total);
    }

    ++processCnt_;
  }

private:
  uint64_t tobCnt_ = 0, printCnt_ = 0, bookDepthCnt_ = 0, processCnt_ = 0;

};


EngineCoreContext makeEngineCores(UniversalContext& uCtx, const engine::EngineConfig& engineCFG) {
  EngineCoreContext engines;

  for (int i=0; i<6; ++i) {
    EngineId eid(i);
    engines.engineCores.emplace_back(std::make_unique<EngineDemo>(uCtx, eid));
  }

  return engines;
}

}

}