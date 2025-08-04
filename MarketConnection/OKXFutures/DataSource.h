#pragma once

#include "CryptoLib/LwsClient.h"
#include "EngineCoreBase.h"
#include "InstrUniv.h"
#include "MarketConnection/DataSource.h"
#include "Utilities.h"

#include <set>

namespace nblg {

namespace MarketConnection {

namespace OKXFutures {
// https://www.okx.com/docs-v5/en/#overview-websocket-overview
// https://www.okx.com/docs-v5/en/#overview-websocket-login
// https://www.okx.com/docs-v5/en/#order-book-trading-trade-ws-place-order
// sign=CryptoJS.enc.Base64.stringify(CryptoJS.HmacSHA256(timestamp +'GET'+'/users/self/verify', secretKey)) 
// timestamp: the Unix Epoch time, the unit is seconds, e.g. 1704876947

struct DataSourceCTX final : public nblg::MarketConnection::DataSourceCTX {
  std::string apiKeyPath;
  std::string passphrasePath;
  std::string secretKeyPath;
  bool isVIP;

  explicit DataSourceCTX(int pin, const InstrUniv& i, TradingStatusMgr& t, engine::DataBuffer::Writer* w,
                         GlobalCounter& c1, GlobalCounter& c2, const nlohmann::json& jsonConfig)
      : nblg::MarketConnection::DataSourceCTX(pin, i, t, w, c1, c2),
        apiKeyPath(jsonConfig.at("apiKeyPath")),
        passphrasePath(jsonConfig.at("passphrasePath")),
        secretKeyPath(jsonConfig.at("secretKeyPath")),
        isVIP(jsonConfig.at("isVIP")) {
  }
};

class DataSource final : public nblg::MarketConnection::DataSource {
  public:
    // 8.210.36.204 1.4x
    static constexpr int WsPort = 8443;
    static constexpr const char WsHost[] = "ws.okx.com";
    static constexpr const char WsPublicPath[] = "/ws/v5/public";
    //static constexpr const char WsBusinessPath[] = "/ws/v5/business";

  private:
    static constexpr int SymbolsSizeMax = 16;
    std::set<std::string> exchSymbols_;
    InstrUniv exchInstrUniv_;

    std::string apiKey_{};
    std::string passphrase_{};
    std::string secretKey_{};
    bool isVIP_ = false;

    LwsClient lwsClient_;
    WsRequest reqWsTicker_;
    WsRequest reqWsTrade_;
    WsRequest reqWsDepth_;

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
    void initializeUpdateId();

    void reqWsTickerConnect();
    void reqWsTradeConnect();
    void reqWsDepthConnect();
    void reqWsDepthLogin();

    void reqWsTickerSubscribe();
    void reqWsTradeSubscribe();
    void reqWsDepthSubscribeBooks();
    void reqWsDepthSubscribeBooks(const std::string& exchSymbol);
    void reqWsDepthUnsubscribeBooks(const std::string& exchSymbol);
    void reqWsDepthSubscribeBooksL2Tbt();
    void reqWsDepthSubscribeBooksL2Tbt(const std::string& exchSymbol);
    void reqWsDepthUnsubscribeBooksL2Tbt(const std::string& exchSymbol);

    void onWsDepthLogin(std::string_view json);
    void onWsTickerMsg(std::string_view json);
    void onWsTradeMsg(std::string_view json);
    void onWsDepthMsg(std::string_view json);
    void onWsDepthUnsubscribe(std::string_view json);
};

} // end namesapce OKXFutures

} // end namespace MarketConnection

} // end namespace nblg
