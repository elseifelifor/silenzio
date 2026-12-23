// Checks for Config/TrustedMode.h: effective values, user values untouched.
#include <cmath>
#include <cstdio>
#include "Silenzio/Config/TrustedMode.h"

using namespace Silenzio::TrustedMode;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
    // ESP only-visible: forced when trusted, user value can still be on/off otherwise.
    CHECK(!EffectiveEspOnlyVisible(false, false));
    CHECK(EffectiveEspOnlyVisible(true, false));
    CHECK(EffectiveEspOnlyVisible(false, true));
    CHECK(EffectiveEspOnlyVisible(true, true));

    // Smooth x1.75 when trusted; user value unchanged.
    float userSmooth = 3.f;
    const float effOff = EffectiveAimSmooth(userSmooth, false);
    const float effOn  = EffectiveAimSmooth(userSmooth, true);
    CHECK(near(effOff, 3.f));
    CHECK(near(effOn, 5.25f));
    CHECK(near(userSmooth, 3.f));

    // Trigger delays +150 / +200 ms when trusted.
    float ub = 20.f, ua = 50.f;
    TriggerDelays off = EffectiveTriggerDelays(ub, ua, false);
    TriggerDelays on  = EffectiveTriggerDelays(ub, ua, true);
    CHECK(near(off.beforeMs, 20.f) && near(off.afterMs, 50.f));
    CHECK(near(on.beforeMs, 170.f) && near(on.afterMs, 250.f));
    CHECK(near(ub, 20.f) && near(ua, 50.f));
    CHECK(near(kAimSmoothMultiplier, 1.75f));
    CHECK(near(kTriggerDelayBeforeExtraMs, 150.f));
    CHECK(near(kTriggerDelayAfterExtraMs, 200.f));

    std::printf(g_fail ? "trusted_mode_test: %d FAILED\n" : "trusted_mode_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
