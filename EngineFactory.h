#pragma once

#include "EngineCoreBase.h"
#include "Utilities.h"

#include "boost/date_time/posix_time/posix_time.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace nblg {

namespace engine {

struct EngineCoreContext {
  std::vector<std::unique_ptr<EngineCoreBase> > engineCores; //ptr to cores created by SO
};

struct InstrConfig {
  InstrId instrId;
  TD spreadMemory;
  float thresholdInBps;

  std::string toString() const {
    return "InstrConfig { "
            "instrId: " + std::to_string(instrId) + ", "
            "spreadMemory: " + boost::posix_time::to_simple_string(spreadMemory) + ", "
            "thresholdInBps: " + std::to_string(thresholdInBps) + " }";
  }

};

struct FactorConfig {
  std::string name;
  double tolNotional = NAN;
  double thrdNotional = NAN;
  double costInBps = NAN;
  std::unordered_map<InstrId, double> loadings;
  int dynamicRiskCostDurationInSec = 60;
  double maxDynamicRiskCostRatio = NAN;

  std::string toString() const {
    std::string result = "FactorConfig {\n";
    result += "  name: " + name + ",\n";
    result += "  tolNotional: " + std::to_string(tolNotional) + ",\n";
    result += "  thrdNotional: " + std::to_string(thrdNotional) + ",\n";
    result += "  costInBps: " + std::to_string(costInBps) + ",\n";
    result += "  loadings: {\n";
    for (const auto& [instrId, loading] : loadings) {
        result += "    " + std::to_string(instrId) + ": " + std::to_string(loading) + ",\n";
    }
    result += "  },\n";
    result += "  dynamicRiskCostDurationInSec: " + std::to_string(dynamicRiskCostDurationInSec) + ",\n";
    result += "  maxDynamicRiskCostRatio: " + std::to_string(maxDynamicRiskCostRatio) + ",\n";
    result += "}";
    return result;
  }
};

struct Risk {
  std::vector<InstrConfig> instrConfigs;
  std::vector<FactorConfig> factorConfigs;
  int logFreqInSec = 2;

  std::string toString() const {
    std::string result = "Risk {\n";
    result += "  instrConfigs: [\n";
    for (const auto& instrument : instrConfigs) {
        result += "    " + instrument.toString() + ",\n";
    }
    result += "  ],\n";
    result += "  factorConfigs: [\n";
    for (const auto& factor : factorConfigs) {
        result += "    " + factor.toString() + ",\n";
    }
    result += "  ]\n";
    result += "}";
    return result;
  }
};

struct CoreBaseCfg {

  //double predCapInBps = NAN;
  bool logging = false;
  double posAdjMul = NAN;
  double minEdgeK = NAN;
  double minEdgeB = NAN;

  std::string toString() const {
    return "CoreBaseCfg { "
            //"predCapInBps : " + std::to_string(predCapInBps) + ", "
            "logging : " + std::to_string(logging) + ", "
            "posAdjMul : " + std::to_string(posAdjMul) + ", "
            "minEdgeK : " + std::to_string(minEdgeK) + ", "
            "minEdgeB : " + std::to_string(minEdgeB) + " }";
  }

};

struct KConfig : public CoreBaseCfg {
  InstrId instrId;
  double minQty = NAN;
  double minNotional = NAN;
  double tickSize = NAN;

  double startInBps = NAN;
  double depthInBps = NAN;
  int gridLength = -1;
  double maxAwayAllowedInBps = NAN;
  //double quotingFeeInBps = NAN;
  double maxQuoteSizeUsd = NAN;
  double quoteMaxEmaSzRatio = NAN;

  TD topBookSizeMemory;
  TD orderCoolDown;
  TD fillHalfLife;

  double fillAllowance = NAN;
  double weight = NAN;
  double sprd2EgMul = NAN;
  double normalRatio = NAN;
  double predCapInBps = NAN;
  double maxVolAllowed = NAN;
  bool ignoreOffset = true;


