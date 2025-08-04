#pragma once

namespace nblg {

namespace MarketConnection {

struct ObjectCTX {
};

class Object {
public:
  virtual ~Object() = default;

  virtual void start() = 0;
  virtual void stop() = 0;
  virtual void restart() = 0;
};

} // namespace MarketConnection

} // namespace nblg
