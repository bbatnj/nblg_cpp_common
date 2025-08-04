#pragma once

#include "EngineCoreBase.h"
#include "InstrUniv.h"
#include "CryptoLib/LwsClient.h"
#include "MarketConnection/DataSource.h"
#include "Utilities.h"

#include <set>

namespace nblg {

namespace MarketConnection {

namespace TestFutures {
// https://developers.binance.com/docs/derivatives/usds-margined-futures/general-info

struct DataSourceCTX final : public nblg::MarketConnection::DataSourceCTX {

  explicit DataSourceCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w,
                         GlobalCounter& c1, GlobalCounter& c2, const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::DataSourceCTX(pin, i, t, w, c1, c2) {
  }
};

class DataSource final : public nblg::MarketConnection::DataSource {
  public:
    static constexpr int RestPort = 9900;
    static constexpr const char RestHost[] = "localhost";

    static constexpr int WsPort = 9901;
    static constexpr const char WsHost[] = "localhost";
    static constexpr const char RawStreamPath[] = "/ws";

  private:
    static constexpr int SymbolsSizeMax = 16;
    std::vector<std::string> exchSymbols_;
    InstrUniv exchInstrUniv_;
    std::size_t requestId_ = 0;

    LwsClient lwsClient_;
    WsRequest reqWsTicker_;

  public:
    DataSource(const DataSourceCTX& ctx);
    ~DataSource() override;
    void start() override;
    void stop() override;
    void restart() override;

  private:
    void initializeLwsRequest();

    void reqWsTickerConnect();
    void reqWsTickerSubscribe();
    void onWsTicker(std::string_view json);

};

} // end namesapce TestFutures

} // end namespace MarketConnection

} // end namespace nblg
