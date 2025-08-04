#pragma once

#include <string>

namespace nblg {

  class Ed25519 {
  public:
    static constexpr int PemPrivateKeySize = 64;
    static constexpr int PemPublicKeySize  = 60;

    static constexpr int DerPrivateKeySize = 48;
    static constexpr int DerPublicKeySize  = 44;

    static constexpr int Ed25519PrivateKeySize = 32;
    static constexpr int Ed25519PublicKeySize  = 32;

    static constexpr int Ed25519PubKeySize = Ed25519PublicKeySize;
    static constexpr int Ed25519PrvKeySize = Ed25519PrivateKeySize + Ed25519PublicKeySize;

    static constexpr int Ed25519SigSize = 64;

  private:
    struct Ed25519Key {
      unsigned char p[Ed25519PubKeySize]; // compressed public key 32
      unsigned char k[Ed25519PrvKeySize]; // private key: 32 secret, 32 pub
    };
    Ed25519Key ed25519Key;

  public:
    Ed25519(const std::string& pemPrivateKey);
    Ed25519(const std::string& pemPrivateKey, const std::string& pemPublicKey);
    ~Ed25519();
    void sign(const unsigned char* msg, int msgLen, unsigned char* out, int* outLen);
    const unsigned char* getPrivateKeyBytes() const { return ed25519Key.k; }
    const unsigned char* getPublicKeyBytes() const { return ed25519Key.p; }

  private:
    void initPemPrivateKey(const std::string& pemPrivateKey);
    void initPemPublicKey(const std::string& pemPublicKey);
    void makePublic();
    void hash(const unsigned char* in, uint32_t inLen, unsigned char* out);
  };

} // namespace nblg

