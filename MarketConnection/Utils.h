#pragma once

#include "nlohmann/json.hpp"

#include <stdexcept>
#include <string>

namespace nblg {

namespace MarketConnection {

enum class ConnectionStatus : uint8_t {
  Connecting = 0,
  Connected,
  Disconnecting,
  Disconnected,
  RemoteClosed,
};

inline int64_t convStr13ToInt64(const char* buf) {
  return buf[0]  * 1000000000000LL
        + buf[1]  * 100000000000LL
        + buf[2]  * 10000000000LL
        + buf[3]  * 1000000000LL
        + buf[4]  * 100000000LL
        + buf[5]  * 10000000LL
        + buf[6]  * 1000000LL
        + buf[7]  * 100000LL
        + buf[8]  * 10000LL
        + buf[9]  * 1000LL
        + buf[10] * 100LL
        + buf[11] * 10LL
        + buf[12]
        - 53333333333328LL;
}

} // end namespace MarketConnection

}
