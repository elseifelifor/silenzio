// Checks for Misc/PunchAt.h: the CS2 PunchAt extrapolation used by recoil control.
// Expected values come from the validated reference model
// (cs-spray-patterns/src/model/punch-cs2.ts, matches CS2 demos to ~1e-6 deg).
// No game, no Windows API.
#include <cmath>
#include <cstdio>

#include "Silenzio/Misc/PunchAt.h"

using namespace Silenzio::Punch;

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

    std::printf(g_fail ? "recoil_punch_test: %d FAILED\n" : "recoil_punch_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
