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
#include "Combat/SmokeOcclusion.h"
#include "Nn/Nn.h"
#include "Nn/NnWeights.h"
#include "Nn/Recorder.h"
#include "Nn/RecoilModel.h"
#include "Nn/TargetRanker.h"

namespace Aimbot {

inline float g_errX = 0.f;
inline float g_errY = 0.f;
inline int   g_lastTarget = -1;
inline double g_lastSwitch = 0.0;

// Recoil state: the extrapolated current punch seen on the previous frame, so only the
// frame-to-frame delta is applied. The base-angle snapshot alone is NOT continuous (it
// is re-based at each shot and misses velocity integration/decay between shots).
inline float g_oldPunchX = 0.f;   // prev extrapolated pitch (QAngle, + = down)
inline float g_oldPunchY = 0.f;   // prev extrapolated yaw   (QAngle, + = left)
inline bool  g_punchTracking = false;
inline double g_rcsTailUntil = 0.0; // steady-clock deadline to track the decaying tail

// Deliberate recoil-control error state (GUI "error" settings). Re-seeded each spray so
// two sprays never receive the same wander.
inline uint32_t g_rcsErrSeed = 0x51A3C0DEu;
inline uint32_t g_rcsErrFrame = 0u;
inline float    g_rcsErrTime = 0.f;
inline int      g_rcsPrevShots = 0;

// Last mouse counts emitted (our output), fed to the NN feature vector next frame.
inline int g_lastMouseX = 0;
inline int g_lastMouseY = 0;

// Gate state lives here (one owner per module); Triggerbot keeps its own instance.
inline Silenzio::VisibilityGate::Gate g_gate;
inline bool g_maskUnavailable = false;

inline void Reset() {
    g_errX = g_errY = 0.f;
    g_lastTarget = -1;
    g_oldPunchX = g_oldPunchY = 0.f;
    g_punchTracking = false;
    g_rcsTailUntil = 0.0;
    g_rcsErrSeed = 0x51A3C0DEu;
    g_rcsErrFrame = 0u;
    g_rcsErrTime = 0.f;
    g_rcsPrevShots = 0;
    g_lastMouseX = g_lastMouseY = 0;
    g_gate.Reset();
    g_maskUnavailable = false;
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
        b.ok = true;
        b.sx = p.boneSx[i];
        b.sy = p.boneSy[i];
        b.w  = Silenzio::AimMath::ClipW(&vm.m[0][0], p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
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

// Punch delta in degrees for this frame; advances the stored previous extrapolated punch.
// shotsOut receives the current m_iShotsFired (0 when recoil is off/unavailable).
//
// The game's current punch is PunchAt(baseAngle 0x50, baseVel 0x5C, baseTick 0x48 +
// baseFrac 0x4C, now). Tracking that continuous value keeps the camera steady and lets
// bullets stay grouped in a small area; the raw base-angle snapshot jumps at each shot
// and stays flat between shots, which is what drove the screen down.
inline void RecoilDelta(const Silenzio::Memory::Process& proc,
                        uintptr_t clientBase,
                        uintptr_t localPawn,
                        const RecoilCfg& rc,
                        float& degX, float& degY, int& shotsOut)
{
    degX = degY = 0.f;
    shotsOut = 0;
    if (!localPawn || !rc.enabled || !clientBase) {
        g_oldPunchX = g_oldPunchY = 0.f;
        g_punchTracking = false;
        g_rcsTailUntil = 0.0;
        g_rcsPrevShots = 0;
        return;
    }

    const int shots = proc.Read<int>(localPawn + Silenzio::off::m_iShotsFired);
    shotsOut = shots;
    const double now = NowSeconds();

    if (shots > 0 && shots < rc.startBullet) {
        // Still before the compensated bullet: do not seed the tracker from the
        // accumulated punch (that would apply the whole punch as one giant delta).
        g_oldPunchX = g_oldPunchY = 0.f;
        g_punchTracking = false;
        g_rcsPrevShots = 0;
        return;
    }
    if (shots > 0) {
        g_rcsTailUntil = now + 1.5; // keep following the decaying punch after the spray
    } else {
        if (!g_punchTracking || now > g_rcsTailUntil) {
            g_oldPunchX = g_oldPunchY = 0.f;
            g_punchTracking = false;
            g_rcsPrevShots = 0;
            return;
        }
    }

    // Recoil lives on CCSPlayer_AimPunchServices; the flat pawn punch slot is stale.
    const uintptr_t punchSvc = proc.Read<uintptr_t>(localPawn + Silenzio::off::m_pAimPunchServices);
    if (!Silenzio::GameState::PlausiblePtr(punchSvc)) {
        g_oldPunchX = g_oldPunchY = 0.f;
        g_punchTracking = false;
        shotsOut = 0;
        return;
    }

    Silenzio::PunchState::State ps;
    if (!Silenzio::PunchState::Read(proc, clientBase, punchSvc, ps) || !ps.valid) {
        g_oldPunchX = g_oldPunchY = 0.f;
        g_punchTracking = false;
        shotsOut = 0;
        return;
    }

    // Tail: stop once the decaying punch has reached the engine's cutoff.
    if (shots <= 0 && std::fabs(ps.pitch) <= Silenzio::Punch::kVelocityCutoff &&
        std::fabs(ps.yaw) <= Silenzio::Punch::kVelocityCutoff) {
        g_oldPunchX = g_oldPunchY = 0.f;
        g_punchTracking = false;
        return;
    }

    if (!g_punchTracking) {
        // First tracked frame: seed prev with the current punch and emit no correction.
        g_oldPunchX = ps.pitch;
        g_oldPunchY = ps.yaw;
        g_punchTracking = true;
        return;
    }

    // Punch angle is in degrees and already in view space; apply only the frame delta.
    degX = (ps.yaw - g_oldPunchY) * 2.f * rc.strengthX;
    degY = (ps.pitch - g_oldPunchX) * 2.f * rc.strengthY;
    g_oldPunchX = ps.pitch;
    g_oldPunchY = ps.yaw;
    if (shots <= 0) shotsOut = 0;
}

// Adds the GUI "error" fraction on top of the completed recoil correction. Zero error is
// a strict no-op (the state is not advanced), so 0 stays bit-identical to pure control.
inline void ApplyRecoilError(const RecoilCfg& rc, int shots, float dt,
                             float& degX, float& degY)
{
    const float amp    = std::fabs(rc.errorDeg);
    const float jitter = std::fabs(rc.errorJitter);
    if (shots <= 0 || shots < rc.startBullet || (amp <= 0.f && jitter <= 0.f)) {
        g_rcsPrevShots = shots;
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
                float dt)
{
    using namespace Silenzio::AimMath;

    if (screenW <= 0 || screenH <= 0) return;

    const bool aimOn = cfg.aimbotEnabled &&
                       (cfg.weaponSelected < 0 || cfg.weaponSelected >= Silenzio::OverlayConfig::kWeaponCount ||
                        cfg.aimWeapons[cfg.weaponSelected]);

    const bool keyHeld = aimOn && (GetAsyncKeyState(cfg.aimbotKey) & 0x8000);
    if (!keyHeld) { g_errX = g_errY = 0.f; g_lastTarget = -1; }
    // Flash is part of the hard gate: with the gate on, a flashed local player never aims.
    if (localFlashed && (cfg.gateVisibility || cfg.aimbotFlashCheck)) return;

    // --- visibility gate: one observation per frame keeps the memory fresh ------------
    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    Silenzio::VisibilityGate::Cfg vcfg;
    vcfg.enabled  = cfg.gateVisibility;
    vcfg.memoryMs = cfg.gateMemoryMs;
    vcfg.failOpen = cfg.gateFailOpen;

    Silenzio::VisibilityGate::Sample gateSamples[Silenzio::VisibilityGate::Gate::kMaxEntries];
    int gateCount = 0;
    const auto& players = esp.Players();
    for (const auto& p : players) {
        if (!p.valid || p.health <= 0 || !p.pawn) continue;
        if (gateCount >= Silenzio::VisibilityGate::Gate::kMaxEntries) break;
        gateSamples[gateCount++] = { p.pawn, p.visible, p.boxH };
    }
    if (g_gate.Observe(gateSamples, gateCount, nowMs, vcfg)) {
        Silenzio::Log("visibility gate: spotted mask empty for >5 s — fail-open engaged");
    }
    g_maskUnavailable = g_gate.MaskUnavailable();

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
        const Silenzio::VisibilityGate::Sample s{ p.pawn, p.visible, p.boxH };
        if (vcfg.enabled) return g_gate.Allowed(s, nowMs, vcfg);
        return !cfg.aimbotOnlyVisible || p.visible; // legacy opt-in filter
    };

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], screenW);
    if (focal <= 0.f) return;

    const float fovPx = FovDegToPx(&vm.m[0][0], cfg.aimbotFov, screenW);

    // --- target selection (only while the aim key is held) ---------------------------
    struct Candidate {
        int   pi = -1;
        int   slot = -1;
        float dist = INFINITY;
        float tx = 0.f, ty = 0.f;
        float w = 0.f;
        bool  bones = false;
    };
    constexpr int kMaxCandidates = 32;
    Candidate cands[kMaxCandidates];
    int candCount = 0;

    float targetX = 0.f, targetY = 0.f;
    int   bestIdx = -1;

    if (keyHeld && fovPx > 0.f) {
        for (int pi = 0; pi < (int)players.size(); ++pi) {
            const auto& p = players[pi];
            if (!p.valid || !p.onScreen || p.health <= 0) continue;
            // Hard visibility gate: invisible enemies never reach bone selection.
            if (!Allowed(p)) continue;

            BoneSample bones[kBones];
            FillBones(p, bones, vm);

            float d = INFINITY;
            const int slot = PickBoneForMode(bones, cfg.aimbotHitboxMask, cfg.aimbotBone, cx, cy, d);

            Candidate c;
            c.pi = pi;
            if (slot >= 0 && d < fovPx) {
                const Silenzio::Vec3 wp = (p.hasBones && p.boneOk[slot]) ? p.boneW[slot] : p.head;
                if (SmokeBlocked(wp)) continue;
                c.slot = slot;
                c.dist = d;
                c.tx = bones[slot].sx;
                c.ty = bones[slot].sy;
                c.w = bones[slot].w;
                c.bones = p.hasBones && p.boneOk[slot];
            } else if (slot < 0 && (cfg.aimbotHitboxMask & ZHead) && p.hx > 0.f) {
                // head-dot fallback when bones are unavailable and head zone is enabled
                const float dx = p.hx - cx;
                const float dy = p.hy - cy;
                const float hd = std::sqrt(dx * dx + dy * dy);
                if (!(hd < fovPx)) continue;
                if (SmokeBlocked(p.head)) continue;
                c.slot = -1;
                c.dist = hd;
                c.tx = p.hx;
                c.ty = p.hy;
                c.w = ClipW(&vm.m[0][0], p.head.x, p.head.y, p.head.z);
                c.bones = false;
            } else {
                continue;
            }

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
        targetX = cands[pick].tx;
        targetY = cands[pick].ty;
    }

    if (keyHeld && fovPx > 0.f) {
        // Target switch delay: keep the previous target for a moment before retargeting.
        if (bestIdx >= 0 && cfg.aimbotTargetSwitchDelay > 0.f &&
            g_lastTarget >= 0 && bestIdx != g_lastTarget) {
            const double now = NowSeconds();
            if (g_lastSwitch == 0.0) g_lastSwitch = now;
            if ((now - g_lastSwitch) * 1000.0 < cfg.aimbotTargetSwitchDelay) {
                if (g_lastTarget < (int)players.size()) {
                    const auto& prev = players[g_lastTarget];
                    if (prev.valid && prev.onScreen && Allowed(prev)) {
                        float d = INFINITY;
                        BoneSample bones[kBones];
                        FillBones(prev, bones, vm);
                        const int slot = PickBoneForMode(bones, cfg.aimbotHitboxMask,
                                                         cfg.aimbotBone, cx, cy, d);
                        const Silenzio::Vec3 wp =
                            (slot >= 0 && prev.hasBones && prev.boneOk[slot]) ? prev.boneW[slot] : prev.head;
                        if (slot >= 0 && d < fovPx && !SmokeBlocked(wp)) {
                            targetX = bones[slot].sx;
                            targetY = bones[slot].sy;
                            bestIdx  = g_lastTarget;
                        }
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
    if (cfg.weaponSelected >= 0 && cfg.weaponSelected < Silenzio::OverlayConfig::kRcsWeaponCount) {
        const auto& r = cfg.rcsWeapons[cfg.weaponSelected];
        rcs.enabled     = r.enabled;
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

    float degX = 0.f, degY = 0.f;
    if (bestIdx >= 0) {
        float dx = targetX - cx;
        float dy = targetY - cy;
        const float alpha = SmoothAlpha(cfg.aimbotSmooth, ImGui::GetIO().DeltaTime);
        dx *= alpha;
        dy *= alpha;
        degX = PxToDeg(dx, focal);
        degY = PxToDeg(dy, focal);
    }

    float rcsX = 0.f, rcsY = 0.f;
    int rcsShots = 0;
    RecoilDelta(proc, clientBase, esp.LocalPawn(), rcs, rcsX, rcsY, rcsShots);
    degX += rcsX;
    degY -= rcsY;

    // Optional NN blend (off by default). The analytic extrapolated delta always keeps
    // at least half of the weight, so the NN can never replace or invert it.
    //   comp = (1-k)*analyticDelta + k*predictedNextDelta,  k <= 0.5
    if (cfg.nnRecoil && cfg.nnRecoilStrength > 0.f && rcs.enabled && rf.valid && rf.velOk &&
        rf.shots >= rcs.startBullet && rcsShots >= rcs.startBullet) {
        float dPitch = 0.f, dYaw = 0.f;
        Silenzio::Nn::PredictRecoilDelta(rf, dPitch, dYaw);
        const float k = 0.5f * std::min(1.f, std::max(0.f, cfg.nnRecoilStrength));
        const float predX = dYaw * 2.f * rcs.strengthX;
        const float predY = dPitch * 2.f * rcs.strengthY;
        degX += k * (predX - rcsX);
        degY -= k * (predY - rcsY);
    }

    // GUI-editable deliberate error; 0 = perfect recoil control (strict no-op).
    if (rcs.enabled && rcsShots >= rcs.startBullet)
        ApplyRecoilError(rcs, rcsShots, dt, degX, degY);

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
