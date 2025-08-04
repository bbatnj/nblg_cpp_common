#pragma once

#include <queue>
#include <string>
#include <vector>

#include "Utilities.h"
#include "EngineCoreBase.h"

namespace nblg {

namespace sim {

constexpr int64_t one_ms_in_nano = 1000000;

using QT = double;  // qty type
using PXT = double; // price type

using SimStraDataQ = std::priority_queue<engine::Data, std::vector<engine::Data>, std::greater<engine::Data> >;


struct SymbolCfg {
  std::string name;     // BTCUSDC.BNF
  float tickSize = NAN;
  float invTickSize;
  float refPx = NAN;

  SymbolCfg(const nlohmann::json& obj)
    : name(obj.at("name")),
      tickSize(obj.at("tickSize").get<double>()),
      invTickSize(1.0 / tickSize),
      refPx(obj.at("refPrice").get<double>()){};
};

struct DataSource {
  std::string dataDir;
  std::vector<SymbolCfg> symbols;
  std::vector<std::string> dataTypes;
  TimeStamp latencyNs;

  DataSource(const nlohmann::json& obj)
    : dataDir(obj.at("dataDir")),
      latencyNs(obj.at("latencyNs").get<int64_t>()) {
    for (const auto& sym : obj.at("symbols"))
      symbols.push_back(SymbolCfg(sym));
    for (const auto& dt : obj.at("dataTypes"))
      dataTypes.push_back(dt.get<std::string>());
  }
};

struct Exch2TELatencyInNs
{
  TimeStamp data;
  TimeStamp print;
  TimeStamp fill;
  TimeStamp cancel;

  Exch2TELatencyInNs(const nlohmann::json& obj)
  {
    data = static_cast<TimeStamp>(obj.at("dataInMs").get<double>() * ONE_MS_IN_NANO);
    print = static_cast<TimeStamp>(obj.at("printInMs").get<double>() * ONE_MS_IN_NANO);
    fill = static_cast<TimeStamp>(obj.at("fillInMs").get<double>() * ONE_MS_IN_NANO);
    cancel = static_cast<TimeStamp>(obj.at("cancelInMs").get<double>() * ONE_MS_IN_NANO);
  }
};

struct TE2ExchLatencyInNs
{
  TimeStamp newOrder;
  TimeStamp cancel;

  TE2ExchLatencyInNs(const nlohmann::json& obj)
  {
    newOrder = static_cast<TimeStamp>(obj.at("newOrderInMs").get<double>() * ONE_MS_IN_NANO);
    cancel = static_cast<TimeStamp>(obj.at("cancelInMs").get<double>() * ONE_MS_IN_NANO);
  }
};

struct Config {
  std::string startDate;
  std::string endDate;
  nlohmann::json nblgJson;
  std::string nblgLibPath;
  std::string logPath;
  std::string eventsCSVPath;
  bool replayOnly = false;
  bool useThreadLoading = false;

  std::string dataDir;
  std::vector<SymbolCfg> symbols;
  std::vector<std::string> dataTypes;   // df_depth.parquet, quote.parquet
  // latency affect relative sequence order between TE orders and market data
  // include t(ex send out, TE receive) + t(TE send out, ex receive)

  Exch2TELatencyInNs exch2teLatency;
  TE2ExchLatencyInNs te2exchLatency;
  
  std::vector<DataSource> additional;

  int64_t timerInteval;
  int MEversion {-1};

  Config(const nlohmann::json& root) :
    exch2teLatency(root.at("Exch2TeLatency")),
    te2exchLatency(root.at("Te2ExchLatency"))
  {
    startDate = root.at("startDate");
    endDate = root.at("endDate");
    nblgLibPath = root.at("nblgLibPath");
    nblgJson = getJsonFromFile(root.at("nblgJsonPath"));
    eventsCSVPath = root.at("eventsCSVPath");
    logPath = root.at("logFilePath");
    replayOnly = root.at("replayOnly");
    useThreadLoading = root.value("useThreadLoading", false);

    // main data source
    dataDir = root.at("dataDir");

    for (const auto& sym : root.at("symbols")) {
      symbols.push_back(SymbolCfg(sym));
    }
    for (const auto& dt : root.at("dataTypes")) {
      dataTypes.push_back(dt.get<std::string>());
    }
    // additional data source
    for (const auto& ds : root.at("additional")) {
      additional.push_back(DataSource(ds));
    }

    // to write feature parquet, we forward some config from SimCfg.json to SimLibCfg.json
    nblgJson["startDate"] = startDate;
    nblgJson["endDate"] = startDate;

    timerInteval = root.at("timerInteval").get<int>() * ONE_SEC_IN_NANO;
    MEversion = root.at("matchEngineVersion");
  }
};

inline std::chrono::system_clock::time_point StringToTimePoint(const std::string& date) {
  std::tm tm = {};
  std::istringstream ss(date);
  ss >> std::get_time(&tm, "%Y-%m-%d");
  return std::chrono::system_clock::from_time_t(std::mktime(&tm));
}

inline std::string TimePointToString(const std::chrono::system_clock::time_point& tp) {
  std::time_t time = std::chrono::system_clock::to_time_t(tp);
  struct tm buf;
  localtime_r(&time, &buf);
  std::ostringstream ss;
  ss << std::put_time(&buf, "%Y-%m-%d");
  return ss.str();
}
struct TEOrder {
  Order order;
  QT nAhead{0};  // non-cumulative non-TE order's quantity
  QT nBehind{0}; // non-cumulative non-TE order's quantity

  TEOrder(const Order& o, double sizeAhead) : order(o), nAhead(sizeAhead)
  {
  }

  bool operator < (const TEOrder& rhs) const {
    return order.px < rhs.order.px;
  }

  bool operator > (const TEOrder& rhs) const {
    return order.px > rhs.order.px;
  }

  bool operator==(const TEOrder& rhs) const {
    return order.handle == rhs.order.handle;
  }
};

using TsOrder = std::pair<TimeStamp, Order>;


} // end namespace sim

} // end namespace nblg



namespace std {
template<>
struct hash<nblg::sim::TEOrder> {
  std::size_t operator()(const nblg::sim::TEOrder& x) const {
    return x.order.handle;
  }
};

} //end namespace std