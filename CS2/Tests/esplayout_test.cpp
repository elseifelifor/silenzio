// Checks for ESP/EspLayout.h: shared ESP element offsets, snapping, clamping,
// resets and the separate weapon layout. Pure header-only, no ImGui / Windows.
#include <cmath>
#include <cstdio>

#include "Silenzio/ESP/EspLayout.h"

using namespace Silenzio;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

int main() {
    // Default layout is all zero = original positions.
    {
        EspLayout l;
        CHECK(l.empty());
        for (int e = 0; e < EspElemCount; ++e) {
            const EspElementOffset& o = l[e];
            CHECK(EspOffsetIsZero(o));
            CHECK(EspOffsetX(o, 120.f) == 0.f && EspOffsetY(o, 240.f) == 0.f);
        }
        WeaponEspLayout w;
        CHECK(w.empty());
        CHECK(EspOffsetIsZero(w.box) && EspOffsetIsZero(w.name) && EspOffsetIsZero(w.distance));
    }

    // Normalized offsets scale with the box; pixel offsets add on top.
    {
        EspElementOffset o;
        o.nx = 0.5f; o.ny = -0.25f; o.px = 3.f; o.py = -4.f;
        CHECK(Near(EspOffsetX(o, 200.f), 103.f));
        CHECK(Near(EspOffsetY(o, 400.f), -104.f));
    }

    // Dragging changes offsets; moving close to the box anchor snaps to zero.
    {
        EspLayout l;
        EspElementOffset& name = l[EspElemName];
        NudgeEspOffset(name, 20.f, 40.f, 100.f, 200.f);
        CHECK(Near(name.nx, 0.2f) && Near(name.ny, 0.2f));
        CHECK(Near(name.px, 0.f) && Near(name.py, 0.f));
        CHECK(Near(EspOffsetX(name, 100.f), 20.f));
        CHECK(Near(EspOffsetY(name, 200.f), 40.f));

        // A small drag that leaves the element within 6 px of its anchor snaps back.
        EspElementOffset near;
        near.nx = 0.04f; // 4 px at boxW 100
        near.ny = 0.02f; // 4 px at boxH 200
        NudgeEspOffset(near, 0.f, 0.f, 100.f, 200.f);
        CHECK(EspOffsetIsZero(near));

        // Outside the snap radius it stays.
        EspElementOffset kept;
        kept.nx = 0.08f; // 8 px
        NudgeEspOffset(kept, 0.f, 0.f, 100.f, 200.f);
        CHECK(Near(kept.nx, 0.08f) && !EspOffsetIsZero(kept));

        // Pixel-only offset within the snap radius snaps too.
        EspElementOffset pix;
        pix.px = 5.f;
        NudgeEspOffset(pix, 0.f, 0.f, 100.f, 200.f);
        CHECK(EspOffsetIsZero(pix));
    }

    // Clamp protects against runaway layouts and non-finite config values.
    {
        EspElementOffset o;
        o.nx = 99.f; o.ny = -99.f; o.px = 9999.f; o.py = -9999.f;
        ClampEspOffset(o);
        CHECK(Near(o.nx, kEspMaxNormOffset) && Near(o.ny, -kEspMaxNormOffset));
        CHECK(Near(o.px, kEspMaxPixelOffset) && Near(o.py, -kEspMaxPixelOffset));
        CHECK(EspOffsetFinite(o));

        EspElementOffset bad;
        bad.nx = NAN; bad.px = INFINITY;
        CHECK(!EspOffsetFinite(bad));
        ClampEspOffset(bad);
        CHECK(EspOffsetIsZero(bad));

        EspElementOffset frozen;
        frozen.nx = 0.1f;
        NudgeEspOffset(frozen, NAN, 0.f, 100.f, 200.f);
        CHECK(Near(frozen.nx, 0.1f)); // NaN drag ignored

        EspLayout l;
        l[EspElemDistance].nx = 5.f;
        l[EspElemHealth].px = -5000.f;
        ClampEspLayout(l);
        CHECK(Near(l[EspElemDistance].nx, kEspMaxNormOffset));
        CHECK(Near(l[EspElemHealth].px, -kEspMaxPixelOffset));
    }

    // Preview bounds clamp: an element cannot be dragged outside the preview rect.
    {
        // Base anchor at x=50 in a [0,100] preview; boxW=100.
        EspElementOffset o;
        o.nx = 1.5f; o.px = 0.f; // offset +150 -> pos 200
        ClampEspOffsetToRect(o, 50.f, 50.f, 100.f, 200.f, 0.f, 0.f, 100.f, 100.f);
        CHECK(Near(50.f + EspOffsetX(o, 100.f), 100.f, 1e-3f));

        // Same with the pixel offset capped: normalized part absorbs the rest.
        EspElementOffset p;
        p.nx = 1.5f; p.px = kEspMaxPixelOffset; // pos 520
        ClampEspOffsetToRect(p, 50.f, 50.f, 100.f, 200.f, 0.f, 0.f, 100.f, 100.f);
        CHECK(Near(50.f + EspOffsetX(p, 100.f), 100.f, 1e-3f));
        CHECK(p.px >= -kEspMaxPixelOffset && p.px <= kEspMaxPixelOffset);

        // Left/top bound as well.
        EspElementOffset l;
        l.nx = -1.5f; l.ny = -1.5f;
        ClampEspOffsetToRect(l, 50.f, 50.f, 100.f, 100.f, 0.f, 0.f, 100.f, 100.f);
        CHECK(50.f + EspOffsetX(l, 100.f) >= -1e-3f);
        CHECK(50.f + EspOffsetY(l, 100.f) >= -1e-3f);

        // An element outside the preview is pulled back in on both axes.
        EspElementOffset r;
        r.nx = 1.0f; r.ny = 1.0f;
        ClampEspOffsetToRect(r, 100.f, 100.f, 100.f, 100.f, 0.f, 0.f, 100.f, 100.f);
        CHECK(100.f + EspOffsetX(r, 100.f) <= 100.f + 1e-3f);
        CHECK(100.f + EspOffsetY(r, 100.f) <= 100.f + 1e-3f);
    }

    // Separate weapon layout has its own reset/clamp storage.
    {
        WeaponEspLayout w;
        NudgeEspOffset(w.box, 12.f, -8.f, 200.f, 100.f);
        NudgeEspOffset(w.name, 0.f, 20.f, 200.f, 100.f);
        NudgeEspOffset(w.distance, 30.f, 0.f, 200.f, 100.f);
        CHECK(!w.empty());
        CHECK(Near(w[0].nx, 0.06f) && Near(w[0].ny, -0.08f));
        CHECK(Near(w[1].ny, 0.2f));
        CHECK(Near(w[2].nx, 0.15f));
        w.box.nx = 99.f;
        ClampWeaponEspLayout(w);
        CHECK(Near(w.box.nx, kEspMaxNormOffset));
        ResetWeaponEspLayout(w);
        CHECK(w.empty());
    }

    // Reset clears every player element; out-of-range indexing is safe.
    {
        EspLayout l;
        for (int e = 0; e < EspElemCount; ++e) l[e].nx = 0.25f * (e + 1);
        CHECK(!l.empty());
        ResetEspLayout(l);
        CHECK(l.empty());
        CHECK(EspOffsetIsZero(l[-1]));
        CHECK(EspOffsetIsZero(l[EspElemCount + 5]));

        for (int e = 0; e < EspElemCount; ++e)
            CHECK(kEspElementNames[e] && kEspElementNames[e][0]);
    }

    // LockEspEnemyBox zeroes only the enemy box offset; every other player
    // element and the separate weapon layout survive untouched.
    {
        EspLayout l;
        for (int e = 0; e < EspElemCount; ++e) {
            l[e].nx = 0.1f * (e + 1);
            l[e].px = 4.f * (e + 1);
        }
        WeaponEspLayout w;
        w.box.nx = 0.2f;
        w.name.nx = 0.3f;
        LockEspEnemyBox(l);
        CHECK(EspOffsetIsZero(l[EspElemBox]));
        for (int e = 0; e < EspElemCount; ++e) {
            if (e == EspElemBox) continue;
            CHECK(!EspOffsetIsZero(l[e]));
            CHECK(Near(l[e].nx, 0.1f * (e + 1)));
            CHECK(Near(l[e].px, 4.f * (e + 1)));
        }
        CHECK(Near(w.box.nx, 0.2f) && Near(w.name.nx, 0.3f));

        // Applying the lock again after clamping still keeps the box pinned.
        l[EspElemBox].nx = 0.5f;
        ClampEspLayout(l);
        LockEspEnemyBox(l);
        CHECK(EspOffsetIsZero(l[EspElemBox]));
    }

    std::printf(g_fail ? "esplayout_test: %d FAILED\n" : "esplayout_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
