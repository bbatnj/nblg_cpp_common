#pragma once

#include <stdexcept>
#include <string>

namespace nblg {

namespace MarketConnection {

namespace BybitFutures {

// BTCUSDT.BBF ==> BTCUSDT
inline std::string snSymbolToExch(const std::string& snSymbol) {
  size_t dotPos = snSymbol.find('.');
  if (dotPos == std::string::npos) [[unlikely]] {
    throw std::invalid_argument("Bybit snSymbolToExch invalid symbol " + snSymbol);
  }

  return snSymbol.substr(0, dotPos);
}

} // end namesapce BybitFutures

} // end namespace MarketConnection

} // end namespace nblg
