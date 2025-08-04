#pragma once

#include "CryptoLib/LwsClient.h"
#include "EngineCoreBase.h"
#include "InstrUniv.h"
#include "MarketConnection/DataSource.h"
#include "Utilities.h"

#include <set>

namespace nblg {

namespace MarketConnection {

namespace BybitFutures {

struct DataSourceCTX final : public nblg::MarketConnection::DataSourceCTX {
  explicit DataSourceCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w,
                         GlobalCounter& c1, GlobalCounter& c2, const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::DataSourceCTX(pin, i, t, w, c1, c2) {
  }
};

class DataSource final : public nblg::MarketConnection::DataSource {
  public:
    static constexpr int RestPort = 443;
    static constexpr const char* RestHost = "api.bybit.com";
    static constexpr const char* RestBasePath = "/v5";

    static constexpr int WsPort = 443;
    static constexpr const char* WsHost = "stream.bybit.com";
    static constexpr const char* WsPublicBasePath = "/v5/public/linear";
    static constexpr const char* WsPrivateBasePath = "/v5/private";

  private:
    static constexpr int SymbolsSizeMax = 16;
    std::set<std::string> exchSymbols_;
    InstrUniv exchInstrUniv_;

    LwsClient lwsClient_;
    WsRequest reqWsTicker_;
    WsRequest reqWsTrade_;
    WsRequest reqWsDepth_;

    std::vector<ToB> tobVec_;

    static constexpr int64_t DefaultDepthUpdateId = std::numeric_limits<int64_t>::min();
    std::vector<int64_t> instrDepthUpdateId_;

  public:
    DataSource(const DataSourceCTX& ctx);
    ~DataSource() override;
    void start() override;
    void stop() override;
    void restart() override;

  private:
    void initializeLwsRequest();
    void initializeToBVec();
    void initializeUpdateId();

    void reqWsTickerConnect();
    void reqWsTradeConnect();
    void reqWsDepthConnect();

    void reqWsTickerSubscribe();
    void reqWsTradeSubscribe();
    void reqWsDepthSubscribe();

    void onWsTickerMsg(std::string_view json);
    void onWsTradeMsg(std::string_view json);
    void onWsDepthMsg(std::string_view json);
};

} // end namesapce BybitFutures

} // end namespace MarketConnection

} // end namespace nblg