  std::string toString() const {
    std::string result = "KConfig { ";
    result += CoreBaseCfg::toString() + ", ";
    result += "instrId: " + std::to_string(instrId) + ", ";
    result += "minQty: " + std::to_string(minQty) + ", ";
    result += "minNotional: " + std::to_string(minNotional) + ", ";
    result += "startInBps: " + std::to_string(startInBps) + ", ";
    result += "depthInBps: " + std::to_string(depthInBps) + ", ";
    result += "gridLength: " + std::to_string(gridLength) + ", ";
    result += "maxAwayAllowedInBps: " + std::to_string(maxAwayAllowedInBps) + ", ";
    //result += "quotingFeeInBps: " + std::to_string(quotingFeeInBps) + ", ";
    result += "maxQuoteSizeUsd: " + std::to_string(maxQuoteSizeUsd) + ", ";
    result += "quoteMaxEmaSzRatio: " + std::to_string(quoteMaxEmaSzRatio) + ", ";
    result += "tickSize: " + std::to_string(tickSize) + ", ";
    result += "topBookSizeMemory: " + boost::posix_time::to_simple_string(topBookSizeMemory) + ", "
              "orderCoolDown: " + boost::posix_time::to_simple_string(orderCoolDown) + ", ";
    result += "fillHalfLife: " + boost::posix_time::to_simple_string(fillHalfLife) + ", ";
    result += "fillAllowance: " + std::to_string(fillAllowance) + ", ";
    result += "weight: " + std::to_string(weight) + ", ";
    result += "sprd2EgMul: " + std::to_string(sprd2EgMul) + ", ";
    result += "predCapInBps: " + std::to_string(predCapInBps) + ", ";
    result += "normalRatio: " + std::to_string(normalRatio) + ", ";
    result += "maxVolAllowed: " + std::to_string(maxVolAllowed) + ", ";
    result += "ignoreOffset: " + std::to_string(ignoreOffset) + ", ";
    result.pop_back(); // Remove the trailing comma and space
    result += " }";
    return result;
  }
};

struct SConfig : public CoreBaseCfg {
  double minNotional = NAN;
  double minQty = NAN;
  double notionalSizeOfTinyOrderRatio = NAN;
  double notionalSizeOfSmallOrder = NAN;
  double deltaSizeRatio = NAN;
  double maxAvgSizeRatio = NAN;
  double maxSweepSizeUsd = NAN;
  double quotingFeeInBps = NAN;
  double takingFeeInBps = NAN;
  double maxQuoteSizeUsd = NAN;
  double quoteAdjMul = NAN;
  double quoteMaxEmaSzRatio = NAN;
  double maxSpreadAllowedDollar = NAN;
  double tickSize = NAN;
  double weight = NAN;
  double posAdjMul = NAN;
  double minEdgeK = NAN;
  double minEdgeB = NAN;
  TD topBookSizeMemory;
  TD orderCoolDown;
  TD qRHalfLife;
  InstrId instrId;
  int quoteCount = 1;

  // TD maxChainIntervalAllowed;
  // unsigned maxChainCountAllowed;

  std::string toString() const {
    std::string result = "SConfig { "
                          "instrId: " + std::to_string(instrId) + ", ";
    result += CoreBaseCfg::toString() + ", ";
    result += "minNotional: " + std::to_string(minNotional) + ", ";
    result += "minQty: " + std::to_string(minQty) + ", ";
    result += "notionalSizeOfTinyOrderRatio: " + std::to_string(notionalSizeOfTinyOrderRatio) + ", ";
    result += "notionalSizeOfSmallOrder: " + std::to_string(notionalSizeOfSmallOrder) + ", ";
    result += "deltaSizeRatio: " + std::to_string(deltaSizeRatio) + ", ";
    result += "maxAvgSizeRatio: " + std::to_string(maxAvgSizeRatio) + ", ";
    result += "maxSweepSizeUsd: " + std::to_string(maxSweepSizeUsd) + ", ";
    result += "quotingFeeInBps: " + std::to_string(quotingFeeInBps) + ", ";
    result += "takingFeeInBps: " + std::to_string(takingFeeInBps) + ", ";
    result += "maxQuoteSizeUsd: " + std::to_string(maxQuoteSizeUsd) + ", ";
    result += "quoteAdjMul: " + std::to_string(quoteAdjMul) + ", ";
    result += "quoteMaxEmaSzRatio: " + std::to_string(quoteMaxEmaSzRatio) + ", ";
    result += "maxSpreadAllowedDollar: " + std::to_string(maxSpreadAllowedDollar) + ", ";
    result += "tickSize: " + std::to_string(tickSize) + ", ";
    result += "weight: " + std::to_string(weight) + ", ";
    result += "topBookSizeMemory: " + boost::posix_time::to_simple_string(topBookSizeMemory) + ", "
              "orderCoolDown: " + boost::posix_time::to_simple_string(orderCoolDown) + ", ";
              "qRHalfLife: " + boost::posix_time::to_simple_string(qRHalfLife) + ", ";
    result += "tickSize: " + std::to_string(quoteCount) + ", ";

    result.pop_back(); // Remove the trailing comma and space
    result += " }";
    return result;
  }
};

struct BConfig : public CoreBaseCfg {
  InstrId instrId;
  bool enable = false;
  double tickSize = NAN;
  double refPrice = NAN;
  unsigned int batchSize = 0;
  std::string toString() const {
    std::string result = "BConfig { "
                         + CoreBaseCfg::toString() + ", "
                          "instrId: "   + std::to_string(instrId)   + ", "
                          "enable: "    + std::to_string(enable)    + ", "
                          "tickSize: "  + std::to_string(tickSize)  + ", "
                          "refPrice: "  + std::to_string(refPrice)  + ", "
                          "batchSize: " + std::to_string(batchSize)
                          + " }";
    return result;
  }
};

struct WConfig : public CoreBaseCfg {
  InstrId instrId;
  bool enable = false;
  unsigned int batchSize = 0;
  double tickSize = NAN;

