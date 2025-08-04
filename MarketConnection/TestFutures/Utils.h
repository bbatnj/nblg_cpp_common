#pragma once

#include <string>

namespace nblg {

namespace MarketConnection {

namespace TestFutures {

// BTCUSDT.BNF ==> BTCUSDT
inline std::string snSymbolToExch(const std::string& snSymbol) {
  auto pos = snSymbol.find('.');
  return snSymbol.substr(0, pos);
}

} // end namesapce TestFutures

} // end namespace MarketConnection

} // end namespace nblg
