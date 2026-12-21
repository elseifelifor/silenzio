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

    // ---- Item 1: projection / perspective-correct angles / hit segments ----------

    // ProjectPoint: close and partially off-screen points still project while w > 0.
    {
        const ScreenPoint on = ProjectPoint(vm, 100.f, 0.f, 0.f, W, H);
        CHECK(on.ok && Near(on.w, 100.f, 1e-4f));
        CHECK(Near(on.x, W * 0.5f, 1e-3f) && Near(on.y, H * 0.5f, 1e-3f));

        // Very close target (w = 2) projects with finite, large coordinates.
        const ScreenPoint closePt = ProjectPoint(vm, 2.f, -0.5f, 0.1f, W, H);
        CHECK(closePt.ok && closePt.w > 0.f && std::isfinite(closePt.x) &&
              std::isfinite(closePt.y) && std::fabs(closePt.x - W * 0.5f) > 100.f);

        // Partially visible / off-screen target: valid projection, outside viewport.
        const ScreenPoint off = ProjectPoint(vm, 100.f, -150.f, -200.f, W, H);
        CHECK(off.ok && std::isfinite(off.x) && std::isfinite(off.y));
        CHECK(off.x > static_cast<float>(W) || off.x < 0.f);

        // Behind the camera and degenerate inputs are rejected.
        CHECK(!ProjectPoint(vm, -10.f, 0.f, 0.f, W, H).ok);
        CHECK(!ProjectPoint(vm, 100.f, 0.f, 0.f, 0, H).ok);
        CHECK(!ProjectPoint(nullptr, 100.f, 0.f, 0.f, W, H).ok);
    }

    // AnglesToPoint: true 3D angle, not independent per-axis screen offsets.
    // Camera at origin looking +X; world (100, -100, 100) maps to camera-local
    // right=+100, up=+100, fwd=+100 -> yaw 45 deg, pitch atan(100/141.42), total 54.74.
    {
        const AimAngles a = AnglesToPoint(vm, 100.f, -100.f, 100.f);
        CHECK(a.ok);
        CHECK(Near(a.yawDeg, 45.f, 1e-3f));
        CHECK(Near(a.pitchDeg, 35.26439f, 1e-3f));
        CHECK(Near(a.angleDeg, 54.73561f, 1e-3f));
        // The old per-axis screen method would report 45 deg of pitch here.
        const float oldPitch = 45.f;
        CHECK(std::fabs(a.pitchDeg - oldPitch) > 9.f);
        // cos(total angle) = forward component / distance.
        const float cosTotal = std::cos(a.angleDeg * kPi / 180.f);
        CHECK(Near(cosTotal, 100.f / std::sqrt(30000.f), 1e-4f));

        const AimAngles centre = AnglesToPoint(vm, 250.f, 0.f, 0.f);
        CHECK(centre.ok && Near(centre.yawDeg, 0.f, 1e-4f) &&
              Near(centre.pitchDeg, 0.f, 1e-4f) && Near(centre.angleDeg, 0.f, 1e-4f));

        const AimAngles right = AnglesToPoint(vm, 100.f, -100.f, 0.f);
        CHECK(right.ok && Near(right.yawDeg, 45.f, 1e-3f) && Near(right.pitchDeg, 0.f, 1e-4f));
        const AimAngles left = AnglesToPoint(vm, 100.f, 100.f, 0.f);
        CHECK(left.ok && Near(left.yawDeg, -45.f, 1e-3f));

        CHECK(!AnglesToPoint(vm, -10.f, 0.f, 0.f).ok); // behind camera
        CHECK(!AnglesToPoint(nullptr, 100.f, 0.f, 0.f).ok);
        float zero[16] = {};
        CHECK(!AnglesToPoint(zero, 100.f, 0.f, 0.f).ok);
    }

    // AngularRadiusDeg widens near targets and rejects unusable inputs.
    {
        CHECK(Near(AngularRadiusDeg(4.f, 96.f), std::atan2(4.f, 96.f) * 180.f / kPi, 1e-4f));
        CHECK(AngularRadiusDeg(4.f, 20.f) > AngularRadiusDeg(4.f, 200.f));
        CHECK(AngularRadiusDeg(0.f, 100.f) == 0.f);
        CHECK(AngularRadiusDeg(4.f, 0.f) == 0.f);
    }

    // CrosshairHit reports the actual winning segment and its parameter t.
    {
        const float f = FocalPx(vm, W);
        BoneSample bs[kBones]{};
        // Neck..Spine2 capsule slightly off-target.
        bs[Neck].ok = true;   bs[Neck].sx = cx;      bs[Neck].sy = cy - 40.f; bs[Neck].w = 100.f;
        bs[Spine2].ok = true; bs[Spine2].sx = cx;    bs[Spine2].sy = cy - 20.f; bs[Spine2].w = 100.f;
        // Spine..Pelvis capsule passes exactly through the crosshair at its midpoint.
        bs[Spine].ok = true;  bs[Spine].sx = cx - 60.f; bs[Spine].sy = cy;     bs[Spine].w = 100.f;
        bs[Pelvis].ok = true; bs[Pelvis].sx = cx + 60.f; bs[Pelvis].sy = cy;   bs[Pelvis].w = 100.f;

        const HitResult h = CrosshairHit(bs, ZBody, cx, cy, f);
        CHECK(h.hit);
        CHECK(h.a == Spine && h.b == Pelvis);
        CHECK(Near(h.t, 0.5f, 1e-3f));
        CHECK(Near(h.norm, 0.f, 1e-4f));
        CHECK(Near(CrosshairNorm(bs, ZBody, cx, cy, f), h.norm, 1e-6f));

        // Unequal endpoint depths require homogeneous interpolation: the screen
        // midpoint maps to world t = 100 / (200 + 100) = 1/3.
        bs[Spine].w = 100.f;
        bs[Pelvis].w = 200.f;
        const HitResult depthHit = CrosshairHit(bs, ZBody, cx, cy, f);
        CHECK(depthHit.a == Spine && depthHit.b == Pelvis);
        CHECK(Near(depthHit.t, 1.f / 3.f, 1e-3f));
        bs[Pelvis].w = 100.f;

        // A miss still identifies the nearest valid segment for smoke checks.
        const HitResult miss = CrosshairHit(bs, ZBody, cx, cy + 500.f, f);
        CHECK(!miss.hit && miss.norm > 1.f && miss.a >= 0 && miss.b >= 0);
        CHECK(miss.a == Spine && miss.b == Pelvis);
        CHECK(miss.t >= 0.f && miss.t <= 1.f);

        // Head sphere hit reports the head slot; radius is configurable.
        BoneSample head[kBones]{};
        head[Head].ok = true; head[Head].sx = cx + 45.f; head[Head].sy = cy; head[Head].w = 100.f;
        const float rx = RadiusPx(4.f, f, 100.f); // 38.4 px at f=960, w=100
        CHECK(Near(rx, 38.4f, 0.01f));
        const Radii tight{ 4.f, 9.f, 5.5f, 3.5f };
        const Radii wide{ 8.f, 9.f, 5.5f, 3.5f };
        const HitResult missHead = CrosshairHit(head, ZHead, cx, cy, f, tight);
        CHECK(!missHead.hit && missHead.a == Head);
        const HitResult hitHead = CrosshairHit(head, ZHead, cx, cy, f, wide);
        CHECK(hitHead.hit && hitHead.a == Head && hitHead.b == Head);

        // Body capsule uses the configured radius too (only this segment is valid).
        bs[Neck] = {};
        bs[Spine2] = {};
        bs[Spine].sx = cx - 60.f; bs[Spine].sy = cy;
        bs[Pelvis].sx = cx + 60.f; bs[Pelvis].sy = cy;
        const float offsetPx = RadiusPx(9.f, f, 100.f); // default radius 9 -> 86.4 px
        const HitResult onEdge = CrosshairHit(bs, ZBody, cx, cy - offsetPx * 0.98f, f, tight);
        CHECK(onEdge.hit && onEdge.a == Spine && onEdge.b == Pelvis);
        const Radii thinBody{ 4.f, 4.f, 5.5f, 3.5f };
        const HitResult outsideThin = CrosshairHit(bs, ZBody, cx, cy - offsetPx * 0.98f, f, thinBody);
        CHECK(!outsideThin.hit && outsideThin.a == Spine && outsideThin.b == Pelvis);
    }

    std::printf(g_fail ? "aimmath_test: %d FAILED\n" : "aimmath_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
