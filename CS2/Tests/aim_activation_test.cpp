// Checks for Combat/AimActivation.h: Always/OnKey/OnAttack rules, random 2..4
// threshold, per-click re-roll, fixed threshold during hold and reset on
// release / foreground loss.  Pure header-only, deterministic RNG wrapper.
#include <cstdio>
#include <random>

#include "Silenzio/Combat/AimActivation.h"

using namespace Silenzio;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

struct CountingRng {
    std::mt19937 inner{ 0xC0FFEEu };
    int calls = 0;
    using result_type = std::mt19937::result_type;
    static constexpr result_type min() { return std::mt19937::min(); }
    static constexpr result_type max() { return std::mt19937::max(); }
    result_type operator()() { ++calls; return inner(); }
};

int main() {
    // Enum values are part of the saved config contract.
    CHECK(static_cast<int>(AimActivation::Always) == 0);
    CHECK(static_cast<int>(AimActivation::OnKey) == 1);
    CHECK(static_cast<int>(AimActivation::OnAttack) == 2);
    CHECK(kAimAttackMinShots == 2 && kAimAttackMaxShots == 4);

    // Random threshold always stays inside 2..4 and hits every boundary value.
    {
        std::mt19937 rng(12345u);
        bool saw2 = false, saw3 = false, saw4 = false;
        for (int i = 0; i < 4000; ++i) {
            const int t = DrawAimAttackThreshold(rng);
            CHECK(t >= 2 && t <= 4);
            saw2 |= (t == 2);
            saw3 |= (t == 3);
            saw4 |= (t == 4);
        }
        CHECK(saw2 && saw3 && saw4);
    }

    // Foreground requirement: LMB without CS2 foreground never counts and never
    // consumes a random draw.
    {
        AimAttackState st;
        CountingRng rng;
        CHECK(!UpdateAimAttack(true, false, 99, st, rng));
        CHECK(rng.calls == 0);
        CHECK(!st.lmbWasDown && st.threshold == 0);

        // Releasing LMB resets and also does not draw.
        CHECK(UpdateAimAttack(true, true, 4, st, rng));
        CHECK(rng.calls > 0);
        const int used = rng.calls;
        CHECK(!UpdateAimAttack(false, true, 4, st, rng));
        CHECK(!st.lmbWasDown && st.threshold == 0);
        CHECK(rng.calls == used);
    }

    // Per-click threshold: below threshold -> inactive, at/above -> active,
    // fixed for the whole hold, re-rolled only on the next press.
    {
        AimAttackState st;
        CountingRng rng;
        CHECK(!UpdateAimAttack(true, true, 0, st, rng));
        const int first = st.threshold;
        CHECK(first >= 2 && first <= 4);
        CHECK(first > 0);
        CHECK(st.lmbWasDown);

        for (int shots = 0; shots < first; ++shots)
            CHECK(!UpdateAimAttack(true, true, shots, st, rng));
        CHECK(UpdateAimAttack(true, true, first, st, rng));
        CHECK(UpdateAimAttack(true, true, first + 5, st, rng));
        CHECK(st.threshold == first); // unchanged while held

        // Release resets state and threshold.
        CHECK(!UpdateAimAttack(false, true, first + 5, st, rng));
        CHECK(!st.lmbWasDown && st.threshold == 0);

        // Next press draws a fresh threshold (in range).
        CHECK(!UpdateAimAttack(true, true, 0, st, rng));
        CHECK(st.threshold >= 2 && st.threshold <= 4);
        CHECK(st.threshold > 0);

        // Many press/release cycles re-roll and observe different values.
        bool changed = false;
        int prev = st.threshold;
        for (int i = 0; i < 64 && !changed; ++i) {
            UpdateAimAttack(false, true, 0, st, rng);
            UpdateAimAttack(true, true, 0, st, rng);
            CHECK(st.threshold >= 2 && st.threshold <= 4);
            if (st.threshold != prev) changed = true;
        }
        CHECK(changed);
    }

    // Losing CS2 foreground mid-hold resets the state; returning with LMB still
    // held is treated as a brand-new press (fresh random threshold).
    {
        AimAttackState st;
        CountingRng rng;
        UpdateAimAttack(true, true, 0, st, rng);
        const int first = st.threshold;
        const int callsBefore = rng.calls;
        CHECK(!UpdateAimAttack(true, false, 99, st, rng));
        CHECK(!st.lmbWasDown && st.threshold == 0);

        UpdateAimAttack(true, true, 0, st, rng);
        CHECK(st.lmbWasDown);
        CHECK(st.threshold >= 2 && st.threshold <= 4);
        CHECK(rng.calls > callsBefore);
        CHECK(st.threshold != 0);
        (void)first;

        // Explicit reset behaves the same.
        ResetAimAttackState(st);
        CHECK(!st.lmbWasDown && st.threshold == 0);
    }

    std::printf(g_fail ? "aim_activation_test: %d FAILED\n" : "aim_activation_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
