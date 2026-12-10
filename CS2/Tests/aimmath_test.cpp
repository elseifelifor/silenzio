// Checks for AimMath.h. No game, no Windows. Build + run:
//   g++ -std=c++17 -Wall -Wextra -I../Include/Silenzio aimmath_test.cpp -o aimmath_test && ./aimmath_test
#include <cstdio>
#include <cmath>
#include "AimMath.h"

using namespace Silenzio::AimMath;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

// Source-style camera at the origin looking along +X (right = -Y, up = +Z), horizontal FOV hfovDeg.
static void MakeViewMatrix(float hfovDeg, float aspect, float m[16]) {
    const float fx = 1.f / std::tan(hfovDeg * kPi / 360.f);
    const float fy = fx * aspect;
    const float r[16] = {
        0.f, -fx, 0.f, 0.f,   // row0: x_clip = fx * right.p
        0.f, 0.f,  fy, 0.f,   // row1
        0.f, 0.f, 0.f, 0.f,   // row2 (depth, unused)
        1.f, 0.f, 0.f, 0.f,   // row3: w = forward.p
    };
    for (int i = 0; i < 16; ++i) m[i] = r[i];
}

static BoneSample Sample(float x, float y, float z, const float* vm, int W, int H) {
    BoneSample b;
    b.w = ClipW(vm, x, y, z);
    if (b.w < 0.001f) return b;
    const float cx = vm[0] * x + vm[1] * y + vm[2] * z + vm[3];
    const float cy = vm[4] * x + vm[5] * y + vm[6] * z + vm[7];
    b.sx = W * 0.5f + cx / b.w * W * 0.5f;
    b.sy = H * 0.5f - cy / b.w * H * 0.5f;
    b.ok = true;
    return b;
}

