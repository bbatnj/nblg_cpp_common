/*
===========================================================================
openssl genpkey -algorithm Ed25519 -out private_key.pem
-----BEGIN PRIVATE KEY-----
MC4CAQAwBQYDK2VwBCIEINTuctv5E1hK1bbY8fdp+K06/nwoy/HU++CXqI9EdVhC
-----END PRIVATE KEY-----

openssl pkey -in private_key.pem -outform DER -out private_key.der
xxd -p private_key.der
302e020100300506032b657004220420d4ee72dbf913584ad5b6d8f1f769f8ad3afe7c28cbf1d4fbe097a88f44755842
302e020100300506032b657004220420 d4ee72dbf913584ad5b6d8f1f769f8ad3afe7c28cbf1d4fbe097a88f44755842

openssl pkeyutl -sign -inkey private_key.pem -out signature.bin -rawin -in msg.bin
7865d839f0d51e4abc883880b56f4c2b85ba9fda56dcf4a71538b97eb3a6
26cb0b98d44748f5f506289391bac1f30940ea16d527b9d6b82a75e4a57d
bbc7fd01
 0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16 
30 2e 02 01 00 30 05 06 03 2b 65 70 04 22 04 20 d4 ee 72 db f9 13 58 4a d5 b6 d8 f1 f7 69 f8 ad 3a fe 7c 28 cb f1 d4 fb e0 97 a8 8f 44 75 58 42 len=48

https://datatracker.ietf.org/doc/html/rfc8410#page-14
 0 30   46: SEQUENCE {
 2 02    1:   INTEGER 0
 5 30    5:   SEQUENCE {
 7 06    3:     OBJECT IDENTIFIER
          :       Ed 25519 signature algorithm { 1 3 101 112 }
          :     }
12 04   34:   OCTET STRING
          :     04 20 D4 EE 72 DB F9 13 58 4A D5 B6 D8 F1 F7 69
          :     F8 AD 3A FE 7C 28 CB F1 D4 FB E0 97 A8 8F 44 75
          :     58 42
          :   }     
Note that the value of the private key is:
D4 EE 72 DB F9 13 58 4A D5 B6 D8 F1 F7 69 F8 AD
3A FE 7C 28 CB F1 D4 FB E0 97 A8 8F 44 75 58 42

===========================================================================
openssl pkey -in private_key.pem -pubout -out public_key.pem
-----BEGIN PUBLIC KEY-----
MCowBQYDK2VwAyEAGb9ECWmEzf6FQbrBZ9w7lshQhqowtrbLDFw4rXAxZuE=
-----END PUBLIC KEY-----

openssl pkey -in private_key.pem -out public_key.der -outform DER -pubout
xxd -p public_key.der
302a300506032b657003210019bf44096984cdfe8541bac167dc3b96c85086aa30b6b6cb0c5c38ad703166e1
 0  1  2  3  4  5  6  7  8  9 10 11 12
30 2a 30 05 06 03 2b 65 70 03 21 00 19 bf 44 09 69 84 cd fe 85 41 ba c1 67 dc 3b 96 c8 50 86 aa 30 b6 b6 cb 0c 5c 38 ad 70 31 66 e1 len=44
0x19, 0xBF, 0x44, 0x09, 0x69, 0x84, 0xCD, 0xFE, 0x85, 0x41, 0xBA, 0xC1, 0x67, 0xDC, 0x3B, 0x96,
0xC8, 0x50, 0x86, 0xAA, 0x30, 0xB6, 0xB6, 0xCB, 0x0C, 0x5C, 0x38, 0xAD, 0x70, 0x31, 0x66, 0xE1

*/   

#include "Ed25519.h"

#include "CryptoLib/Base64.h"
#include "GroupElement.h"
#include "Sha512.h"

#include <cstring>
#include <stdexcept>

using namespace nblg;


//static void printHex(const unsigned char* data, int sz) {
//  for (int i = 0; i < sz; i++) {
//    printf("%02x ", data[i]);
//  }
//  printf("\n");
//}
//static void printW64(uint64_t* data, int sz) {
//  for (int i = 0; i < sz; i++) {
//    printf("%lx ", data[i]);
//  }
//  printf("\n");
//}


Ed25519::Ed25519(const std::string& pemPrivateKey) {
  initPemPrivateKey(pemPrivateKey);
  makePublic();
}

Ed25519::Ed25519(const std::string& pemPrivateKey, const std::string& pemPublicKey) {
  initPemPrivateKey(pemPrivateKey);
  initPemPublicKey(pemPublicKey);
}

