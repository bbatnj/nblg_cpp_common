#include "Sha512.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

using namespace nblg;

// [[maybe_unused]] static void printHex(const unsigned char* data, int sz) {
//   for (int i = 0; i < sz; i++) {
//     printf("%02X ", data[i]);
//   }
//   printf("len=%d\n", sz);
// }
// [[maybe_unused]] static void printW64(const uint64_t* data, int sz) {
//   for (int i = 0; i < sz; i++) {
//     printf("%lx ", data[i]);
//   }
//   printf("len=%d\n", sz);
// }

inline void byteReverseWords64(uint64_t* out, const uint64_t* in, uint32_t byteCount) {
  uint32_t count = byteCount / (uint32_t)sizeof(uint64_t);
  for (uint32_t i = 0; i < count; ++i) {
    out[i] = __builtin_bswap64(in[i]);
  }
}

inline uint64_t rotrFixed64(uint64_t x, uint64_t y) {
  return (x >> y) | (x << (sizeof(y) * 8 - y));
}

Sha512::Sha512()
    : digest_{}, buffer_{}, buffLen_(0), loLen_(0), hiLen_(0) {
  digest_[0] = 0x6a09e667f3bcc908;
  digest_[1] = 0xbb67ae8584caa73b;
  digest_[2] = 0x3c6ef372fe94f82b;
  digest_[3] = 0xa54ff53a5f1d36f1;
  digest_[4] = 0x510e527fade682d1;
  digest_[5] = 0x9b05688c2b3e6c1f;
  digest_[6] = 0x1f83d9abfb41bd6b;
  digest_[7] = 0x5be0cd19137e2179;
}

Sha512::~Sha512() {

}

void Sha512::hashUpdate(const unsigned char* data, uint32_t len) {
  // do block size increments

  //addLength(len);
  uint64_t tmp = loLen_;
  loLen_ += len;
  if (loLen_ < tmp) {
    hiLen_++;  // carry low to high
  }

  if (buffLen_ > 0) {
    uint32_t add = std::min(len, Sha512BlockSize - buffLen_);
    if (add > 0) {
      std::memcpy((unsigned char*)buffer_ + buffLen_, data, add);
      buffLen_ += add;
      data     += add;
      len      -= add;
    }
    if (buffLen_ == Sha512BlockSize) {
      byteReverseWords64(buffer_, buffer_, Sha512BlockSize);
      transform();
      buffLen_ = 0;
    }
  }

  while (len >= Sha512BlockSize) {
    std::memcpy((unsigned char*)buffer_, data, Sha512BlockSize);
    data += Sha512BlockSize;
    len  -= Sha512BlockSize;
    byteReverseWords64(buffer_, buffer_, Sha512BlockSize);
    transform();
  }

  if (len > 0) {
    std::memcpy((unsigned char*)buffer_, data, len);
    buffLen_ = len;
  }
}

void Sha512::hashFinal(unsigned char* hash) {
  // we'll add a 0x80 byte at the end, so make sure we have appropriate buffer length.
  if (buffLen_ > Sha512BlockSize - 1) [[unlikely]] {
    throw std::runtime_error("buffLen_=" + std::to_string(buffLen_) + " greater than Sha512BlockSize - 1");
  }
  ((unsigned char*)buffer_)[buffLen_++] = 0x80; // add 1

  // pad with zeros
  if (buffLen_ > Sha512PadSize) {
    if (buffLen_ < Sha512BlockSize ) {
      std::memset((unsigned char*)buffer_ + buffLen_, 0, Sha512BlockSize - buffLen_);
    }
    buffLen_ += Sha512BlockSize - buffLen_;
    byteReverseWords64(buffer_, buffer_, Sha512BlockSize);
    transform();
    buffLen_ = 0;
  } // (buffLen_ > Sha512PadSize) pad with zeros

  std::memset((unsigned char*)buffer_ + buffLen_, 0, Sha512PadSize - buffLen_);

  // put lengths in bits
  hiLen_ = (loLen_ >> (8 * sizeof(loLen_) - 3)) + (hiLen_ << 3);
  loLen_ = loLen_ << 3;

  // store lengths
  byteReverseWords64(buffer_, buffer_, Sha512PadSize);

  buffer_[Sha512BlockSize / sizeof(uint64_t) - 2] = hiLen_;
  buffer_[Sha512BlockSize / sizeof(uint64_t) - 1] = loLen_;

  transform();

  byteReverseWords64(digest_, digest_, Sha512DigestSize);
  //printf(" digest "); printW64(digest_, Sha512DigestSize / sizeof(uint64_t));
  //printf(" buffer "); printW64(buffer_, Sha512BlockSize  / sizeof(uint64_t));
  //printf(" buffLen=%d loLen=%ld hiLen=%ld\n", buffLen_, loLen_, hiLen_);

  std::memcpy(hash, digest_, Sha512DigestSize);

  // // initialize Sha512 structure for the next use
  // ret = initfp(sha512);
}

