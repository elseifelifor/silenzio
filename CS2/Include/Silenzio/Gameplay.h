#pragma once
// Silenzio — gameplay helper functions shared by main.cpp.

#include <Windows.h>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <mutex>
#include <thread>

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
#include "Silenzio/ESP/GameRadar.h"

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

inline bool FeatureBindOn(const OverlayConfig& rc, FeatBind fb, bool enabled) {
    return FeatOn(enabled, FeatureBindSlot(fb), rc.featBinds[static_cast<int>(fb)]);
}

// Applies the per-feature binds to a runtime copy of the config. The stored
// config (and the menu) keeps the user's toggle states; only the effective copy
// used by the frame's runtime is gated by the hold/toggle bind.
inline void ApplyFeatureBinds(OverlayConfig& eff, const OverlayConfig& rc) {
#define SILENZIO_FEAT_APPLY(name, field, ru, en) \
    eff.field = FeatureBindOn(rc, FeatBind::name, rc.field);
    SILENZIO_FEATURE_BIND_LIST(SILENZIO_FEAT_APPLY)
#undef SILENZIO_FEAT_APPLY
    for (int g = 0; g < 6; ++g) {
        eff.matChams[g].visibleEnabled = FeatureBindOn(
            rc, ChamsVisibleBind(g), rc.matChams[g].visibleEnabled);
        eff.matChams[g].hiddenEnabled = FeatureBindOn(
            rc, ChamsHiddenBind(g), rc.matChams[g].hiddenEnabled);
    }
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
    }
    // Regular (glow) chams are removed: MatChams is the only chams renderer.
    // The old dropped-weapon ESP is replaced by the unified Item ESP.
    ec.showWeaponWorld  = false;
    ec.showWeaponBox    = false;
    ec.showWeaponDist   = false;
    ec.showWeaponName   = false;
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

// Radar: makes live enemies appear on the game's own radar. The game clears
// m_bSpotted on its own, so the background worker in ESP/GameRadar re-applies
// it every 5 ms. Only m_bSpotted is written - never m_bSpottedByMask, because
// the local bit in that mask is the authoritative visibility source for
// ESP/Aimbot/Triggerbot (writing it would make every enemy look visible).
inline void UpdateRadar(const EspSystem& esp, const Memory::Process& proc,
                        uintptr_t /*clientBase*/, const OverlayConfig& rc,
                        const Offsets& /*offs*/) {
    // Both the Misc "Radar" switch and the HUD "Radar overlay" widget make the
    // in-game radar show enemies. `rc` here is already the bind-gated copy, so
    // radarOverlay is used directly while radarHack keeps its legacy bind check.
    const bool on = FeatOn(rc.radarHack, BindSlot::Radar, rc.bindRadar) || rc.radarOverlay;
    std::vector<uintptr_t> pawns;
    if (on) {
        for (const auto& p : esp.Players()) {
            if (!p.valid || p.health <= 0 || !p.pawn) continue;
            pawns.push_back(p.pawn);
        }
    }
    GameRadar::Update(proc, on, pawns);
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

// Movement helpers — external SendInput (scan codes) plus a low-level keyboard
// hook in our own process that tells physical keys apart from injected ones.
// This makes null binds possible and keeps quick stop / air strafe from fighting
// keys the player physically holds. True subtick precision needs an injected
// game thread; timings here are frame/tick best-effort.
inline void SendKeyInput(int vk, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof(INPUT));
}
inline void SendKeyDown(WORD vk) { SendKeyInput(static_cast<int>(vk), true); }
inline void SendKeyUp(WORD vk)   { SendKeyInput(static_cast<int>(vk), false); }

