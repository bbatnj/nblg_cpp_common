#include "CryptoLib/HmacSha256/HmacSha256.h"
#include "CryptoLib/Base64.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace nblg;

static void printHex(const char* prefix, const uint8_t* data, int len) {
  printf("%s", prefix);
  for (int i = 0; i < len; i++) {
    printf("%02x", data[i]);
  }
  printf(" len=%d\n", len);
}

void testBinanceSign() {
  printf("testBinanceSign\n");
  std::string key = "2b5eb11e18796d12d88f13dc27dbbd02c2cc51ff7059765ed9821957d82bb4d9";
  std::string msg = "symbol=BTCUSDT&side=BUY&type=LIMIT&quantity=1&price=9000&timeInForce=GTC&recvWindow=5000&timestamp=1591702613943";

  char sig[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(key.c_str(), key.size(), msg.c_str(), msg.size(), sig);

  printf("Key    %s\n", key.c_str());
  printf("Msg    %s size=%ld\n", msg.c_str(), msg.size());
  printf("HMAC   %s\n", sig);
  printf("Expect 3c661234138461fcc7a7d8746c6558c9842d4e10870d2ecbedf7777cad694af9\n");
  printf("\n");
}

void testOKXSign() {
  printf("testOKXSign\n");
  std::string key = "A426228311C110CB84B682D562005766";
  std::string msg = "1732003211GET/users/self/verify";

  char bytes[HmacSha256::SIGN_BIN_SIZE];
  HmacSha256::signBin(key.c_str(), key.size(), msg.c_str(), msg.size(), bytes);

  char b64[128];
  int b64len{};
  Base64::encode((const unsigned char*)bytes, HmacSha256::SIGN_BIN_SIZE, (unsigned char*)b64, &b64len);
  std::string sign(b64, b64 + b64len);

  printf("Key    %s\n", key.c_str());
  printf("Msg    %s size=%ld\n", msg.c_str(), msg.size());
  printHex("HMAC   ", (const uint8_t*)bytes, 32);
  printf("Expect cfd6eec9cbae28dd6d4f4f101cf0aa482b7d281fda7027d07c647bde2a7d3062\n");
  printf("B64    %s len=%d\n", sign.c_str(), b64len);
  printf("\n");
}

void testBitMartSign() {
  printf("testBitMartSign\n");
  std::string key = "aaaa6aaaa7eaaaa2eaaaa9821aaaa2d1aaaa9daaaaecfaaaa29aaaa5caaaaaaa"; // 64 bytes
  std::string msg = R"(1732786570399#NBLG#"symbol":"BTCUSDT","client_order_id":"1","side":1,"type":"limit","leverage":"1","mode":4,"open_type":"cross","price":"95000.0""size":1)"; // 154 bytes

  char sig[HmacSha256::SIGN_HEX_SIZE + 1];
  HmacSha256::signHex(key.c_str(), key.size(), msg.c_str(), msg.size(), sig);

  printf("Key    %s\n", key.c_str());
  printf("Msg    %s size=%ld\n", msg.c_str(), msg.size());
  printf("HMAC   %s\n", sig);
  printf("Expect 2af88f9e7b16f5c1577a5b2bbe92dba710ecd1e4b73fc664d4567ec735da32ba\n");
  printf("\n");

}

int main() {
  testBinanceSign();
  testOKXSign();
  testBitMartSign();

  //hmacSha256x(strKey, keyLen, strData, dataLen, sig);
  //memset(&out_str, 0, sizeof(out_str));
  //for (i = 0; i < sizeof(sig); i++) {
  //  snprintf(&out_str[i*2], 3, "%02x", sig[i]);
  //}
  //printf("HMAC: %s\n", out_str);

  //unsigned char* digest = HMAC(EVP_sha256(), strKey, keyLen, (unsigned char*)strData, dataLen, NULL, NULL);
  //static const char codes[] = "0123456789abcdef";
  //char str[256];
  //for (int i = 32; i >= 0; --i) {
  //  char binval = digest[i];
  //  str[i*2]     = codes[binval >> 4];
  //  str[i*2 + 1] = codes[binval & 0x0F];
  //}
  //str[32*2 + 1 + 1] = '\0';
  //printf("ssl0: %s\n", str);

  // This assertion fails if something went wrong
  //assert(strncmp(
  //           out_str,
  //           "4b393abced1c497f8048860ba1ede46a23f1ff5209b18e9c428bddfbb690aad8",
  //           SHA256_HASH_SIZE * 2) == 0);
  return 0;
}