  std::string toString() const {
    std::string result = "WConfig { "
                         + CoreBaseCfg::toString() + ", "
                         "instrId: " + std::to_string(instrId) + ", "
                         "enable: " + std::to_string(enable) + ", "
                         + " }";
    return result;
  }
};


struct EngineConfig {
  std::string nblgJsonPath;
  bool enableTrading;
  bool useCachedFeatures = false;
  Risk risk;
  std::vector<KConfig> kConfigs;
  std::vector<KConfig> k2Configs;
  std::vector<SConfig> sConfigs;
  std::vector<BConfig> bConfigs;
  std::vector<WConfig> wConfigs;
  FeatureReader::Config featureReaderConfig;

  double getDouble(const nlohmann::json& node) {
    if (node.is_string()) {
      auto val = node.get<std::string>();
      if (val == "NAN" || val == "NaN" || val == "nan" || val == "Nan")
        return NAN;
      else
        throw std::runtime_error("Can not convert json value to double!");
    } else {
      return node.get<double>();
    }
  }

  void init(UCTX& ctx, const nlohmann::json& para) {
    auto& instrUniv_ = ctx.instrUniv;
    nblgJsonPath = para.value("nblgJsonPath", "");
    enableTrading = para.at("enableTrading");
    useCachedFeatures = para.at("useCachedFeatures");

    if (useCachedFeatures) {
      auto& obj = para.at("featureCache");
      featureReaderConfig.prefix = obj.at("prefix");
      featureReaderConfig.filename = obj.at("filename");
      featureReaderConfig.batchSize = obj.at("batchSize");
      featureReaderConfig.bufferSize = obj.at("bufferSize");
      featureReaderConfig.latencyNs = static_cast<TimeStamp>(obj.at("latencyInSec").get<double>() * ONE_SEC_IN_NANO);
    }

    /////////////////////////////////////////
    //Risk
    for (const auto& [instrName, obj] : para.at("risk").at("instrConfigs").items()) {
      InstrConfig instr_config = {
        .instrId = instrUniv_.v2k(instrName),
        .spreadMemory = boost::posix_time::seconds(obj.at("spreadMemory")),
        .thresholdInBps = obj.at("thresholdInBps"),
      };
      risk.instrConfigs.push_back(instr_config);
    }

    for (const auto& [factorName, obj] : para.at("risk").at("factorConfigs").items()) {
      FactorConfig factor_config = {
        .name = factorName,
        .tolNotional = getDouble(obj.at("tolNotional")),
        .thrdNotional = getDouble(obj.at("thrdNotional")),
        .costInBps = getDouble(obj.at("costInBps")),
        .dynamicRiskCostDurationInSec = obj.at("dynamicRiskCostDurationInSec"),
        .maxDynamicRiskCostRatio = getDouble(obj.at("maxDynamicRiskCostRatio")),
      };

      const auto& loading_obj = obj.at("loadings");
      for (const auto& [instrName, obj] : loading_obj.items()) {
          auto instrId = instrUniv_.v2k(instrName);
          factor_config.loadings[instrId] = getDouble(obj);
      }
      risk.factorConfigs.push_back(factor_config);
    }

    risk.logFreqInSec = para.at("risk").at("logFreqInSec");

    ////////////////////////////////////////////////////////////////////
    //K-core

    for (const auto& [instrName, obj] : para.at("K-Core").items()) {
      KConfig config_k = {
        .instrId = instrUniv_.v2k(instrName),
        .minQty = getDouble(obj.at("minQty")),
        .minNotional = getDouble(obj.at("minNotional")),
        .tickSize = getDouble(obj.at("tickSize")),
        .startInBps = getDouble(obj.at("startInBps")),
        .depthInBps = getDouble(obj.at("depthInBps")),
        .gridLength  = obj.at("gridLength"),
        .maxAwayAllowedInBps = getDouble(obj.at("maxAwayAllowedInBps")),
        .maxQuoteSizeUsd = getDouble(obj.at("maxQuoteSizeUsd")),
        .quoteMaxEmaSzRatio = getDouble(obj.at("quoteMaxEmaSzRatio")),
        .topBookSizeMemory = boost::posix_time::seconds(obj.at("topBookSizeMemory")),
        .orderCoolDown = boost::posix_time::seconds(obj.at("orderCoolDown")),
        .weight = getDouble(obj.at("weight")),
      };

      config_k.posAdjMul = getDouble(obj.at("posAdjMul"));
      config_k.minEdgeK = getDouble(obj.at("minEdgeK"));
      config_k.minEdgeB = getDouble(obj.at("minEdgeB"));
      config_k.sprd2EgMul = obj.at("sprd2EgMul");
      config_k.predCapInBps = obj.at("predCapInBps");
      config_k.normalRatio = obj.at("normalRatio");
      config_k.maxVolAllowed = obj.at("maxVolAllowed");
      config_k.fillHalfLife = boost::posix_time::seconds(obj.at("fillHalfLife"));
      config_k.fillAllowance = getDouble(obj.at("fillAllowance"));

      kConfigs.push_back(config_k);
    }

    for (const auto& [instrName, obj] : para.at("K2-Core").items()) {
      KConfig config_k = {
        .instrId = instrUniv_.v2k(instrName),
        .minQty = getDouble(obj.at("minQty")),
        .minNotional = getDouble(obj.at("minNotional")),
        .tickSize = getDouble(obj.at("tickSize")),
        .startInBps = getDouble(obj.at("startInBps")),
        .depthInBps = getDouble(obj.at("depthInBps")),
        .gridLength  = obj.at("gridLength"),
        .maxAwayAllowedInBps = getDouble(obj.at("maxAwayAllowedInBps")),
        .maxQuoteSizeUsd = getDouble(obj.at("maxQuoteSizeUsd")),
        .quoteMaxEmaSzRatio = getDouble(obj.at("quoteMaxEmaSzRatio")),
        .topBookSizeMemory = boost::posix_time::seconds(obj.at("topBookSizeMemory")),
        .orderCoolDown = boost::posix_time::seconds(obj.at("orderCoolDown")),
        .weight = getDouble(obj.at("weight")),
      };

      config_k.posAdjMul = getDouble(obj.at("posAdjMul"));
      config_k.minEdgeK = getDouble(obj.at("minEdgeK"));
      config_k.minEdgeB = getDouble(obj.at("minEdgeB"));
      config_k.sprd2EgMul = obj.at("sprd2EgMul");
      config_k.predCapInBps = obj.at("predCapInBps");
      config_k.normalRatio = obj.at("normalRatio");
      config_k.maxVolAllowed = obj.at("maxVolAllowed");

      config_k.fillHalfLife = boost::posix_time::seconds(obj.at("fillHalfLife"));
      config_k.fillAllowance = getDouble(obj.at("fillAllowance"));

      k2Configs.push_back(config_k);
    }


    for (const auto& [instrName, obj] : para.at("S-Core").items()) {
      SConfig config_s = {
        .minNotional = getDouble(obj.at("minNotional")),
        .minQty = getDouble(obj.at("minQty")),
        .notionalSizeOfTinyOrderRatio = getDouble(obj.at("notionalSizeOfTinyOrderRatio")),
        .notionalSizeOfSmallOrder = getDouble(obj.at("notionalSizeOfSmallOrder")),
        .deltaSizeRatio = getDouble(obj.at("deltaSizeRatio")),
        .maxAvgSizeRatio = getDouble(obj.at("maxAvgSizeRatio")),
        .maxSweepSizeUsd = getDouble(obj.at("maxSweepSizeUsd")),
        .quotingFeeInBps = getDouble(obj.at("quotingFeeInBps")),
        .takingFeeInBps = getDouble(obj.at("takingFeeInBps")),
        .maxQuoteSizeUsd = getDouble(obj.at("maxQuoteSizeUsd")),
        .quoteAdjMul = getDouble(obj.at("quoteAdjMul")),
        .quoteMaxEmaSzRatio = getDouble(obj.at("quoteMaxEmaSzRatio")),
        .maxSpreadAllowedDollar = getDouble(obj.at("maxSpreadAllowedDollar")),
        .tickSize = getDouble(obj.at("tickSize")),
        .weight = getDouble(obj.at("weight")),
        .posAdjMul = getDouble(obj.at("posAdjMul")),
        .minEdgeK  = getDouble(obj.at("minEdgeK")),
        .minEdgeB  = getDouble(obj.at("minEdgeB")),
        .topBookSizeMemory = boost::posix_time::seconds(obj.at("topBookSizeMemory")),
        .orderCoolDown = boost::posix_time::seconds(obj.at("orderCoolDown")),
        .qRHalfLife = boost::posix_time::seconds(obj.at("qRHalfLife"))
      };

      config_s.instrId = instrUniv_.v2k(instrName),
      config_s.quoteCount = obj.at("quoteCount");

      sConfigs.push_back(config_s);
    }

    for (const auto& [instrName, obj] : para.at("B-Core").items()) {
      BConfig bConfig = {
        .instrId = instrUniv_.v2k(instrName),
        .enable = obj.at("enable"),
        .tickSize = getDouble(obj.at("tickSize")),
        .refPrice = getDouble(obj.at("refPrice")),
        .batchSize = obj.at("batchSize")
      };
      bConfig.logging = obj.at("logging");
      bConfigs.push_back(bConfig);
    }

    for (const auto& [instrName, obj] : para.at("W-Core").items()) {
      WConfig wConfig = {
        .instrId = instrUniv_.v2k(instrName),
        .enable = obj.at("enable"),
        .batchSize = obj.at("batchSize"),
        .tickSize = getDouble(obj.at("tickSize"))
      };
      wConfig.logging = obj.at("logging");
      wConfigs.push_back(wConfig);
    }

    QUILL_LOG_INFO(ctx.logger, "Loaded {}", toString());
    //ctx.logger.info("Loaded {}", toString());
  }

