#pragma once

#include <openssl/evp.h>

#include "DynamicLibrary.h"

namespace nblg {

  class Crypto3DynamicLib {
  private:
    nblg::DynamicLibrary crypto3Lib;

    using FnBIO_s_mem = BIO_METHOD* (*)();
    FnBIO_s_mem fnBIO_s_mem;

    using FnBIO_new = BIO* (*)(const BIO_METHOD* type);
    FnBIO_new fnBIO_new;

    using FnBIO_new_ex = BIO* (*)(OSSL_LIB_CTX* libctx, const BIO_METHOD* type);
    FnBIO_new_ex fnBIO_new_ex;

    using FnBIO_write = int (*)(BIO* b, const void* data, int dlen);
    FnBIO_write fnBIO_write;

    using FnPEM_read_bio_PrivateKey = EVP_PKEY* (*)(BIO* bp, EVP_PKEY** x, pem_password_cb* cb, void* u);
    FnPEM_read_bio_PrivateKey fnPEM_read_bio_PrivateKey;

    using FnBIO_free = int (*)(BIO* a);
    FnBIO_free fnBIO_free;

    using FnEVP_MD_CTX_new = EVP_MD_CTX* (*)();
    FnEVP_MD_CTX_new fnEVP_MD_CTX_new;

    using FnEVP_DigestSignInit = int (*)(EVP_MD_CTX* ctx, EVP_PKEY_CTX** pctx, const EVP_MD* type, ENGINE* e, EVP_PKEY* pkey);
    FnEVP_DigestSignInit fnEVP_DigestSignInit;

    using FnEVP_DigestSign = int (*)(EVP_MD_CTX *ctx, unsigned char *sig, size_t *siglen, const unsigned char *tbs, size_t tbslen);
    FnEVP_DigestSign fnEVP_DigestSign;

  public:
    Crypto3DynamicLib(const char* const libPath)
        : crypto3Lib(libPath) {
      fnBIO_s_mem = (FnBIO_s_mem)crypto3Lib.getFunc("BIO_s_mem", "OPENSSL_3.0.0");
      fnBIO_new = (FnBIO_new)crypto3Lib.getFunc("BIO_new", "OPENSSL_3.0.0");
      fnBIO_new_ex = (FnBIO_new_ex)crypto3Lib.getFunc("BIO_new_ex", "OPENSSL_3.0.0");
      fnBIO_write = (FnBIO_write)crypto3Lib.getFunc("BIO_write", "OPENSSL_3.0.0");
      fnPEM_read_bio_PrivateKey = (FnPEM_read_bio_PrivateKey)crypto3Lib.getFunc("PEM_read_bio_PrivateKey", "OPENSSL_3.0.0");
      fnBIO_free = (FnBIO_free)crypto3Lib.getFunc("BIO_free", "OPENSSL_3.0.0");
      fnEVP_MD_CTX_new = (FnEVP_MD_CTX_new)crypto3Lib.getFunc("EVP_MD_CTX_new", "OPENSSL_3.0.0");
      fnEVP_DigestSignInit = (FnEVP_DigestSignInit)crypto3Lib.getFunc("EVP_DigestSignInit", "OPENSSL_3.0.0");
      fnEVP_DigestSign = (FnEVP_DigestSign)crypto3Lib.getFunc("EVP_DigestSign", "OPENSSL_3.0.0");
    }

    BIO_METHOD* BIO_s_mem() const {
      return fnBIO_s_mem();
    }

    BIO* BIO_new(const BIO_METHOD* type) const {
      return fnBIO_new(type);
    }

    BIO* BIO_new_ex(OSSL_LIB_CTX* libctx, const BIO_METHOD* type) const {
      return fnBIO_new_ex(libctx, type);
    }

    int BIO_write(BIO* b, const void* data, int dlen) const {
      return fnBIO_write(b, data, dlen);
    }

    EVP_PKEY* PEM_read_bio_PrivateKey(BIO* bp, EVP_PKEY** x, pem_password_cb* cb, void* u) const {
      return fnPEM_read_bio_PrivateKey(bp, x, cb, u);
    }

    int BIO_free(BIO* a) const {
      return fnBIO_free(a);
    }

    EVP_MD_CTX* EVP_MD_CTX_new() const {
      return fnEVP_MD_CTX_new();
    }

    int EVP_DigestSignInit(EVP_MD_CTX* ctx, EVP_PKEY_CTX** pctx, const EVP_MD* type, ENGINE* e, EVP_PKEY* pkey) const {
      return fnEVP_DigestSignInit(ctx, pctx, type, e, pkey);
    }

    int EVP_DigestSign(EVP_MD_CTX* ctx, unsigned char* sig, size_t* siglen, const unsigned char* tbs, size_t tbslen) const {
      return fnEVP_DigestSign(ctx, sig, siglen, tbs, tbslen);
    }
  };

}

