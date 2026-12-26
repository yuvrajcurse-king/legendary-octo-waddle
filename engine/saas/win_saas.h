#pragma once
// QUADREST Phase 4 - Windows side of the SaaS layer: signature verification with the built-in CNG (bcrypt) library,
// license / fleet-policy file loading and a cryptographically random device id. No network access.
#include "saas/license.h"
#include <cstdint>
#include <filesystem>
#include <string>

namespace quadrest::saas {

class CngVerifier : public ISignatureVerifier {
public:
    CngVerifier();
    ~CngVerifier() override;
    bool verify(const std::string& message, const std::string& sig) override;   // false when no vendor key is configured
private:
    void* alg_ = nullptr;
    void* key_ = nullptr;
};

bool fillRandom(uint8_t* out, size_t n);
std::string readTextFile(const std::filesystem::path& p, size_t maxBytes = 16384);
int64_t unixNow();

} // namespace quadrest::saas
