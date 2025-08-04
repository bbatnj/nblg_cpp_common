#include "SPMSRing.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

struct Obj {
  double a;
  double b;
};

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
      std::cout << "sub0 obj=" << obj.a << "," << obj.b << "\n";
    }
  });

  std::thread sub1([ring, &sub1Run] {
    sub1Run.store(true);
    int ringIndex = 0;
    while (sub1Run.load()) {
      int size = ring->Size();
      if (ringIndex >= size) continue;  
      auto obj = ring->Get<Obj>(ringIndex++);
      std::cout << "sub1 obj=" << obj.a << "," << obj.b << "\n";
    }
  });

  std::thread pub([ring] {
    for (int i = 0; i < 10; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(600));
      auto buffer = ring->NextBufferToWrite();
      auto obj = new (buffer) Obj();
      obj->a = i;
      obj->b = i + 0.01;
      ring->CommitNextBuffer();
    }
  });

  pub.join();
  std::cout << "pub done" << std::endl;
  sub0Run.store(false);
  sub1Run.store(false);
  sub0.join();
  sub1.join();

  return 0;
}

