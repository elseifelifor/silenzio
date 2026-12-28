// Checks Skins/SkinChanger: no process writes without verified offsets, no
// apply when skinsEnabled is off, selection changes on weapon switch, and
// cleanup transitions on disable/death/round change.
#include <cstdio>

#include "Silenzio/Skins/SkinCatalog.h"
#include "Silenzio/Skins/SkinChanger.h"

using namespace Silenzio::Skins;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

struct Sink {
    int calls = 0;
    int lastPaintKit = 0;
};

static bool CountWrite(void* ctx, int paintKit) {
    Sink* s = static_cast<Sink*>(ctx);
    if (!s) return false;
    ++s->calls;
    s->lastPaintKit = paintKit;
    return true;
}

int main() {
    // No unverified offsets in production.
    CHECK(!kPaintKitOffsetsVerified);

    const Catalog& cat = Shared();
    CHECK(cat.Loaded());
    if (!cat.Loaded()) return 1;
    const WeaponInfo* glock = cat.WeaponByKey("glock");
    const WeaponInfo* fiveseven = cat.WeaponByKey("fiveseven");
    const WeaponInfo* ak47 = cat.WeaponByKey("ak47");
    const WeaponInfo* awp = cat.WeaponByKey("awp");
    CHECK(glock && fiveseven && ak47 && awp);
    if (!(glock && fiveseven && ak47 && awp)) return 1;

    const int glockPk = glock->skins[0].paintKit;
    const int akPk = ak47->skins[0].paintKit;
    const int awpPk = awp->skins[0].paintKit;

    // CommitDecision hard gate: no verified offsets => handler never called.
    {
        Sink sink;
        MatchInput in{};
        in.skinsEnabled = true;
        in.cs2Active = true;
        in.connected = true;
        in.localPawn = 0x1000;
        in.team = kTeamT;
        in.health = 100;
        in.defindex = glock->defindex;
        in.round = 1;
        in.selectedPaintKit = glockPk;
        in.teamAllowed = true;
        Decision d{};
        d.action = Action::Apply;
        d.paintKit = glockPk;
        CHECK(!CommitDecision(d, in, false, &sink, &CountWrite));
        CHECK(sink.calls == 0);

        // Verification true allows the handler to run (future path).
        CHECK(CommitDecision(d, in, true, &sink, &CountWrite));
        CHECK(sink.calls == 1 && sink.lastPaintKit == glockPk);
    }

    // Production Runtime never writes with unverified offsets, even when enabled.
    {
        Runtime rt;
        Sink sink;
        for (int i = 0; i < 5; ++i) {
            rt.Update(true, true, true, 0x1000, kTeamT, 100, glock->defindex, 1,
                      glockPk, &sink, &CountWrite);
        }
        CHECK(sink.calls == 0);
        CHECK(!rt.Status().offsetsVerified);
        CHECK(!rt.Status().canApply);
        CHECK(rt.Status().enabled);
        CHECK(rt.Status().active);
        CHECK(rt.Status().resolvedPaintKit == glockPk);
        CHECK(rt.GetTracker().ActionsRequested() >= 1);
    }

    // skinsEnabled off => no apply, even with verified offsets.
    {
        Tracker tr;
        Sink sink;
        MatchInput in{};
        in.skinsEnabled = false;
        in.cs2Active = true;
        in.connected = true;
        in.localPawn = 0x1000;
        in.team = kTeamT;
        in.health = 100;
        in.defindex = glock->defindex;
        in.round = 1;
        in.selectedPaintKit = glockPk;
        in.teamAllowed = true;
        Decision d = tr.Update(in);
        CHECK(d.action == Action::None);
        CHECK(!CommitDecision(d, in, true, &sink, &CountWrite));
        CHECK(sink.calls == 0);
        CHECK(!tr.HasTracked());

        Runtime rt;
        rt.Update(false, true, true, 0x1000, kTeamT, 100, glock->defindex, 1,
                  glockPk, &sink, &CountWrite);
        CHECK(sink.calls == 0);
    }

    // Tracker: apply once, no per-frame actions, switch on weapon change.
    {
        Tracker tr;
        MatchInput in{};
        in.skinsEnabled = true;
        in.cs2Active = true;
        in.connected = true;
        in.localPawn = 0x1000;
        in.team = kTeamT;
        in.health = 100;
        in.round = 1;
        in.defindex = glock->defindex;
        in.selectedPaintKit = glockPk;
        in.teamAllowed = true;

        Decision d1 = tr.Update(in);
        CHECK(d1.action == Action::Apply && d1.paintKit == glockPk && d1.changed);
        Decision d2 = tr.Update(in);
        CHECK(d2.action == Action::None && !d2.changed);

        // Weapon switch -> restore old and apply new weapon's selection.
        in.defindex = ak47->defindex;
        in.selectedPaintKit = akPk;
        Decision d3 = tr.Update(in);
        CHECK(d3.action == Action::Apply && d3.paintKit == akPk);
        CHECK(d3.restoreOld);
        CHECK(tr.Update(in).action == Action::None);

        // Selection change on the same weapon -> apply new paint kit.
        in.selectedPaintKit = awpPk;
        Decision d4 = tr.Update(in);
        CHECK(d4.action == Action::Apply && d4.paintKit == awpPk && !d4.restoreOld);
        CHECK(tr.Update(in).action == Action::None);

        // Clearing the selection restores default.
        in.selectedPaintKit = 0;
        Decision d5 = tr.Update(in);
        CHECK(d5.action == Action::Restore && d5.paintKit == 0);
        CHECK(tr.Update(in).action == Action::None);
    }

    // Death / disable / disconnect / round change cleanup transitions.
    {
        Tracker tr;
        MatchInput in{};
        in.skinsEnabled = true;
        in.cs2Active = true;
        in.connected = true;
        in.localPawn = 0x2000;
        in.team = kTeamT;
        in.health = 100;
        in.defindex = glock->defindex;
        in.round = 2;
        in.selectedPaintKit = glockPk;
        in.teamAllowed = true;
        CHECK(tr.Update(in).action == Action::Apply);
        CHECK(tr.Update(in).action == Action::None);

        // Death restores.
        in.health = 0;
        Decision dead = tr.Update(in);
        CHECK(dead.action == Action::Restore && dead.paintKit == 0);
        CHECK(!tr.HasTracked());

        // Respawn applies again.
        in.health = 100;
        in.round = 3;
        CHECK(tr.Update(in).action == Action::Apply);
        CHECK(tr.Update(in).action == Action::None);

        // Round change restores old and reapplies.
        in.round = 4;
        Decision roundD = tr.Update(in);
        CHECK(roundD.action == Action::Apply && roundD.restoreOld);
        CHECK(tr.Update(in).action == Action::None);

        // Disable restores.
        in.skinsEnabled = false;
        Decision offD = tr.Update(in);
        CHECK(offD.action == Action::Restore && offD.paintKit == 0);
        CHECK(!tr.HasTracked());
        // No per-frame restore spam while disabled.
        CHECK(tr.Update(in).action == Action::None);

        // Disconnect restores similarly.
        in.skinsEnabled = true;
        CHECK(tr.Update(in).action == Action::Apply);
        in.connected = false;
        Decision disc = tr.Update(in);
        CHECK(disc.action == Action::Restore && disc.paintKit == 0);
    }

    // Team compatibility: T-only skin is not applied while on CT, applied on T.
    {
        Runtime rt;
        Sink sink;
        rt.Update(true, true, true, 0x3000, kTeamCT, 100, glock->defindex, 1,
                  glockPk, &sink, &CountWrite);
        CHECK(!rt.Status().teamCompatible);
        CHECK(rt.Status().resolvedPaintKit == 0);
        CHECK(rt.Status().lastDecision.action == Action::None);
        rt.Update(true, true, true, 0x3000, kTeamT, 100, glock->defindex, 1,
                  glockPk, &sink, &CountWrite);
        CHECK(rt.Status().teamCompatible);
        CHECK(rt.Status().resolvedPaintKit == glockPk);
        CHECK(rt.Status().lastDecision.action == Action::Apply);
        CHECK(sink.calls == 0); // still unverified offsets
    }

    // Runtime selection follows active weapon changes.
    {
        Runtime rt;
        Sink sink;
        rt.Update(true, true, true, 0x4000, kTeamT, 100, glock->defindex, 1,
                  glockPk, &sink, &CountWrite);
        CHECK(rt.Status().lastDecision.action == Action::Apply);
        CHECK(rt.Status().resolvedPaintKit == glockPk);
        rt.Update(true, true, true, 0x4000, kTeamT, 100, ak47->defindex, 1,
                  akPk, &sink, &CountWrite);
        CHECK(rt.Status().lastDecision.action == Action::Apply);
        CHECK(rt.Status().lastDecision.restoreOld);
        CHECK(rt.Status().resolvedPaintKit == akPk);
        const int before = rt.GetTracker().ActionsRequested();
        rt.Update(true, true, true, 0x4000, kTeamT, 100, ak47->defindex, 1,
                  akPk, &sink, &CountWrite);
        CHECK(rt.GetTracker().ActionsRequested() == before);
        CHECK(sink.calls == 0);
    }

    std::printf(g_fail ? "skins_runtime_test: %d FAILED\n" : "skins_runtime_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
