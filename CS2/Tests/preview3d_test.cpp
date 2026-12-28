// Checks for Gui/Preview3D: auto-fit bounds, static redraw skipping and manual input.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "Silenzio/Gui/Preview3D.h"

using namespace p3d;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    CharacterPreview p;
    CHECK(!p.autoRotate()); // auto-rotation is off by default

    p.resize(160, 200);
    Input none{};
    CHECK(p.update(0.016f, none));   // first render
    CHECK(!p.update(0.016f, none));  // idle frame: no CPU re-render

    ScreenBounds b = p.projectedBounds();
    CHECK(b.valid);
    CHECK(b.minX >= 0.0f && b.maxX <= 160.0f && b.minY >= 0.0f && b.maxY <= 200.0f);
    CHECK(b.minX > 0.0f && b.maxX < 160.0f && b.minY > 0.0f && b.maxY < 200.0f); // auto-fit margins

    // Pixels exist and contain both transparent and opaque pixels (smooth alpha).
    const std::uint8_t* px = p.pixels();
    std::size_t opaque = 0, transparent = 0;
    for (int i = 0; i < p.width() * p.height(); ++i) {
        const std::uint8_t a = px[i * 4 + 3];
        if (a == 255) ++opaque;
        if (a == 0) ++transparent;
    }
    CHECK(opaque > 0 && transparent > 0);

    // Manual drag re-renders and changes the view; idle afterwards skips again.
    Input drag{};
    drag.dragX = 18.0f;
    CHECK(p.update(0.016f, drag));
    CHECK(!p.update(0.016f, none));
    Input wheel{};
    wheel.wheel = 1.0f;
    CHECK(p.update(0.016f, wheel));

    // Resize and tint/skeleton changes invalidate the cached frame.
    p.resize(200, 160);
    CHECK(p.update(0.016f, none));
    p.setMeshTint(0.5f, 0.8f, 0.2f);
    CHECK(p.update(0.016f, none));
    p.setSkeletonVisible(true);
    CHECK(p.update(0.016f, none));

    // Procedural colored 3D models for every weapon/accessory kind + agents.
    {
        const float base[3] = { 0.9f, 0.2f, 0.25f };
        const float accent[3] = { 0.2f, 0.8f, 0.9f };
        for (const char* kind : { "pistol", "smg", "lmg", "rifle", "sniper", "shotgun",
                                  "knife", "gloves", "zeus" }) {
            CharacterPreview wp;
            wp.resize(160, 100);
            wp.setMeshTint(1.f, 1.f, 1.f);
            CHECK(wp.loadProceduralWeapon(kind, base, accent, 1));
            CHECK(wp.hasExternalModel());
            CHECK(wp.update(0.016f, none));
            const ScreenBounds wb = wp.projectedBounds();
            CHECK(wb.valid && wb.maxX > wb.minX && wb.maxY > wb.minY);
            std::size_t opaque = 0;
            const std::uint8_t* wpx = wp.pixels();
            for (int i = 0; i < wp.width() * wp.height(); ++i)
                if (wpx[i * 4 + 3] > 128) ++opaque;
            CHECK(opaque > 100);
        }
        const float suitCT[3] = { 0.16f, 0.23f, 0.33f };
        const float accCT[3] = { 0.20f, 0.55f, 0.90f };
        const float skin[3] = { 0.86f, 0.72f, 0.62f };
        CharacterPreview agent;
        agent.resize(120, 160);
        CHECK(agent.loadProceduralAgent(1, suitCT, accCT, skin, 0));
        CHECK(agent.update(0.016f, none));
        const ScreenBounds ab = agent.projectedBounds();
        CHECK(ab.valid);
    }

    // Real CS2 game models extracted to Resources/Skins/models (OBJ with
    // baked texture vertex colors) load and render.
    {
        const char* ak = SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_ak47.obj";
        CharacterPreview real;
        real.resize(180, 120);
        real.setMeshTint(1.f, 1.f, 1.f);
        CHECK(real.loadObj(ak));
        CHECK(real.hasExternalModel());
        CHECK(real.update(0.016f, none));
        const ScreenBounds rb = real.projectedBounds();
        CHECK(rb.valid && rb.maxX > rb.minX && rb.maxY > rb.minY);
        const char* ag = SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/agent_sas.obj";
        CharacterPreview realAgent;
        realAgent.resize(120, 160);
        realAgent.setMeshTint(1.f, 1.f, 1.f);
        CHECK(realAgent.loadObj(ag));
        CHECK(realAgent.update(0.016f, none));
        CHECK(realAgent.projectedBounds().valid);
    }

    // Real per-skin CS2 finish colors (SKNC packs) replace the placeholder tint:
    // different paint kits produce visibly different vertex colors.
    {
        const char* ak = SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_ak47.obj";
        const char* akPack = SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_ak47.skn";
        CharacterPreview sp;
        sp.resize(180, 120);
        sp.setMeshTint(1.f, 1.f, 1.f);
        CHECK(!sp.loadSkinPack(akPack)); // no model loaded yet
        CHECK(sp.loadObj(ak));
        CHECK(sp.loadSkinPack(akPack));
        CHECK(sp.update(0.016f, none));
        auto checksum = [](const CharacterPreview& p) {
            std::uint64_t h = 1469598103934665603ull;
            const std::uint8_t* px = p.pixels();
            const std::size_t n = p.pixelBytes();
            for (std::size_t i = 0; i < n; ++i) { h ^= px[i]; h *= 1099511628211ull; }
            return h;
        };
        const std::uint64_t baseHash = checksum(sp);
        CHECK(sp.setSkinPaintKit(282)); // AK-47 | Redline
        CHECK(sp.update(0.016f, none));
        const std::uint64_t redlineHash = checksum(sp);
        CHECK(redlineHash != baseHash);
        CHECK(!sp.setSkinPaintKit(999999)); // unknown finish leaves current colors
        CHECK(sp.setSkinPaintKit(44)); // AK-47 | Case Hardened
        CHECK(sp.update(0.016f, none));
        const std::uint64_t hardenedHash = checksum(sp);
        CHECK(hardenedHash != redlineHash);
        CHECK(sp.setSkinPaintKit(0)); // default factory colors
        CHECK(sp.update(0.016f, none));
        CHECK(checksum(sp) == baseHash);
        CHECK(!sp.loadSkinPack(SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/does_not_exist.skn"));

        // The same baked-color pipeline drives knives, gloves and Zeus models.
        struct PackCase { const char* obj; const char* pack; int pk; };
        const PackCase cases[] = {
            { SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_knife.obj",
              SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_knife.skn", 901 },
            { SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_gloves_sporty.obj",
              SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_gloves_sporty.skn", 950 },
            { SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_zeus.obj",
              SILENZIO_SOURCE_DIR "/CS2/Resources/Skins/models/weapon_zeus.skn", 971 },
        };
        for (const PackCase& c : cases) {
            CharacterPreview m;
            m.resize(160, 110);
            m.setMeshTint(1.f, 1.f, 1.f);
            CHECK(m.loadObj(c.obj));
            CHECK(m.loadSkinPack(c.pack));
            CHECK(m.setSkinPaintKit(c.pk));
            CHECK(m.update(0.016f, none));
            CHECK(m.projectedBounds().valid);
        }
    }

    // ---- Stage: explicit orbit camera, mannequin poses and overlays ----
    {
        Stage st;
        CHECK(!st.hasModel());
        CHECK(st.width() == 0 && st.height() == 0);
        CHECK(st.pixels() == nullptr);
        CHECK(st.anchorCount() == 0);
        CHECK(std::fabs(st.camYaw() - 0.55f) < 1e-4f);
        CHECK(std::fabs(st.camPitch() - 0.14f) < 1e-4f);
        CHECK(std::fabs(st.camDistance() - 5.2f) < 1e-4f);
        float ctx = 0.f, cty = 0.f, ctz = 0.f;
        st.cameraTarget(ctx, cty, ctz);
        CHECK(std::fabs(ctx) < 1e-4f && std::fabs(cty - 0.9f) < 1e-4f && std::fabs(ctz) < 1e-4f);
        CHECK(!st.skeletonVisible());
        float tr = 0.f, tg = 0.f, tb = 0.f;
        st.getMeshTint(tr, tg, tb);
        CHECK(std::fabs(tr - 1.f) < 1e-4f && std::fabs(tg - 1.f) < 1e-4f && std::fabs(tb - 1.f) < 1e-4f);
        ProjectedPoint pp{};
        CHECK(!st.project(0.0f, 1.0f, 0.0f, pp)); // no size yet

        st.resize(200, 160);
        CHECK(st.width() == 200 && st.height() == 160);
        CHECK(st.pixels() == nullptr); // not rendered yet

        CHECK(st.loadMannequin(1));
        CHECK(st.hasModel());
        CHECK(st.anchorCount() == 17);
        for (int i = 0; i < st.anchorCount(); ++i) {
            StagePoint a{};
            CHECK(st.anchor(i, a));
            CHECK(std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z));
        }
        StagePoint bad{};
        CHECK(!st.anchor(17, bad));
        CHECK(!st.anchor(-1, bad));

        // Head anchor (index 4) projects inside the stage, near the top of the
        // projected bounds, even before the first render.
        StagePoint headAnchor{};
        CHECK(st.anchor(4, headAnchor));
        ProjectedPoint head{};
        CHECK(st.project(headAnchor, head));
        CHECK(head.visible);
        CHECK(head.x > 0.0f && head.x < 200.0f && head.y > 0.0f && head.y < 160.0f);
        const ScreenBounds sb = st.bounds();
        CHECK(sb.valid && sb.maxX > sb.minX && sb.maxY > sb.minY);
        CHECK(head.x >= sb.minX && head.x <= sb.maxX && head.y >= sb.minY && head.y <= sb.maxY);
        CHECK(std::fabs(head.x - 0.5f * (sb.minX + sb.maxX)) < 25.0f);
        CHECK(head.y - sb.minY < 0.20f * (sb.maxY - sb.minY) + 20.0f);

        // A point far behind the camera and a point far outside the rectangle
        // are both reported invisible.
        const float cyaw = st.camYaw(), cpitch = st.camPitch(), cdist = st.camDistance();
        ProjectedPoint behind{};
        CHECK(!st.project(std::cos(cpitch) * std::sin(cyaw) * cdist * 6.0f,
                          0.9f + std::sin(cpitch) * cdist * 6.0f,
                          std::cos(cpitch) * std::cos(cyaw) * cdist * 6.0f, behind));
        CHECK(!behind.visible);
        ProjectedPoint outside{};
        CHECK(!st.project(std::cos(cyaw) * 40.0f, 0.9f, -std::sin(cyaw) * 40.0f, outside));
        CHECK(!outside.visible);

        CHECK(st.render());  // first render
        CHECK(!st.render()); // idle call does not re-render
        const std::uint8_t* spx = st.pixels();
        CHECK(spx != nullptr);
        std::size_t sopaque = 0, stransparent = 0;
        const std::size_t sbytes = static_cast<std::size_t>(200 * 160 * 4);
        for (int i = 0; i < 200 * 160; ++i) {
            const std::uint8_t a = spx[i * 4 + 3];
            if (a == 255) ++sopaque;
            if (a == 0) ++stransparent;
        }
        CHECK(sopaque > 0 && stransparent > 0);

        // Pose changes mark dirty and change the rendered frame; repeating the
        // same pose and time is a no-op.
        std::vector<std::uint8_t> prev(spx, spx + sbytes);
        st.setPose(StagePose::Step, 0.25f);
        CHECK(st.render());
        CHECK(!st.render());
        CHECK(std::memcmp(prev.data(), st.pixels(), sbytes) != 0);
        st.setPose(StagePose::Step, 0.25f);
        CHECK(!st.render());
        prev.assign(st.pixels(), st.pixels() + sbytes);
        st.setPose(StagePose::Throw, 0.9f);
        CHECK(st.render());
        CHECK(std::memcmp(prev.data(), st.pixels(), sbytes) != 0);
        CHECK(!st.render());

        // Floor grid toggle changes the output.
        prev.assign(st.pixels(), st.pixels() + sbytes);
        st.setShowGrid(false);
        CHECK(st.render());
        CHECK(!st.render());
        CHECK(std::memcmp(prev.data(), st.pixels(), sbytes) != 0);
        st.setShowGrid(true);
        CHECK(st.render());

        // Mesh tint invalidates and affects the output; skeleton overlay too.
        prev.assign(st.pixels(), st.pixels() + sbytes);
        st.setMeshTint(0.2f, 0.8f, 0.3f);
        CHECK(st.render());
        CHECK(std::memcmp(prev.data(), st.pixels(), sbytes) != 0);
        st.getMeshTint(tr, tg, tb);
        CHECK(std::fabs(tr - 0.2f) < 1e-4f && std::fabs(tg - 0.8f) < 1e-4f && std::fabs(tb - 0.3f) < 1e-4f);
        prev.assign(st.pixels(), st.pixels() + sbytes);
        st.setSkeletonVisible(true);
        CHECK(st.skeletonVisible());
        CHECK(st.render());
        CHECK(std::memcmp(prev.data(), st.pixels(), sbytes) != 0);
        st.setSkeletonVisible(false);
        CHECK(st.render());

        // Orbit and zoom update camera state, clamp, and invalidate.
        const float yawBefore = st.camYaw();
        const float pitchBefore = st.camPitch();
        const float distBefore = st.camDistance();
        st.orbit(0.3f, 0.2f);
        CHECK(std::fabs(st.camYaw() - (yawBefore + 0.3f)) < 1e-4f);
        CHECK(st.camPitch() > pitchBefore);
        CHECK(st.render());
        CHECK(!st.render());
        st.zoomBy(0.5f);
        CHECK(std::fabs(st.camDistance() - distBefore * 0.5f) < 1e-4f);
        CHECK(st.render());
        st.orbit(0.0f, 10.0f);
        CHECK(std::fabs(st.camPitch() - 1.15f) < 1e-4f);
        st.zoomBy(100.0f);
        CHECK(std::fabs(st.camDistance() - 12.0f) < 1e-4f);
        st.zoomBy(0.001f);
        CHECK(std::fabs(st.camDistance() - 2.0f) < 1e-4f);
        CHECK(st.render());
        CHECK(!st.render());
    }

    // Same Stage with an external OBJ actor: normalized model, canonical rig
    // anchors exposed, Step/Throw pose as a rigid-body motion.
    {
        Stage objStage;
        objStage.resize(180, 120);
        const char* stdObj = SILENZIO_SOURCE_DIR "/CS2/Resources/cs2_standard.obj";
        CHECK(objStage.loadObj(stdObj));
        CHECK(objStage.hasModel());
        CHECK(objStage.anchorCount() == 17);
        StagePoint anchor0{};
        CHECK(objStage.anchor(0, anchor0));
        CHECK(std::isfinite(anchor0.x) && std::isfinite(anchor0.y) && std::isfinite(anchor0.z));
        StagePoint headAnchor{};
        CHECK(objStage.anchor(4, headAnchor));
        CHECK(headAnchor.y > 1.3f && headAnchor.y < 1.9f);
        CHECK(objStage.bounds().valid);
        CHECK(objStage.render());
        CHECK(!objStage.render());
        const std::uint8_t* opx = objStage.pixels();
        CHECK(opx != nullptr);
        std::size_t oopaque = 0;
        for (int i = 0; i < 180 * 120; ++i)
            if (opx[i * 4 + 3] > 128) ++oopaque;
        CHECK(oopaque > 100);
        const std::size_t obytes = static_cast<std::size_t>(180 * 120 * 4);
        std::vector<std::uint8_t> oprev(opx, opx + obytes);
        objStage.setPose(StagePose::Step, 0.25f);
        CHECK(objStage.render());
        CHECK(!objStage.render());
        CHECK(std::memcmp(oprev.data(), objStage.pixels(), obytes) != 0);
        StagePoint posedHead{};
        CHECK(objStage.anchor(4, posedHead));
        CHECK(std::fabs(posedHead.x - headAnchor.x) + std::fabs(posedHead.y - headAnchor.y) +
              std::fabs(posedHead.z - headAnchor.z) > 0.01f);
        oprev.assign(objStage.pixels(), objStage.pixels() + obytes);
        objStage.setPose(StagePose::Throw, 0.45f);
        CHECK(objStage.render());
        CHECK(std::memcmp(oprev.data(), objStage.pixels(), obytes) != 0);
        CHECK(!objStage.loadObj(SILENZIO_SOURCE_DIR "/CS2/Resources/does_not_exist.obj"));
        CHECK(objStage.hasModel());
        CHECK(!objStage.render());
    }

    std::printf(g_fail ? "preview3d_test: %d FAILED\n" : "preview3d_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
