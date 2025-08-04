#pragma once

#include <string>

namespace nblg {

  class Args {
  public:
    Args() = default;
    DEFAULT_COPY_AND_ASSIGN(Args);
    DEFAULT_MOVE_AND_ASSIGN(Args);

  public:
    std::string name;
    double xxx = 1.23;
  };

}

