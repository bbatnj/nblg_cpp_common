#include "CryptoLib/Base64.h"
#include "CryptoLib/Ed25519/Ed25519.h"

#include <cstdio>

static void printHex(const unsigned char* data, int len) {
  for (int i = 0; i < len; i++) {
    printf("%02X ", data[i]);
  }
  printf("\n");
}

static void printStr(const unsigned char* data, int len) {
  printf("\"");
  for (int i = 0; i < len; i++) {
    printf("%c", data[i]);
  }
  printf("\"\n");
}

static void sign(const std::string& msg, const std::string& pemPrivateKey) {
  printf("sign by private key\n");
  unsigned char sig[128];
  int sigLen = 0;

  nblg::Ed25519 ed25519(pemPrivateKey);

  const unsigned char* pri = ed25519.getPrivateKeyBytes();
  printf("private key: ");
  printHex(pri, nblg::Ed25519::Ed25519PrivateKeySize);

  const unsigned char* pub = ed25519.getPublicKeyBytes();
  printf(" public key: ");
  printHex(pub, nblg::Ed25519::Ed25519PublicKeySize);

  ed25519.sign((const unsigned char*)msg.c_str(), msg.size(), sig, &sigLen);
  printHex(sig, sigLen);

  unsigned char sigEncode[128];
  int sigEncodeLen = 0;
  nblg::Base64::encode(sig, sigLen, sigEncode, &sigEncodeLen);
  int expectLen = (4 * (sigLen + 2) / 3); // 88
  printf("sigLen=%d expectLen=%d sigEncodeLen=%d expect 88\n", sigLen, expectLen, sigEncodeLen);
  printStr(sigEncode, sigEncodeLen);
}

static void sign(const std::string& msg, const std::string& pemPrivateKey, const std::string& pemPublicKey) {
  printf("sign by private and public key\n");
  unsigned char sig[128];
  int sigLen = 0;

  nblg::Ed25519 ed25519(pemPrivateKey, pemPublicKey);
  ed25519.sign((const unsigned char*)msg.c_str(), msg.size(), sig, &sigLen);
  printHex(sig, sigLen);

}

int main() {
  {
    std::string pemPrivateKey = "MC4CAQAwBQYDK2VwBCIEINTuctv5E1hK1bbY8fdp+K06/nwoy/HU++CXqI9EdVhC";
    std::string pemPublicKey = "MCowBQYDK2VwAyEAGb9ECWmEzf6FQbrBZ9w7lshQhqowtrbLDFw4rXAxZuE=";
    std::string msg = "Hello, world!";
    sign(msg, pemPrivateKey);
    sign(msg, pemPrivateKey, pemPublicKey);
    printf("\n");
  }

  {
    std::string pemPrivateKey = "MC4CAQAwBQYDK2VwBCIEINnQEiuNTJeLzxeYL3dba/XVWJUbxU4++Da/MZSPHFRa";
    std::string pemPublicKey = "MCowBQYDK2VwAyEATUiw6RaIuOb/qKnRTa8Ib6HdOqB3z4xz4L6F6fnk3io=";
    std::string msg = "Sd8jji4qIAgZHHgLTD8WwurDOwMVxiqKYgrYsimqxfFFxGx9kHI7LVYLw28wYUjk&timestamp=1728275593112";
    sign(msg, pemPrivateKey);
    sign(msg, pemPrivateKey, pemPublicKey);
    // private key: D9 D0 12 2B 8D 4C 97 8B CF 17 98 2F 77 5B 6B F5 D5 58 95 1B C5 4E 3E F8 36 BF 31 94 8F 1C 54 5A len=32
    //  public key: 4D 48 B0 E9 16 88 B8 E6 FF A8 A9 D1 4D AF 08 6F A1 DD 3A A0 77 CF 8C 73 E0 BE 85 E9 F9 E4 DE 2A len=32
    // "aFXUL8h+B3Uv/PojWrCJ5FLAGak2p5hFAsmteGk/KOrVttnuMis7wMLcjQdlR6FKdBQnPjbyi6wA3pKeCg4C =="
  }

  return 0;
}

