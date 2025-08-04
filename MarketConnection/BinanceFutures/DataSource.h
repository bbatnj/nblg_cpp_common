#pragma once

#include "EngineCoreBase.h"
#include "InstrUniv.h"
#include "CryptoLib/LwsClient.h"
#include "MarketConnection/DataSource.h"
#include "Utilities.h"

#include <set>

namespace nblg {

namespace MarketConnection {

namespace BinanceFutures {
// https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

struct DataSourceCTX final : public nblg::MarketConnection::DataSourceCTX {

  explicit DataSourceCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w,
                         GlobalCounter& c1, GlobalCounter& c2, const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::DataSourceCTX(pin, i, t, w, c1, c2) {
  }
};

class DataSource final : public nblg::MarketConnection::DataSource {
  public:
    static constexpr int RestPort = 443;
    //static constexpr const char RestHost[] = "fapi.binance.com";
    static constexpr const char RestHost[] = "fapi-mm.binance.com";

    static constexpr int WsPort = 443;
    //static constexpr const char WsHost[] = "fstream.binance.com";
    static constexpr const char WsHost[] = "fstream-mm.binance.com";
    //static constexpr const char CombinedStreamPath[] = "/stream?streams=";
    static constexpr const char RawStreamPath[] = "/ws";

  private:
    static constexpr int SymbolsSizeMax = 16;
    std::vector<std::string> exchSymbols_;
    std::vector<std::string> streamSymbols_;
    InstrUniv exchInstrUniv_;
    std::size_t requestId_ = 0;

    LwsClient lwsClient_;
    std::unordered_map<std::string, HttpRequest> reqQueryDepthMap_;
    WsRequest reqWsTicker_;
    WsRequest reqWsTrade_;
    WsRequest reqWsDepth_;

    static constexpr int64_t MaxUpdateId = std::numeric_limits<int64_t>::max();
    static constexpr int64_t MinUpdateId = std::numeric_limits<int64_t>::min();
    std::vector<int64_t> instrSnapshotUpdateId_;
    std::vector<int64_t> instrDepthUpdateId_;

  public:
    DataSource(const DataSourceCTX& ctx);
    ~DataSource() override;
    void start() override;
    void stop() override;
    void restart() override;

  private:
    void initializeLwsRequest();
    void initializeUpdateId();

    void reqWsTickerConnect();
    void reqWsTradeConnect();
    void reqWsDepthConnect();

    void reqWsTickerSubscribe();
    void reqWsTradeSubscribe();
    void reqWsDepthSubscribe();

    void queryDepthSnapshot(const std::string& exchSymbol);

    // void onWsCombinedFuturesBookTicker(const std::string& json);
    // void onWsCombinedTrade(const std::string& json);
    // void onWsCombinedAggTrade(const std::string& json);
    // void onWsCombinedDepth(const std::string& json);
    void onWsTicker(std::string_view json);
    void onWsTrade(std::string_view json);
    void onWsDepth(std::string_view json);
    void onRestQueryDepthSnapshot(const std::string& exchSymbol, const std::string& json);

};

} // end namesapce BinanceFutures

} // end namespace MarketConnection

} // end namespace nblg
