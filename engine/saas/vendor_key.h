#pragma once
// QUADREST - the vendor's ECDSA P-256 PUBLIC key used to verify licenses and fleet policies offline.
//
// All zeros = "no key configured": every license is rejected (the product runs as Free), the safe default for development builds.
// scripts/release.sh writes your real public key here automatically (python scripts/issue_license.py pubkey). The PRIVATE key
// (keys/vendor_private.pem) never goes into this repository, the zip or the binary.
#include <cstdint>

namespace quadrest::saas {
constexpr uint8_t kVendorKeyX[32] = {0};
constexpr uint8_t kVendorKeyY[32] = {0};
inline bool vendorKeyConfigured() { for (auto b : kVendorKeyX) if (b) return true; return false; }
}
