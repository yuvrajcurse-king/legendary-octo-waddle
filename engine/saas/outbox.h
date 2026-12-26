#pragma once
// QUADREST Phase 4 - consent-gated outbox for an (optional, future) cloud service.
//
// THIS BUILD CONTAINS NO NETWORK CODE. The outbox only decides what MAY leave the PC and keeps it in a local queue; the only
// transport that ships is NullTransport, which sends nothing. Rules enforced here and unit-tested:
//   * consent Off (default)  -> nothing is even queued.
//   * only the schemas quadrest.optsession/1 and quadrest.analysis/1 are accepted.
//   * a payload that looks like it contains a program name, a path, an e-mail address or the user / computer name is REFUSED.
//   * the device id is random (never derived from hardware or the user), is created only when consent is first granted, and can be rotated.
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace quadrest::saas {

enum class SyncConsent { Off = 0, Diagnostics = 1, Analytics = 2 };
inline const char* consentName(SyncConsent c) { return c == SyncConsent::Off ? "Off" : c == SyncConsent::Diagnostics ? "Diagnostics only" : "Anonymous analytics"; }

inline std::string newDeviceId(const uint8_t rnd[16]) {
    static const char* H = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 16; ++i) { s += H[rnd[i] >> 4]; s += H[rnd[i] & 15]; }
    return s;
}

// `forbidden`: strings that must never appear in a payload (user name, computer name) - supplied by the OS layer.
inline bool payloadIsAnonymous(const std::string& json, const std::vector<std::string>& forbidden) {
    auto lower = [](std::string s) { for (auto& c : s) c = (char)((c >= 'A' && c <= 'Z') ? c + 32 : c); return s; };
    const std::string l = lower(json);
    for (const char* bad : {".exe", ".dll", ":\\", "\\\\", "/users/", "@"}) if (l.find(bad) != std::string::npos) return false;
    for (auto& f : forbidden) if (f.size() >= 3 && l.find(lower(f)) != std::string::npos) return false;
    return true;
}

struct OutboxItem { std::string schema, json; };

class ITransport {
public:
    virtual ~ITransport() = default;
    virtual bool send(const OutboxItem& item, std::string& error) = 0;
};
class NullTransport : public ITransport {
public:
    bool send(const OutboxItem&, std::string& error) override { error = "No cloud service is configured in this build; nothing is uploaded."; return false; }
};

class Outbox {
public:
    explicit Outbox(size_t cap = 100) : cap_(cap) {}
    void setConsent(SyncConsent c) { consent_ = c; if (c == SyncConsent::Off) q_.clear(); }   // withdrawing consent also discards what was queued
    SyncConsent consent() const { return consent_; }
    void setForbidden(std::vector<std::string> f) { forbidden_ = std::move(f); }
    size_t size() const { return q_.size(); }
    const std::deque<OutboxItem>& items() const { return q_; }

    enum class Result { Queued, ConsentOff, SchemaNotAllowed, NotAnonymous };
    Result enqueue(const std::string& schema, const std::string& json) {
        if (consent_ == SyncConsent::Off) return Result::ConsentOff;
        const bool ok = schema == "quadrest.optsession/1" || (schema == "quadrest.analysis/1" && consent_ == SyncConsent::Analytics);
        if (!ok) return Result::SchemaNotAllowed;
        if (!payloadIsAnonymous(json, forbidden_)) return Result::NotAnonymous;
        if (q_.size() >= cap_) q_.pop_front();
        q_.push_back({schema, json});
        return Result::Queued;
    }
    // Sends queued items; items that were not accepted stay queued. Returns the number sent.
    size_t drain(ITransport& t, std::string& lastError) {
        size_t sent = 0;
        while (!q_.empty()) {
            if (!t.send(q_.front(), lastError)) break;
            q_.pop_front(); ++sent;
        }
        return sent;
    }
private:
    size_t cap_;
    SyncConsent consent_ = SyncConsent::Off;
    std::vector<std::string> forbidden_;
    std::deque<OutboxItem> q_;
};

} // namespace quadrest::saas
