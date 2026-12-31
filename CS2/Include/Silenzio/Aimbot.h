#pragma once
// Silenzio Aimbot — external mouse move with recoil compensation.
//
// Target selection is screen-space (AimMath), converted to real mouse counts through the
// sensitivity convar. Recoil control (RCS) is applied in the same degree-space pass, so
// aim and recoil never fight each other.
//
// Hard rule (Phase 0): an enemy is only a candidate when VisibilityGate allows it
// (spotted now or within gateMemoryMs) and, with gateSmoke on, the segment eye -> target
// does not cross an active smoke sphere. Invisible enemies are dropped before any bone
// selection, so nothing can pre-fire through a wall, smoke or a flash. The gate fails
// open only when the spotted mask is detected as empty for > 5 s (gateFailOpen).
//
// Optional NN modules (off by default): nnRecoil adds a predicted next-punch correction
// on top of the analytic RCS; nnRanker resolves close distances among gated candidates.

#include <Windows.h>
#include <cmath>
#include <algorithm>
#include <chrono>

#include "ESP/ESP.h"
#include "Gui/Gui.h"
#include "AimMath.h"
#include "Misc/GameState.h"
#include "Misc/PunchState.h"
#include "Silenzio.h"
#include "Combat/VisibilityGate.h"
#include "Combat/CombatVisibility.h"
#include "Combat/TeamFilter.h"
#include "Combat/SmokeOcclusion.h"
#include "Combat/RecoilTracker.h"
#include "Combat/MeleeBot.h"
#include "Combat/AimActivation.h"
#include "Combat/CombatVisibility.h"
#include "Input/KeyBind.h"
#include "Config/TrustedMode.h"
#include "Config/WeaponProfiles.h"
#include "Nn/Nn.h"
#include "Nn/NnWeights.h"
#include "Nn/Recorder.h"
#include "Nn/RecoilModel.h"
#include "Nn/TargetRanker.h"
#include "Nn/PolicyRuntime.h"
#include "Combat/AiSafety.h"
#include "Combat/AimAssist.h"
#include "Combat/TriggerMachine.h"

namespace Aimbot {

inline float g_errX = 0.f;
inline float g_errY = 0.f;
inline int   g_lastTarget = -1;
inline double g_lastSwitch = 0.0;

// Recoil state: pure tracker handling the extrapolated punch frame to frame. It is
// active only while the player is actually spraying; zero shots resets it at once so
// the decaying punch tail never pulls the crosshair back after the spray ends.
inline Silenzio::RecoilTracking::Tracker g_rcsTracker;

// Deliberate recoil-control error state (GUI "error" settings). Re-seeded each spray so
// two sprays never receive the same wander.
inline uint32_t g_rcsErrSeed = 0x51A3C0DEu;
inline uint32_t g_rcsErrFrame = 0u;
inline float    g_rcsErrTime = 0.f;
inline int      g_rcsPrevShots = 0;
// Fire-hold gate: RCS only engages on a held spray (actual fire button held,
// at least two shots fired during that hold), never on a single click/tap.
inline float    g_rcsHoldTime = 0.f;
inline bool     g_rcsHoldPrev = false;
inline int      g_rcsHoldStartShots = 0;

// Last mouse counts emitted (our output), fed to the NN feature vector next frame.
inline int g_lastMouseX = 0;
inline int g_lastMouseY = 0;

// Gate state lives here (one owner per module); Triggerbot keeps its own instance.
inline Silenzio::VisibilityGate::Gate g_gate;
inline bool g_maskUnavailable = false;

// Neural policy runtimes (section 10): aim and recoil models are cached by
// id+hash and evaluated only inside the common degree-space pass below.
inline Silenzio::Nn::CachedPolicy g_aiAim;
inline Silenzio::Nn::CachedPolicy g_aiRecoil;

// OnAttack state: random 2..4 shot threshold drawn once per LMB press.
inline Silenzio::AimAttackState g_attackState;
inline std::mt19937 g_attackRng{ std::random_device{}() };

// Humanized aim state: reaction delay on a newly acquired target, micro-jitter
// while tracking and a short cooldown before a lost target can be picked again.
inline uintptr_t g_humanPawn = 0;
inline uintptr_t g_humanLostPawn = 0;
inline double    g_humanAcquiredMs = 0.0;
inline double    g_humanLostMs = 0.0;
inline uint32_t  g_humanRng = 0x9E3779B9u;

inline void Reset() {
    g_errX = g_errY = 0.f;
    g_lastTarget = -1;
    g_humanPawn = 0;
    g_humanLostPawn = 0;
    g_humanAcquiredMs = 0.0;
    g_humanLostMs = 0.0;
    g_rcsTracker.Reset();
    g_rcsErrSeed = 0x51A3C0DEu;
    g_rcsErrFrame = 0u;
    g_rcsErrTime = 0.f;
    g_rcsPrevShots = 0;
    g_rcsHoldTime = 0.f;
    g_rcsHoldPrev = false;
    g_rcsHoldStartShots = 0;
    g_lastMouseX = g_lastMouseY = 0;
    g_gate.Reset();
    g_maskUnavailable = false;
    if (g_aiAim.runtime.Loaded()) g_aiAim.runtime.ResetTemporal();
    if (g_aiRecoil.runtime.Loaded()) g_aiRecoil.runtime.ResetTemporal();
    ResetAimAttackState(g_attackState);
    Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Aimbot));
}

inline bool MaskUnavailable() { return g_maskUnavailable; }

inline double NowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

