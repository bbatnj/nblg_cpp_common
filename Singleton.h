#pragma once

#include "Macros.h"

namespace nblg {

template <typename Class>
class Singleton {
public:
  static Class& instance() noexcept {
    static Class _instance;
    return _instance;
  }
  DELETE_COPY_AND_ASSIGN(Singleton);
  DELETE_MOVE_AND_ASSIGN(Singleton);

protected:
  Singleton() = default;
  ~Singleton() = default;
};

}

