#pragma once
// Silenzio - Combat/MeleeRunner.h : Windows runtime pass for knife bot / zeus
// bot. Uses only existing ESP/GameState data and the shared active-CS2 gate;
// input is sent via SendInput pulses, never while the overlay is inactive.

#include <Windows.h>
#include <chrono>
#include <cmath>

#include "Silenzio/ESP/ESP.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/AimMath.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Combat/CombatVisibility.h"
#include "Silenzio/Combat/MeleeBot.h"

namespace Silenzio {
namespace MeleeRunner {

inline Melee::Controller g_ctrl;
inline bool g_lmbDown = false;
inline bool g_rmbDown = false;

inline double NowSec() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

inline void SendButton(bool right, bool down) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    if (right) inp.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
    else inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
    if (right) g_rmbDown = down;
    else g_lmbDown = down;
}

inline void Emit(const Melee::MeleeOutput& out) {
    if (out.lmbDown && !g_lmbDown) SendButton(false, true);
    if (out.lmbUp && g_lmbDown) SendButton(false, false);
    if (out.rmbDown && !g_rmbDown) SendButton(true, true);
    if (out.rmbUp && g_rmbDown) SendButton(true, false);
}

inline void ReleaseAll() {
    if (g_lmbDown) SendButton(false, false);
    if (g_rmbDown) SendButton(true, false);
    Emit(g_ctrl.ForceRelease());
    g_lmbDown = false;
    g_rmbDown = false;
}

inline void Shutdown() {
    ReleaseAll();
}

// Call only while CS2 itself owns focus (combatOk). `activeCs2` is checked again.
inline void Run(const Silenzio::OverlayConfig& cfg,
                const Silenzio::EspSystem& esp,
                const Silenzio::Memory::Process& proc,
                uintptr_t clientBase,
                uintptr_t entityList,
                int W, int H, bool activeCs2)
{
    (void)W; (void)H;
    const uintptr_t localPawn = esp.LocalPawn();
    int def = 0;
    if (activeCs2 && localPawn && entityList && clientBase)
        def = Silenzio::GameState::ReadActiveWeaponDefIndex(proc, entityList, localPawn);
    const bool knifeOn = activeCs2 && cfg.knifeBot && Silenzio::Melee::IsKnifeDef(def);
    const bool zeusOn = activeCs2 && cfg.zeusBot && Silenzio::Melee::IsZeusDef(def);
    if (!knifeOn && !zeusOn) {
        Emit(g_ctrl.Step(NowSec(), Silenzio::Melee::Action::None));
        return;
    }

    // User input always wins: never inject while the user holds a mouse button.
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
        Emit(g_ctrl.Step(NowSec(), Silenzio::Melee::Action::None));
        return;
    }

    const bool flashed = Silenzio::GameState::ReadLocalFlashed(proc, localPawn);
    const Silenzio::Vec3 lo = esp.LocalOrigin();
    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    Silenzio::Melee::Action best = Silenzio::Melee::Action::None;
    float bestDist = 1e9f;
    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0) continue;
        if (!Silenzio::CombatVisibility::CanTarget(true, p.visible, p.visibleDataOk,
                                                   flashed, false, cfg.aimbotFlashCheck, false))
            continue;
        const float dx = p.origin.x - lo.x;
        const float dy = p.origin.y - lo.y;
        const float dz = p.origin.z - lo.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist)) continue;
        const auto ang = Silenzio::AimMath::AnglesToPoint(&vm.m[0][0],
                                                          p.head.x, p.head.y, p.head.z);
        if (!ang.ok || !std::isfinite(ang.angleDeg)) continue;
        Silenzio::Melee::Action a = Silenzio::Melee::Action::None;
        if (knifeOn && cfg.knifeBot) {
            a = Silenzio::Melee::ChooseKnifeAction(true, true, dist, ang.angleDeg,
                                                   static_cast<float>(p.health));
        }
        if (zeusOn && cfg.zeusBot) {
            const auto z = Silenzio::Melee::ChooseZeusAction(true, true, dist,
                                                             ang.angleDeg,
                                                             static_cast<float>(p.health));
            if (z != Silenzio::Melee::Action::None) a = z;
        }
        if (a == Silenzio::Melee::Action::None) continue;
        if (dist < bestDist) { bestDist = dist; best = a; }
    }
    Emit(g_ctrl.Step(NowSec(), best));
}

} // namespace MeleeRunner
} // namespace Silenzio