namespace MovementExt {

constexpr int   kMoveKeys[4] = { 'W', 'S', 'A', 'D' }; // 0 W, 1 S, 2 A, 3 D
constexpr float kPi = 3.14159265358979f;

struct Shared {
    std::mutex mtx;
    std::atomic<bool> hookReady{false};
    bool physDown[256] = {};
    bool hookHeld[4] = {};
    bool nulled[4] = {};
    std::atomic<bool> nullActive{false};
};

inline Shared& SharedState() { static Shared s; return s; }

inline bool OnMoveKey(int key, bool down) {
    auto& S = SharedState();
    std::lock_guard<std::mutex> lk(S.mtx);
    const int opp = key ^ 1; // W & S, A & D
    const bool repeat = down && S.hookHeld[key];
    S.hookHeld[key] = down;
    if (!S.nullActive.load()) {
        if (!down && S.nulled[key]) { S.nulled[key] = false; return true; }
        return false;
    }
    if (down) {
        if (repeat) return S.nulled[key];
        // Newest key wins, the opposite one is let go while it stays held.
        if (S.hookHeld[opp] && !S.nulled[opp]) {
            S.nulled[opp] = true;
            SendKeyInput(kMoveKeys[opp], false);
        }
        return false;
    }
    // Released while taken over: the game already saw it go up.
    if (S.nulled[key]) { S.nulled[key] = false; return true; }
    // Back to the key still held.
    if (S.hookHeld[opp] && S.nulled[opp]) {
        S.nulled[opp] = false;
        SendKeyInput(kMoveKeys[opp], true);
    }
    return false;
}

inline LRESULT CALLBACK KeyboardHookProc(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION) {
        const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        if (info && !(info->flags & LLKHF_INJECTED)) {
            const int vk = static_cast<int>(info->vkCode);
            const bool down = (wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN);
            {
                auto& S = SharedState();
                std::lock_guard<std::mutex> lk(S.mtx);
                if (vk >= 0 && vk < 256) S.physDown[vk] = down;
            }
            for (int i = 0; i < 4; ++i) {
                if (vk == kMoveKeys[i]) {
                    if (OnMoveKey(i, down)) return 1;
                    break;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

inline void EnsureHook() {
    static std::once_flag once;
    std::call_once(once, []() {
        std::thread([]() {
            HHOOK hook = SetWindowsHookExA(WH_KEYBOARD_LL, KeyboardHookProc,
                                           GetModuleHandleA(nullptr), 0);
            if (!hook) return;
            SharedState().hookReady.store(true);
            MSG msg;
            while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }).detach();
    });
}

inline bool PhysKeyDown(int vk) {
    auto& S = SharedState();
    if (S.hookReady.load()) {
        std::lock_guard<std::mutex> lk(S.mtx);
        return (vk >= 0 && vk < 256) ? S.physDown[vk] : false;
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

inline bool PhysMoveHeld(const bool* counterDown) {
    auto& S = SharedState();
    if (S.hookReady.load()) {
        std::lock_guard<std::mutex> lk(S.mtx);
        for (int i = 0; i < 4; ++i)
            if (S.hookHeld[i]) return true;
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if ((GetAsyncKeyState(kMoveKeys[i]) & 0x8000) && !(counterDown && counterDown[i]))
            return true;
    }
    return false;
}

inline void RestoreNullBinds() {
    auto& S = SharedState();
    bool resend[4] = {};
    {
        std::lock_guard<std::mutex> lk(S.mtx);
        for (int i = 0; i < 4; ++i) {
            if (S.nulled[i]) {
                S.nulled[i] = false;
                if (S.hookHeld[i]) resend[i] = true;
            }
        }
    }
    for (int i = 0; i < 4; ++i)
        if (resend[i]) SendKeyInput(kMoveKeys[i], true);
}

struct PawnState {
    bool  valid = false;
    bool  onGround = false;
    float vx = 0.f, vy = 0.f, vz = 0.f;
    float yaw = 0.f;
};

inline PawnState ReadPawn(const Memory::Process& proc, uintptr_t pawn) {
    PawnState ps;
    if (!pawn) return ps;
    int hp = 0;
    if (!GameState::ReadChecked(proc, pawn + off::m_iHealth, hp) || hp <= 0) return ps;
    uint32_t flags = 0;
    if (!GameState::ReadChecked(proc, pawn + off::m_fFlags, flags)) return ps;
    ps.onGround = (flags & 1u) != 0;
    Vec3 v{};
    if (GameState::ReadChecked(proc, pawn + off::m_vecVelocity, v) &&
        std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
        ps.vx = v.x; ps.vy = v.y; ps.vz = v.z;
    }
    Vec3 ang{};
    if (GameState::ReadChecked(proc, pawn + off::m_angEyeAngles, ang) &&
        std::isfinite(ang.y)) {
        ps.yaw = ang.y;
    }
    ps.valid = true;
    return ps;
}

inline float NormalizeDeg(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}

struct Runtime {
    uintptr_t pawn = 0;
    bool  hadPawn = false;
    bool  prevOnGround = false;
    bool  jumpSent = false;
    bool  bugJumpSent = false;
    float bugJumpTimer = 0.f;
    bool  duckSent = false;
    int   strafeVk = 0;
    bool  counterDown[4] = {};
};

inline Runtime& Rt() { static Runtime r; return r; }

inline void ReleaseAllKeys(Runtime& rt) {
    if (rt.jumpSent) { SendKeyInput(VK_SPACE, false); rt.jumpSent = false; }
    if (rt.bugJumpSent) { SendKeyInput(VK_SPACE, false); rt.bugJumpSent = false; }
    if (rt.duckSent) { SendKeyInput(VK_CONTROL, false); rt.duckSent = false; }
    if (rt.strafeVk) { SendKeyInput(rt.strafeVk, false); rt.strafeVk = 0; }
    for (int i = 0; i < 4; ++i) {
        if (rt.counterDown[i]) {
            SendKeyInput(kMoveKeys[i], false);
            rt.counterDown[i] = false;
        }
    }
    rt.bugJumpTimer = 0.f;
}

} // namespace MovementExt

inline void UpdateMovement(const OverlayConfig& cfg, const Memory::Process& proc,
                           uintptr_t localPawn, float dt, bool cs2Foreground) {
    using namespace MovementExt;
    EnsureHook();
    auto& S = SharedState();
    auto& rt = Rt();
    const float d = (dt > 0.f && dt <= 0.1f) ? dt : 0.f;

    const bool activeGame = cs2Foreground && !cfg.showMenu;
    const PawnState ps = (activeGame && localPawn) ? ReadPawn(proc, localPawn) : PawnState{};

    // Null binds only work in game (CS2 focused, menu closed, player alive).
    const bool nullWanted = activeGame && cfg.nullBinds && ps.valid;
    if (S.nullActive.load() && !nullWanted) {
        RestoreNullBinds();
        S.nullActive.store(false);
    } else if (nullWanted) {
        S.nullActive.store(true);
    }

    if (!activeGame) {
        if (rt.jumpSent || rt.bugJumpSent || rt.duckSent || rt.strafeVk ||
            rt.counterDown[0] || rt.counterDown[1] || rt.counterDown[2] || rt.counterDown[3])
            ReleaseAllKeys(rt);
        rt.pawn = 0;
        rt.hadPawn = false;
        rt.prevOnGround = false;
        return;
    }
    if (localPawn != rt.pawn) {
        ReleaseAllKeys(rt);
        rt.pawn = localPawn;
        rt.hadPawn = false;
        rt.prevOnGround = false;
    }

    const bool spacePhys = PhysKeyDown(VK_SPACE);
    const bool ctrlPhys  = PhysKeyDown(VK_CONTROL);
    const bool movePhys  = PhysMoveHeld(rt.counterDown);

    // ---- Jump bug landing jump: release the tap shortly after ----
    if (rt.bugJumpTimer > 0.f) {
        rt.bugJumpTimer -= d;
        if (rt.bugJumpTimer <= 0.f && rt.bugJumpSent) {
            SendKeyInput(VK_SPACE, false);
            rt.bugJumpSent = false;
        }
    }

    // ---- Bunny hop: hold jump on the ground, release in the air ----
    const bool bhopOn = FeatOn(cfg.bhop, BindSlot::Bhop, cfg.bindBhop) && ps.valid;
    if (bhopOn && spacePhys) {
        const bool wantJump = ps.onGround;
        if (wantJump != rt.jumpSent) {
            SendKeyInput(VK_SPACE, wantJump);
            rt.jumpSent = wantJump;
        }
    } else if (rt.jumpSent) {
        SendKeyInput(VK_SPACE, false);
        rt.jumpSent = false;
    }

    // ---- Air strafe: in the air hold A/D toward the view ----
    int wantStrafe = 0;
    if (cfg.autoStrafe && ps.valid && !ps.onGround && !spacePhys && !movePhys) {
        const float hspeed = std::sqrt(ps.vx * ps.vx + ps.vy * ps.vy);
        if (hspeed > 30.f) {
            const float flight = std::atan2(ps.vy, ps.vx) * (180.f / kPi);
            const float diff = NormalizeDeg(ps.yaw - flight);
            if (rt.strafeVk == 'A' || rt.strafeVk == 'D') {
                // Hysteresis so the side does not flap every frame.
                if (diff > 4.f) wantStrafe = 'A';
                else if (diff < -4.f) wantStrafe = 'D';
                else wantStrafe = rt.strafeVk;
            } else {
                wantStrafe = (diff >= 0.f) ? 'A' : 'D';
            }
        }
    }
    if (wantStrafe != rt.strafeVk) {
        if (rt.strafeVk) SendKeyInput(rt.strafeVk, false);
        if (wantStrafe) SendKeyInput(wantStrafe, true);
        rt.strafeVk = wantStrafe;
    }

    // ---- Quick stop: on the ground counter-strafe opposite to velocity ----
    const bool quickOn = cfg.autoStop && ps.valid && ps.onGround && !spacePhys && !movePhys;
    if (quickOn) {
        const float yaw = ps.yaw * (kPi / 180.f);
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        const float forward = ps.vx * cy + ps.vy * sy;
        const float right   = ps.vx * sy - ps.vy * cy;
        auto drive = [&](int idx, float against) {
            const bool pressed = rt.counterDown[idx];
            if (!pressed) {
                if (against > 15.f) {
                    rt.counterDown[idx] = true;
                    SendKeyInput(kMoveKeys[idx], true);
                }
            } else if (against < 3.f) {
                rt.counterDown[idx] = false;
                SendKeyInput(kMoveKeys[idx], false);
            }
        };
        drive(1, forward);   // moving forward -> hold S (Back)
        drive(0, -forward);  // moving back    -> hold W (Forward)
        drive(2, right);     // moving right   -> hold A (Left)
        drive(3, -right);    // moving left    -> hold D (Right)
    } else {
        for (int i = 0; i < 4; ++i) {
            if (rt.counterDown[i]) {
                rt.counterDown[i] = false;
                SendKeyInput(kMoveKeys[i], false);
            }
        }
    }

    // ---- Jump bug (external approximation): duck while falling, jump on landing ----
    const bool bugOn = cfg.jumpBug && ps.valid;
    const bool landed = ps.valid && rt.hadPawn && !rt.prevOnGround && ps.onGround;
    if (!bugOn) {
        if (rt.duckSent) { SendKeyInput(VK_CONTROL, false); rt.duckSent = false; }
    } else {
        const bool falling = !ps.onGround && ps.vz < -40.f;
        if (falling && !ctrlPhys) {
            if (!rt.duckSent) { SendKeyInput(VK_CONTROL, true); rt.duckSent = true; }
        } else if (ps.onGround && landed && rt.duckSent) {
            SendKeyInput(VK_CONTROL, false);
            rt.duckSent = false;
            if (!rt.jumpSent && !rt.bugJumpSent) {
                SendKeyInput(VK_SPACE, true);
                rt.bugJumpSent = true;
                rt.bugJumpTimer = 0.035f;
            }
        } else if (rt.duckSent && !falling) {
            if (!ctrlPhys) SendKeyInput(VK_CONTROL, false);
            rt.duckSent = false;
        }
    }

    if (ps.valid) {
        rt.prevOnGround = ps.onGround;
        rt.hadPawn = true;
    }
}

} // namespace Silenzio
