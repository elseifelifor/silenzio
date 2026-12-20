#pragma once
// Silenzio — RecoilModel.h : module A feature extraction + inference.
//
// Features come only from verified / sanity-checked values:
//   shots      m_iShotsFired (0x1EE8, verified live)
//   punchX/Y   current extrapolated punch (PunchAt of predictable base state at game now)
//   velX/Y     current decayed punch velocity deg/s, velOk=false if unavailable
//   dt/sens/fovAdjust/weaponDef/last mouse counts — from the caller / verified offsets
//
// Label (during recording) is punch[t+1] - punch[t]; the model predicts that delta, so the
// aimbot can compensate the next punch increment instead of reacting one frame late.
// The analytic PunchAt path in Aimbot::RecoilDelta is authoritative; NN only blends when
// explicitly enabled.

#include <cmath>
#include <cstdint>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Misc/PunchState.h"
#include "Silenzio/Nn/Nn.h"
#include "Silenzio/Nn/NnWeights.h"

namespace Silenzio {
namespace Nn {

struct RecoilFrame {
    bool  valid = false;
    int   shots = 0;
    float punchX = 0.f, punchY = 0.f;
    float velX = 0.f, velY = 0.f;
    bool  velOk = false;
    float dt = 0.f, sens = 0.f, fovAdjust = 1.f;
    int   weaponDef = 0;
    float mouseDX = 0.f, mouseDY = 0.f;
};

// Reads one recoil frame; returns false when the local pawn is not firing or any verified
// value fails its sanity check.
inline bool ReadRecoilFrame(const Memory::Process& proc, uintptr_t clientBase,
                            uintptr_t localPawn, uintptr_t entityList, float dt,
                            float sens, float fovAdjust, float mouseDX, float mouseDY,
                            RecoilFrame& out) {
    out = {};
    if (!GameState::PlausiblePtr(localPawn)) return false;

    int shots = 0;
    if (!GameState::ReadChecked(proc, localPawn + bo::m_iShotsFired, shots)) return false;
    if (shots <= 0 || shots > 1000) return false;

    const uintptr_t punchSvc = proc.Read<uintptr_t>(localPawn + bo::m_pAimPunchServices);
    if (!GameState::PlausiblePtr(punchSvc)) return false;

    PunchState::State ps;
    if (!PunchState::Read(proc, clientBase, punchSvc, ps) || !ps.valid) return false;

    out.valid = true;
    out.shots = shots;
    out.punchX = ps.pitch;
    out.punchY = ps.yaw;
    out.velX = ps.curVelPitch;
    out.velY = ps.curVelYaw;
    out.velOk = ps.velOk;
    out.dt = dt;
    out.sens = sens;
    out.fovAdjust = fovAdjust;
    out.weaponDef = GameState::ReadActiveWeaponDefIndex(proc, entityList, localPawn);
    out.mouseDX = mouseDX;
    out.mouseDY = mouseDY;
    return true;
}

// Output: out[0] = predicted dPunchX (pitch), out[1] = predicted dPunchY (yaw), degrees.
inline void PredictRecoilDelta(const RecoilFrame& f, float out[kRecoilOut]) {
    RecoilInputs in;
    in.shots = static_cast<float>(f.shots);
    in.punchX = f.punchX;
    in.punchY = f.punchY;
    in.velX = f.velX;
    in.velY = f.velY;
    in.dt = f.dt;
    in.sens = f.sens;
    in.fovAdjust = f.fovAdjust;
    in.weaponDef = static_cast<float>(f.weaponDef);
    in.mouseDX = f.mouseDX;
    in.mouseDY = f.mouseDY;
    in.velOk = f.velOk;

    float x[kRecoilIn];
    EncodeRecoil(in, x);
    NnWeights::kRecoil.Forward(x, out);
}

inline void PredictRecoilDelta(const RecoilFrame& f, float& dPitch, float& dYaw) {
    float out[kRecoilOut]{};
    PredictRecoilDelta(f, out);
    dPitch = out[0];
    dYaw = out[1];
}

} // namespace Nn
} // namespace Silenzio