#define __SHA512_blk0(i) (W[i] = buffer_[i])

#define __SHA512_blk2(i) (\
               W[ (i)     & 15] += \
            __SHA512_s1(W[((i)-2)  & 15])+ \
               W[((i)-7)  & 15] + \
            __SHA512_s0(W[((i)-15) & 15])  \
        )

#define __SHA512_Ch(x,y,z)  ((z) ^ ((x) & ((y) ^ (z))))
#define __SHA512_Maj(x,y,z) (((x) & (y)) | ((z) & ((x) | (y))))

#define __SHA512_a(i) T[(0-(i)) & 7]
#define __SHA512_b(i) T[(1-(i)) & 7]
#define __SHA512_c(i) T[(2-(i)) & 7]
#define __SHA512_d(i) T[(3-(i)) & 7]
#define __SHA512_e(i) T[(4-(i)) & 7]
#define __SHA512_f(i) T[(5-(i)) & 7]
#define __SHA512_g(i) T[(6-(i)) & 7]
#define __SHA512_h(i) T[(7-(i)) & 7]

#define __SHA512_S0(x) (rotrFixed64(x,28) ^ rotrFixed64(x,34) ^ rotrFixed64(x,39))
#define __SHA512_S1(x) (rotrFixed64(x,14) ^ rotrFixed64(x,18) ^ rotrFixed64(x,41))
#define __SHA512_s0(x) (rotrFixed64(x,1)  ^ rotrFixed64(x,8)  ^ ((x)>>7))
#define __SHA512_s1(x) (rotrFixed64(x,19) ^ rotrFixed64(x,61) ^ ((x)>>6))

#define __SHA512_R(i) \
    __SHA512_h(i) += __SHA512_S1(__SHA512_e(i)) + __SHA512_Ch(__SHA512_e(i),__SHA512_f(i),__SHA512_g(i)) + K512[(i)+j] + (j ? __SHA512_blk2(i) : __SHA512_blk0(i)); \
    __SHA512_d(i) += __SHA512_h(i); \
    __SHA512_h(i) += __SHA512_S0(__SHA512_a(i)) + __SHA512_Maj(__SHA512_a(i),__SHA512_b(i),__SHA512_c(i))

void Sha512::transform() {
  uint64_t T[8];
  uint64_t W[16];

  // Copy digest to working vars
  std::memcpy(T, digest_, sizeof(T));

  // 80 operations, partially loop unrolled
  for (uint32_t j = 0; j < 80; j += 16) {
    __SHA512_R( 0); __SHA512_R( 1); __SHA512_R( 2); __SHA512_R( 3);
    __SHA512_R( 4); __SHA512_R( 5); __SHA512_R( 6); __SHA512_R( 7);
    __SHA512_R( 8); __SHA512_R( 9); __SHA512_R(10); __SHA512_R(11);
    __SHA512_R(12); __SHA512_R(13); __SHA512_R(14); __SHA512_R(15);
  }

  // Add the working vars back into digest
  digest_[0] += __SHA512_a(0);
  digest_[1] += __SHA512_b(0);
  digest_[2] += __SHA512_c(0);
  digest_[3] += __SHA512_d(0);
  digest_[4] += __SHA512_e(0);
  digest_[5] += __SHA512_f(0);
  digest_[6] += __SHA512_g(0);
  digest_[7] += __SHA512_h(0);
}

