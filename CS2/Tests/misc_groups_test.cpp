// Checks Gui/MiscGroups.h + BindRegistry HUD rows for the three Misc groups (section 11).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Silenzio/Gui/MiscGroups.h"
#include "Silenzio/Gui/SearchIndex.h"
#include "Silenzio/Input/BindRegistry.h"
#include "Silenzio/Combat/MeleeBot.h"
#include "Silenzio/Combat/Matchmaking.h"
#include "Silenzio/Misc/MatchmakingRuntime.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    CHECK(kMiscGroupCount == 3);
    CHECK(std::strcmp(MiscGroupKey(MiscGroup::Movement), "movement") == 0);
    CHECK(std::strcmp(MiscGroupNameRU(MiscGroup::Grenades), "Гранаты") == 0);
    CHECK(std::strcmp(MiscGroupNameEN(MiscGroup::Other), "Other") == 0);
    CHECK(std::string(MiscGroupPathRU(MiscGroup::Movement)).find("Движение") != std::string::npos);
    CHECK(std::string(MiscGroupPathEN(MiscGroup::Grenades)).find("Grenades") != std::string::npos);

    CHECK(MiscGroupOf("misc_bhop") == MiscGroup::Movement);
    CHECK(MiscGroupOf("misc_strafe") == MiscGroup::Movement);
    CHECK(MiscGroupOf("misc_autostop") == MiscGroup::Movement);
    CHECK(MiscGroupOf("misc_grenade") == MiscGroup::Grenades);
    CHECK(MiscGroupOf("world_grenade_traj") == MiscGroup::Grenades);
    CHECK(MiscGroupOf("misc_noflash") == MiscGroup::Other);
    CHECK(MiscGroupOf("misc_radar") == MiscGroup::Other);
    CHECK(MiscGroupOf("misc_obs") == MiscGroup::Other);
    CHECK(MiscGroupOf(nullptr) == MiscGroup::Other);

    CHECK(SanitizeMiscSubTab(-5) == 0);
    CHECK(SanitizeMiscSubTab(0) == 0);
    CHECK(SanitizeMiscSubTab(1) == 1);
    CHECK(SanitizeMiscSubTab(2) == 2);
    CHECK(SanitizeMiscSubTab(3) == 0);
    CHECK(SanitizeMiscSubTab(999) == 0);

    // Every Misc search entry maps to the same group MiscGroupOf reports.
    for (int i = 0; i < Search::kEntryCount; ++i) {
        const Search::Entry& e = Search::kEntries[i];
        if (e.tab != 3) continue;
        CHECK(e.subTab == static_cast<int>(MiscGroupOf(e.id)));
        CHECK(e.subTab >= 0 && e.subTab < kMiscGroupCount);
        CHECK(std::string(e.pathEN).find("Misc") != std::string::npos);
    }

    // Misc -> General functions: knife bot, zeus bot, auto accept, cancel.
    CHECK(Search::EntryById("misc_knife") && Search::EntryById("misc_knife")->tab == 3 &&
          Search::EntryById("misc_knife")->subTab == 2);
    CHECK(Search::EntryById("misc_zeus") && Search::EntryById("misc_zeus")->tab == 3 &&
          Search::EntryById("misc_zeus")->subTab == 2);
    CHECK(Search::EntryById("misc_autoaccept") && Search::EntryById("misc_autoaccept")->tab == 3);
    CHECK(Search::EntryById("misc_cancel") && Search::EntryById("misc_cancel")->tab == 3);
    {
        using namespace Silenzio::Melee;
        CHECK(IsKnifeDef(500) && IsKnifeDef(526) && !IsKnifeDef(499) && !IsKnifeDef(527));
        CHECK(IsZeusDef(31) && !IsZeusDef(30));
        // Knife: stab only when lethal, otherwise slash; visible/range/FOV gated.
        CHECK(ChooseKnifeAction(true, true, 30.f, 5.f, 100.f) == Action::Slash);
        CHECK(ChooseKnifeAction(true, true, 30.f, 5.f, 65.f) == Action::Stab);
        CHECK(ChooseKnifeAction(true, true, 30.f, 5.f, 10.f) == Action::Stab);
        CHECK(ChooseKnifeAction(true, false, 30.f, 5.f, 100.f) == Action::None);
        CHECK(ChooseKnifeAction(false, true, 30.f, 5.f, 100.f) == Action::None);
        CHECK(ChooseKnifeAction(true, true, 200.f, 5.f, 100.f) == Action::None);
        CHECK(ChooseKnifeAction(true, true, 30.f, 90.f, 100.f) == Action::None);
        CHECK(ChooseKnifeAction(true, true, 30.f, 5.f, 0.f) == Action::None);
        // Zeus: range and field of view required.
        CHECK(ChooseZeusAction(true, true, 100.f, 10.f, 80.f) == Action::Zeus);
        CHECK(ChooseZeusAction(true, true, 100.f, 40.f, 80.f) == Action::None);
        CHECK(ChooseZeusAction(true, false, 100.f, 10.f, 80.f) == Action::None);
        CHECK(ChooseZeusAction(true, true, 300.f, 10.f, 80.f) == Action::None);

        // Press/release pulses with per-action cooldown.
        Controller c;
        auto down = c.Step(0.0, Action::Stab);
        CHECK(down.rmbDown && !down.lmbDown);
        CHECK(!c.Step(0.03, Action::Stab).Any());
        auto up = c.Step(0.09, Action::Stab);
        CHECK(up.rmbUp && !c.Active());
        CHECK(!c.Step(0.20, Action::Stab).Any()); // still in stab cooldown
        auto down2 = c.Step(0.70, Action::Slash);
        CHECK(down2.lmbDown);
        auto up2 = c.Step(0.76, Action::None);
        CHECK(up2.lmbUp);
        auto forced = c.ForceRelease();
        CHECK(!forced.Any() && !c.Active());

        // Matchmaking auto-accept / cancel gates and cooldown.
        using namespace Silenzio::Matchmaking;
        CHECK(ShouldAutoAccept(true, true, true));
        CHECK(!ShouldAutoAccept(true, true, false));
        CHECK(!ShouldAutoAccept(true, false, true));
        CHECK(!ShouldAutoAccept(false, true, true));
        CHECK(ShouldCancelMatch(true, true, true, false));
        CHECK(!ShouldCancelMatch(true, true, false, false));
        CHECK(!ShouldCancelMatch(true, true, true, true)); // match already started
        Matchmaking::Controller mc;
        CHECK(mc.PollAccept(10.0, true, true, true));
        CHECK(!mc.PollAccept(10.2, true, true, true)); // cooldown
        CHECK(mc.PollAccept(11.1, true, true, true));
        CHECK(mc.PollCancel(20.0, true, true, true, false));
        CHECK(!mc.PollCancel(20.3, true, true, true, false));

        // MatchmakingRuntime pixel classifiers and cluster centroid.
        using namespace Silenzio::MatchmakingRuntime;
        CHECK(IsAcceptGreen(54, 183, 82));   // accept fill
        CHECK(IsAcceptGreen(19, 60, 8));     // accept border
        CHECK(!IsAcceptGreen(38, 38, 39));   // lobby grey
        CHECK(!IsAcceptGreen(9, 89, 0));     // friends-panel green
        CHECK(IsCancelRed(164, 45, 38));     // cancel button
        CHECK(IsCancelRed(130, 40, 35));
        CHECK(!IsCancelRed(54, 183, 82));    // accept green is not red
        CHECK(!IsCancelRed(92, 45, 35));     // desaturated brown
        {
            // 100x100 buffer, green blob around (50,50), red blob bottom-right.
            std::vector<unsigned char> px(100 * 100 * 4, 0);
            auto put = [&](int x, int y, unsigned char r, unsigned char g, unsigned char b) {
                unsigned char* p = &px[(y * 100 + x) * 4];
                p[0] = b; p[1] = g; p[2] = r; p[3] = 255;
            };
            for (int y = 45; y < 56; ++y) for (int x = 45; x < 56; ++x) put(x, y, 54, 183, 82);
            for (int y = 90; y < 96; ++y) for (int x = 80; x < 90; ++x) put(x, y, 170, 45, 38);
            POINT c{};
            CHECK(FindCluster(px.data(), 100, 100, 400, kAcceptBand, 10, &IsAcceptGreen, c));
            CHECK(c.x >= 45 && c.x <= 55 && c.y >= 45 && c.y <= 55);
            CHECK(FindCluster(px.data(), 100, 100, 400, kCancelBand, 5, &IsCancelRed, c));
            CHECK(c.x >= 80 && c.x <= 89 && c.y >= 90 && c.y <= 95);
            CHECK(!FindCluster(px.data(), 100, 100, 400, kAcceptBand, 10000, &IsAcceptGreen, c));
        }
    }

    // HUD bind rows: only active binds are shown. Hold = key down only,
    // Toggle = while switched on; disabled/unbound/menu are absent.
    {
        OverlayConfig c;
        c.bhop = true;
        c.bindBhop = { 'B', BindMode::Hold };
        c.radarHack = true;
        c.bindRadar = { 'R', BindMode::Toggle };
        c.noFlash = true;
        c.bindNoFlash = { 'F', BindMode::Hold };
        c.grenadeTrajectory = true;
        c.bindGrenadeTraj = { 'G', BindMode::Hold };
        c.autoStrafe = true; // no HUD bind row expected

        auto findDesc = [](const char* id) -> const Binds::Descriptor* {
            for (int i = 0; i < Binds::kRegistryCount; ++i)
                if (std::strcmp(Binds::kRegistry[i].id, id) == 0) return &Binds::kRegistry[i];
            return nullptr;
        };
        const Binds::Descriptor* bhop = findDesc("bhop");
        const Binds::Descriptor* radar = findDesc("radar");
        const Binds::Descriptor* noflash = findDesc("no_flash");
        CHECK(bhop && radar && noflash);
        // Hold bind: hidden when the key is up, visible only while held.
        if (bhop) {
            CHECK(!Binds::HudBindVisible(c, *bhop, false));
            CHECK(Binds::HudBindVisible(c, *bhop, true));
        }
        // Toggle bind: hidden until switched on, visible while on, hidden after off.
        if (radar) {
            g_keyBindStates[static_cast<int>(BindSlot::Radar)].toggleOn = false;
            CHECK(!Binds::HudBindVisible(c, *radar, false));
            CHECK(!Binds::HudBindVisible(c, *radar, true)); // key-down alone does not show toggle
            g_keyBindStates[static_cast<int>(BindSlot::Radar)].toggleOn = true;
            CHECK(Binds::HudBindVisible(c, *radar, false));
        }
        // With no hold keys pressed only the toggled-on Radar row is shown.
        auto rows = Binds::BuildHudBindRows(c, false);
        auto has = [&](const char* name) {
            for (const auto& r : rows) if (r.name == name) return true;
            return false;
        };
        CHECK(has("Radar"));
        CHECK(!has("Bunny hop"));
        CHECK(!has("No flash"));
        CHECK(!has("Grenades")); // hold bind, key not pressed
        CHECK(!has("Menu"));
        CHECK(!has("Auto-strafe"));
        CHECK(rows.size() == 1);

        // Toggle off + disabled feature + cleared bind removes rows.
        g_keyBindStates[static_cast<int>(BindSlot::Radar)].toggleOn = false;
        c.bhop = false;
        c.bindRadar.vk = 0;
        auto rows2 = Binds::BuildHudBindRows(c, true);
        CHECK(rows2.empty());
        CHECK(!Binds::HudBindVisible(c, *radar, true)); // unbound toggle never shown
    }

    std::printf(g_fail ? "misc_groups_test: %d FAILED\n" : "misc_groups_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
