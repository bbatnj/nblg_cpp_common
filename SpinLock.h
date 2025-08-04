#pragma once

#include <atomic>

namespace nblg {

class SpinLock {
public:
  void lock() noexcept {
    while (true) {
      if (try_lock()) break;
      while (_lock.load(std::memory_order_relaxed));
    }
  }

  bool try_lock() noexcept {
    return !_lock.exchange(State::Locked, std::memory_order_acquire);
  }

  void unlock() noexcept {
    _lock.exchange(State::Free, std::memory_order_release);
  }

private:
  enum State : uint8_t {
    Free = 0,
    Locked = 1
  };
  alignas(64) std::atomic<State> _lock{ State::Free };
};

} //end namespace nblg

