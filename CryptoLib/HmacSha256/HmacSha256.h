// g++ -O3 -std=c++2a -msse4 -msha HmacSha256.cpp

#pragma once

#include <cstdint>

namespace nblg {

  class HmacSha256 { 
  public:
    static constexpr uint32_t SHA256_BLOCK_SIZE = 64;
    static constexpr uint32_t SHA256_HASH_SIZE  = 32;
    static constexpr uint32_t SIGN_BIN_SIZE  = 32;
    static constexpr uint32_t SIGN_HEX_SIZE  = 64;
  private:
    static constexpr uint8_t I_PAD = 0x36;
    static constexpr uint8_t O_PAD = 0x5C;

  public:
    static void signBin(const char* key, uint32_t keyLen, const char* data, uint32_t dataLen, char* out);
    static void signHex(const char* key, uint32_t keyLen, const char* data, uint32_t dataLen, char* out);
  private:
    static void sha256(uint32_t state[8], const uint8_t msg[], uint32_t blockNum);
  };

} // namespace nblg

