/*
openssl genpkey -algorithm Ed25519 -out private_key.pem
-----BEGIN PRIVATE KEY-----
MC4CAQAwBQYDK2VwBCIEINTuctv5E1hK1bbY8fdp+K06/nwoy/HU++CXqI9EdVhC
-----END PRIVATE KEY-----

openssl pkey -in private_key.pem -outform DER -out private_key.der
xxd -p private_key.der
302e020100300506032b657004220420d4ee72dbf913584ad5b6d8f1f769f8ad3afe7c28cbf1d4fbe097a88f44755842

 0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16
30 2e 02 01 00 30 05 06 03 2b 65 70 04 22 04 20 d4 ee 72 db f9 13 58 4a d5 b6 d8 f1 f7 69 f8 ad 3a fe 7c 28 cb f1 d4 fb e0 97 a8 8f 44 75 58 42 len=48

openssl pkey -in private_key.pem -pubout -out public_key.pem
-----BEGIN PUBLIC KEY-----
MCowBQYDK2VwAyEAGb9ECWmEzf6FQbrBZ9w7lshQhqowtrbLDFw4rXAxZuE=
-----END PUBLIC KEY-----

 0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16
30 2a 30 05 06 03 2b 65 70 03 21 00 19 bf 44 09 69 84 cd fe 85 41 ba c1 67 dc 3b 96 c8 50 86 aa 30 b6 b6 cb 0c 5c 38 ad 70 31 66 e1 len=44
*/

#pragma once

// Based on wolfssl/wolfcrypt/src/coding.c

#include <stdexcept>

namespace nblg {

  class Base64 {
  public:
    static constexpr unsigned char BAD = 0xFF;
    static constexpr unsigned char PAD = '=';
    static constexpr unsigned char Base64Min = 0x2B;
    static constexpr unsigned char DecodeTable[] = {
                                              // + starts at 0x2B
                      62, BAD, BAD, BAD,  63, // 0x28:       + , - . /
       52,  53,  54,  55,  56,  57,  58,  59, // 0x30: 0 1 2 3 4 5 6 7
       60,  61, BAD, BAD, BAD, BAD, BAD, BAD, // 0x38: 8 9 : ; < = > ?
      BAD,   0,   1,   2,   3,   4,   5,   6, // 0x40: @ A B C D E F G
        7,   8,   9,  10,  11,  12,  13,  14, // 0x48: H I J K L M N O
       15,  16,  17,  18,  19,  20,  21,  22, // 0x50: P Q R S T U V W
       23,  24,  25, BAD, BAD, BAD, BAD, BAD, // 0x58: X Y Z [ \ ] ^ _
      BAD,  26,  27,  28,  29,  30,  31,  32, // 0x60: ` a b c d e f g
       33,  34,  35,  36,  37,  38,  39,  40, // 0x68: h i j k l m n o
       41,  42,  43,  44,  45,  46,  47,  48, // 0x70: p q r s t u v w
       49,  50,  51                           // 0x78: x y z          
    };
    static constexpr unsigned char maxIdx = sizeof(DecodeTable) + Base64Min - 1;

    static constexpr unsigned char EncodeTable[] = {
      'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J',
      'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T',
      'U', 'V', 'W', 'X', 'Y', 'Z',
      'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j',
      'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't',
      'u', 'v', 'w', 'x', 'y', 'z',
      '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
      '+', '/'
    };

  public:
    static void decode(const unsigned char* in, int inLen, unsigned char* out, int* outLen) {
      int i = 0;
      int j = 0;

      while (inLen > 3) {
        inLen -= 4;
        unsigned char e1 = in[j++];
        unsigned char e2 = in[j++];
        unsigned char e3 = in[j++];
        unsigned char e4 = in[j++];
        bool pad3 = e3 == PAD ? true : false;
        bool pad4 = e4 == PAD ? true : false;

        if (pad3 && !pad4) {
          throw std::runtime_error("Base64::decode pad3 && !pad4");
        }
        if (e1 < Base64Min || e2 < Base64Min || e3 < Base64Min || e4 < Base64Min) {
          throw std::runtime_error("Base64::decode too small");
        }
        if (e1 > maxIdx || e2 > maxIdx || e3 > maxIdx || e4 > maxIdx) {
          throw std::runtime_error("Base64::decode too big");
        }

        e1 = DecodeTable[e1 - Base64Min];
        e2 = DecodeTable[e2 - Base64Min];
        e3 = (unsigned char)((e3 == PAD) ? 0 : DecodeTable[e3 - Base64Min]);
        e4 = (unsigned char)((e4 == PAD) ? 0 : DecodeTable[e4 - Base64Min]);

        if (e1 == BAD || e2 == BAD || e3 == BAD || e4 == BAD) {
          throw std::runtime_error("Base64::decode bad character");
        }

        out[i++] = (e1 << 2) | (e2 >> 4); // b1
        if (!pad3)
          out[i++] = ((e2 & 0xF) << 4) | (e3 >> 2); // b2
        if (!pad4)
          out[i++] = ((e3 & 0x3) << 6) | e4; // b3
        else
          break;
      }

      *outLen = i;
    }

    static void encode(const unsigned char* in, int inLen, unsigned char* out, int* outLen) {
      int i = 0, j = 0;

      while (inLen > 2) {
        unsigned char b1 = in[j++];
        unsigned char b2 = in[j++];
        unsigned char b3 = in[j++];
        out[i++] = EncodeTable[b1 >> 2];
        out[i++] = EncodeTable[(unsigned char)(((b1 & 0x3) << 4) | (b2 >> 4))];
        out[i++] = EncodeTable[(unsigned char)(((b2 & 0xF) << 2) | (b3 >> 6))];
        out[i++] = EncodeTable[b3 & 0x3F];
        inLen -= 3;
      }

      if (inLen > 0) {
          bool twoBytes = (inLen == 2);
          unsigned char b1 = in[j++];
          unsigned char b2 = (twoBytes) ? in[j++] : 0;
          out[i++] = EncodeTable[b1 >> 2];
          out[i++] = EncodeTable[((b1 & 0x3) << 4) | (b2 >> 4)];
          out[i++] = twoBytes ? EncodeTable[(b2 & 0xF) << 2] : PAD; // third
          out[i++] = PAD; // fourth always pad
      }

      *outLen = i; // (inLen + 3 - 1) / 3 * 4;
    }
  };

} // namespace nblg

