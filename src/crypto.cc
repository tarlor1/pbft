#include <stdexcept>
#include <cstdio>
#include "crypto.h"
#include <vector>

using PKeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

PKeyPtr LoadPrivateKey(const std::string& key_path) {
	FILE* key_file = fopen(key_path.c_str(), "r");
	if (!key_file) {
		throw std::runtime_error("Failed to open private key file");
	}
	EVP_PKEY* pkey = PEM_read_PrivateKey(key_file, nullptr, nullptr, nullptr);
	fclose(key_file);
	if (!pkey) {
		throw std::runtime_error("Failed to load private key");
	}
	return { pkey, EVP_PKEY_free };
}

PKeyPtr LoadPublicKey(const std::string& key_path) {
	FILE* key_file = fopen(key_path.c_str(), "r");
	if (!key_file) {
		throw std::runtime_error("Failed to open public key file");
	}
	EVP_PKEY* pkey = PEM_read_PUBKEY(key_file, nullptr, nullptr, nullptr);
	fclose(key_file);

	if (!pkey) {
		throw std::runtime_error("Failed to load public key");
	}

	return { pkey, EVP_PKEY_free };
}

std::string SignMessage(const std::string& message, EVP_PKEY* private_key) {
	EVP_MD_CTX* md_ctx = EVP_MD_CTX_new();
	if (!md_ctx) {
		throw std::runtime_error("Failed to create message digest context");
	}
	if (EVP_DigestSignInit(md_ctx, nullptr, EVP_sha256(), nullptr, private_key) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to initialize signing context");
	}
	if (EVP_DigestSignUpdate(md_ctx, message.data(), message.size()) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to update signing context");
	}
	size_t sig_len = 0;
	if (EVP_DigestSignFinal(md_ctx, nullptr, &sig_len) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to finalize signing context");
	}
	std::string signature(sig_len, '\0');
	if (EVP_DigestSignFinal(md_ctx, reinterpret_cast<unsigned char*>(&signature[0]), &sig_len) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to generate signature");
	}
	signature.resize(sig_len);
	EVP_MD_CTX_free(md_ctx);
	return signature;
}

bool VerifySignature(const std::string& message, const std::string& signature, EVP_PKEY* public_key) {
	EVP_MD_CTX* md_ctx = EVP_MD_CTX_new();

	if (!md_ctx) {
		throw std::runtime_error("Failed to create message digest context");
	}

	if (EVP_DigestVerifyInit(md_ctx, nullptr, EVP_sha256(), nullptr, public_key) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to initialize verification context");
	}

	if (EVP_DigestVerifyUpdate(md_ctx, message.data(), message.size()) <= 0) {
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to update verification context");
	}

	int result = EVP_DigestVerifyFinal(md_ctx, reinterpret_cast<const unsigned char*>(signature.data()), signature.size());

	EVP_MD_CTX_free(md_ctx);
	return result == 1; 
}

std::string CalculateSHA256(const std::string& input) {
	EVP_MD_CTX* md_ctx = EVP_MD_CTX_new();
	EVP_MD* sha256 = EVP_MD_fetch(nullptr, "SHA256", nullptr);
	
	if (!sha256) {
		if (md_ctx) EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to fetch SHA256 algorithm");
	}

	std::vector<unsigned char> hash(EVP_MD_get_size(sha256));
	unsigned int hash_len = 0;

	if (EVP_DigestInit_ex(md_ctx, sha256, nullptr) <= 0) {
		EVP_MD_free(sha256);
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to initialize digest context");
	}

	if (EVP_DigestUpdate(md_ctx, input.data(), input.size()) <= 0) {
		EVP_MD_free(sha256);
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to update digest context");
	}
	if (EVP_DigestFinal_ex(md_ctx, hash.data(), &hash_len) <= 0) {
		EVP_MD_free(sha256);
		EVP_MD_CTX_free(md_ctx);
		throw std::runtime_error("Failed to finalize digest context");
	}

	EVP_MD_free(sha256);
	EVP_MD_CTX_free(md_ctx);
	return std::string(reinterpret_cast<char*>(hash.data()), hash_len);
}
