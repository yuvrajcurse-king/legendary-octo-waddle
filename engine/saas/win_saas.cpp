#include "saas/win_saas.h"
#include "saas/vendor_key.h"
#include <windows.h>
#include <bcrypt.h>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

namespace quadrest::saas {

CngVerifier::CngVerifier() {
    if (!vendorKeyConfigured()) return;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) return;
    // BCRYPT_ECCKEY_BLOB { ULONG dwMagic; ULONG cbKey; } followed by X and Y (big-endian, cbKey bytes each)
    std::vector<uint8_t> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
    hdr->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    for (int i = 0; i < 32; ++i) { blob[sizeof(BCRYPT_ECCKEY_BLOB) + (size_t)i] = kVendorKeyX[i]; blob[sizeof(BCRYPT_ECCKEY_BLOB) + 32 + (size_t)i] = kVendorKeyY[i]; }
    BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(), (ULONG)blob.size(), 0) != 0) { BCryptCloseAlgorithmProvider(alg, 0); return; }
    alg_ = alg;
    key_ = key;
}

CngVerifier::~CngVerifier() {
    if (key_) BCryptDestroyKey(static_cast<BCRYPT_KEY_HANDLE>(key_));
    if (alg_) BCryptCloseAlgorithmProvider(static_cast<BCRYPT_ALG_HANDLE>(alg_), 0);
}

bool CngVerifier::verify(const std::string& message, const std::string& sig) {
    if (!key_ || sig.size() != 64) return false;
    uint8_t digest[32];
    BCRYPT_ALG_HANDLE sha = nullptr;
    if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    const NTSTATUS hs = BCryptHash(sha, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(message.data())), (ULONG)message.size(), digest, sizeof digest);
    BCryptCloseAlgorithmProvider(sha, 0);
    if (hs != 0) return false;
    // CNG expects the raw r||s (IEEE P1363) form for ECDSA, which is what the issuing script produces.
    return BCryptVerifySignature(static_cast<BCRYPT_KEY_HANDLE>(key_), nullptr, digest, sizeof digest,
                                 reinterpret_cast<PUCHAR>(const_cast<char*>(sig.data())), (ULONG)sig.size(), 0) == 0;
}

bool fillRandom(uint8_t* out, size_t n) {
    return BCryptGenRandom(nullptr, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

std::string readTextFile(const std::filesystem::path& p, size_t maxBytes) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::string s(maxBytes, '\0');
    f.read(s.data(), (std::streamsize)maxBytes);
    s.resize((size_t)f.gcount());
    return s;
}

int64_t unixNow() { return (int64_t)std::time(nullptr); }

} // namespace quadrest::saas
