#include "SPMSRing.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

constexpr static size_t N = 1000ULL * 1000 * 100 * 1;
constexpr static size_t L = 128;

struct Obj {
  double a[L];
};

bool verifyObj(Obj& obj) {
  for (size_t k = 0; k < L; ++k) {
    if (obj.a[k] != obj.a[0]) {
      return false;
    }
  }
  return true;
}

std::atomic<size_t> counter = 0;

int main() {
  int ringCapacity = 128;
  SPMSRing* ring = SPMSRing::Create(ringCapacity, sizeof(Obj));

  std::atomic_bool sub0Run = false;
  std::atomic_bool sub1Run = false;

  std::thread sub0([ring, &sub0Run] {
    sub0Run.store(true);
    int ringIndex = 0;
    while (sub0Run.load()) {
      int size = ring->Size();
      if (ringIndex >= size) continue;  
      auto obj = ring->Get<Obj>(ringIndex++);
      if (!verifyObj(obj)) std::cout << "INCORRECT DATA READ" << std::endl;
      counter.fetch_add(1);     
    }
  });

  std::thread sub1([ring, &sub1Run] {
    sub1Run.store(true);
    int ringIndex = 0;
    while (sub1Run.load()) {
      //std::this_thread::sleep_for(std::chrono::milliseconds(1));
      int size = ring->Size();
      if (ringIndex >= size) continue;  
      auto obj = ring->Get<Obj>(ringIndex++);
      if (!verifyObj(obj)) std::cout << "INCORRECT DATA READ" << std::endl;
      counter.fetch_add(1);     
    }
  });

  std::thread pub([ring] {
    for (size_t i = 0; i < N; ++i) {
      //std::this_thread::sleep_for(std::chrono::milliseconds(600));
      auto buffer = ring->NextBufferToWrite();
      auto obj = new (buffer) Obj();
      for(size_t j = 0; j < L; ++j) {
        obj->a[j] = i;
      }
      ring->CommitNextBuffer();
    }
  });

  pub.join();
  std::cout << "pub done" << std::endl;
  sub0Run.store(false);
  sub1Run.store(false);
  sub0.join();
  sub1.join();

  std::cout << counter.load() <<std::endl;
  return 0;
}