Ed25519::~Ed25519() {

}

void Ed25519::initPemPrivateKey(const std::string& pemPrivateKey) {
  if (pemPrivateKey.size() != PemPrivateKeySize) {
    throw std::runtime_error("pemPrivateKey size not " + std::to_string(PemPrivateKeySize));
  }

  unsigned char derPrivateKey[128];
  int derPrivateKeyLen = 0;
  Base64::decode((const unsigned char*)pemPrivateKey.c_str(), pemPrivateKey.size(), derPrivateKey, &derPrivateKeyLen);
  if (derPrivateKeyLen != DerPrivateKeySize) {
    throw std::runtime_error("derPrivateKeyLen not " + std::to_string(DerPrivateKeySize));
  }

  std::memcpy(ed25519Key.k, derPrivateKey + DerPrivateKeySize - Ed25519PrivateKeySize, Ed25519PrivateKeySize);
}

void Ed25519::initPemPublicKey(const std::string& pemPublicKey) {
  if (pemPublicKey.size() != PemPublicKeySize) {
    throw std::runtime_error("pemPublicKey size not " + std::to_string(PemPublicKeySize));
  }

  unsigned char derPublicKey[128];
  int derPublicKeyLen = 0;
  Base64::decode((const unsigned char*)pemPublicKey.c_str(), pemPublicKey.size(), derPublicKey, &derPublicKeyLen);
  if (derPublicKeyLen != DerPublicKeySize) {
    throw std::runtime_error("derPublicKeyLen not " + std::to_string(DerPublicKeySize));
  }

  std::memcpy(ed25519Key.p, derPublicKey + DerPublicKeySize - Ed25519PublicKeySize, Ed25519PublicKeySize);
  std::memcpy(ed25519Key.k + Ed25519PrivateKeySize, ed25519Key.p, Ed25519PublicKeySize);
}

void Ed25519::sign(const unsigned char* msg, int msgLen, unsigned char* out, int* outLen) {
  unsigned char nonce[Sha512::Sha512DigestSize];
  unsigned char az[Ed25519PrvKeySize];

  // step 1: create nonce to use where nonce is r in r = H(h_b, ... ,h_2b-1,M)
  hash(ed25519Key.k, Ed25519PrivateKeySize, az);

  // apply clamp
  az[0]  &= 248;
  az[31] &= 63; // same than az[31] &= 127 because of az[31] |= 64
  az[31] |= 64;
  Sha512 nonceSha;
  nonceSha.hashUpdate(az + Ed25519PrivateKeySize, Ed25519PrivateKeySize);
  nonceSha.hashUpdate(msg, msgLen);
  nonceSha.hashFinal(nonce);
  sc_reduce(nonce);

  // step 2: computing R = rB where rB is the scalar multiplication of r and B
  ge_p3 R;
  ge_scalarmult_base(&R, nonce);
  ge_p3_tobytes(out, &R);

  // step 3: hash R + public key + message getting H(R,A,M) then creating S = (r + H(R,A,M)a) mod l
  unsigned char hram[Sha512::Sha512DigestSize]{};

  Sha512 hramSha;
  hramSha.hashUpdate((const unsigned char*)out, Ed25519SigSize / 2);
  hramSha.hashUpdate((const unsigned char*)ed25519Key.p, Ed25519PublicKeySize);
  hramSha.hashUpdate(msg, msgLen);
  hramSha.hashFinal(hram);

  sc_reduce(hram);
  sc_muladd(out + (Ed25519SigSize / 2), hram, az, nonce);

  *outLen = Ed25519SigSize;
}

void Ed25519::makePublic() {
  unsigned char az[Ed25519PrvKeySize];

  hash(ed25519Key.k, Ed25519PrivateKeySize, az);

  // apply clam/
  az[0]  &= 248;
  az[31] &= 63; // same than az[31] &= 127 because of az[31] |= 64
  az[31] |= 64;

  ge_p3 A;
  ge_scalarmult_base(&A, az);
  ge_p3_tobytes(ed25519Key.p, &A);

  std::memcpy(ed25519Key.k + Ed25519PrivateKeySize, ed25519Key.p, Ed25519PublicKeySize);
}

void Ed25519::hash(const unsigned char* in, uint32_t inLen, unsigned char* out) {
  Sha512 sha;
  sha.hashUpdate(in, inLen);
  sha.hashFinal(out);
}


