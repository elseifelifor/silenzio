// Checks for VisibilityGate.h, AimMath DistPointSeg3D and SmokeOcclusion::Occluded.
// No game, no memory reads. Build + run:
//   g++ -std=c++17 -Wall -Wextra -I../Include visibility_test.cpp -o visibility_test && ./visibility_test
#include <cstdio>
#include <cmath>

#include "Silenzio/Combat/VisibilityGate.h"
#include "Silenzio/Combat/SmokeOcclusion.h"

using namespace Silenzio;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

int main() {
    // ---- VisibilityGate --------------------------------------------------------------
    VisibilityGate::Cfg cfg; // enabled, memory 200 ms, fail-open on
    const uintptr_t A = 0x1000;
    const uintptr_t B = 0x2000;

    VisibilityGate::Gate gate;
    VisibilityGate::Sample a{ A, true, 80.f };

    // spotted right now -> allowed
    gate.Observe(&a, 1, 1000.0, cfg);
    CHECK(gate.Allowed(a, 1000.0, cfg));

    // hidden now, but seen 150 ms ago -> still allowed (memory 200 ms)
    a.visible = false;
    CHECK(gate.Allowed(a, 1150.0, cfg));

    // exactly at the memory edge -> allowed; one ms later -> expired
    CHECK(gate.Allowed(a, 1200.0, cfg));
    CHECK(!gate.Allowed(a, 1201.0, cfg));

    // never seen enemy -> never allowed
    VisibilityGate::Sample b{ B, false, 80.f };
    CHECK(!gate.Allowed(b, 1000.0, cfg));

    // memory 0 -> only current visibility counts
    {
        VisibilityGate::Cfg c2 = cfg;
        c2.memoryMs = 0;
        CHECK(gate.Allowed(a, 1000.0, c2)); // last seen at 1000
        CHECK(!gate.Allowed(a, 1001.0, c2));
    }

    // gate disabled -> everything allowed, even never-seen hidden pawns
    {
        VisibilityGate::Cfg c2 = cfg;
        c2.enabled = false;
        CHECK(gate.Allowed(b, 5000.0, c2));
    }

    // AgeMs: 0 for just seen, grows while hidden, large for never seen
    CHECK(Near(static_cast<float>(gate.AgeMs(A, 1000.0)), 0.f, 1e-3f));
    CHECK(Near(static_cast<float>(gate.AgeMs(A, 1250.0)), 250.f, 1e-3f));
    CHECK(gate.AgeMs(B, 1000.0) > 59999.0);

    // ---- fail-open detector ----------------------------------------------------------
    {
        VisibilityGate::Gate fg;
        VisibilityGate::Sample hidden{ 0x3000, false, 90.f }; // boxH > 40 px
        bool latched = false;
        for (int t = 0; t <= 4000; t += 1000)
            latched = fg.Observe(&hidden, 1, static_cast<double>(t), cfg) || latched;
        CHECK(!latched);
        CHECK(!fg.MaskUnavailable());
        CHECK(!fg.Allowed(hidden, 4000.0, cfg)); // still closed before 5 s

        latched = fg.Observe(&hidden, 1, 5000.0, cfg);
        CHECK(latched);
        CHECK(fg.MaskUnavailable());
        CHECK(fg.Allowed(hidden, 5000.0, cfg));  // open now
        // no repeated log event while latched
        CHECK(!fg.Observe(&hidden, 1, 6000.0, cfg));

        // a spotted enemy means the mask works again -> latch clears
        VisibilityGate::Sample seen{ 0x3000, true, 90.f };
        CHECK(!fg.Observe(&seen, 1, 7000.0, cfg));
        CHECK(!fg.MaskUnavailable());
        hidden.visible = false;
        CHECK(!fg.Allowed(hidden, 9000.0, cfg));
    }

    // small boxes (no enemy clearly on screen) never trip fail-open
    {
        VisibilityGate::Gate fg;
        VisibilityGate::Sample small{ 0x4000, false, 20.f };
        bool latched = false;
        for (int t = 0; t <= 10000; t += 1000)
            latched = fg.Observe(&small, 1, static_cast<double>(t), cfg) || latched;
        CHECK(!latched);
        CHECK(!fg.MaskUnavailable());
    }

    // gateFailOpen off: never latches, hidden stays blocked
    {
        VisibilityGate::Cfg nc = cfg;
        nc.failOpen = false;
        VisibilityGate::Gate ng;
        VisibilityGate::Sample hidden{ 0x5000, false, 90.f };
        bool latched = false;
        for (int t = 0; t <= 10000; t += 1000)
            latched = ng.Observe(&hidden, 1, static_cast<double>(t), nc) || latched;
        CHECK(!latched);
        CHECK(!ng.MaskUnavailable());
        CHECK(!ng.Allowed(hidden, 10000.0, nc));
    }

    // empty frame resets the hidden timer
    {
        VisibilityGate::Gate fg;
        VisibilityGate::Sample hidden{ 0x6000, false, 90.f };
        for (int t = 0; t <= 4000; t += 1000) fg.Observe(&hidden, 1, static_cast<double>(t), cfg);
        fg.Observe(nullptr, 0, 4500.0, cfg);
        CHECK(!fg.Observe(&hidden, 1, 6000.0, cfg)); // timer restarted at 6000, not latched
        CHECK(!fg.MaskUnavailable());
    }

    // ---- DistPointSeg3D --------------------------------------------------------------
    {
        float t = 0.f;
        // sphere centre on the segment -> distance 0, parameter 0.5
        CHECK(Near(AimMath::DistPointSeg3D(5.f, 0.f, 0.f, 0.f, 0.f, 0.f, 10.f, 0.f, 0.f, t), 0.f, 1e-5f));
        CHECK(Near(t, 0.5f, 1e-5f));
        // centre outside the segment -> perpendicular distance 4
        CHECK(Near(AimMath::DistPointSeg3D(5.f, 4.f, 0.f, 0.f, 0.f, 0.f, 10.f, 0.f, 0.f, t), 4.f, 1e-5f));
        CHECK(Near(t, 0.5f, 1e-5f));
        // beyond the segment end -> clamped to the endpoint (3-4-5 triangle)
        CHECK(Near(AimMath::DistPointSeg3D(-3.f, 4.f, 0.f, 0.f, 0.f, 0.f, 10.f, 0.f, 0.f, t), 5.f, 1e-5f));
        CHECK(Near(t, 0.f, 1e-5f));
        // z offset counts as well
        CHECK(Near(AimMath::DistPointSeg3D(5.f, 0.f, 3.f, 0.f, 0.f, 0.f, 10.f, 0.f, 0.f, t), 3.f, 1e-5f));
    }

    // ---- SmokeOcclusion::Occluded (segment vs sphere) ---------------------------------
    {
        using namespace SmokeOcclusion;
        const Vec3f eye{ 0.f, 0.f, 64.f };
        const Vec3f tgt{ 300.f, 0.f, 64.f };

        List none;
        CHECK(!Occluded(eye, tgt, none));

        // smoke centre on the segment: distance 0 <= radius -> occluded
        List onLine;
        onLine.s[0] = { 150.f, 0.f, 64.f, 144.f };
        onLine.count = 1;
        CHECK(Occluded(eye, tgt, onLine));

        // sphere centre off the segment: distance 200 > 144 -> not occluded
        List aside;
        aside.s[0] = { 150.f, 200.f, 64.f, 144.f };
        aside.count = 1;
        CHECK(!Occluded(eye, tgt, aside));

        // touching: distance == radius is inside (<=)
        List touch;
        touch.s[0] = { 150.f, 144.f, 64.f, 144.f };
        touch.count = 1;
        CHECK(Occluded(eye, tgt, touch));

        // one pixel further -> miss
        List miss;
        miss.s[0] = { 150.f, 144.5f, 64.f, 144.f };
        miss.count = 1;
        CHECK(!Occluded(eye, tgt, miss));

        // sphere behind the eye -> clamped endpoint distance 200 > radius -> not occluded
        List behind;
        behind.s[0] = { -200.f, 0.f, 64.f, 144.f };
        behind.count = 1;
        CHECK(!Occluded(eye, tgt, behind));
    }

    std::printf(g_fail ? "visibility_test: %d FAILED\n" : "visibility_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
