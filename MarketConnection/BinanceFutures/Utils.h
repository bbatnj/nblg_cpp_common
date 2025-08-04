#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <set>
#include <unordered_map>
#include <fstream>

#include "Utilities.h" // for fmt?

#include "CryptoLib/Ed25519/Ed25519.h"
#include "CryptoLib/Base64.h"
#include "CryptoLib/LwsClient.h"

namespace nblg {

namespace MarketConnection {

namespace BinanceFutures {

inline std::string execCommand(const std::string& cmd) {
  char buffer[128];
  std::string result = "";
  FILE* fp = popen(cmd.c_str(), "r");
  if (!fp) {
    throw std::runtime_error("popen() failed!");
  }
  while (fgets(buffer, sizeof(buffer), fp) != nullptr) {
    result += buffer;
  }
  return result;
}


inline void printAsciiValues(const char* data, size_t length) {
  for (size_t i = 0; i < length; ++i) {
    // Cast each byte to an unsigned int to print its ASCII value
    std::cout << static_cast<unsigned int>(static_cast<unsigned char>(data[i])) << " ";
  }
  std::cout << std::endl;
}


// BTCUSDT.BNF ==> BTCUSDT
inline std::string snSymbolToExch(const std::string& snSymbol) {
  auto pos = snSymbol.find('.');
  return snSymbol.substr(0, pos);
}


// BTCUSDT ==> btcusdt
inline std::string exchSymbolToStream(const std::string& exchSymbol) {
  std::string streamSym(exchSymbol);
  std::transform(streamSym.begin(), streamSym.end(), streamSym.begin(), [](unsigned char c){ return std::tolower(c); });
  return streamSym;
}


inline std::string createSubscribePath(const std::set<std::string>& exchSymbols, const std::string& basePath, const std::string& streamName) {
  // combined streams path: /stream?streams=algousdt@bookTicker/btcusdt@bookTicker
  std::string subscribeStr{basePath};
  int i = 0;
  for (const auto& exchSym : exchSymbols) {
    auto streamSym = exchSymbolToStream(exchSym);
    if (i == 0) {
      subscribeStr += fmt::format("{}@{}", streamSym, streamName);
    } else {
      subscribeStr += fmt::format("/{}@{}", streamSym, streamName);
    }
    ++i;
  }

  return subscribeStr;
}


inline std::string readPemKey(const std::string& filepath) {
  std::ifstream file(filepath);
  if (!file.is_open()) {
    throw std::runtime_error("Unable to open file " + filepath);
  }

  std::string line;
  std::string keyContent;

  while (std::getline(file, line)) {
    // Skip the "BEGIN" and "END" lines
    if (line.find("BEGIN") != std::string::npos || line.find("END") != std::string::npos) {
      continue;
    }
    // Otherwise, capture the key content
    keyContent += line;
  }

  file.close();
  return keyContent;
}


inline std::string signEd25519OpenSSL(const std::string& msg, const std::string& privateKey) {
  // fmt::print("sign msg:{}\n", msg);
  BIO* bo = BIO_new(BIO_s_mem());
  BIO_write(bo, privateKey.c_str(), privateKey.size());

  // https://www.openssl.org/docs/man3.1/man3/PEM_read_bio_PrivateKey.html
  // EVP_PKEY *PEM_read_bio_PrivateKey(BIO *bp, EVP_PKEY **x, pem_password_cb *cb, void *u);
  EVP_PKEY* pkey = nullptr;
  PEM_read_bio_PrivateKey(bo, &pkey, nullptr, nullptr);
  BIO_free(bo);

  EVP_MD_CTX* ctx = EVP_MD_CTX_new();
  int ret = EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, pkey);
  if (ret != 1) {
    auto err = ERR_get_error();
    fmt::print("EVP_DigestSignInit ret={}, err={}, errString={}\n", ret, err, ERR_reason_error_string(err));
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return "";
  }

  // Ed25519 signatures are 64 bytes
  unsigned char ed25519sig[64 + 1];
  size_t ed25519len;

  // https://www.openssl.org/docs/man3.0/man3/EVP_DigestSign.html
  // int EVP_DigestSign(EVP_MD_CTX* ctx, unsigned char* sigret, size_t* siglen, const unsigned char* tbs, size_t tbslen);
  ret = EVP_DigestSign(ctx, ed25519sig, &ed25519len, (const unsigned char*)msg.c_str(), msg.size());
  if (ret != 1) {
    auto err = ERR_get_error();
    fmt::print("EVP_DigestSign ret={}, err={}, errString={}\n", ret, err, ERR_reason_error_string(err));
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return "";
  }
  EVP_MD_CTX_free(ctx);
  EVP_PKEY_free(pkey);
  ed25519sig[64] = '\0';
  printAsciiValues(reinterpret_cast<const char*>(ed25519sig), 64);

  // Base64 encoding
  // https://www.openssl.org/docs/man3.1/man3/EVP_EncodeBlock.html
  // Additionally a NUL terminator character will be added
  // The length of the data generated without the NUL terminator is returned from the function.
  // int EVP_EncodeBlock(unsigned char *t, const unsigned char *f, int n);
  std::string signature(4 * (ed25519len + 2) / 3, '\0'); // expected to be 88 bytes
  EVP_EncodeBlock((unsigned char*)signature.c_str(), ed25519sig, ed25519len);
  return signature;
}


inline std::string signEd25519Cmd(const std::string& msg, const std::string& privateKeyPath) {
  // Write the message to a temporary file
  std::string messagePath = "/tmp/message.txt";
  std::ofstream outFile(messagePath);
  outFile << msg;
  outFile.close();

  // Command to sign the message using the private key
  std::string signaturePath = "/tmp/signature.bin";
  auto command = fmt::format("/bin/openssl pkeyutl -sign -inkey {} -out {} -rawin -in {}", privateKeyPath, signaturePath, messagePath);
  fmt::print("sign Ed25519 command {}\n", command);

  // Execute the command
  execCommand(command);

  // Read the signature from the file
  std::ifstream signatureFile(signaturePath, std::ios::binary);
  std::string sigBytes((std::istreambuf_iterator<char>(signatureFile)), std::istreambuf_iterator<char>());
  // printAsciiValues(signature.c_str(), 64);

  std::string signature(4 * (sigBytes.size() + 2) / 3, '\0'); // expected to be 88 bytes
  EVP_EncodeBlock((unsigned char*)signature.c_str(), reinterpret_cast<const unsigned char *>(sigBytes.c_str()), sigBytes.size());
  return signature;
}

} // end namesapce BinanceFutures

} // end namespace MarketConnection

} // end namespace nblg
