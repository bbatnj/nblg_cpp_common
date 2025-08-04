#pragma once

#include <stdexcept>
#include <string>

namespace nblg {

namespace MarketConnection {

namespace BitMartFutures {

// BTCUSDT.BMF ==> BTCUSDT
inline std::string snSymbolToExch(const std::string& snSymbol) {
  size_t dotPos = snSymbol.find('.');
  if (dotPos == std::string::npos) [[unlikely]] {
    throw std::invalid_argument("BitMart snSymbolToExch invalid symbol " + snSymbol);
  }

  return snSymbol.substr(0, dotPos);
}

} // end namesapce BitMartFutures

} // end namespace MarketConnection

} // end namespace nblg
