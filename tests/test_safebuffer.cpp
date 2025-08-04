//
// Created by bb on 1/22/24.
//
#include <thread>
#include "Utilities.h"

using namespace std;
using namespace nblg;

static constexpr size_t N = 128;
static constexpr size_t L = 1000 * 1000 * 64;
struct Data {
  double x[N];
};


bool verify(const Data& p) {
  for (int i = 0; i < N; ++i) {
    if (p.x[i] != p.x[0]) throw std::runtime_error("INCORRECT DATA READ!!!!");
  }
  return true;
}


void fill(Data& temp, int z) {
  for (size_t i = 0; i < N; ++i) {
    temp.x[i] = z;
  }
}

int main() {
  std::cout << "start" << std::endl;

  SIMRBuffer<Data> buffer(32);

  auto pReader1 = buffer.getReader();
  auto pReader2 = buffer.getReader();
//  auto pReader3 = buffer.getReader();
//  auto pReader4 = buffer.getReader();
//  auto pReader5 = buffer.getReader();
//  auto pReader6 = buffer.getReader();

  auto pWriter  = buffer.getWriter();

  using Reader = SIMRBuffer<Data>::Reader;
  using PReader = std::unique_ptr<Reader>;

  auto fRead = [&](bool& start, PReader&& pReader) {
    Data temp;
    size_t counter = 0;
    while(!start){
      ;
    }

    while (counter < L) {
      if (pReader->read(temp)) {
        verify(temp);
        if(temp.x[0] != counter)
          throw std::runtime_error("INCORRECT - II DATA READ!!!!");
        ++counter;
      }
    }
  };

  bool start1 = false;
  std::thread readerI(fRead, std::ref(start1), std::move(pReader1));

  bool start2 = false;
  std::thread readerII(fRead, std::ref(start2), std::move(pReader2));
  /////for reader 3 - 6
//  bool start3 = false;
//  std::thread readerIII(fRead, std::ref(start3), std::move(pReader3));
//
//  bool start4 = false;
//  std::thread reader4(fRead, std::ref(start4), std::move(pReader4));
//  bool start5 = false;
//  std::thread reader5(fRead, std::ref(start5), std::move(pReader5));
//  bool start6 = false;
//  std::thread reader6(fRead, std::ref(start6), std::move(pReader6));

  bool startWrite = false;
  std::thread writer([&]() {
    Data temp;
    while(!startWrite){
      ;
    }
    for (size_t i = 0; i < L; ++i) {
      fill(temp, i);
      pWriter->write(temp);}
    }
  );

  auto start_time = std::chrono::high_resolution_clock::now();

  start1 = true;
  start2 = true;
//  start3 = true;
//  start4 = true;
//  start5 = true;
//  start6 = true;

  readerI.join();
  readerII.join();
//  readerIII.join();
//  reader4.join();
//  reader5.join();
//  reader6.join();
  writer.join();

  auto end_time = std::chrono::high_resolution_clock::now();

  auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end_time - start_time);
  // Print the duration
  std::cout << "Per Block Time Taken: " << duration.count() / (L) << " nanoseconds" << std::endl;



  return 0;

}