int main() {
    const int W = 1920, H = 1080;
    float vm[16];
    MakeViewMatrix(90.f, static_cast<float>(W) / H, vm);

    // FocalPx: hFov 90 -> W/2 pixels per unit tangent.
    CHECK(Near(FocalPx(vm, W), 960.f, 0.01f));
    // 45 deg off axis lands on the screen edge for hFov 90, so the FOV radius is W/2.
    CHECK(Near(FovDegToPx(vm, 45.f, W), 960.f, 0.5f));
    // ...and that matches real projection of a point at 45 deg.
    { const BoneSample p = Sample(100.f, -100.f, 0.f, vm, W, H); CHECK(Near(p.sx - W * 0.5f, 960.f, 0.5f)); }
    // 5 deg radius: tan(5 deg) * 960.
    CHECK(Near(FovDegToPx(vm, 5.f, W), std::tan(5.f * kPi / 180.f) * 960.f, 0.01f));
    // Scoped (hFov 40) widens the same angle in pixels.
    { float z[16]; MakeViewMatrix(40.f, static_cast<float>(W) / H, z);
      CHECK(FovDegToPx(z, 5.f, W) > FovDegToPx(vm, 5.f, W) * 2.f); }
    // Bad matrix -> 0, never garbage.
    { float zero[16] = {}; CHECK(FocalPx(zero, W) == 0.f); CHECK(FocalPx(nullptr, W) == 0.f); }

    // PxToCounts: 1 px at hFov 90 / 1920 = atan(1/960) deg; / (sens 1 * 0.022).
    CHECK(Near(PxToCounts(1.f, 960.f, 1.f), std::atan(1.f / 960.f) * 180.f / kPi / 0.022f, 1e-3f));
    CHECK(Near(PxToCounts(1.f, 960.f, 2.f), PxToCounts(1.f, 960.f, 1.f) * 0.5f, 1e-4f));
    CHECK(PxToCounts(3.f, 960.f, 0.f) == 3.f);  // unknown sensitivity -> 1 count / px
    CHECK(PxToCounts(3.f, 0.f, 1.f) == 3.f);    // unknown focal -> 1 count / px

    // Sub-pixel residual: 5 x 0.4 = 2.0 whole counts, nothing lost.
    { float res = 0.f; int sum = 0; for (int i = 0; i < 5; ++i) sum += TakeWhole(0.4f, res);
      CHECK(sum == 2); CHECK(Near(res, 0.f, 1e-5f)); }
    { float res = 0.f; int sum = 0; for (int i = 0; i < 5; ++i) sum += TakeWhole(-0.4f, res);
      CHECK(sum == -2); }
    { float res = 0.f; CHECK(TakeWhole(0.99f, res) == 0); CHECK(Near(res, 0.99f, 1e-6f)); }

    // Smoothing.
    CHECK(SmoothAlpha(1.f, 0.007f) == 1.f);
    CHECK(Near(SmoothAlpha(3.f, 1.f / 144.f), 1.f - std::exp(-20.f / 144.f), 1e-5f));
    CHECK(SmoothAlpha(30.f, 0.007f) < SmoothAlpha(3.f, 0.007f));

    // Segment distance.
    { float t; CHECK(Near(DistPointSeg(5, 5, 0, 0, 10, 0, t), 5.f, 1e-5f)); CHECK(Near(t, 0.5f, 1e-5f));
      CHECK(Near(DistPointSeg(-3, 4, 0, 0, 10, 0, t), 5.f, 1e-5f)); CHECK(t == 0.f); }

    const float f = FocalPx(vm, W);
    const float cx = W * 0.5f, cy = H * 0.5f;

    // Head sphere: radius scales with distance.
    {
        BoneSample bs[kBones];
        bs[Head] = Sample(200.f, 0.f, 0.f, vm, W, H);       // dead centre, 200 units away
        CHECK(CrosshairNorm(bs, ZHead, cx, cy, f) <= 0.01f);
        bs[Head] = Sample(100.f, -4.f, 0.f, vm, W, H);      // 4 units to the side at depth 100
        CHECK(Near(CrosshairNorm(bs, ZHead, cx, cy, f), 1.f, 0.02f)); // exactly on the edge (radius 4)
        bs[Head] = Sample(100.f, -5.f, 0.f, vm, W, H);
        CHECK(CrosshairNorm(bs, ZHead, cx, cy, f) > 1.f);
        bs[Head] = Sample(1000.f, -5.f, 0.f, vm, W, H);     // same 5 units, far away -> tiny, outside
        CHECK(CrosshairNorm(bs, ZHead, cx, cy, f) > 1.f);
        bs[Head] = Sample(100.f, -3.f, 0.f, vm, W, H);
        CHECK(CrosshairNorm(bs, ZBody, cx, cy, f) == INFINITY); // mask excludes head, body bones missing
    }

    // Body capsule: crosshair between neck and pelvis is inside; beside it is not.
    {
        BoneSample bs[kBones];
        bs[Neck]   = Sample(300.f, 0.f,  30.f, vm, W, H);
        bs[Spine2] = Sample(300.f, 0.f,  15.f, vm, W, H);
        bs[Spine]  = Sample(300.f, 0.f,   0.f, vm, W, H);
        bs[Pelvis] = Sample(300.f, 0.f, -10.f, vm, W, H);
        CHECK(CrosshairNorm(bs, ZBody, cx, cy, f) <= 1.f);
        BoneSample off[kBones];
        for (int i = 0; i < kBones; ++i) off[i] = bs[i];
        off[Neck]   = Sample(300.f, -40.f,  30.f, vm, W, H);
        off[Spine2] = Sample(300.f, -40.f,  15.f, vm, W, H);
        off[Spine]  = Sample(300.f, -40.f,   0.f, vm, W, H);
        off[Pelvis] = Sample(300.f, -40.f, -10.f, vm, W, H);
        CHECK(CrosshairNorm(off, ZBody, cx, cy, f) > 1.f);
        // A bone behind the camera (ok == false) must never produce a hit.
        BoneSample bad[kBones] = {};
        bad[Head].ok = false;
        CHECK(CrosshairNorm(bad, ZHead | ZBody | ZLegs | ZArms, cx, cy, f) == INFINITY);
        // Non-finite screen coordinates are rejected.
        bad[Head].ok = true; bad[Head].sx = NAN; bad[Head].sy = 0.f; bad[Head].w = 100.f;
        CHECK(CrosshairNorm(bad, ZHead, cx, cy, f) == INFINITY);
    }

    // Aim bone choice: nearest enabled bone wins; mask is honoured.
    {
        BoneSample bs[kBones];
        bs[Head]   = Sample(300.f, -20.f, 25.f, vm, W, H);
        bs[Spine2] = Sample(300.f, -2.f,   5.f, vm, W, H);
        float d = 0.f;
        CHECK(PickAimBone(bs, ZHead | ZBody, cx, cy, d) == Spine2);
        CHECK(PickAimBone(bs, ZHead, cx, cy, d) == Head);
        CHECK(PickAimBone(bs, ZLegs, cx, cy, d) == -1);
        CHECK(PickAimBone(bs, 0, cx, cy, d) == -1);
    }

    std::printf(g_fail ? "aimmath_test: %d FAILED\n" : "aimmath_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
