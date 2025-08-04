#pragma once

#include <string>
#include <memory>

#include <MarketConnection/DataSource.h>
#include <MarketConnection/Gateway.h>
#include <MarketConnection/TestFutures/Gateway.h>
#include <MarketConnection/TestFutures/DataSource.h>
#include <MarketConnection/BinanceFutures/Gateway.h>
#include <MarketConnection/BinanceFutures/DataSource.h>
#include <MarketConnection/OKXFutures/Gateway.h>
#include <MarketConnection/OKXFutures/DataSource.h>
#include <MarketConnection/BitMartFutures/Gateway.h>
#include <MarketConnection/BitMartFutures/DataSource.h>
#include <MarketConnection/BybitFutures/Gateway.h>
#include <MarketConnection/BybitFutures/DataSource.h>

namespace nblg {

namespace MarketConnection {

enum class MarketName : uint8_t {
  INVALID = 0,
  SN,
  TestFutures,
  BinanceFutures,
  OKXFutures,
  BitMartSpot,
  BitMartFutures,
  BybitFutures,
};

inline MarketName getMarketNameEnum(const std::string& name) {
  static const std::unordered_map<std::string, MarketName> marketNameMap {
    {"SN",             MarketName::SN},
    {"TestFutures",    MarketName::TestFutures},
    {"BinanceFutures", MarketName::BinanceFutures},
    {"OKXFutures",     MarketName::OKXFutures},
    {"BitMartFutures", MarketName::BitMartFutures},
    {"BybitFutures",   MarketName::BybitFutures},
  };

  auto it = marketNameMap.find(name);
  if (it == marketNameMap.end()) [[unlikely]] {
    throw std::runtime_error("invalid market name");
  }
  return it->second;
}

#define CASE_DATASOURCE_CTX(MARKET_NAME, ARGS...) \
  case MarketName::MARKET_NAME: return std::make_unique<nblg::MarketConnection::MARKET_NAME::DataSourceCTX>(ARGS);

#define CASE_GATEWAY_CTX(MARKET_NAME, ARGS...) \
  case MarketName::MARKET_NAME: return std::make_unique<nblg::MarketConnection::MARKET_NAME::GatewayCTX>(ARGS);

#define CASE_DATASOURCE(MARKET_NAME, CTX) \
  case MarketName::MARKET_NAME: { \
    const auto& c = static_cast<const nblg::MarketConnection::MARKET_NAME::DataSourceCTX&>(CTX); \
    return std::make_unique<nblg::MarketConnection::MARKET_NAME::DataSource>(c); \
}

#define CASE_GATEWAY(MARKET_NAME, CTX) \
  case MarketName::MARKET_NAME: { \
    const auto& c = static_cast<const nblg::MarketConnection::MARKET_NAME::GatewayCTX&>(CTX); \
    return std::make_unique<nblg::MarketConnection::MARKET_NAME::Gateway>(c);\
}

inline std::unique_ptr<DataSourceCTX> createDataSourceCTX(
    MarketName name,
    int pin, const InstrUniv& i, TradingStatusMgr& t, GlobalCounter& c1, GlobalCounter& c2,
    engine::DataBuffer::Writer* w, const nlohmann::json& jsonConfig) {
  switch (name) {
    CASE_DATASOURCE_CTX(TestFutures,    pin, i, t, w, c1, c2, jsonConfig);
    CASE_DATASOURCE_CTX(BinanceFutures, pin, i, t, w, c1, c2, jsonConfig);
    CASE_DATASOURCE_CTX(OKXFutures,     pin, i, t, w, c1, c2, jsonConfig);
    CASE_DATASOURCE_CTX(BitMartFutures, pin, i, t, w, c1, c2, jsonConfig);
    CASE_DATASOURCE_CTX(BybitFutures,   pin, i, t, w, c1, c2, jsonConfig);
    default:
      throw std::runtime_error("createDataSourceCTX unknown market name " + static_cast<int>(name));
  }
}

inline std::unique_ptr<GatewayCTX> createGatewayCTX(
    MarketName name,
    int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w, PosMgr& p,
    std::atomic_bool& d, const nlohmann::json& jsonConfig) {
  switch (name) {
  CASE_GATEWAY_CTX(TestFutures,    pin, i, t, w, p, d, jsonConfig);
  CASE_GATEWAY_CTX(BinanceFutures, pin, i, t, w, p, d, jsonConfig);
  CASE_GATEWAY_CTX(OKXFutures,     pin, i, t, w, p, d, jsonConfig);
  CASE_GATEWAY_CTX(BitMartFutures, pin, i, t, w, p, d, jsonConfig);
  CASE_GATEWAY_CTX(BybitFutures,   pin, i, t, w, p, d, jsonConfig);
  default:
    throw std::runtime_error("createGatewayCTX unknown market name " + static_cast<int>(name));
  }
}

inline std::unique_ptr<DataSource> createDataSource(MarketName name, const DataSourceCTX& ctx) {
  switch (name) {
  CASE_DATASOURCE(TestFutures,    ctx);
  CASE_DATASOURCE(BinanceFutures, ctx);
  CASE_DATASOURCE(OKXFutures,     ctx);
  CASE_DATASOURCE(BitMartFutures, ctx);
  CASE_DATASOURCE(BybitFutures,   ctx);
  default:
    throw std::runtime_error("createDataSource unknown market name " + static_cast<int>(name));
  }
}

inline std::unique_ptr<Gateway> createGateway(MarketName name, const GatewayCTX& ctx) {
  switch (name) {
  CASE_GATEWAY(TestFutures,    ctx);
  CASE_GATEWAY(BinanceFutures, ctx);
  CASE_GATEWAY(OKXFutures,     ctx);
  CASE_GATEWAY(BitMartFutures, ctx);
  CASE_GATEWAY(BybitFutures,   ctx);
  default:
    throw std::runtime_error("createGateway unknown market name " + static_cast<int>(name));
  }
}

} // namespace MarketConnection

} // namespace nblg
