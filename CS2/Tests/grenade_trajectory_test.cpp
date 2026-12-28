// Checks Misc/GrenadeTrajectory.h: CS2 throw speeds, pitch bias, gravity,
// bounce elasticity, player-velocity inheritance and view-matrix camera.
#include <cstdio>
#include <cmath>
#include "Silenzio/Misc/GrenadeTrajectory.h"
#include "Silenzio/Misc/GrenadeCollision.h"
#include <vector>

using namespace Silenzio::GrenadeTrajectory;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

int main() {
    CHECK(IsGrenadeDefIndex(43) && IsGrenadeDefIndex(44) && IsGrenadeDefIndex(45));
    CHECK(IsGrenadeDefIndex(46) && IsGrenadeDefIndex(47) && IsGrenadeDefIndex(48));
    CHECK(!IsGrenadeDefIndex(7) && !IsGrenadeDefIndex(49) && !IsGrenadeDefIndex(0));

    // Flat aim, full throw: speed 675, +10 deg pitch bias, spawn = eye + 16 * dir.
    Params p{};
    p.eye = { 0.f, 0.f, 64.f };
    p.forward = { 1.f, 0.f, 0.f };
    p.groundZ = 0.f;
    p.throwStrength = 1.f;
    Result full = Compute(p);
    CHECK(full.valid);
    CHECK(Near(std::sqrt(Dot(full.initialVel, full.initialVel)), 675.f, 0.5f));
    CHECK(Near(full.initialVel.z, 675.f * std::sin(10.f * 0.01745329251f), 0.5f));
    CHECK(Near(full.initialVel.x, 675.f * std::cos(10.f * 0.01745329251f), 0.5f));
    CHECK(Near(full.spawn.z, 64.f + 16.f * std::sin(10.f * 0.01745329251f), 0.05f));
    CHECK(full.pointCount > 20 && full.bounceCount > 0);
    CHECK(full.stopped);
    CHECK(full.restPos.z >= 0.f && full.restPos.z < 4.f);
    // First bounce happens at floor + radius and inside the flat arc bounds.
    CHECK(full.bounces[0].pos.z >= 1.9f && full.bounces[0].pos.z <= 2.2f);
    CHECK(full.bounces[0].time > 0.3f && full.bounces[0].time < 1.5f);

    // Underhand (right click): 202.5 u/s, source lowered by 12 units.
    p.throwStrength = 0.f;
    Result under = Compute(p);
    CHECK(under.valid);
    CHECK(Near(std::sqrt(Dot(under.initialVel, under.initialVel)), 202.5f, 0.5f));
    CHECK(Near(under.spawn.z, 64.f - 12.f + 16.f * std::sin(10.f * 0.01745329251f), 0.05f));
    CHECK(under.restPos.x < full.restPos.x);

    // Medium (both buttons): 438.75 u/s; strength values near 0.5 snap to it.
    p.throwStrength = 0.5f;
    Result med = Compute(p);
    CHECK(Near(std::sqrt(Dot(med.initialVel, med.initialVel)), 438.75f, 0.5f));
    p.throwStrength = 0.57f;
    Result med2 = Compute(p);
    CHECK(Near(std::sqrt(Dot(med2.initialVel, med2.initialVel)), 438.75f, 0.5f));
    p.throwStrength = 1.f;

    // Player velocity inheritance: +1.25 * player velocity.
    p.playerVel = { 100.f, 0.f, 0.f };
    Result run = Compute(p);
    CHECK(Near(run.initialVel.x - full.initialVel.x, 125.f, 0.5f));

    // Gravity: after one tick (2 substeps) free-fall dz relative to spawn.
    p.playerVel = {};
    p.groundZ = -10000.f; // no floor for this check
    Result fly = Compute(p);
    CHECK(fly.valid && !fly.stopped);
    // At 1/64 s: z = z0 + vz*dt - 0.5*320*dt^2.
    const float dt = 1.f / 64.f;
    const float expectZ = fly.spawn.z + fly.initialVel.z * dt - 0.5f * 320.f * dt * dt;
    CHECK(Near(fly.points[1].z, expectZ, 0.05f));

    // Pitch bias at pitch -60 deg (looking up) -> -63.33 deg.
    p.forward = { 0.5f, 0.f, std::sqrt(3.f) * 0.5f }; // yaw 0, pitch -60
    Result up = Compute(p);
    CHECK(Near(up.initialVel.x / std::sqrt(Dot(up.initialVel, up.initialVel)),
               std::cos(63.3333f * 0.01745329251f), 0.002f));
    CHECK(up.initialVel.z > 0.f);

    // Camera recovery from a synthetic CS2 view matrix.
    {
        // Eye (10, 20, 30), yaw 0, pitch 0, sx=0.75, sy=1.3333.
        float m[16] = {};
        // right = (0,-1,0) * 0.75; t = -sx * right.dot(eye) = +15
        m[0] = 0.f; m[1] = -0.75f; m[2] = 0.f; m[3] = 15.f;
        // up = (0,0,1) * 1.3333; t = -sy * 30 = -40
        m[4] = 0.f; m[5] = 0.f; m[6] = 1.3333f; m[7] = -40.f;
        // depth row unused by the camera math
        m[8] = 1.f; m[9] = 0.f; m[10] = 0.f; m[11] = 0.f;
        // forward = (1,0,0); t = -eye.x = -10
        m[12] = 1.f; m[13] = 0.f; m[14] = 0.f; m[15] = -10.f;
        Vec3 eye{}, fwd{};
        CHECK(CameraFromViewMatrix(m, eye, fwd));
        CHECK(Near(eye.x, 10.f, 0.01f) && Near(eye.y, 20.f, 0.01f) && Near(eye.z, 30.f, 0.01f));
        CHECK(Near(fwd.x, 1.f, 0.001f) && Near(fwd.y, 0.f, 0.001f) && Near(fwd.z, 0.f, 0.001f));
        // Zero matrix fails closed.
        float z[16] = {};
        CHECK(!CameraFromViewMatrix(z, eye, fwd));
        // Degenerate forward fails closed.
        float bad[16] = { 0.75f, 0, 0, 0, 0, 1.33f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        CHECK(!CameraFromViewMatrix(bad, eye, fwd));
    }

    // Wall collision: a throw aimed into a vertical wall box must reflect back
    // (negative x velocity after impact), stop/produce a bounce marker, and
    // never pass through the wall plane unchanged.
    {
        Params p{};
        p.eye = { 0.f, 0.f, 64.f };
        p.forward = { 1.f, 0.f, 0.f };
        p.groundZ = 0.f;
        p.throwStrength = 1.f;
        p.maxTime = 2.f;
        Box wall{};
        wall.min = { 120.f, -200.f, -50.f };
        wall.max = { 140.f, 200.f, 400.f };
        p.boxes = &wall;
        p.boxCount = 1;
        Result r = Compute(p);
        CHECK(r.valid);
        CHECK(r.bounceCount >= 1);
        bool bounced = false;
        for (int i = 0; i < r.bounceCount; ++i) {
            if (r.bounces[i].pos.x <= 122.f && r.bounces[i].pos.x >= 100.f) bounced = true;
        }
        CHECK(bounced);
        bool stayedBeforeWall = true;
        for (int i = 0; i < r.pointCount; ++i)
            if (r.points[i].x > 125.f) stayedBeforeWall = false;
        CHECK(stayedBeforeWall);
        // No collider -> old straight/open-ground behaviour still works.
        Params open = p;
        open.boxes = nullptr;
        open.boxCount = 0;
        Result ro = Compute(open);
        CHECK(ro.valid);
        bool passedWall = false;
        for (int i = 0; i < ro.pointCount; ++i)
            if (ro.points[i].x > 140.f) passedWall = true;
        CHECK(passedWall);
        // TraceBoxes basic hit normal and t.
        CollisionHit hit{};
        CHECK(TraceBoxes(&wall, 1, { 100.f, 0.f, 64.f }, { 130.f, 0.f, 64.f }, hit));
        CHECK(hit.hit && hit.normal.x < -0.9f);
        CHECK(Near(hit.point.x, 120.f, 0.01f));
    }

    // Impact radius: only fire/flash/decoy; smoke and HE return 0.
    {
        CHECK(HasImpactRadius(43) && HasImpactRadius(46) && HasImpactRadius(47) && HasImpactRadius(48));
        CHECK(!HasImpactRadius(44) && !HasImpactRadius(45));
        CHECK(ImpactRadiusForDefIndex(46) > 0.f);
        CHECK(ImpactRadiusForDefIndex(43) > ImpactRadiusForDefIndex(46));
    }

    // Optional map collider JSON parser (walls from Resources/grenade_collision.json).
    {
        const std::string json =
            "{ \"de_mirage\": [ { \"min\": [1, 2, 3], \"max\": [4, 5, 6] }, "
            "{ \"min\": [-10,-20,-30], \"max\": [0,0,0] } ], "
            "\"de_dust2\": [ { \"min\": [0,0,0], \"max\": [1,1,1] } ] }";
        std::vector<Box> boxes;
        CHECK(Silenzio::GrenadeCollision::ParseBoxesForMap(json, "de_mirage", boxes) == 2);
        CHECK(boxes.size() == 2 && Near(boxes[0].max.z, 6.f, 1e-4f));
        CHECK(Silenzio::GrenadeCollision::ParseBoxesForMap(json, "de_dust2", boxes) == 1);
        CHECK(Silenzio::GrenadeCollision::ParseBoxesForMap(json, "de_nuke", boxes) == 0);
        CHECK(Silenzio::GrenadeCollision::ParseBoxesForMap("garbage", "de_mirage", boxes) == 0);
        // Reversed bounds are normalized.
        std::vector<Box> rev;
        CHECK(Silenzio::GrenadeCollision::ParseBoxesForMap(
            "\"m\": [ { \"min\": [5,5,5], \"max\": [1,1,1] } ]", "m", rev) == 1);
        CHECK(rev[0].min.x == 1.f && rev[0].max.x == 5.f);
    }

    std::printf(g_fail ? "grenade_trajectory_test: %d FAILED\n" : "grenade_trajectory_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
