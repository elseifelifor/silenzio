// Silenzio - Skins/SkinChanger.cpp : tracker + gated commit + runtime status.

#include "Silenzio/Skins/SkinChanger.h"

namespace Silenzio {
namespace Skins {

Decision Tracker::Update(const MatchInput& in) {
    const bool valid = in.skinsEnabled && in.cs2Active && in.connected &&
                       in.localPawn != 0 && in.health > 0;
    if (!valid) {
        Decision d;
        if (tracked_) {
            d.changed = true;
            if (paintKit_ != 0) {
                d.action = Action::Restore;
                d.paintKit = 0;
                ++actionsRequested_;
            }
        }
        tracked_ = false;
        pawn_ = 0;
        round_ = -1;
        defindex_ = 0;
        paintKit_ = 0;
        return d;
    }

    const int desired = in.teamAllowed ? (in.selectedPaintKit > 0 ? in.selectedPaintKit : 0) : 0;
    const bool identityChanged = !tracked_ || pawn_ != in.localPawn ||
                                 round_ != in.round || defindex_ != in.defindex;
    if (identityChanged) {
        Decision d;
        d.changed = true;
        // Switching to a different entity/weapon/round: restore the old paint
        // kit first, then apply the desired skin to the new target.
        d.restoreOld = tracked_ && paintKit_ != 0;
        d.paintKit = desired;
        d.action = (desired != 0) ? Action::Apply : Action::None;
        if (d.action != Action::None || d.restoreOld) ++actionsRequested_;
        tracked_ = true;
        pawn_ = in.localPawn;
        round_ = in.round;
        defindex_ = in.defindex;
        paintKit_ = desired;
        return d;
    }

    if (desired != paintKit_) {
        Decision d;
        d.changed = true;
        d.paintKit = desired;
        d.action = (desired != 0) ? Action::Apply : Action::Restore;
        if (d.action == Action::Restore) d.paintKit = 0;
        ++actionsRequested_;
        paintKit_ = desired;
        return d;
    }
    return Decision{};
}

void Tracker::Reset() {
    tracked_ = false;
    pawn_ = 0;
    round_ = -1;
    defindex_ = 0;
    paintKit_ = 0;
    actionsRequested_ = 0;
}

bool CommitDecision(const Decision& d, const MatchInput& in, bool verifiedOffsets,
                    void* ctx, WriteHandler handler) {
    // Hard gate: no verified offsets -> never touch the process.
    if (!verifiedOffsets) return false;
    if (!in.cs2Active || !in.connected || in.localPawn == 0) return false;
    if (!handler) return false;
    if (d.action == Action::None && !d.restoreOld) return false;

    const bool wantsApply = (d.action == Action::Apply);
    const bool wantsRestore = (d.action == Action::Restore) || d.restoreOld;
    // Apply is allowed only while skins are enabled and the player is alive.
    if (wantsApply && (!in.skinsEnabled || in.health <= 0 || d.paintKit <= 0))
        return false;
    // Restore is cleanup: on disable/death it must still be able to run once
    // if the tracker previously applied something (verified offsets required).
    if (!wantsApply && !wantsRestore) return false;

    bool wrote = false;
    if (d.restoreOld) {
        if (handler(ctx, 0)) wrote = true;
    }
    if (wantsApply) {
        if (handler(ctx, d.paintKit)) wrote = true;
    } else if (d.action == Action::Restore) {
        if (handler(ctx, 0)) wrote = true;
    }
    return wrote;
}

void Runtime::Update(bool skinsEnabled, bool cs2Active, bool connected, uintptr_t localPawn,
                     int team, int health, int defindex, int round,
                     int selectedPaintKit, void* ctx, WriteHandler handler) {
    const Catalog& cat = Shared();
    const WeaponInfo* w = cat.WeaponByDefIndex(defindex);
    int resolved = 0;
    bool compatible = true;
    if (selectedPaintKit > 0) {
        if (w && (team == kTeamCT || team == kTeamT)) {
            resolved = cat.ResolvePaintKitForTeam(w->id, selectedPaintKit, team);
            compatible = resolved != 0;
        } else {
            compatible = false;
        }
    }

    MatchInput in;
    in.skinsEnabled = skinsEnabled;
    in.cs2Active = cs2Active;
    in.connected = connected;
    in.localPawn = localPawn;
    in.team = team;
    in.health = health;
    in.defindex = defindex;
    in.round = round;
    in.selectedPaintKit = resolved;
    in.teamAllowed = compatible;

    const Decision d = tracker_.Update(in);
    // Production path always passes the compile-time verification flag (false).
    (void)CommitDecision(d, in, kPaintKitOffsetsVerified, ctx, handler);

    status_.offsetsVerified = kPaintKitOffsetsVerified;
    status_.enabled = skinsEnabled;
    status_.active = cs2Active && connected && localPawn != 0 && health > 0;
    status_.canApply = kPaintKitOffsetsVerified && skinsEnabled && status_.active;
    status_.localPawn = localPawn;
    status_.team = team;
    status_.defindex = defindex;
    status_.selectedPaintKit = selectedPaintKit;
    status_.resolvedPaintKit = resolved;
    status_.teamCompatible = compatible;
    status_.lastDecision = d;
}

void Runtime::Reset() {
    tracker_.Reset();
    status_ = RuntimeStatus{};
}

} // namespace Skins
} // namespace Silenzio
