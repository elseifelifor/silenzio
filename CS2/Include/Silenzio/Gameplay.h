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
#include "Silenzio/Combat/TeamFilter.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Config/TrustedMode.h"
#include "Silenzio/Config/WeaponProfiles.h"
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

// Unified bind variant: Hold/Toggle per KeyBind; unbound = enabled rule.
// Disabling a feature clears its toggle state so it cannot come back stuck on.
inline bool FeatOn(bool enabled, BindSlot slot, const KeyBind& bind) {
    if (!enabled) {
        ResetKeyBindState(KeyBindStateFor(slot));
        return false;
    }
    return EvalKeyBind(slot, bind);
}

inline EspConfig MakeEspConfig(const OverlayConfig& rc, const Matrix4x4& vm, int screenW) {
    EspConfig ec;
    ec.enabled       = FeatOn(rc.espEnabled, BindSlot::Esp, rc.bindEsp);
    ec.localTeam     = 0; // filled by EspSystem::Update
    {
        const bool onlyVisKey = EvalKeyBind(BindSlot::EspOnlyVisible, rc.bindEspOnlyVisible);
        ec.onlyVisible = Silenzio::TrustedMode::EffectiveEspOnlyVisible(
            rc.espOnlyVisible && onlyVisKey, rc.trustedMode);
    }
    ec.showBox       = rc.espBox;
    ec.showSkeleton  = rc.espSkeleton;
    ec.showHead      = rc.espHead;
    ec.showHealth    = rc.espHealth;
    ec.showName      = rc.espName;
    ec.showWeapon    = rc.espWeapon;
    ec.showDistance  = rc.espDistance;
    ec.showSnapline  = rc.espSnapline; // restored (was forced off)
    ec.boxStyle      = rc.espBoxStyle;
    ec.tracerStyle   = rc.espTracerStyle;
    ec.showTracers   = rc.espTracers;
    ec.trackerDot    = rc.espTrackerDot;
    ec.useVisColors  = rc.espUseVisColors;
    ec.showArmor     = rc.espArmor;
    ec.showFlags     = rc.espFlags;
    ec.healthPlacement = EspHealthLeft; // fixed anchor; offset dragged in preview
    ec.healthStyle     = rc.espHealthStyle;
    // FOV circle radius comes from the same AimMath conversion the aimbot uses.
    ec.showFovCircle = rc.aimbotDrawFov;
    ec.fovRadiusPx   = AimMath::FovDegToPx(&vm.m[0][0], rc.aimbotFov, screenW);
    for (int i = 0; i < 4; ++i) ec.fovColor[i] = rc.accentColor[i];
    for (int i = 0; i < 4; ++i) {
        ec.espColor[i]      = rc.espBoxColor[i];
        ec.espOccColor[i]   = rc.espOccColor[i];
        ec.skelColor[i]     = rc.espSkelColor[i];
        ec.skelOccColor[i]  = rc.espSkelOccColor[i];
        ec.trackerColor[i]  = rc.espTrackerColor[i];
        ec.trackerOccColor[i] = rc.espTrackerColor[i];
        ec.nameColor[i]     = rc.espNameColor[i];
        ec.weaponColor[i]   = rc.espWeaponColor[i];
        ec.chamsColor[i]    = rc.chamsVisColor[i];
        ec.chamsOccColor[i] = rc.chamsOccColor[i];
    }
    ec.showChams        = FeatOn(rc.chamsEnabled, BindSlot::Chams, rc.bindChams);
    ec.chamsMode        = rc.chamsVisStyle;
    ec.chamsOccMode     = rc.chamsOccStyle;
    ec.showWeaponWorld  = rc.espWeaponWorld;
    ec.showWeaponBox    = rc.espWeaponBox;
    ec.showWeaponDist   = rc.espWeaponDist;
    ec.showWeaponName   = rc.espWeaponName;
    for (int i = 0; i < 4; ++i) ec.weaponWorldColor[i] = rc.espWeaponWorldColor[i];
    ec.layout       = rc.espLayout;
    LockEspEnemyBox(ec.layout);
    ec.weaponLayout = rc.espWeaponLayout;
    ec.soundEsp           = FeatOn(rc.soundEsp, BindSlot::SoundEsp, rc.bindSoundEsp);
    ec.soundEspChamsBurst = rc.soundEspChamsBurst;
    ec.soundEspMaxDist    = rc.soundEspMaxDist;
    ec.soundEspMinSpeed   = rc.soundEspMinSpeed;
    ec.soundEspRadius     = rc.soundEspRadius;
    ec.soundEspDuration   = rc.soundEspDuration;
    ec.soundEspThickness  = rc.soundEspThickness;
    ec.soundEspRingCount  = rc.soundEspRingCount;
    ec.soundEspFill       = rc.soundEspFill;
    ec.soundEspStyle      = rc.soundEspStyle;
    ec.soundEspFadeIn     = rc.soundEspFadeIn;
    ec.soundEspStartScale = rc.soundEspStartScale;
    ec.soundEspEndScale   = rc.soundEspEndScale;
    ec.soundEspStagger    = rc.soundEspStagger;
    for (int i = 0; i < 4; ++i) ec.soundEspColor[i] = rc.soundEspColor[i];
    return ec;
}

