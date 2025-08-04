// echo -n "symbol=BTCUSDT&side=BUY&type=LIMIT&quantity=1&price=9000&timeInForce=GTC&recvWindow=5000&timestamp=1591702613943" | openssl dgst -sha256 -hmac "2b5eb11e18796d12d88f13dc27dbbd02c2cc51ff7059765ed9821957d82bb4d9"
// (stdin)= 3c661234138461fcc7a7d8746c6558c9842d4e10870d2ecbedf7777cad694af9

#include "HmacSha256.h"

#include <cstring>
#include <stdexcept>
#include <x86intrin.h>

using namespace nblg;

/*
Block padding rule before sha256 calculation (each block is 64 bytes)
1. If the current block has enough space:
  Padding starts with 0x80.
  Zeros fill the block, leaving the last 8 bytes for the message length.
2. If the current block has less than 8 bytes remaining:
  Add the 0x80 byte to the current block.
  Fill the rest of the block with zeros.
  Create a new block (entirely zeros except for the last 8 bytes, which store the message length).
3. 1 block  can hold max 64 * 1 - 9 =  55 bytes
   2 blocks can hold max 64 * 2 - 9 = 119 bytes
   3 blocks can hold max 64 * 3 - 9 = 183 bytes

Example:
10 bytes msg
block1: 10 (data) + 1 (0x80) + 45 (zeros) + 8 (length)

56 bytes msg
block1: 56 (data) + 1 (0x80) + 7 (zeros)
block2: 56 (zeros) + 8 (length)

64 bytes msg
block1: 64 (data)
block2: 1 (0x80) + 55 (zeros) + 8 (length)

120 bytes msg
block1: 64 (data)
block2: 56 (data) + 1 (0x80) + 7 (zeros)
block3: 56 (zeros) + 8 (length)

154 bytes msg
block1: 64 (data)
block2: 64 (data)
block3: 26 (data) + 1 (0x80) + 37 (zeros) + 8 (length) = 64 bytes
*/

