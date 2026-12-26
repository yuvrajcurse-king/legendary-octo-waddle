#pragma once
// Replaceable advertising layer. No SDK is bundled: with no provider the ad area stays hidden.
namespace quadrest::ads {
enum class State { Idle, Loading, Ready, Failed };
enum class Screen { Dashboard, Info, Optimizing, SecurityScan, Alert, Dialog };
struct Consent { bool ads = false; bool personalized = false; };   // opt-in, off by default
class AdsProvider {
public:
    virtual ~AdsProvider() = default;
    virtual bool available() const = 0;
    virtual void requestBanner(bool personalized) = 0;   // must return at once (no UI-thread blocking)
    virtual State state() const = 0;
};
class AdsManager {
    AdsProvider* p_;
public:
    explicit AdsManager(AdsProvider* p = nullptr) : p_(p) {}
    bool allowed(Screen s, bool premium, Consent c, bool online) const {
        return p_ && p_->available() && !premium && c.ads && online && (s == Screen::Dashboard || s == Screen::Info);
    }
    void refresh(Screen s, bool premium, Consent c, bool online) {
        if (allowed(s, premium, c, online) && p_->state() != State::Loading) p_->requestBanner(c.personalized);
    }
    bool visible(Screen s, bool premium, Consent c, bool online) const { return allowed(s, premium, c, online) && p_->state() == State::Ready; }
};
}
