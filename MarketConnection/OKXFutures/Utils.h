#pragma once

#include "CryptoLib/Base64.h"
#include "CryptoLib/HmacSha256/HmacSha256.h"
#include "MarketConnection/Utils.h"

#include <stdexcept>
#include <string>

namespace nblg {

namespace MarketConnection {

namespace OKXFutures {

// BTCUSDT.OKF ==> BTC-USDT-SWAP
inline std::string snSymbolToExch(const std::string& snSymbol) {
  size_t dotPos = snSymbol.find('.');
  if (dotPos == std::string::npos) [[unlikely]] {
    throw std::invalid_argument("OKX snSymbolToExch invalid symbol " + snSymbol);
  }

  const auto& prefix = snSymbol.substr(0, dotPos); 
  size_t symbolPos = prefix.size() - 4;
  return fmt::format("{}-{}-SWAP", prefix.substr(0, symbolPos), prefix.substr(symbolPos));
}

inline std::string sign(const std::string& key, const std::string& msg) {
  char bytes[HmacSha256::SIGN_BIN_SIZE];
  HmacSha256::signBin(key.c_str(), key.size(), msg.c_str(), msg.size(), bytes);

  std::string b64(44, '\0'); // ceil(32 / 3) * 4
  int b64Len = 0;
  Base64::encode((const unsigned char*)bytes, HmacSha256::SIGN_BIN_SIZE, (unsigned char*)b64.data(), &b64Len);

  return b64;
}

inline std::string genLoginMsg(const std::string& apiKey, const std::string& passphrase, const std::string& secretKey) {
  auto timestamp = getEpochSs();
  auto query = fmt::format("{}GET/users/self/verify", timestamp);
  std::string signature = sign(secretKey, query);

  return fmt::format(
    R"({{"op":"login","args":[{{"apiKey":"{}","passphrase":"{}","timestamp":"{}","sign":"{}"}}]}})",
    apiKey, passphrase, timestamp, signature);
}

} // end namesapce OKXFutures

} // end namespace MarketConnection

} // end namespace nblg
