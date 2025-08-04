#pragma once

#include "DynamicLibrary.h"
#include "EngineCoreBase.h"
#include "EngineFactory.h"

namespace nblg {

  class NblgLib {
  private:
    nblg::DynamicLibrary nblgLib;

    using FnMakeEngineCores = nblg::engine::EngineCoreContext (*)(nblg::engine::UCTX& ctx, const nblg::engine::EngineConfig& cfg);
    FnMakeEngineCores fnMakeEngineCores;

    // using FnGetVersion = const char* (*)();
    // FnGetVersion fnGetVersion;

  public:
    NblgLib(const char* const libPath)
        : nblgLib(libPath) {
      fnMakeEngineCores = (FnMakeEngineCores)nblgLib.getFunc("_ZN4nblg6engine15makeEngineCoresERNS0_16UniversalContextERKNS0_12EngineConfigE");
      // fnGetVersion = (FnGetVersion)nblgLib.getFunc("xxx");
    }

    nblg::engine::EngineCoreContext makeEngineCores(nblg::engine::UCTX& ctx, const nblg::engine::EngineConfig& cfg) const {
      return fnMakeEngineCores(ctx, cfg);
    }
  };

}

