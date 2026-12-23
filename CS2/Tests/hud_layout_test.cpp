// Checks for Gui/HudLayout.h: normalized positions, clamping and round-trips.
#include <cmath>
#include <cstdio>
#include "Silenzio/Gui/HudLayout.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    HudLayout def = DefaultHudLayout();
    CHECK(def[HudElemWatermark].nx >= 0.f && def[HudElemWatermark].nx <= 1.f);
    CHECK(def[HudElemBinds].ny > def[HudElemWatermark].ny);
    CHECK(def[HudElemBombTimer].nx > 0.3f && def[HudElemBombTimer].nx < 0.6f);
    CHECK(def[HudElemSpectators].nx > 0.9f);
    for (int i = 0; i < HudElemCount; ++i) {
        CHECK(std::isfinite(def[i].nx) && std::isfinite(def[i].ny));
        CHECK(kHudElementNames[i] && kHudElementNames[i][0]);
    }

    // Clamp to 0..1 and sanitize NaN/Inf.
    HudLayout l = def;
    l[HudElemWatermark] = { -2.f, 5.f };
    l[HudElemBinds] = { NAN, INFINITY };
    ClampHudLayout(l);
    CHECK(l[HudElemWatermark].nx == 0.f && l[HudElemWatermark].ny == 1.f);
    CHECK(l[HudElemBinds].nx == 0.f && l[HudElemBinds].ny == 0.f);

    // Pixel conversion clamps the card fully inside the screen.
    float x = 0.f, y = 0.f;
    HudPixelPos({ 1.f, 1.f }, 200.f, 80.f, 1920, 1080, x, y);
    CHECK(x == 1720.f && y == 1000.f);
    HudPixelPos({ -1.f, -1.f }, 200.f, 80.f, 1920, 1080, x, y);
    CHECK(x == 0.f && y == 0.f);
    HudPixelPos({ 0.5f, 0.25f }, 100.f, 50.f, 1000, 800, x, y);
    CHECK(x == 500.f && y == 200.f);
    HudPixelPos({ 0.5f, 0.5f }, 0.f, 0.f, 0, 0, x, y);
    CHECK(x == 0.f && y == 0.f);

    // Drag round-trip: pixel -> normalized -> pixel.
    HudElementPos p{};
    SetHudPosFromPixels(p, 300.f, 200.f, 100.f, 50.f, 1000, 800);
    CHECK(std::fabs(p.nx - 0.3f) < 1e-5f && std::fabs(p.ny - 0.25f) < 1e-5f);
    HudPixelPos(p, 100.f, 50.f, 1000, 800, x, y);
    CHECK(std::fabs(x - 300.f) < 1e-3f && std::fabs(y - 200.f) < 1e-3f);

    // Out-of-bounds drag is clamped.
    SetHudPosFromPixels(p, -50.f, 5000.f, 100.f, 50.f, 1000, 800);
    CHECK(p.nx == 0.f && std::fabs(p.ny - 0.9375f) < 1e-5f); // + ny=1 would put the card past the bottom edge
    HudPixelPos(p, 100.f, 50.f, 1000, 800, x, y);
    CHECK(x == 0.f && y == 750.f);

    // Reset restores defaults.
    ResetHudLayout(l);
    for (int i = 0; i < HudElemCount; ++i) {
        CHECK(std::fabs(l[i].nx - def[i].nx) < 1e-6f);
        CHECK(std::fabs(l[i].ny - def[i].ny) < 1e-6f);
    }

    std::printf(g_fail ? "hud_layout_test: %d FAILED\n" : "hud_layout_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
