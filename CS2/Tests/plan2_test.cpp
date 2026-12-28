// Checks pure modules for GUI-PLAN2 items 2-9.
#include <cstdio>
#include <cstring>
#include <cmath>
#include "Silenzio/Combat/CombatVisibility.h"
#include "Silenzio/Combat/HitChance.h"
#include "Silenzio/Combat/TriggerMachine.h"
#include "Silenzio/ESP/SoundEsp.h"
#include "Silenzio/ESP/EspLayout.h"
#include "Silenzio/Input/OverlayGate.h"
#include "Silenzio/Input/BindRegistry.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    // Item 3: CombatVisibility hard rule.
    CHECK(!CombatVisibility::CanTarget(true, false, true, false, false, false, false));
    CHECK(!CombatVisibility::CanTarget(true, true, false, false, false, false, false));
    CHECK(!CombatVisibility::CanTarget(false, true, true, false, false, false, false));
    CHECK(CombatVisibility::CanTarget(true, true, true, false, false, true, true));
    CHECK(!CombatVisibility::CanTarget(true, true, true, true, false, true, true));
    CHECK(!CombatVisibility::CanTarget(true, true, true, false, true, true, true));

    // Item 5/6: weapon stats, classification, hit chance.
    const auto ak = Combat::StatsForDefIndex(7);
    CHECK(ak.valid && Combat::IsAutomaticClass(ak.fireClass));
    const auto nova = Combat::StatsForDefIndex(35);
    CHECK(nova.valid && nova.fireClass == Combat::FireClass::Shotgun && nova.pellets > 1);
    CHECK(!Combat::StatsForDefIndex(9999).valid);
    {
        Combat::HitChanceInput in{}; in.angularDistDeg = 0.1f; in.hitRadiusDeg = 1.0f; in.spreadDeg = 0.5f; in.pellets = 1;
        float ch = Combat::HitChance(in);
        CHECK(Combat::GuaranteedHit(ch));
        in.angularDistDeg = 1.8f;
        CHECK(!Combat::GuaranteedHit(Combat::HitChance(in)));
        in.angularDistDeg = 4.0f;
        CHECK(Combat::HitChance(in) <= 0.0001f);
    }
    // Trigger machine: explicit delayBefore state machine.
    {
        TriggerMachine::Machine m;
        TriggerMachine::MachineCfg cfg{};
        cfg.delayBeforeMs = 30.f; cfg.delayAfterMs = 50.f; cfg.automatic = false;
        bool down = false; int downs = 0, ups = 0;
        auto cb = [&](bool d) { down = d; if (d) ++downs; else ++ups; };
        m.Tick(0.001f, true, 77, true, cfg, cb); CHECK(!down);
        m.Tick(0.016f, true, 77, true, cfg, cb); CHECK(!down);
        m.Tick(0.013f, true, 77, true, cfg, cb); // ~29 ms since acquire
        CHECK(!down);
        m.Tick(0.002f, true, 77, true, cfg, cb); // >= 30 ms
        CHECK(down && downs == 1);
        m.Tick(0.030f, false, 0, true, cfg, cb); // target lost -> immediate release
        CHECK(!down && ups == 1);
        // delayBefore=0 fires on first valid frame.
        TriggerMachine::Machine z;
        TriggerMachine::MachineCfg zc{}; zc.delayBeforeMs = 0.f; zc.automatic = false;
        bool zd = false; z.Tick(0.001f, true, 5, true, zc, [&](bool d){ zd = d; });
        CHECK(zd);
        // Automatic spray hold > 42 ms then release.
        TriggerMachine::Machine a;
        TriggerMachine::MachineCfg ac{}; ac.delayBeforeMs = 0.f; ac.delayAfterMs = 50.f; ac.automatic = true; ac.sprayHoldMs = 120.f;
        bool ad = false; int aups = 0;
        auto acb = [&](bool d) { ad = d; if (!d) ++aups; };
        a.Tick(0.001f, true, 9, true, ac, acb); CHECK(ad);
        a.Tick(0.080f, true, 9, true, ac, acb); CHECK(ad); // still held past 42 ms
        a.Tick(0.050f, true, 9, true, ac, acb); CHECK(!ad && aups == 1); // released at hold
    }

    // Item 4: Sound ESP animation starts invisible, rises and dies.
    {
        SoundEsp::Anim a0 = SoundEsp::Evaluate(0.f, 0.85f, 0.12f, 0.35f, 1.25f);
        CHECK(a0.alive && a0.alpha == 0.f && a0.scale == 0.f);
        SoundEsp::Anim amid = SoundEsp::Evaluate(0.12f, 0.85f, 0.12f, 0.35f, 1.25f);
        CHECK(amid.alive && amid.alpha > 0.5f && amid.scale > 0.35f);
        SoundEsp::Anim dead = SoundEsp::Evaluate(0.85f, 0.85f, 0.12f, 0.35f, 1.25f);
        CHECK(!dead.alive && dead.alpha == 0.f);
    }

    // Item 8: OverlayGate.
    {
        OverlayGate::Input in{};
        in.cs2Foreground = true; in.cs2Visible = true; in.cs2ClientMatchesOverlay = true;
        auto r = OverlayGate::Resolve(in);
        CHECK(r.gameActive && !r.hideOverlay && r.cs2Foreground);
        in.cs2Foreground = false; in.overlayForeground = true; in.menuOpen = true; in.menuInitiatedFromCs2 = true;
        r = OverlayGate::Resolve(in);
        CHECK(r.menuOverCs2 && r.gameActive);
        in.cs2Minimized = true;
        r = OverlayGate::Resolve(in);
        CHECK(!r.gameActive && r.hideOverlay);
        in.cs2Minimized = false; in.cs2Foreground = false; in.overlayForeground = false; in.menuOpen = false;
        r = OverlayGate::Resolve(in);
        CHECK(r.hideOverlay && !r.gameActive);
    }

    // Item 9: health placement four sides + plaque clamp.
    {
        for (int p = 0; p < 4; ++p) {
            EspRect r = HealthBarRect(p, 100.f, 50.f, 40.f, 80.f, EspElementOffset{});
            CHECK(r.w > 0.f && r.h > 0.f);
            const bool vertical = (p == EspHealthLeft || p == EspHealthRight);
            if (vertical) CHECK(r.h > r.w); else CHECK(r.w > r.h);
            EspRect q = HealthPlaqueRect(p, 100.f, 50.f, 40.f, 80.f, 24.f, 12.f, EspElementOffset{});
            CHECK(q.w >= 24.f && q.h >= 12.f);
        }
        CHECK(SanitizeHealthPlacement(99) == EspHealthLeft);
        CHECK(SanitizeHealthStyle(-5) == EspHealthBar);
    }

    // Item 7: HUD bind rows are active-only (Hold = key held, Toggle = switched on),
    // enabled + assigned key; removed only-visible binds are gone.
    {
        OverlayConfig c;
        c.hudLayout = DefaultHudLayout();
        c.bhop = true; c.bindBhop = { 'B', BindMode::Toggle };
        c.radarHack = true; // no bind -> hidden
        c.noFlash = false; c.bindNoFlash = { 'N', BindMode::Hold }; // disabled -> hidden
        const Binds::Descriptor* bhopD = nullptr;
        for (int i = 0; i < Binds::kRegistryCount; ++i)
            if (std::strcmp(Binds::kRegistry[i].id, "bhop") == 0) bhopD = &Binds::kRegistry[i];
        CHECK(bhopD != nullptr);
        g_keyBindStates[static_cast<int>(BindSlot::Bhop)].toggleOn = false;
        if (bhopD) CHECK(!Binds::HudBindVisible(c, *bhopD, false));
        g_keyBindStates[static_cast<int>(BindSlot::Bhop)].toggleOn = true;
        if (bhopD) CHECK(Binds::HudBindVisible(c, *bhopD, false));

        auto rows = Binds::BuildHudBindRows(c, false);
        bool hasBhop = false, hasRadar = false, hasNoFlash = false;
        for (const auto& r : rows) {
            if (r.name == "Bunny hop") hasBhop = true;
            if (r.name == "Radar") hasRadar = true;
            if (r.name == "No flash") hasNoFlash = true;
        }
        CHECK(hasBhop && !hasRadar && !hasNoFlash);
        bool badReg = false;
        for (int i = 0; i < Binds::kRegistryCount; ++i) {
            const char* id = Binds::kRegistry[i].id;
            if (std::strcmp(id, "aim_only_visible") == 0 || std::strcmp(id, "trig_only_visible") == 0)
                badReg = true;
        }
        CHECK(!badReg);
        g_keyBindStates[static_cast<int>(BindSlot::Bhop)].toggleOn = false;
        c.bhop = false;
        auto empty = Binds::BuildHudBindRows(c, false);
        CHECK(empty.empty());
    }

    std::printf(g_fail ? "plan2_test: %d FAILED\n" : "plan2_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
