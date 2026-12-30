// Checks for Misc/PunchAt.h: the CS2 PunchAt extrapolation used by recoil control.
// Expected values come from the validated reference model
// (cs-spray-patterns/src/model/punch-cs2.ts, matches CS2 demos to ~1e-6 deg).
// No game, no Windows API.
#include <cmath>
#include <cstdio>

#include "Silenzio/Misc/PunchAt.h"
#include "Silenzio/Combat/RecoilTracker.h"
#include "Silenzio/Combat/RecoilPreview.h"

using namespace Silenzio::Punch;
using namespace Silenzio::RecoilTracking;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool Near(float a, float b, float eps = 5e-4f) { return std::fabs(a - b) <= eps; }

static void ExpectPunch(float bp, float by, float vp, float vy, float dt,
                        float ep, float ey, const char* tag) {
    float p = 1.f, y = 1.f;
    PunchAfter(bp, by, vp, vy, dt, p, y);
    if (!Near(p, ep) || !Near(y, ey)) {
        std::printf("FAIL %s dt=%.4f: got (%.6f, %.6f) want (%.6f, %.6f)\n",
                    tag, dt, p, y, ep, ey);
        ++g_fail;
    }
}

int main() {
    // ---- Case A: AK base state after 3 shots (base angle + base velocity) ----------
    {
        const float bp = -0.6233522647053367f;
        const float by =  0.0006945939102681912f;
        const float vp = -44.09569881294274f;
        const float vy = -2.2964130027067147f;
        struct Row { float dt, p, y; };
        static const Row rows[] = {
            { 0.f,        -0.6233522647f,  0.0006945939f },
            { 0.0078125f, -0.7835075817f, -0.0171350274f },
            { 0.01f,      -0.8223688548f, -0.0207495291f },
            { 0.05f,      -1.3181069423f, -0.0614926730f },
            { 0.1f,       -1.4505375344f, -0.0732106637f },
            { 0.2f,       -0.9363036795f, -0.0485563056f },
            { 0.4f,       -0.0579695605f, -0.0030189351f },
            { 0.8f,        0.f,            0.f           },
            { 1.2f,        0.f,            0.f           },
            { 2.0f,        0.f,            0.f           },
        };
        for (const auto& r : rows) ExpectPunch(bp, by, vp, vy, r.dt, r.p, r.y, "caseA");
    }

    // ---- Case B: arbitrary base state, sanity + cutoff -----------------------------
    {
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 0.f,  0.5f, -0.25f, "caseB");
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 0.02f, -0.1220308439f, 0.0610154220f, "caseB");
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 0.1f,  -0.1014219435f, 0.0507109718f, "caseB");
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 0.3f,  -0.0412370804f, 0.0206185402f, "caseB");
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 0.7f,  0.f, 0.f, "caseB");
        ExpectPunch(0.5f, -0.25f, -20.f, 10.f, 1.5f,  0.f, 0.f, "caseB");
    }

    // ---- Between shots the extrapolated punch MUST move (velocity integration) -----
    // Raw baseAngle would stay at 0 here; that was the recoil bug.
    {
        const float vp = -19.988423553640096f;
        const float vy = -10.330194762940621f;
        float p = 0.f, y = 0.f;
        PunchAfter(0.f, 0.f, vp, vy, 0.01f, p, y);
        CHECK(Near(p, -0.1573641645f) && Near(y, -0.0813271974f));
        PunchAfter(0.f, 0.f, vp, vy, 0.1f, p, y);
        CHECK(Near(p, -0.1013632383f) && Near(y, -0.0523854215f));
        PunchAfter(0.f, 0.f, vp, vy, 0.3f, p, y);
        CHECK(Near(p, -0.0412132115f) && Near(y, -0.0212993536f));
        PunchAfter(0.f, 0.f, vp, vy, 0.5f, p, y);
        CHECK(p == 0.f && y == 0.f);
    }

    // ---- clamp and missing-velocity decay ------------------------------------------
    {
        float p = 0.f, y = 0.f;
        PunchAfter(100.f, -100.f, 0.f, 0.f, 0.f, p, y);
        CHECK(p == 89.f && y == -89.f);
        PunchAfter(100.f, 0.f, 0.f, 0.f, 1.5f, p, y);
        CHECK(Near(p, 89.f * std::exp(-8.f * 1.5f), 1e-2f));

        float vp = 0.f, vy = 0.f;
        VelocityAfter(-44.0956988f, -2.2964130f, 0.f, vp, vy);
        CHECK(Near(vp, -44.0956988f) && Near(vy, -2.2964130f));
        VelocityAfter(-44.0956988f, -2.2964130f, 2.f, vp, vy);
        CHECK(vp == 0.f && vy == 0.f); // below the 1/32 cutoff
    }

    // ---- RecoilTracker: active spray -> zero -> decaying punch = zero tail ----------
    {
        Tracker t;
        float dx = 0.f, dy = 0.f;
        bool emitted = false;
        const float sx = 1.f, sy = 1.f;

        // First tracked frame only seeds the current punch.
        emitted = t.Update(1, 1, true, 0.f, 0.f, sx, sy, dx, dy);
        CHECK(!emitted && dx == 0.f && dy == 0.f);
        // Second frame emits the difference in degrees.
        emitted = t.Update(2, 1, true, -0.50f, 0.25f, sx, sy, dx, dy);
        CHECK(emitted && Near(dx, 0.50f) && Near(dy, -1.00f));

        // Spray stops: reset and never track the decaying punch tail.
        float sumX = 0.f, sumY = 0.f;
        emitted = t.Update(0, 1, true, -0.80f, 0.40f, sx, sy, dx, dy);
        sumX += dx; sumY += dy;
        CHECK(!emitted && dx == 0.f && dy == 0.f);
        for (int i = 0; i < 20; ++i) {
            const float decay = 0.7f - 0.03f * static_cast<float>(i);
            emitted = t.Update(0, 1, true, decay, -decay * 0.5f, sx, sy, dx, dy);
            sumX += dx; sumY += dy;
            if (emitted || dx != 0.f || dy != 0.f) break;
        }
        CHECK(!emitted && sumX == 0.f && sumY == 0.f);

        // Next spray starts fresh: first frame seeds without a jump even when the
        // previous punch state was completely different.
        emitted = t.Update(1, 1, true, -12.0f, 7.0f, sx, sy, dx, dy);
        CHECK(!emitted && dx == 0.f && dy == 0.f);
        emitted = t.Update(2, 1, true, -12.25f, 7.10f, sx, sy, dx, dy);
        CHECK(emitted && Near(dx, 0.20f) && Near(dy, -0.50f));
    }

    // ---- RecoilTracker: startBullet, missed zero (count drop), invalid frame --------
    {
        Tracker t;
        float dx = 0.f, dy = 0.f;

        // Shots below startBullet never emit and never seed.
        CHECK(!t.Update(1, 3, true, -0.2f, 0.1f, 1.f, 1.f, dx, dy));
        CHECK(!t.Update(2, 3, true, -1.0f, 0.5f, 1.f, 1.f, dx, dy));
        CHECK(!t.Update(3, 3, true, -1.2f, 0.6f, 1.f, 1.f, dx, dy)); // seed at first active
        CHECK(t.Update(4, 3, true, -1.3f, 0.7f, 1.f, 1.f, dx, dy));
        CHECK(Near(dx, 0.20f) && Near(dy, -0.20f));

        // Count dropped (missed zero frame): reseed, no giant inverse delta.
        CHECK(!t.Update(1, 1, true, 0.5f, -0.5f, 1.f, 1.f, dx, dy));
        CHECK(dx == 0.f && dy == 0.f);
        CHECK(t.Update(2, 1, true, 0.4f, -0.4f, 1.f, 1.f, dx, dy));
        CHECK(Near(dx, 0.20f) && Near(dy, -0.20f));

        // Invalid punch resets; next valid frame seeds.
        CHECK(!t.Update(3, 1, false, 1.f, 1.f, 1.f, 1.f, dx, dy));
        CHECK(dx == 0.f && dy == 0.f);
        CHECK(!t.Update(4, 1, true, 2.f, 2.f, 1.f, 1.f, dx, dy));
        CHECK(dx == 0.f && dy == 0.f);
        CHECK(t.Update(5, 1, true, 1.5f, 2.25f, 1.f, 1.f, dx, dy));
        CHECK(Near(dx, 0.50f) && Near(dy, -1.00f));

        // Reset clears all state without producing output.
        t.Reset();
        CHECK(!t.tracking && t.lastShots == 0 && t.prevPitch == 0.f && t.prevYaw == 0.f);
    }

    // ---- Real CS2 recoil preview (no synthetic sine pattern) ----
    {
        using namespace Silenzio::RecoilPreview;
        const BuildResult ak = Build(Silenzio::WeaponProfiles::kAk47, 0.f, 0.f, 1);
        CHECK(ak.count == 30);
        CHECK(ak.raw.count == 30 && ak.control.count == 30);
        CHECK(Near(ak.raw.p[1].x, 0.108520f, 1e-4f));
        CHECK(Near(ak.raw.p[1].y, 0.209980f, 1e-4f));
        // Full compensation starting at bullet 1 leaves every compensated shot at 0.
        const BuildResult full = Build(Silenzio::WeaponProfiles::kAk47, 1.f, 1.f, 1);
        for (int i = 0; i < full.count; ++i) {
            CHECK(Near(full.control.p[i].x, 0.f, 1e-5f));
            CHECK(Near(full.control.p[i].y, 0.f, 1e-5f));
        }
        // Bullets before startBullet stay uncompensated; later deltas are scaled.
        const BuildResult late = Build(Silenzio::WeaponProfiles::kAk47, 1.f, 1.f, 3);
        CHECK(Near(late.control.p[0].y, late.raw.p[0].y, 1e-5f));
        CHECK(Near(late.control.p[1].y, late.raw.p[1].y, 1e-5f));
        CHECK(Near(late.control.p[2].y, late.raw.p[1].y, 1e-5f));
        // Every selectable profile has a finite, non-empty real pattern.
        for (int id = 0; id < Silenzio::WeaponProfiles::kProfileCount; ++id) {
            const BuildResult r = Build(id, 0.5f, 0.5f, 1);
            CHECK(r.count >= 1 && r.count <= 30);
            CHECK(std::isfinite(r.raw.p[r.count - 1].x) &&
                  std::isfinite(r.raw.p[r.count - 1].y));
        }
    }

    std::printf(g_fail ? "recoil_punch_test: %d FAILED\n" : "recoil_punch_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
