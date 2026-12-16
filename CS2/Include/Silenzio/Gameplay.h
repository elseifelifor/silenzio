#pragma once
// Silenzio — gameplay helper functions shared by main.cpp.

#include <Windows.h>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <algorithm>
#include <chrono>

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Triggerbot.h"
#include "Silenzio/Misc/Spectators.h"
#include "Silenzio/Misc/GrenadeHelper.h"

namespace Silenzio {

inline bool IsCS2CurrentlyRunning(const Memory::Process& proc) {
    return proc.IsAttached() || FindWindowW(nullptr, L"Counter-Strike 2") != nullptr;
}

// Module active: enabled && (bind == 0 || key held).
inline bool FeatOn(bool enabled, int key) {
    if (!enabled) return false;
    if (key == 0) return true;
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

inline EspConfig MakeEspConfig(const OverlayConfig& rc, const Matrix4x4& vm, int screenW) {
    EspConfig ec;
    ec.enabled       = FeatOn(rc.espEnabled, rc.bindEsp);
    ec.onlyEnemy     = rc.espOnlyEnemy;
    ec.localTeam     = 0; // filled by EspSystem::Update
    ec.onlyVisible   = rc.espOnlyVisible;
    ec.showBox       = rc.espBox;
    ec.showSkeleton  = rc.espSkeleton;
    ec.showHead      = rc.espHead;
    ec.showHealth    = rc.espHealth;
    ec.showName      = rc.espName;
    ec.showWeapon    = rc.espWeapon;
    ec.showDistance  = rc.espDistance;
    ec.showSnapline  = false;
    // FOV circle radius comes from the same AimMath conversion the aimbot uses.
    ec.showFovCircle = rc.aimbotDrawFov;
    ec.fovRadiusPx   = AimMath::FovDegToPx(&vm.m[0][0], rc.aimbotFov, screenW);
    for (int i = 0; i < 4; ++i) ec.fovColor[i] = rc.accentColor[i];
    for (int i = 0; i < 4; ++i) {
        ec.espColor[i]      = rc.espBoxColor[i];
        ec.skelColor[i]     = rc.espSkelColor[i];
        ec.nameColor[i]     = rc.espNameColor[i];
        ec.weaponColor[i]   = rc.espWeaponColor[i];
        ec.chamsColor[i]    = rc.chamsVisColor[i];
        ec.chamsOccColor[i] = rc.chamsOccColor[i];
    }
    ec.showChams        = FeatOn(rc.chamsEnabled, rc.bindChams);
    ec.chamsMode        = rc.chamsVisStyle;
    ec.chamsOccMode     = rc.chamsOccStyle;
    ec.showWeaponWorld  = rc.espWeaponWorld;
    ec.showWeaponBox    = rc.espWeaponBox;
    ec.showWeaponDist   = rc.espWeaponDist;
    ec.showWeaponName   = rc.espWeaponName;
    for (int i = 0; i < 4; ++i) ec.weaponWorldColor[i] = rc.espWeaponWorldColor[i];
    ec.soundEsp           = FeatOn(rc.soundEsp, rc.bindSoundEsp);
    ec.soundEspChamsBurst = rc.soundEspChamsBurst;
    ec.soundEspMaxDist    = rc.soundEspMaxDist;
    ec.soundEspMinSpeed   = rc.soundEspMinSpeed;
    ec.soundEspRadius     = rc.soundEspRadius;
    for (int i = 0; i < 4; ++i) ec.soundEspColor[i] = rc.soundEspColor[i];
    return ec;
}

// Writes glow only for live enemies; reverts everything when chams turns off.
inline void UpdateChams(const EspSystem& esp, const Memory::Process& proc,
                        uintptr_t clientBase, const EspConfig& ecfg,
                        const Offsets& offs) {
    static bool chamsWasOn = false;
    if (ecfg.showChams) {
        esp.ApplyChams(proc, clientBase, ecfg, offs);
        chamsWasOn = true;
    } else if (chamsWasOn) {
        esp.ClearGlow(proc, clientBase, offs);
        chamsWasOn = false;
    }
}

// Radar: set m_bSpotted on enemies while on, clear once when it turns off.
inline void UpdateRadar(const EspSystem& esp, const Memory::Process& proc,
                        uintptr_t clientBase, const OverlayConfig& rc,
                        const Offsets& offs) {
    static bool radarWasOn = false;
    const bool on = FeatOn(rc.radarHack, rc.bindRadar);
    if (on) {
        const int localTeam = esp.LocalTeam();
        for (auto& p : esp.Players()) {
            if (!p.valid || p.health <= 0) continue;
            if (localTeam != 0 && p.team == localTeam) continue;
            proc.Write<bool>(p.pawn + off::m_entitySpottedState + off::m_bSpotted, true);
        }
        radarWasOn = true;
    } else if (radarWasOn) {
        esp.ClearSpotted(proc, clientBase, offs);
        radarWasOn = false;
    }
}

// No flash: zero the flash timer on the local pawn, restore it once when turned off.
inline void UpdateNoFlash(const Memory::Process& proc, uintptr_t localPawn,
                          const OverlayConfig& rc) {
    static float savedFlash  = 0.f;
    static bool  flashWasOn  = false;
    const bool on = FeatOn(rc.noFlash, rc.bindNoFlash);
    if (!on) {
        if (flashWasOn && localPawn && savedFlash > 0.f) {
            proc.Write<float>(localPawn + off::m_flFlashDuration, savedFlash);
            savedFlash = 0.f;
        }
        flashWasOn = false;
        return;
    }
    if (!localPawn) return;
    if (!flashWasOn) {
        float cur = 0.f;
        if (proc.Read(localPawn + off::m_flFlashDuration, cur) && cur > 0.f)
            savedFlash = cur;
        flashWasOn = true;
    }
    proc.Write<float>(localPawn + off::m_flFlashDuration, 0.f);
}

// Movement helpers — external SendInput, never touches keys the player physically holds.
inline void SendKeyDown(WORD vk) {
    INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk; SendInput(1, &in, sizeof(INPUT));
}
inline void SendKeyUp(WORD vk) {
    INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk; in.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(INPUT));
}

inline void UpdateMovement(const OverlayConfig& cfg, float dt, bool cs2Foreground) {
    static float bhopCd    = 0.f;
    static float strafeT   = 0.f;
    static float pulseT    = 0.f;
    static bool  strafeLeft = false;
    static WORD  strafeKey  = 0;

    bhopCd  = (std::max)(0.f, bhopCd  - dt);
    strafeT = (std::max)(0.f, strafeT - dt);
    pulseT  = (std::max)(0.f, pulseT  - dt);

    if (!cs2Foreground) {
        if (strafeKey) { SendKeyUp(strafeKey); strafeKey = 0; }
        return;
    }

    if (cfg.bhop) {
        const bool wantJump = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        if (wantJump && bhopCd <= 0.f) {
            SendKeyUp(VK_SPACE);
            SendKeyDown(VK_SPACE);
            bhopCd = 0.045f + (rand() % 20) * 0.001f;
        }
    }

    // Auto-strafe: alternate A/D pulses while Space is held, only while the player
    // is not holding A or D himself.
    if (cfg.autoStrafe) {
        const bool airish = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        const bool userHolds = (GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState('D') & 0x8000);
        if (airish && !userHolds) {
            if (strafeKey && strafeT <= 0.f) { SendKeyUp(strafeKey); strafeKey = 0; }
            if (pulseT <= 0.f) {
                strafeLeft = !strafeLeft;
                const WORD want = strafeLeft ? 'A' : 'D';
                if (want != strafeKey) {
                    if (strafeKey) SendKeyUp(strafeKey);
                    SendKeyDown(want);
                    strafeKey = want;
                }
                pulseT  = 0.03f;
                strafeT = 0.12f + (rand() % 10) * 0.005f;
            }
        } else if (strafeKey) {
            SendKeyUp(strafeKey);
            strafeKey = 0;
        }
    } else if (strafeKey) {
        SendKeyUp(strafeKey);
        strafeKey = 0;
    }
    (void)cfg.autoStop; // auto-stop would require releasing physical keys; not supported
}

} // namespace Silenzio