// Chams: CS2 resets m_iGlowType every ~190 ms (measured), so the glow writer thread
// re-applies the target list built here each frame.
//
// Style -> real glow mode (only 1 and 3 render on this build):
//   0 Flat      type 3, colour as chosen
//   1 Shaded    type 3, colour darkened (reads as a flatter, dimmer fill)
//   2 Wire      type 1, outline only
//   3 Glow      type 3, flashing (pulse)
//   4 Metallic  type 3, colour lifted toward white
inline void UpdateChams(EspSystem& esp, const EspConfig& ecfg) {
    static bool chamsWasOn = false;
    if (!ecfg.showChams) {
        if (chamsWasOn) {
            esp.SetGlowTargets({});
            chamsWasOn = false;
        }
        return;
    }

    auto clamp01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };

    std::vector<GlowTarget> targets;
    targets.reserve(16);
    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0 || !p.pawn) continue;
        if (ecfg.onlyVisible && !p.visible) continue;
        const bool  visible = p.visible;
        const int   style   = visible ? ecfg.chamsMode : ecfg.chamsOccMode;
        const float* col    = visible ? ecfg.chamsColor : ecfg.chamsOccColor;

        int   type     = 3;
        bool  flashing = false;
        float r = col[0], g = col[1], b = col[2];

        switch (style) {
        case 1:                       // shaded — dimmer fill
            r *= 0.78f; g *= 0.78f; b *= 0.78f;
            break;
        case 2:                       // wire — outline only
            type = 1;
            break;
        case 3:                       // glow — pulsing fill
            flashing = true;
            r = clamp01(r * 1.20f); g = clamp01(g * 1.20f); b = clamp01(b * 1.20f);
            break;
        case 4:                       // metallic — washed-out fill
            r = clamp01(r * 0.70f + 0.28f);
            g = clamp01(g * 0.70f + 0.28f);
            b = clamp01(b * 0.70f + 0.28f);
            break;
        default:                      // flat
            break;
        }

        GlowTarget t;
        t.pawn     = p.pawn;
        t.type     = type;
        t.flashing = flashing;
        t.r = clamp01(r);
        t.g = clamp01(g);
        t.b = clamp01(b);
        t.a = (col[3] > 0.f && col[3] <= 1.f) ? col[3] : 1.f;
        targets.push_back(t);
    }
    esp.SetGlowTargets(targets);
    chamsWasOn = true;
}

// Radar: mark live enemies as spotted for the game's own radar. Only the
// m_bSpotted bool is written - never m_bSpottedByMask, because the local bit in
// that mask is the authoritative visibility source for ESP/Aimbot/Triggerbot
// (writing it would make every enemy look visible). Cleared once when off.
inline void UpdateRadar(const EspSystem& esp, const Memory::Process& proc,
                        uintptr_t clientBase, const OverlayConfig& rc,
                        const Offsets& offs) {
    static bool radarWasOn = false;
    const bool on = FeatOn(rc.radarHack, BindSlot::Radar, rc.bindRadar);
    if (on) {
        const int localTeam = esp.LocalTeam();
        if (!esp.Players().empty()) {
            for (const auto& p : esp.Players()) {
                if (!p.valid || p.health <= 0) continue;
                if (!IsEnemyTeam(localTeam, p.team)) continue;
                proc.Write<bool>(p.pawn + bo::m_entitySpottedState + bo::m_bSpotted, true);
            }
            radarWasOn = true;
        }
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
    const bool on = FeatOn(rc.noFlash, BindSlot::NoFlash, rc.bindNoFlash);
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

    // Keep the bhop toggle/edge state updated even while CS2 is unfocused.
    const bool bhopOn = FeatOn(cfg.bhop, BindSlot::Bhop, cfg.bindBhop);

    if (!cs2Foreground) {
        if (strafeKey) { SendKeyUp(strafeKey); strafeKey = 0; }
        return;
    }

    if (bhopOn) {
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