  std::string toString() const {
    std::string result = "EngineConfig { "
                          "risk: " + risk.toString() + ",\n";

    result += "  k_configs: [\n";
    for (const auto& kCfg : kConfigs) {
        result += "    " + kCfg.toString() + ",\n";
    }
    result += "  ],\n";

    if (k2Configs.size() > 0) {
      for (const auto& kCfg : k2Configs) {
        result += "    " + kCfg.toString() + ",\n";
      }
      result += "  ],\n";
    }

    result += "  s_configs: [\n";
    for (const auto& sCfg : sConfigs) {
        result += "    " + sCfg.toString() + ",\n";
    }
    result += "  ]\n";

    result += "  b_configs: [\n";
    for (const auto& bCfg : bConfigs) {
      result += "    " + bCfg.toString() + ",\n";
    }
    result += "  ]\n";

    result += "  w_configs: [\n";
    for (const auto& wCfg : wConfigs) {
      result += "    " + wCfg.toString() + ",\n";
    }
    result += "  ]\n";

    result += "}";
    return result;
  }
};

} //end namespace engine

template<SideSgn SIDE>
static std::string instr2FmFore(const std::string& instr) {
  if constexpr (SIDE == SideSgn::BUY) {
    return instr + "_FM_Fore_Buy";
  } else if constexpr (SIDE == SideSgn::SELL) {
    return instr + "_FM_Fore_Sell";
  }
}

static std::string instr2FwdFore(const std::string& instr) {
  return instr + "_FW_Fore";
}

static std::string instr2RvFore(const std::string& instr) {
  return instr + "_RV_Fore";
}

}//end namespace nblg

