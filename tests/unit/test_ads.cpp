#include "ads/ads.h"
#include <cstdio>
using namespace quadrest::ads;
struct Fake : AdsProvider {
    State st = State::Idle; int calls = 0;
    bool available() const override { return true; }
    void requestBanner(bool) override { ++calls; st = State::Failed; }
    State state() const override { return st; }
};
#define CHECK(x) if (!(x)) { std::puts("FAIL: " #x); return 1; }
int main() {
    Fake f; AdsManager m(&f), none; Consent yes{true, false}, no{};
    CHECK(!none.allowed(Screen::Dashboard, false, yes, true));
    CHECK(!m.allowed(Screen::Dashboard, true, yes, true));
    CHECK(!m.allowed(Screen::Dashboard, false, no, true));
    CHECK(!m.allowed(Screen::Dashboard, false, yes, false));
    CHECK(!m.allowed(Screen::SecurityScan, false, yes, true));
    CHECK(!m.allowed(Screen::Optimizing, false, yes, true));
    m.refresh(Screen::Dashboard, false, yes, true);
    CHECK(f.calls == 1 && !m.visible(Screen::Dashboard, false, yes, true));
}
