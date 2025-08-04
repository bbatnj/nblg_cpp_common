#pragma once

#include <atomic>
#include <stdexcept>
#include <string>


static constexpr int CacheLineSize = 64;

static int log2i(int n) {
  return sizeof(int) * 8 - __builtin_clz(n) - 1;
}

static int pow2i(int exp) {
  return 1 << exp;
}

static int ceil2i(int n) {
  // n must > 1
  // TODO: consider c++20 std::bit_ceil
  return 1 << (64 - __builtin_clzl(n - 1));
}

class SPMSRing {
private:
  char pad0[CacheLineSize] = { 0 };

  int mask;
  int blockSizeLog2;
  std::atomic<int> size = 0;
  bool needFreeMemory;

  char pad1[CacheLineSize
    - sizeof(mask) - sizeof(blockSizeLog2)
    - sizeof(size)
    - sizeof(needFreeMemory)]
    = { 0 };

private:
  SPMSRing() = default;
  ~SPMSRing() = default;

public:
  static int GetBufferSize(int capacity, int blockSize) {
    int realCapacity = ceil2i(capacity);
    auto realBlockSize = ceil2i(blockSize);
    return static_cast<int>(sizeof(SPMSRing)) + (realCapacity * realBlockSize);
  }

  static SPMSRing * Create(int capacity, int blockSize, void * buffer = nullptr, int bufferSize = 0) {
    static_assert(sizeof(SPMSRing) == 128U);
    int realCapacity = ceil2i(capacity);
    auto blockSizeLog2 = log2i(blockSize);
    if (pow2i(blockSizeLog2) < blockSize) blockSizeLog2++;
    auto arraySize = realCapacity << blockSizeLog2;
    auto requiredBufferSize = static_cast<int>(sizeof(SPMSRing)) + arraySize;

    auto needFreeMemory = !buffer;
    if (!buffer)
      buffer = operator new(requiredBufferSize);
    else if (bufferSize < requiredBufferSize)
      throw std::runtime_error("Inssuficient buffer. Requires at least "
        + std::to_string(requiredBufferSize) + " but get only " + std::to_string(bufferSize));

    auto ring = new(buffer) SPMSRing();
    ring->mask = realCapacity - 1;
    ring->blockSizeLog2 = blockSizeLog2;
    ring->needFreeMemory = needFreeMemory;

    auto array = static_cast<char *>(buffer) + sizeof(SPMSRing);
    new(array) char[arraySize]{};
    //memset(array, 0, arraySize);

    return ring;
  }

  static void Free(SPMSRing * ring) {
    if (ring->needFreeMemory)
      operator delete(ring);
  }

  SPMSRing(const SPMSRing & rhs) = delete;
  SPMSRing & operator=(const SPMSRing & rhs) = delete;
  SPMSRing(const SPMSRing && rhs) = delete;
  SPMSRing & operator=(SPMSRing && rhs) = delete;

private:
  char * GetBuffer(int index) const {
    int offset = (index & mask) << blockSizeLog2;
    return (char *)this + sizeof(SPMSRing) + offset;
  }

public:
  template <typename Element, typename... Args>
  Element & EmplaceBack(Args&&... args) {
    // Assert((int)sizeof(Element) <= (1 << blockSizeLog2));
    auto index = size.load(std::memory_order_relaxed);
    auto element = new (GetBuffer(index)) Element(std::forward<Args>(args)...);
    size.store(index + 1, std::memory_order_release);
    return *element;
  }

  template <typename T>
  void Add(const T & value) {
    EmplaceBack<T>(value);
  }

  template <typename T>
  void Add(T & value) {
    EmplaceBack<T>(value);
  }

  template <typename T>
  void Add(T && value) {
    EmplaceBack<T>(std::move(value));
  }

  void * Get(int index) const {
    int sz = size.load(std::memory_order_acquire);
    if (index < sz - mask - 1 || index >= sz)
      throw std::runtime_error("Index out of bounds: " + std::to_string(index)
        + " " + std::to_string(FirstAvailableIndex()) + " " + std::to_string(size));
    return GetBuffer(index);
  }

  template <typename T>
  T & Get(int index) {
    return *reinterpret_cast<T*>(Get(index));
  }

  template <typename T>
  const T & Get(int index) const {
    return *reinterpret_cast<T*>(Get(index));
  }

  void * NextBufferToWrite() const {
    auto index = size.load(std::memory_order_relaxed);
    return GetBuffer(index);
  }

  int CommitNextBuffer() {
    return size.fetch_add(1, std::memory_order_release);
  }

  int Capacity() const {
    return mask + 1;
  }

  int Size() const {
    return size.load(std::memory_order_acquire);
  }

  int FirstAvailableIndex() const {
    return std::max(0, Size() - Capacity());
  }

};