// Builds the AimMath bone table from the player record. Slots follow kBoneIndex order.
inline void FillBones(const Silenzio::Player& p, Silenzio::AimMath::BoneSample out[Silenzio::AimMath::kBones],
                      const Silenzio::Matrix4x4& vm) {
    for (int i = 0; i < Silenzio::AimMath::kBones; ++i) {
        Silenzio::AimMath::BoneSample& b = out[i];
        b = {};
        if (!p.hasBones || !p.boneOk[i]) continue;
        if (!std::isfinite(p.boneSx[i]) || !std::isfinite(p.boneSy[i])) continue;
        const float w = Silenzio::AimMath::ClipW(&vm.m[0][0], p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
        if (!(w > 0.f) || !std::isfinite(w)) continue;
        b.ok = true;
        b.sx = p.boneSx[i];
        b.sy = p.boneSy[i];
        b.w  = w;
    }
}

// sel: 0 = nearest enabled bone, 1 = head only, 2 = body only
inline int PickBoneForMode(const Silenzio::AimMath::BoneSample* bones, int mask, int sel,
                           float cx, float cy, float& dist) {
    using namespace Silenzio::AimMath;
    if (sel == 1) {
        float best = INFINITY;
        int slot = -1;
        ConsiderBones(bones, kHeadAim, cx, cy, best, slot);
        dist = best;
        return slot;
    }
    if (sel == 2) {
        float best = INFINITY;
        int slot = -1;
        ConsiderBones(bones, kBodyAim, cx, cy, best, slot);
        dist = best;
        return slot;
    }
    return PickAimBone(bones, mask, cx, cy, dist);
}

struct RecoilCfg {
    bool  enabled     = false;
    float strengthX   = 1.0f;  // 0..1 horizontal compensation
    float strengthY   = 1.0f;  // 0..1 vertical compensation
    int   startBullet = 1;     // first shot that gets compensated
    // Deliberate error ("human error"), GUI-editable per weapon:
    float errorDeg    = 0.f;   // smooth wander amplitude, degrees
    float errorHz     = 1.2f;  // wander frequency, Hz
    float errorJitter = 0.f;   // extra random per-frame jitter, degrees @ 60 Hz
};

inline uint32_t RecoilHash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

inline float RecoilSignedNoise(uint32_t x) {
    return static_cast<float>(RecoilHash(x) & 0xFFFFFFu) * (1.f / 8388608.f) - 1.f;
}

// Punch delta in degrees for this frame. Only active shots produce a correction:
//   shots == 0 / below startBullet -> tracker reset, zero output (no tail pull-back);
//   first tracked frame of a spray -> seeds the current punch, zero output;
//   later frames -> (current - previous) * 2 * strength.
// shotsOut receives the current m_iShotsFired (0 when unavailable).
inline bool RecoilDelta(const Silenzio::Memory::Process& proc,
                        uintptr_t clientBase,
                        uintptr_t localPawn,
                        const RecoilCfg& rc,
                        float& degX, float& degY, int& shotsOut)
{
    degX = degY = 0.f;
    shotsOut = 0;
    if (!localPawn || !rc.enabled || !clientBase) {
        g_rcsTracker.Reset();
        g_rcsPrevShots = 0;
        return false;
    }

    const int shots = proc.Read<int>(localPawn + Silenzio::off::m_iShotsFired);
    shotsOut = shots;
    if (shots <= 0 || shots < rc.startBullet) {
        // Outside an active compensated spray: never track the decaying punch.
        g_rcsTracker.Reset();
        g_rcsPrevShots = 0;
        return false;
    }

    // Recoil lives on CCSPlayer_AimPunchServices; the flat pawn punch slot is stale.
    const uintptr_t punchSvc = proc.Read<uintptr_t>(localPawn + Silenzio::off::m_pAimPunchServices);
    if (!Silenzio::GameState::PlausiblePtr(punchSvc)) {
        g_rcsTracker.Reset();
        shotsOut = 0;
        return false;
    }

    Silenzio::PunchState::State ps;
    if (!Silenzio::PunchState::Read(proc, clientBase, punchSvc, ps) || !ps.valid) {
        g_rcsTracker.Reset();
        shotsOut = 0;
        return false;
    }

    // Punch angle is in degrees and already in view space; apply only the frame delta.
    return g_rcsTracker.Update(shots, rc.startBullet, true, ps.pitch, ps.yaw,
                               rc.strengthX, rc.strengthY, degX, degY);
}

// Adds the GUI "error" fraction on top of the completed recoil correction. Zero error is
// a strict no-op (the state is not advanced), so 0 stays bit-identical to pure control.
inline void ApplyRecoilError(const RecoilCfg& rc, int shots, float dt,
                             float& degX, float& degY)
{
    const float amp    = std::fabs(rc.errorDeg);
    const float jitter = std::fabs(rc.errorJitter);
    if (shots <= 0 || shots < rc.startBullet || (amp <= 0.f && jitter <= 0.f)) {
        // Reset the spray sentinel while inactive (or while error is disabled),
        // so the first compensated frame always seeds a fresh error phase even
        // when startBullet skips the opening shots. No output/state evolution at 0.
        g_rcsPrevShots = 0;
        return;
    }

    if (shots <= 1 || shots < g_rcsPrevShots || g_rcsPrevShots == 0) {
        // New spray: a fresh seed and phase so the error is never identical twice.
        const uint32_t ticks = static_cast<uint32_t>(GetTickCount64());
        g_rcsErrSeed = RecoilHash(ticks ^ (static_cast<uint32_t>(shots) * 0x9E3779B1u));
        if (!g_rcsErrSeed) g_rcsErrSeed = 0x51A3C0DEu;
        g_rcsErrTime = 0.f;
        g_rcsErrFrame = 0u;
    }
    g_rcsPrevShots = shots;

    const float d = (dt > 0.f) ? ((dt < 0.1f) ? dt : 0.1f) : 0.f;
    g_rcsErrTime += d;
    ++g_rcsErrFrame;

    float ex = 0.f, ey = 0.f;
    if (amp > 0.f) {
        const float hz = (rc.errorHz > 0.05f) ? ((rc.errorHz < 20.f) ? rc.errorHz : 20.f) : 0.05f;
        const float w = 2.f * 3.14159265358979f * hz;
        const float t = g_rcsErrTime;
        const float p1 = RecoilSignedNoise(g_rcsErrSeed ^ 0x1111u) * 3.14159265f;
        const float p2 = RecoilSignedNoise(g_rcsErrSeed ^ 0x2222u) * 3.14159265f;
        const float p3 = RecoilSignedNoise(g_rcsErrSeed ^ 0x3333u) * 3.14159265f;
        const float p4 = RecoilSignedNoise(g_rcsErrSeed ^ 0x4444u) * 3.14159265f;
        ex = amp * (0.60f * std::sin(w * t + p1) + 0.40f * std::sin(w * 1.73f * t + p2));
        ey = amp * (0.60f * std::sin(w * 0.91f * t + p3) + 0.40f * std::sin(w * 1.57f * t + p4));
    }
    if (jitter > 0.f) {
        const float scale = std::sqrt((d > 0.001f ? d : 0.001f) * 60.f);
        ex += jitter * scale * RecoilSignedNoise(g_rcsErrSeed ^ (g_rcsErrFrame * 0x9E3779B9u + 0x5555u));
        ey += jitter * scale * RecoilSignedNoise(g_rcsErrSeed ^ (g_rcsErrFrame * 0x85EBCA6Bu + 0x6666u));
    }
    degX += ex;
    degY += ey;
}

inline void Run(const Silenzio::EspSystem& esp,
                const Silenzio::OverlayConfig& cfg,
                const Silenzio::Memory::Process& proc,
                uintptr_t clientBase,
                uintptr_t entityList,
                int screenW, int screenH,
                float sensitivity,
                float fovAdjust,
                bool localFlashed,
                bool cs2Foreground,
                float dt)
{
    using namespace Silenzio::AimMath;

    if (screenW <= 0 || screenH <= 0) {
        g_rcsTracker.Reset();
        g_rcsPrevShots = 0;
        ResetAimAttackState(g_attackState);
        return;
    }

    // Weapon profiles no longer gate the whole module: the edited profile only
    // changes which settings the UI shows. Runtime resolves the held weapon.
    const bool aimOn = cfg.aimbotEnabled;

    // Activation mode: Always / OnKey (unified KeyBind) / OnAttack (LMB in CS2).
    bool keyHeld = false;
    if (aimOn) {
        switch (cfg.aimActivation) {
        case Silenzio::AimActivation::Always:
            ResetAimAttackState(g_attackState);
            keyHeld = true;
            break;
        case Silenzio::AimActivation::OnKey:
            ResetAimAttackState(g_attackState);
            keyHeld = Silenzio::EvalKeyBind(Silenzio::BindSlot::Aimbot, cfg.aimBind);
            break;
        case Silenzio::AimActivation::OnAttack: {
            const bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            int shots = 0;
            if (esp.LocalPawn())
                shots = proc.Read<int>(esp.LocalPawn() + Silenzio::off::m_iShotsFired);
            keyHeld = Silenzio::UpdateAimAttack(lmb, cs2Foreground, shots,
                                                g_attackState, g_attackRng);
            break;
        }
        default:
            ResetAimAttackState(g_attackState);
            break;
        }
    } else {
        // Drop OnKey toggle state while the master switch is off so re-enabling
        // does not inherit a stale active state.
        Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Aimbot));
        ResetAimAttackState(g_attackState);
    }

    if (!keyHeld) { g_errX = g_errY = 0.f; g_lastTarget = -1; }
    // Flash check only affects aiming; RCS keeps working for a Triggerbot spray.
    const bool aimFlashed = localFlashed && cfg.aimbotFlashCheck;
    if (aimFlashed) keyHeld = false;

    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    const auto& players = esp.Players();
    g_maskUnavailable = false;
    for (const auto& p : players)
        if (p.valid && p.health > 0 && !p.visibleDataOk) g_maskUnavailable = true;

    // Recorder is opened/closed only when the flag changes; disabled = no hot-path work.
    Silenzio::Nn::Recorder& rec = Silenzio::Nn::Recorder::Get();
    rec.SetEnabled(cfg.nnRecord);

    // --- smoke spheres (throttled scan, fixed array, no allocation) ------------------
    Silenzio::SmokeOcclusion::List smokes;
    static double s_smokeLastMs = -1.0;
    if (cfg.gateSmoke)
        Silenzio::SmokeOcclusion::UpdateCached(proc, entityList, cfg.smokeRadius,
                                               nowMs, s_smokeLastMs, smokes);
    const Silenzio::Vec3 lo = esp.LocalOrigin();
    const Silenzio::SmokeOcclusion::Vec3f eye{ lo.x, lo.y, lo.z + 64.f }; // [MINE] eye height

    auto SmokeBlocked = [&](const Silenzio::Vec3& tp) {
        if (!cfg.gateSmoke || smokes.count <= 0) return false;
        return Silenzio::SmokeOcclusion::Occluded(eye, { tp.x, tp.y, tp.z }, smokes);
    };
    auto Allowed = [&](const Silenzio::Player& p) {
        // Hard rule: current-frame visible only; no memory/fail-open/user flag.
        return Silenzio::CombatVisibility::CanTarget(
            p.valid && p.health > 0, p.visible, p.visibleDataOk,
            aimFlashed, SmokeBlocked(p.head), cfg.aimbotFlashCheck, cfg.gateSmoke);
    };

    // Only firearms can activate aim. Supported firearms with no individual
    // profile (AUG/SG 553) still use the global settings.
    int heldDef = 0;
    if (entityList && esp.LocalPawn())
        heldDef = Silenzio::GameState::ReadActiveWeaponDefIndex(proc, entityList, esp.LocalPawn());
    const auto& firearms = Silenzio::WeaponProfiles::kDefIndexTable;
    const bool firearm = std::any_of(std::begin(firearms), std::end(firearms),
        [heldDef](const auto& weapon) { return weapon.defindex == heldDef; });
    if (!firearm) {
        keyHeld = false;
        g_errX = g_errY = 0.f;
        g_lastTarget = -1;
    }
    const int aimPid = Silenzio::WeaponProfiles::ProfileForDefIndex(heldDef);
    // Per-weapon Aimbot switch: disabled profiles never aim, independently of
    // the global Aimbot master switch and of other weapons.
    if (aimPid >= 0 && !cfg.aimWeapons[aimPid].enabled) {
        Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Aimbot));
        keyHeld = false;
        g_errX = g_errY = 0.f;
        g_lastTarget = -1;
    }
    const Silenzio::OverlayConfig::AimWeaponCfg* aimProf =
        (aimPid >= 0) ? &cfg.aimWeapons[aimPid] : nullptr;
    const bool assistVariant = (cfg.aimVariant == 1);
    Silenzio::AimAssist::Params assistParams{};
    const float aimFovConfigured = aimProf ? aimProf->fov : cfg.aimbotFov;
    // Gentle aim assist only picks up targets near the crosshair; it never
    // pulls from across the configured FOV.
    const float aimFov = assistVariant
        ? std::min(aimFovConfigured, assistParams.radiusDeg)
        : aimFovConfigured;
    const float aimSmooth = aimProf ? aimProf->smooth : cfg.aimbotSmooth;
    const float aimSwitchDelay = aimProf ? aimProf->targetSwitchDelay : cfg.aimbotTargetSwitchDelay;
    const int aimMask = aimProf ? aimProf->hitboxMask : cfg.aimbotHitboxMask;

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], screenW);
    if (focal <= 0.f) {
        g_rcsTracker.Reset();
        g_rcsPrevShots = 0;
        return;
    }

    const float fovPx = FovDegToPx(&vm.m[0][0], aimFov, screenW);
    const float fovDeg = std::clamp(aimFov, 0.01f, 85.f);
    const float row3Len = std::sqrt(vm.m[3][0] * vm.m[3][0] +
                                    vm.m[3][1] * vm.m[3][1] +
                                    vm.m[3][2] * vm.m[3][2]);
    const float invRow3 = (row3Len > 1e-5f) ? (1.f / row3Len) : 1.f;
    const Radii hitRadii{cfg.hitHeadRadius, cfg.hitBodyRadius,
                         cfg.hitLegsRadius, cfg.hitArmsRadius};

    auto SlotRadius = [&](int slot) -> float {
        if (slot == Head) return hitRadii.head;
        if (slot == Spine2 || slot == Spine || slot == Pelvis) return hitRadii.body;
        if (slot == LThigh || slot == LCalf || slot == RThigh || slot == RCalf) return hitRadii.legs;
        return hitRadii.arms;
    };
    auto SlotAllowed = [&](int slot) -> bool {
        if (cfg.aimbotBone == 1) return slot == Head;
        if (cfg.aimbotBone == 2) return slot == Spine2 || slot == Spine || slot == Pelvis;
        if (slot == Head) return (aimMask & ZHead) != 0;
        if (slot == Spine2 || slot == Spine || slot == Pelvis)
            return (aimMask & ZBody) != 0;
        if (slot == LUpper || slot == LFore || slot == RUpper || slot == RFore)
            return (aimMask & ZArms) != 0;
        if (slot == LThigh || slot == LCalf || slot == RThigh || slot == RCalf)
            return (aimMask & ZLegs) != 0;
        return false;
    };

    // --- target selection (only while the aim key is held) ---------------------------
    struct Candidate {
        int   pi = -1;
        int   slot = -1;
        float dist = INFINITY; // screen px distance, used for ordering / NN input
        float angle = 0.f;     // true angular distance from the view direction
        float w = 0.f;
        Silenzio::Vec3 wp{};
        bool  bones = false;
    };
    constexpr int kMaxCandidates = 32;
    Candidate cands[kMaxCandidates];
    int candCount = 0;

    // The target point is valid when its active bone/hitbox intersects the FOV cone
    // (or the head-dot fallback is within the cone). Invalid/behind-camera bones and
    // gated/smoke-occluded players never become candidates.
    auto BuildCandidate = [&](int pi, const Silenzio::Player& p, Candidate& out) -> bool {
        if (!p.valid || p.health <= 0 || !Silenzio::IsEnemyTeam(esp.LocalTeam(), p.team)) return false;
        if (!Allowed(p)) return false;

        BoneSample bones[kBones];
        FillBones(p, bones, vm);

        bool anySelectable = false;
        bool found = false;
        float bestEff = INFINITY;
        float bestRaw = INFINITY;
        float bestDist = INFINITY;
        Candidate best;
        best.pi = pi;

        for (int s = 0; s < kBones; ++s) {
            if (!SlotAllowed(s)) continue;
            const BoneSample& b = bones[s];
            if (!b.ok || !(b.w > 0.f) || !std::isfinite(b.w)) continue;
            anySelectable = true;
            const Silenzio::Vec3& wp = p.boneW[s];
            if (!std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) continue;
            const AimAngles ang = AnglesToPoint(&vm.m[0][0], wp.x, wp.y, wp.z);
            if (!ang.ok) continue;
            const float depth = b.w * invRow3;
            const float eff = ang.angleDeg - AngularRadiusDeg(SlotRadius(s), depth);
            if (!(eff <= fovDeg)) continue;
            if (SmokeBlocked(wp)) continue;

            const float dist = std::hypot(b.sx - cx, b.sy - cy);
            bool better = false;
            if (!found) better = true;
            else if (eff < bestEff) better = true;
            else if (eff == bestEff && ang.angleDeg < bestRaw) better = true;
            else if (eff == bestEff && ang.angleDeg == bestRaw && dist < bestDist) better = true;
            if (!better) continue;

            found = true;
            bestEff = eff;
            bestRaw = ang.angleDeg;
            bestDist = dist;
            best.slot = s;
            best.dist = dist;
            best.angle = ang.angleDeg;
            best.w = b.w;
            best.wp = wp;
            best.bones = true;
        }
        if (found) {
            out = best;
            return true;
        }

        // Head-dot fallback when bones are unavailable (or no usable selected bone).
        if (!anySelectable && (aimMask & ZHead)) {
            const ScreenPoint hp = ProjectPoint(&vm.m[0][0], p.head.x, p.head.y, p.head.z,
                                                screenW, screenH);
            if (!hp.ok) return false;
            const AimAngles ang = AnglesToPoint(&vm.m[0][0], p.head.x, p.head.y, p.head.z);
            if (!ang.ok) return false;
            const float depth = hp.w * invRow3;
            const float eff = ang.angleDeg - AngularRadiusDeg(hitRadii.head, depth);
            if (!(eff <= fovDeg)) return false;
            if (SmokeBlocked(p.head)) return false;

            Candidate c;
            c.pi = pi;
            c.slot = -1;
            c.dist = std::hypot(hp.x - cx, hp.y - cy);
            c.angle = ang.angleDeg;
            c.w = hp.w;
            c.wp = p.head;
            c.bones = false;
            out = c;
            return true;
        }
        return false;
    };

    Silenzio::Vec3 targetW{};
    int bestIdx = -1;

    if (keyHeld && fovPx > 0.f) {
        for (int pi = 0; pi < (int)players.size(); ++pi) {
            Candidate c;
            if (!BuildCandidate(pi, players[pi], c)) continue;

            if (candCount < kMaxCandidates) {
                cands[candCount++] = c;
            } else {
                // keep the closest kMaxCandidates; replace the farthest when this is closer
                int worst = 0;
                for (int i = 1; i < candCount; ++i)
                    if (cands[i].dist > cands[worst].dist) worst = i;
                if (c.dist < cands[worst].dist) cands[worst] = c;
            }
        }
    }

    auto BuildRankerInputs = [&](const Candidate& c) {
        const auto& p = players[c.pi];
        Silenzio::Nn::RankerInputs in;
        in.distNorm = (fovPx > 0.f) ? c.dist / fovPx : 0.f;
        in.depth = c.w;
        in.health = static_cast<float>(p.health);
        in.distance = p.distance;
        in.spottedAgeMs = static_cast<float>(g_gate.AgeMs(p.pawn, nowMs));
        in.bonesOk = c.bones ? 1.f : 0.f;
        in.speed = p.speed;
        in.candidates = static_cast<float>(candCount);
        return in;
    };

    if (candCount > 0) {
        // Nearest first; stable keeps the earlier player on exact ties (pre-NN behaviour).
        std::stable_sort(cands, cands + candCount,
                         [](const Candidate& a, const Candidate& b) { return a.dist < b.dist; });

        int pick = 0;
        if (cfg.nnRanker) {
            // Only candidates within a couple of pixels of the nearest one compete; the
            // ranker resolves near-ties and steadies switching, it never widens the search.
            constexpr float kTieBandPx = 2.0f;
            constexpr float kKeepMargin = 0.05f;
            const float band = cands[0].dist + kTieBandPx;
            float scores[kMaxCandidates]{};
            float bestScore = -1.f;
            int best = 0;
            for (int i = 0; i < candCount && cands[i].dist <= band; ++i) {
                scores[i] = Silenzio::Nn::ScoreCandidate(BuildRankerInputs(cands[i]));
                if (scores[i] > bestScore) { bestScore = scores[i]; best = i; }
            }
            // Hysteresis: keep the current target inside the band unless clearly worse.
            if (g_lastTarget >= 0) {
                for (int i = 0; i < candCount && cands[i].dist <= band; ++i) {
                    if (cands[i].pi == g_lastTarget && scores[i] >= bestScore - kKeepMargin) {
                        best = i;
                        break;
                    }
                }
            }
            // Confidence threshold: below it fall back to the nearest candidate.
            if (bestScore >= cfg.nnRankerThreshold) pick = best;
        }

        bestIdx = cands[pick].pi;
        targetW = cands[pick].wp;
    }

    if (keyHeld && fovPx > 0.f) {
        // Target switch delay: keep the previous target for a moment before retargeting.
        if (bestIdx >= 0 && aimSwitchDelay > 0.f &&
            g_lastTarget >= 0 && bestIdx != g_lastTarget) {
            const double now = NowSeconds();
            if (g_lastSwitch == 0.0) g_lastSwitch = now;
            if ((now - g_lastSwitch) * 1000.0 < aimSwitchDelay) {
                if (g_lastTarget < (int)players.size()) {
                    Candidate prevCand;
                    if (BuildCandidate(g_lastTarget, players[g_lastTarget], prevCand)) {
                        targetW = prevCand.wp;
                        bestIdx = g_lastTarget;
                    }
                }
            } else {
                g_lastSwitch = now;
            }
        } else if (bestIdx != g_lastTarget) {
            g_lastSwitch = NowSeconds();
        }
        g_lastTarget = bestIdx;
    }

    // --- module B recording: label comes from UpdateHitDetection (hit within 250 ms) --
    if (rec.enabled()) {
        if (bestIdx >= 0) {
            const bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            const int shotsFired = esp.LocalPawn()
                ? proc.Read<int>(esp.LocalPawn() + Silenzio::off::m_iShotsFired) : 0;
            if (lmb || shotsFired > 0) {
                for (int i = 0; i < candCount; ++i) {
                    if (cands[i].pi != bestIdx) continue;
                    Silenzio::Nn::Recorder::Get().PushRanker(BuildRankerInputs(cands[i]),
                                                             players[cands[i].pi].pawn, nowMs);
                    break;
                }
            }
        }
        rec.Tick(nowMs);
    }

    // --- one degree-space pass: aim + recoil --------------------------------------
    // Mouse counts are degrees / (sensitivity * m_yaw * fovAdjust); doing both offsets in
    // degrees means smoothing and RCS share the same units and never double-convert.
    const float sens = (sensitivity > 0.f) ? sensitivity : 0.f;
    const float yaw  = kDefaultYaw;
    const float fovAdj = (fovAdjust > 0.01f && fovAdjust < 10.f) ? fovAdjust : 1.f;
    const float degPerCount = (sens > 0.f) ? (sens * yaw * fovAdj) : 0.f;

    RecoilCfg rcs;
    if (cfg.rcsMaster && aimPid >= 0 && cfg.rcsWeapons[aimPid].enabled) {
        // Recoil control follows the weapon actually held, never the UI selection.
        const auto& r = cfg.rcsWeapons[aimPid];
        rcs.enabled     = true;
        rcs.strengthX   = r.strengthX / 100.f;
        rcs.strengthY   = r.strengthY / 100.f;
        rcs.startBullet = r.startBullet > 0 ? r.startBullet : 1;
        rcs.errorDeg    = r.errorDeg;
        rcs.errorHz     = r.errorHz;
        rcs.errorJitter = r.errorJitter;
    }

    // NN frame is only read when a module needs it: data recording or recoil correction.
    const bool needFrame = cfg.nnRecord || (cfg.nnRecoil && rcs.enabled);
    Silenzio::Nn::RecoilFrame rf{};
    if (needFrame)
        Silenzio::Nn::ReadRecoilFrame(proc, clientBase, esp.LocalPawn(), entityList, dt, sens,
                                      fovAdj, static_cast<float>(g_lastMouseX),
                                      static_cast<float>(g_lastMouseY), rf);

    if (cfg.nnRecord) {
        if (rf.valid) {
            Silenzio::Nn::Recorder::Frame f{};
            f.shots = rf.shots;
            f.punchX = rf.punchX; f.punchY = rf.punchY;
            f.velX = rf.velX; f.velY = rf.velY; f.velOk = rf.velOk;
            f.dt = rf.dt; f.sens = rf.sens; f.fovAdjust = rf.fovAdjust;
            f.weaponDef = rf.weaponDef;
            f.mouseDX = rf.mouseDX; f.mouseDY = rf.mouseDY;
            rec.PushFrame(f);
        } else {
            // shots == 0: close the current spray (no label for its last frame)
            Silenzio::Nn::Recorder::Frame end{};
            rec.PushFrame(end);
        }
    }

    float aimDegX = 0.f, aimDegY = 0.f;
    AimAngles aimForAi{};
    // Humanized aim: a newly acquired target is followed after a short reaction
    // delay, and a target that just disappeared behind cover is not snapped back
    // to until the reacquire cooldown expires.
    bool humanHold = false;
    if (cfg.aimHumanize) {
        const uintptr_t curPawn = (bestIdx >= 0 && bestIdx < (int)players.size())
            ? players[bestIdx].pawn : 0;
        if (curPawn != 0) {
            if (curPawn != g_humanPawn) {
                g_humanPawn = curPawn;
                if (g_humanLostPawn == curPawn && g_humanLostMs > 0.0 &&
                    (nowMs - g_humanLostMs) < (double)cfg.aimReacquireMs) {
                    g_humanAcquiredMs = g_humanLostMs + (double)cfg.aimReacquireMs;
                } else {
                    g_humanAcquiredMs = nowMs;
                }
            }
            if ((nowMs - g_humanAcquiredMs) < (double)cfg.aimReactionMs) humanHold = true;
        } else if (g_humanPawn != 0) {
            g_humanLostPawn = g_humanPawn;
            g_humanLostMs = nowMs;
            g_humanPawn = 0;
        }
    } else {
        g_humanPawn = 0;
        g_humanLostPawn = 0;
        g_humanLostMs = 0.0;
    }
    if (bestIdx >= 0 && !humanHold) {
        // Perspective-correct angular delta from the view matrix. Yaw + = right,
        // pitch + = up (mouse dy is screen-down, hence the sign flip on degY).
        const AimAngles aim = AnglesToPoint(&vm.m[0][0], targetW.x, targetW.y, targetW.z);
        if (aim.ok) {
            aimForAi = aim;
            const float effSmooth = Silenzio::TrustedMode::EffectiveAimSmooth(aimSmooth, cfg.trustedMode);
            if (assistVariant) {
                // Goal is (yaw, -pitch) in the same mouse-degree convention as
                // the classic path; helper applies reduced gain + hard speed cap.
                float ax = 0.f, ay = 0.f;
                Silenzio::AimAssist::Compute(aim.yawDeg, -aim.pitchDeg, effSmooth,
                                             std::isfinite(dt) ? dt : ImGui::GetIO().DeltaTime,
                                             ax, ay, assistParams);
                aimDegX = ax;
                aimDegY = ay;
            } else {
                const float alpha = SmoothAlpha(effSmooth, ImGui::GetIO().DeltaTime);
                aimDegX = aim.yawDeg * alpha;
                aimDegY = -aim.pitchDeg * alpha;
            }
            if (cfg.aimHumanize && cfg.aimJitterDeg > 0.f) {
                // Small hand-like wobble so the motion is not perfectly straight.
                g_humanRng = g_humanRng * 1664525u + 1013904223u;
                const float r1 = ((g_humanRng >> 8) & 0xFFFFu) / 65535.f - 0.5f;
                g_humanRng = g_humanRng * 1664525u + 1013904223u;
                const float r2 = ((g_humanRng >> 8) & 0xFFFFu) / 65535.f - 0.5f;
                aimDegX += r1 * 2.f * cfg.aimJitterDeg;
                aimDegY += r2 * 2.f * cfg.aimJitterDeg;
            }
        }
    }

    // Recoil control engages only while fire is actually held (human LMB or a
    // Triggerbot spray), and only after at least two shots during that hold.
    // A single click/tap never gets compensation.
    if (rcs.enabled) {
        const bool lmbHeld = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool fireHeld = lmbHeld || Silenzio::TriggerMachine::g_mouseDownInjected;
        const float rdt = std::clamp(dt, 0.f, 0.1f);
        int shotsNow = 0;
        if (esp.LocalPawn())
            shotsNow = proc.Read<int>(esp.LocalPawn() + Silenzio::off::m_iShotsFired);
        if (!fireHeld) {
            g_rcsHoldTime = 0.f;
            g_rcsHoldPrev = false;
            g_rcsHoldStartShots = 0;
        } else {
            if (!g_rcsHoldPrev) {
                g_rcsHoldPrev = true;
                g_rcsHoldTime = 0.f;
                // A fresh spray usually starts with shots reset to 0 or already
                // at 1 by the time this frame sees the press.
                g_rcsHoldStartShots = (shotsNow <= 1) ? 0 : shotsNow;
            } else {
                g_rcsHoldTime += rdt;
                if (shotsNow < g_rcsHoldStartShots) g_rcsHoldStartShots = 0;
            }
        }
        const int shotsDuringHold =
            (fireHeld && shotsNow >= g_rcsHoldStartShots) ? (shotsNow - g_rcsHoldStartShots) : 0;
        if (g_rcsHoldTime < 0.10f || shotsDuringHold < 2)
            rcs.enabled = false;
    }

    float rcsX = 0.f, rcsY = 0.f;
    int rcsShots = 0;
    const bool rcsEmitted = RecoilDelta(proc, clientBase, esp.LocalPawn(), rcs, rcsX, rcsY, rcsShots);

    // Optional legacy NN blend (off by default). The analytic extrapolated delta always keeps
    // at least half of the weight, so the NN can never replace or invert it.
    //   comp = (1-k)*analyticDelta + k*predictedNextDelta,  k <= 0.5
    // The seed frame of a spray emits no analytic delta and no NN recoil either, so a
    // new spray starts without a jump.
    if (cfg.nnRecoil && cfg.nnRecoilStrength > 0.f && rcs.enabled && rf.valid && rf.velOk &&
        rcsEmitted && rf.shots >= rcs.startBullet && rcsShots >= rcs.startBullet) {
        float dPitch = 0.f, dYaw = 0.f;
        Silenzio::Nn::PredictRecoilDelta(rf, dPitch, dYaw);
        const float k = 0.5f * std::min(1.f, std::max(0.f, cfg.nnRecoilStrength));
        const float predX = dYaw * 2.f * rcs.strengthX;
        const float predY = dPitch * 2.f * rcs.strengthY;
        rcsX = rcsX + k * (predX - rcsX);
        rcsY = rcsY + k * (predY - rcsY);
    }

    // ---- neural policy runtime (section 10) -------------------------------------
    // The shared degree-space pass below is the only place that converts degrees
    // to mouse counts; NN outputs are merged here (never sent raw to SendInput).
    // Hard gates: active CS2, visible target, calibrated, non-shadow and a valid
    // model; otherwise the analytic path is kept and a fallback message is logged.
    float aiAimDegX = 0.f, aiAimDegY = 0.f;
    float aiRecoilDegX = 0.f, aiRecoilDegY = 0.f;
    bool aiAimUsable = false, aiRecoilUsable = false;
    const bool anyAiRequested = cfg.aiAimEnabled || cfg.aiRecoilEnabled;
    if (anyAiRequested) {
        const bool targetVis = bestIdx >= 0 && keyHeld && !aimFlashed;
        Silenzio::Nn::PolicyInput pin{};
        pin.targetDx = std::clamp(aimForAi.yawDeg / 30.f, -1.f, 1.f);
        pin.targetDy = std::clamp(aimForAi.pitchDeg / 30.f, -1.f, 1.f);
        pin.targetVisible = targetVis ? 1.f : 0.f;
        pin.targetAngleDeg = std::isfinite(aimForAi.angleDeg) ? aimForAi.angleDeg : 0.f;
        pin.targetDistance = 0.f;
        pin.recoilPitch = std::isfinite(rcsY) ? rcsY : 0.f;
        pin.recoilYaw = std::isfinite(rcsX) ? rcsX : 0.f;
        pin.shots = static_cast<float>(rcsShots);
        pin.dt = std::isfinite(dt) ? std::clamp(dt, 0.001f, 0.1f) : 0.016f;
        pin.crosshairOnTarget = (bestIdx >= 0 && aimForAi.angleDeg < 1.f) ? 1.f : 0.f;

        Silenzio::Nn::PolicyLimits lim{};
        lim.gameActive = cs2Foreground;
        lim.calibrated = cfg.aiCalibrated;
        lim.shadowMode = cfg.aiShadowMode;
        lim.dt = pin.dt;
        lim.maxAimDegPerTick = 2.0f;
        lim.maxAimSpeedDegPerSec = 120.f;
        lim.maxRecoilDegPerTick = 1.5f;
        lim.degreesPerUnit = 0.5f * std::clamp(cfg.aiCalibFovDeg / 90.f, 0.5f, 2.f);

        if (cfg.aiAimEnabled && cfg.aiAimMode != 0) {
            const bool loaded = g_aiAim.Ensure(cfg.aiAimModelId, cfg.aiAimModelHash);
            if (!loaded && !g_aiAim.message.empty())
                Silenzio::Nn::LastMessage() = g_aiAim.message;
            else if (!cfg.aiCalibrated)
                Silenzio::Nn::LastMessage() = Silenzio::Nn::PolicyModelStatusMessage(
                    cfg.aiAimModelId, cfg.aiAimModelHash, loaded, g_aiAim.message, false);
        }
        if (cfg.aiRecoilEnabled && cfg.aiRecoilMode != 0) {
            const bool loaded = g_aiRecoil.Ensure(cfg.aiRecoilModelId, cfg.aiRecoilModelHash);
            if (!loaded && !g_aiRecoil.message.empty())
                Silenzio::Nn::LastMessage() = g_aiRecoil.message;
            else if (!cfg.aiCalibrated)
                Silenzio::Nn::LastMessage() = Silenzio::Nn::PolicyModelStatusMessage(
                    cfg.aiRecoilModelId, cfg.aiRecoilModelHash, loaded, g_aiRecoil.message, false);
        }

        if (cfg.aiAimEnabled && cfg.aiAimMode != 0 && g_aiAim.runtime.Loaded()) {
            lim.triggerThreshold = cfg.aiTriggerThreshold;
            const Silenzio::Nn::PolicyOutput out =
                g_aiAim.runtime.Evaluate(pin, lim, cfg.aiStyleId);
            aiAimUsable = Silenzio::AiSafety::NnOutputUsable(
                cs2Foreground, targetVis, out.valid, cfg.aiCalibrated, cfg.aiShadowMode) &&
                out.applied;
            if (out.applied) { aiAimDegX = out.aimDegX; aiAimDegY = out.aimDegY; }
            if (out.fallback) Silenzio::Nn::LastMessage() =
                "Модель ИИ-аима недоступна — используется аналитика";
        }
        if (cfg.aiRecoilEnabled && cfg.aiRecoilMode != 0 && g_aiRecoil.runtime.Loaded()) {
            const Silenzio::Nn::PolicyOutput out =
                g_aiRecoil.runtime.Evaluate(pin, lim, cfg.aiStyleId);
            aiRecoilUsable = Silenzio::AiSafety::NnOutputUsable(
                cs2Foreground, targetVis, out.valid, cfg.aiCalibrated, cfg.aiShadowMode) &&
                out.applied;
            if (out.applied) { aiRecoilDegX = out.recoilDegX; aiRecoilDegY = out.recoilDegY; }
            if (out.fallback) Silenzio::Nn::LastMessage() =
                "Модель ИИ-отдачи недоступна — используется аналитика";
        }
    }

    // Merge analytic + NN in degrees (weighted merge, never stacked/double-applied).
    // If NN is enabled with mode 1 (pure NN) but unusable, MergeComponent keeps
    // the analytic value (fallback).
    float mergedAimX = Silenzio::AiSafety::MergeComponent(
        aimDegX, aiAimDegX, cfg.aiAimEnabled ? cfg.aiAimMode : 0, cfg.aiAimBlend, aiAimUsable);
    float mergedAimY = Silenzio::AiSafety::MergeComponent(
        aimDegY, aiAimDegY, cfg.aiAimEnabled ? cfg.aiAimMode : 0, cfg.aiAimBlend, aiAimUsable);
    float mergedRcsX = Silenzio::AiSafety::MergeComponent(
        rcsX, aiRecoilDegX, cfg.aiRecoilEnabled ? cfg.aiRecoilMode : 0, cfg.aiRecoilBlend, aiRecoilUsable);
    float mergedRcsY = Silenzio::AiSafety::MergeComponent(
        -rcsY, -aiRecoilDegY, cfg.aiRecoilEnabled ? cfg.aiRecoilMode : 0, cfg.aiRecoilBlend, aiRecoilUsable);

    // Safety clamp for NN-fed sums: per-tick angle cap.
    mergedAimX = Silenzio::AiSafety::ClampDegrees(mergedAimX, 15.f);
    mergedAimY = Silenzio::AiSafety::ClampDegrees(mergedAimY, 15.f);
    mergedRcsX = Silenzio::AiSafety::ClampDegrees(mergedRcsX, 10.f);
    mergedRcsY = Silenzio::AiSafety::ClampDegrees(mergedRcsY, 10.f);

    float degX = mergedAimX + mergedRcsX;
    float degY = mergedAimY + mergedRcsY;

    // GUI-editable deliberate error; 0 = perfect recoil control (strict no-op).
    // Called every enabled frame including shots == 0 so the next spray reseeds even
    // when startBullet skips the first shots of the spray.
    if (rcs.enabled)
        ApplyRecoilError(rcs, rcsShots, dt, degX, degY);

    // No NN input outside active CS2 / shadow mode: MergeComponent only receives
    // usable NN values when cs2Foreground is true and shadow is off; analytic
    // aim/RCS are also already gated by the caller (Reset on focus loss).
    if (degX == 0.f && degY == 0.f) { g_lastMouseX = g_lastMouseY = 0; return; }

    // No usable sensitivity: fall back to 1 count per pixel (pre-existing behaviour).
    const float countsX = (degPerCount > 0.f) ? (degX / degPerCount) : (degX * focal * kPi / 180.f);
    const float countsY = (degPerCount > 0.f) ? (degY / degPerCount) : (degY * focal * kPi / 180.f);

    const int mx = TakeWhole(countsX, g_errX);
    const int my = TakeWhole(countsY, g_errY);
    if (mx == 0 && my == 0) { g_lastMouseX = g_lastMouseY = 0; return; }

    g_lastMouseX = mx;
    g_lastMouseY = my;

    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dx = mx;
    inp.mi.dy = my;
    inp.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace Aimbot
