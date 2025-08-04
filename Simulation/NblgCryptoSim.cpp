#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <optional>
#include <queue>
#include <string>
#include <memory>
#include <variant>
#include <vector>

#include "Simulation/NblgCryptoSim.h"
#include "Simulation/SimExchange.h"
#include "Simulation/utils.h"

int main(int argc, char **argv) {
  std::string jsonPath;
  if (argc == 2) {         // directly read config from json path
    jsonPath = argv[1];
  } else if (argc == 3) {  // run through slurm
    std::string argv1 = argv[1];
    if (argv1 != "slurm") {
      fmt::print("we only support slurm.\n");
      return 1;
    }
    std::string configDir = argv[2];
    const char* taskId = std::getenv("SLURM_ARRAY_TASK_ID");
    if (taskId) {
      fmt::print("SLURM_ARRAY_TASK_ID: {}\n", taskId);
    } else {
      fmt::print("SLURM_ARRAY_TASK_ID is not set.\n");
      return 1;
    }
    std::filesystem::path cfgPath = std::filesystem::path(configDir) / ("slurm_" + std::string(taskId));
    if (!std::filesystem::exists(cfgPath)) {
      fmt::print("Config file does not exist: {}\n", std::string(cfgPath));
      return 1;
    }
    jsonPath = cfgPath;
  } else {
    fmt::print("usage: NblgCryptoSim JSON_PATH\n");
    fmt::print("usage: NblgCryptoSim slurm CONFIG_DIR\n");
    return 1;
  }

  nlohmann::json para = nblg::getJsonFromFile(jsonPath);
  nblg::logging::initializeLogger(para.at("logFilePath"), 4096);
  nblg::sim::Config cfg(para);

  switch (cfg.MEversion)
  {
  case 1: {
    nblg::sim::NblgCryptoSim<nblg::sim::SimExchange_v1> program(cfg);
    program.run();
    break;
  }
  // case 2: {
  //   nblg::sim::NblgCryptoSim<nblg::sim::SimExchange_v2> program(cfg);
  //   program.run();
  // }
  default:
    fmt::print("unexpected match engine version.\n");
    return 1;
  }
  nblg::logging::finalizeLogger();
  return 0;
}