// Based on https://github.com/noloader/SHA-Intrinsics/blob/master/sha256-x86.c
void HmacSha256::sha256(uint32_t state[8], const uint8_t msg[], uint32_t blockNum) {
  // initial state
  state[0] = 0x6a09e667;
  state[1] = 0xbb67ae85;
  state[2] = 0x3c6ef372;
  state[3] = 0xa54ff53a,
  state[4] = 0x510e527f;
  state[5] = 0x9b05688c;
  state[6] = 0x1f83d9ab;
  state[7] = 0x5be0cd19;

  __m128i STATE0, STATE1;
  __m128i MSG, TMP;
  __m128i MSG0, MSG1, MSG2, MSG3;
  __m128i ABEF_SAVE, CDGH_SAVE;
  const __m128i MASK = _mm_set_epi64x(0x0c0d0e0f08090a0bULL, 0x0405060700010203ULL);

  /* Load initial values */
  TMP = _mm_loadu_si128((const __m128i*) &state[0]);
  STATE1 = _mm_loadu_si128((const __m128i*) &state[4]);

  TMP = _mm_shuffle_epi32(TMP, 0xB1);          /* CDAB */
  STATE1 = _mm_shuffle_epi32(STATE1, 0x1B);    /* EFGH */
  STATE0 = _mm_alignr_epi8(TMP, STATE1, 8);    /* ABEF */
  STATE1 = _mm_blend_epi16(STATE1, TMP, 0xF0); /* CDGH */

  uint32_t i;
  uint8_t* data;
  for (i = 0, data = (uint8_t*)msg; i < blockNum; ++i, data += 64) {
    /* Save current state */
    ABEF_SAVE = STATE0;
    CDGH_SAVE = STATE1;

    /* Rounds 0-3 */
    MSG = _mm_loadu_si128((const __m128i*) (data+0));
    MSG0 = _mm_shuffle_epi8(MSG, MASK);
    MSG = _mm_add_epi32(MSG0, _mm_set_epi64x(0xE9B5DBA5B5C0FBCFULL, 0x71374491428A2F98ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);

    /* Rounds 4-7 */
    MSG1 = _mm_loadu_si128((const __m128i*) (data+16));
    MSG1 = _mm_shuffle_epi8(MSG1, MASK);
    MSG = _mm_add_epi32(MSG1, _mm_set_epi64x(0xAB1C5ED5923F82A4ULL, 0x59F111F13956C25BULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG0 = _mm_sha256msg1_epu32(MSG0, MSG1);

    /* Rounds 8-11 */
    MSG2 = _mm_loadu_si128((const __m128i*) (data+32));
    MSG2 = _mm_shuffle_epi8(MSG2, MASK);
    MSG = _mm_add_epi32(MSG2, _mm_set_epi64x(0x550C7DC3243185BEULL, 0x12835B01D807AA98ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG1 = _mm_sha256msg1_epu32(MSG1, MSG2);

    /* Rounds 12-15 */
    MSG3 = _mm_loadu_si128((const __m128i*) (data+48));
    MSG3 = _mm_shuffle_epi8(MSG3, MASK);
    MSG = _mm_add_epi32(MSG3, _mm_set_epi64x(0xC19BF1749BDC06A7ULL, 0x80DEB1FE72BE5D74ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG3, MSG2, 4);
    MSG0 = _mm_add_epi32(MSG0, TMP);
    MSG0 = _mm_sha256msg2_epu32(MSG0, MSG3);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG2 = _mm_sha256msg1_epu32(MSG2, MSG3);

    /* Rounds 16-19 */
    MSG = _mm_add_epi32(MSG0, _mm_set_epi64x(0x240CA1CC0FC19DC6ULL, 0xEFBE4786E49B69C1ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG0, MSG3, 4);
    MSG1 = _mm_add_epi32(MSG1, TMP);
    MSG1 = _mm_sha256msg2_epu32(MSG1, MSG0);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG3 = _mm_sha256msg1_epu32(MSG3, MSG0);

    /* Rounds 20-23 */
    MSG = _mm_add_epi32(MSG1, _mm_set_epi64x(0x76F988DA5CB0A9DCULL, 0x4A7484AA2DE92C6FULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG1, MSG0, 4);
    MSG2 = _mm_add_epi32(MSG2, TMP);
    MSG2 = _mm_sha256msg2_epu32(MSG2, MSG1);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG0 = _mm_sha256msg1_epu32(MSG0, MSG1);

    /* Rounds 24-27 */
    MSG = _mm_add_epi32(MSG2, _mm_set_epi64x(0xBF597FC7B00327C8ULL, 0xA831C66D983E5152ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG2, MSG1, 4);
    MSG3 = _mm_add_epi32(MSG3, TMP);
    MSG3 = _mm_sha256msg2_epu32(MSG3, MSG2);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG1 = _mm_sha256msg1_epu32(MSG1, MSG2);

    /* Rounds 28-31 */
    MSG = _mm_add_epi32(MSG3, _mm_set_epi64x(0x1429296706CA6351ULL,  0xD5A79147C6E00BF3ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG3, MSG2, 4);
    MSG0 = _mm_add_epi32(MSG0, TMP);
    MSG0 = _mm_sha256msg2_epu32(MSG0, MSG3);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG2 = _mm_sha256msg1_epu32(MSG2, MSG3);

    /* Rounds 32-35 */
    MSG = _mm_add_epi32(MSG0, _mm_set_epi64x(0x53380D134D2C6DFCULL, 0x2E1B213827B70A85ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG0, MSG3, 4);
    MSG1 = _mm_add_epi32(MSG1, TMP);
    MSG1 = _mm_sha256msg2_epu32(MSG1, MSG0);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG3 = _mm_sha256msg1_epu32(MSG3, MSG0);

    /* Rounds 36-39 */
    MSG = _mm_add_epi32(MSG1, _mm_set_epi64x(0x92722C8581C2C92EULL, 0x766A0ABB650A7354ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG1, MSG0, 4);
    MSG2 = _mm_add_epi32(MSG2, TMP);
    MSG2 = _mm_sha256msg2_epu32(MSG2, MSG1);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG0 = _mm_sha256msg1_epu32(MSG0, MSG1);

    /* Rounds 40-43 */
    MSG = _mm_add_epi32(MSG2, _mm_set_epi64x(0xC76C51A3C24B8B70ULL, 0xA81A664BA2BFE8A1ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG2, MSG1, 4);
    MSG3 = _mm_add_epi32(MSG3, TMP);
    MSG3 = _mm_sha256msg2_epu32(MSG3, MSG2);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG1 = _mm_sha256msg1_epu32(MSG1, MSG2);

    /* Rounds 44-47 */
    MSG = _mm_add_epi32(MSG3, _mm_set_epi64x(0x106AA070F40E3585ULL, 0xD6990624D192E819ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG3, MSG2, 4);
    MSG0 = _mm_add_epi32(MSG0, TMP);
    MSG0 = _mm_sha256msg2_epu32(MSG0, MSG3);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG2 = _mm_sha256msg1_epu32(MSG2, MSG3);

    /* Rounds 48-51 */
    MSG = _mm_add_epi32(MSG0, _mm_set_epi64x(0x34B0BCB52748774CULL, 0x1E376C0819A4C116ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG0, MSG3, 4);
    MSG1 = _mm_add_epi32(MSG1, TMP);
    MSG1 = _mm_sha256msg2_epu32(MSG1, MSG0);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);
    MSG3 = _mm_sha256msg1_epu32(MSG3, MSG0);

    /* Rounds 52-55 */
    MSG = _mm_add_epi32(MSG1, _mm_set_epi64x(0x682E6FF35B9CCA4FULL, 0x4ED8AA4A391C0CB3ULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG1, MSG0, 4);
    MSG2 = _mm_add_epi32(MSG2, TMP);
    MSG2 = _mm_sha256msg2_epu32(MSG2, MSG1);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);

    /* Rounds 56-59 */
    MSG = _mm_add_epi32(MSG2, _mm_set_epi64x(0x8CC7020884C87814ULL, 0x78A5636F748F82EEULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    TMP = _mm_alignr_epi8(MSG2, MSG1, 4);
    MSG3 = _mm_add_epi32(MSG3, TMP);
    MSG3 = _mm_sha256msg2_epu32(MSG3, MSG2);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);

    /* Rounds 60-63 */
    MSG = _mm_add_epi32(MSG3, _mm_set_epi64x(0xC67178F2BEF9A3F7ULL, 0xA4506CEB90BEFFFAULL));
    STATE1 = _mm_sha256rnds2_epu32(STATE1, STATE0, MSG);
    MSG = _mm_shuffle_epi32(MSG, 0x0E);
    STATE0 = _mm_sha256rnds2_epu32(STATE0, STATE1, MSG);

    /* Combine state  */
    STATE0 = _mm_add_epi32(STATE0, ABEF_SAVE);
    STATE1 = _mm_add_epi32(STATE1, CDGH_SAVE);
  }

  //TMP = _mm_shuffle_epi32(STATE0, 0x1B);       /* FEBA */
  //STATE1 = _mm_shuffle_epi32(STATE1, 0xB1);    /* DCHG */
  //STATE0 = _mm_blend_epi16(TMP, STATE1, 0xF0); /* DCBA */
  //STATE1 = _mm_alignr_epi8(STATE1, TMP, 8);    /* ABEF */
  //const __m128i vm = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
  //STATE0 = _mm_shuffle_epi8(STATE0, vm);
  //STATE1 = _mm_shuffle_epi8(STATE1, vm);
  //printHex((const uint8_t*)&STATE0, 16);
  //printHex((const uint8_t*)&STATE1, 16);

  const __m128i vm = _mm_setr_epi8(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0);
  __m128i ABEF = _mm_shuffle_epi8(STATE0, vm);
  __m128i CDGH = _mm_shuffle_epi8(STATE1, vm);
  STATE0 = _mm_unpacklo_epi64(ABEF, CDGH); // low half AB from ABEF + low half CD from CDGH => ABCD
  STATE1 = _mm_unpackhi_epi64(ABEF, CDGH); // high half EF from ABEF + high half GH from CDGH => EFGH

  /* Save state */
  _mm_storeu_si128((__m128i*) &state[0], STATE0);
  _mm_storeu_si128((__m128i*) &state[4], STATE1);
}

// void HmacSha256::signBinOld(const char* key, int keylen, const char* msg, int msglen, char* out) {
//   // buf[kIPad[SHA256_BLOCK_SIZE], msg[msglen], kOPad[SHA256_BLOCK_SIZE], ihash[SHA256_HASH_SIZE]]
//   // sha256(kIPad + msg) => ihash
//   // sha256(kOPad + ihash) => out
//   int kOPadOffset = SHA256_BLOCK_SIZE + msglen;
//   int ihashOffset = SHA256_BLOCK_SIZE + msglen + SHA256_BLOCK_SIZE;
//   int bufLen      = SHA256_BLOCK_SIZE + msglen + SHA256_BLOCK_SIZE + SHA256_HASH_SIZE;
//   uint8_t buf[bufLen];
// 
//   for (int i = 0; i < keylen; ++i) {
//     buf[i] = I_PAD ^ key[i];
//     buf[i + kOPadOffset] = O_PAD ^ key[i];
//   }
//   for (int i = keylen; i < SHA256_BLOCK_SIZE; ++i) {
//     buf[i] = I_PAD;
//     buf[i + kOPadOffset] = O_PAD;
//   }
//   memcpy(buf + SHA256_BLOCK_SIZE, msg, msglen);
//   sha256((uint32_t*)(buf + ihashOffset), buf, kOPadOffset);
//   sha256((uint32_t*)out, buf + kOPadOffset, SHA256_BLOCK_SIZE + SHA256_HASH_SIZE);
// }

// keylen should be <= SHA256_BLOCK_SIZE 64 bytes
// out* size should be >= SIGN_BIN_SIZE 32 bytes
void HmacSha256::signBin(const char* key, uint32_t keyLen, const char* msg, uint32_t msgLen, char* out) {
  constexpr uint32_t padmsgLen = 192; // support at most 3 blocks !!!
  if (msgLen > padmsgLen - 9) [[unlikely]] {
    throw std::runtime_error("signBin msgLen > 183");
  }

  // buf[kIPad[SHA256_BLOCK_SIZE], msg[padmsgLen], kOPad[SHA256_BLOCK_SIZE], ihash[SHA256_HASH_SIZE]]
  constexpr uint32_t kOPadOffset = SHA256_BLOCK_SIZE + padmsgLen;
  constexpr uint32_t ihashOffset = SHA256_BLOCK_SIZE + padmsgLen + SHA256_BLOCK_SIZE;
  constexpr uint32_t bufLen      = SHA256_BLOCK_SIZE + padmsgLen + SHA256_BLOCK_SIZE + SHA256_HASH_SIZE; // 64 + 192-9 + 64 + 32 = 343
  uint8_t buf[SHA256_BLOCK_SIZE * 6]{}; // 64 * 6 = 384, init zeros, so no need to pad zeros below

  for (uint32_t i = 0; i < keyLen; ++i) {
    buf[i] = I_PAD ^ key[i];
    buf[i + kOPadOffset] = O_PAD ^ key[i];
  }
  for (uint32_t i = keyLen; i < SHA256_BLOCK_SIZE; ++i) {
    buf[i] = I_PAD;
    buf[i + kOPadOffset] = O_PAD;
  }

  memcpy(buf + SHA256_BLOCK_SIZE, msg, msgLen);

  // step 1: sha256(kIPad + msg) => ihash
  uint32_t shaMsgLen = SHA256_BLOCK_SIZE + msgLen;
  buf[shaMsgLen] = 0x80;
  uint32_t bit1 = shaMsgLen * 8;
  uint32_t blockNum = (shaMsgLen + 9 + (SHA256_BLOCK_SIZE - 1)) / SHA256_BLOCK_SIZE;
  uint32_t shaPadLen = blockNum * SHA256_BLOCK_SIZE;
  buf[shaPadLen - 2] = ((uint8_t*)&bit1)[1];
  buf[shaPadLen - 1] = ((uint8_t*)&bit1)[0];
  sha256((uint32_t*)(buf + ihashOffset), buf, blockNum);

  // step 2: sha256(kOPad + ihash) => out
  buf[bufLen] = 0x80;
  constexpr uint32_t bit2 = (SHA256_BLOCK_SIZE + SHA256_HASH_SIZE) * 8;
  buf[kOPadOffset + SHA256_BLOCK_SIZE * 2 - 2] = ((uint8_t*)&bit2)[1];
  buf[kOPadOffset + SHA256_BLOCK_SIZE * 2 - 1] = ((uint8_t*)&bit2)[0];
  sha256((uint32_t*)out, buf + kOPadOffset, 2);
}

// out* size should be exactly SIGN_HEX_SIZE + 1
void HmacSha256::signHex(const char* key, uint32_t keylen, const char* msg, uint32_t msglen, char* out) {
  HmacSha256::signBin(key, keylen, msg, msglen, out);

  // bytes to hex string
  static constexpr char codes[] = "0123456789abcdef";
  //for (int i = 32; i >= 0; --i) {
  //  uint8_t binval = out[i];
  //  out[i*2]     = codes[binval >> 4];
  //  out[i*2 + 1] = codes[binval & 0x0F];
  //}
  const __m128i mask = _mm_set1_epi8(0x0F);
  const __m128i chars = _mm_load_si128((const __m128i*)codes);

  __m128i value = _mm_loadu_si64(out + 24);
  value = _mm_and_si128(_mm_unpacklo_epi8(_mm_srli_epi64(value, 4), value), mask);
  value = _mm_shuffle_epi8(chars, value);
  _mm_storeu_si128((__m128i*)(out + 48), value);

  value = _mm_loadu_si64(out + 16);
  value = _mm_and_si128(_mm_unpacklo_epi8(_mm_srli_epi64(value, 4), value), mask);
  value = _mm_shuffle_epi8(chars, value);
  _mm_storeu_si128((__m128i*)(out + 32), value);

  value = _mm_loadu_si64(out + 8);
  value = _mm_and_si128(_mm_unpacklo_epi8(_mm_srli_epi64(value, 4), value), mask);
  value = _mm_shuffle_epi8(chars, value);
  _mm_storeu_si128((__m128i*)(out + 16), value);

  value = _mm_loadu_si64(out + 0);
  value = _mm_and_si128(_mm_unpacklo_epi8(_mm_srli_epi64(value, 4), value), mask);
  value = _mm_shuffle_epi8(chars, value);
  _mm_storeu_si128((__m128i*)(out + 0), value);

  out[SIGN_HEX_SIZE] = '\0';
}

