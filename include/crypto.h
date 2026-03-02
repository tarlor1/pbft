#pragma once
#include <OpenSSL/evp.h>
#include <OpenSSL/pem.h>
#include <OpenSSL/err.h>
#include <memory>
#include <string>

using PKeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

PKeyPtr LoadPrivateKey(const std::string& key_path); 

PKeyPtr LoadPublicKey(const std::string& key_path);

std::string SignMessage(const std::string& message, EVP_PKEY* private_key);

bool VerifySignature(const std::string& message, const std::string& signature, EVP_PKEY* public_key);

std::string CalculateSHA256(const std::string& input);

