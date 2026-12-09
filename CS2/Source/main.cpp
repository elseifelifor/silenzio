// Silenzio CS2 external — entry | C++17 | Windows 10/11

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"
#include "Silenzio/ESP/Chams.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Input.h"

#include <imgui.h>
#include <thread>
#include <chrono>
#include <cmath>
#include <Windows.h>

WNDPROC g_originalWndProc = nullptr;

static bool IsCS2Foreground(DWORD pid) {
    HWND active = GetForegroundWindow();
    if (!active) return false;
    DWORD activePid = 0;
    GetWindowThreadProcessId(active, &activePid);
    return activePid == pid;
}

namespace {

Silenzio::Memory::Process g_proc;
Silenzio::Renderer        g_renderer;
Silenzio::EspSystem       g_esp;

uintptr_t g_clientBase = 0;
Silenzio::Offsets g_offs{};

bool AttachCS2() {
    if (!g_proc.Attach(L"cs2.exe")) {
        Silenzio::Log("cs2.exe not found — waiting");
        return false;
    }
    g_clientBase = g_proc.ModuleBase(L"client.dll");
    const auto clientSize = g_proc.ModuleSize(L"client.dll");
    if (!g_clientBase) return false;

    Silenzio::Offsets dumped{};
    const bool dumpOk = Silenzio::DumpOffsets(g_proc, g_clientBase, clientSize, dumped);
    if (dumpOk && dumped.dwEntityList && dumped.dwViewMatrix && dumped.dwLocalPlayerPawn) {
        g_offs = dumped;
        Silenzio::Log("dynamic offsets ok");
    } else {
        g_offs.dwEntityList      = Silenzio::off::dwEntityList;
        g_offs.dwViewMatrix      = Silenzio::off::dwViewMatrix;
        g_offs.dwLocalPlayerPawn = Silenzio::off::dwLocalPlayerPawn;
        Silenzio::Log("hardcoded offsets");
    }
    return true;
}

// -----------------------------------------------------------------------
// Build EspConfig from OverlayConfig — single point of truth
// -----------------------------------------------------------------------
static Silenzio::EspConfig MakeEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::EspConfig ec;
    ec.enabled       = rc.espEnabled;
    ec.onlyEnemy     = true;                    // always
    ec.onlyVisible   = rc.espOnlyVisible;
    ec.showBox       = rc.espBox;
    ec.showSkeleton  = rc.espSkeleton;
    ec.showHead      = rc.espHead;
    ec.showHealth    = rc.espHealth;
    ec.showName      = rc.espName;
    ec.showWeapon    = rc.espWeapon;
    ec.showDistance  = rc.espDistance;
    ec.showArmor     = rc.espArmor;
    ec.showSnapline  = false;
    // *** FOV CIRCLE FIX — was never set ***
    ec.showFovCircle = rc.aimbotDrawFov;
    ec.fovRadius     = rc.aimbotFov;
    for (int i = 0; i < 4; ++i) ec.fovColor[i] = rc.accentColor[i];
    for (int i = 0; i < 4; ++i) {
        ec.espColor[i]      = rc.espBoxColor[i];
        ec.skelColor[i]     = rc.espSkelColor[i];
        ec.nameColor[i]     = rc.espNameColor[i];
        ec.weaponColor[i]   = rc.espWeaponColor[i];
        ec.chamsColor[i]    = rc.chamsVisColor[i];
        ec.chamsOccColor[i] = rc.chamsOccColor[i];
    }
    ec.showChams = rc.chamsEnabled;
    ec.chamsMode = rc.chamsVisStyle;
    return ec;
}

// -----------------------------------------------------------------------
// Triggerbot
// Fix: zone-based hit check instead of single bone point
//      mask bits: 1=Head 2=Body 4=Legs 8=Arms
//      always only-visible (spotted=true required)
// -----------------------------------------------------------------------
static bool s_lmbDown = false;
static void TriggerFire(bool down) {
    if (s_lmbDown == down) return;
    s_lmbDown = down;
    INPUT inp{};
    inp.type       = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

static bool CrosshairOnTarget(const Silenzio::EspSystem& esp,
                               int mask, int W, int H)
{
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen) continue;
        // Visibility is optional. The ESP visibility bit is version-sensitive
        // and must not disable triggerbot unless the user enabled the filter.
        if (!std::isfinite(p.hx) || !std::isfinite(p.hy)) continue;
        if (p.boxW < 1.f || p.boxH < 1.f) continue;

        const float bx  = p.hx - p.boxW * 0.5f;
        const float by  = p.hy;              // top of box
        const float bw  = p.boxW;
        const float bh  = p.boxH;

        // cursor must be inside box X span
        if (cx < bx || cx > bx + bw) continue;

        // vertical regions as fraction of box height
        // head: 0–22%  body: 22–65%  legs: 65–100%  arms: 20–62% (wide)
        struct Zone { int bit; float y0; float y1; };
        static constexpr Zone zones[] = {
            { 1, 0.00f, 0.22f },   // head
            { 2, 0.22f, 0.65f },   // body
            { 4, 0.65f, 1.00f },   // legs
            { 8, 0.18f, 0.62f },   // arms (overlaps body/chest)
        };

        for (const auto& z : zones) {
            if (!(mask & z.bit)) continue;
            const float zy0 = by + bh * z.y0;
            const float zy1 = by + bh * z.y1;
            if (cy >= zy0 && cy <= zy1) return true;
        }
    }
    return false;
}

struct TriggerState {
    bool  firing     = false;
    float delayTimer = 0.f;
    float cooldown   = 0.f;
};
static TriggerState g_trig;

static void UpdateTrigger(const Silenzio::OverlayConfig& cfg,
                           const Silenzio::EspSystem& esp,
                           int W, int H, float dt)
{
    if (!cfg.triggerMaster || !IsCS2Foreground(g_proc.Pid())) {
        TriggerFire(false);
        g_trig = {};
        return;
    }

    // don't override player's own click
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        g_trig.firing = false; g_trig.delayTimer = 0.f; g_trig.cooldown = 0.f;
        return;
    }

    if (g_trig.cooldown > 0.f) {
        g_trig.cooldown -= dt;
        if (g_trig.cooldown > 0.f) { TriggerFire(false); return; }
    }

    // get config for currently selected weapon
    const int sel = cfg.triggerSelected;
    const float delayBefore =
        (sel >= 0 && sel < Silenzio::OverlayConfig::kTrigWeaponCount)
        ? cfg.triggerWeapons[sel].delayBeforeMs : 0.f;
    const float delayAfter =
        (sel >= 0 && sel < Silenzio::OverlayConfig::kTrigWeaponCount)
        ? cfg.triggerWeapons[sel].delayAfterMs : 50.f;

    const bool onTarget = CrosshairOnTarget(esp, cfg.triggerHitboxMask, W, H);

    if (onTarget) {
        if (!g_trig.firing) {
            if (g_trig.delayTimer <= 0.f) g_trig.delayTimer = delayBefore / 1000.f;
            g_trig.delayTimer -= dt;
            if (g_trig.delayTimer > 0.f) return;
            TriggerFire(true);
            g_trig.firing = true;
        }
    } else {
        if (g_trig.firing) {
            TriggerFire(false);
            g_trig.firing = false;
            g_trig.cooldown = delayAfter / 1000.f;
        }
        g_trig.delayTimer = 0.f;
    }
}

} // namespace

namespace Silenzio {
bool Init() { return true; }
void Shutdown() {
    TriggerFire(false);
    g_renderer.Destroy();
    g_proc.Close();
    Log("shutdown");
}
} // namespace Silenzio

int main() {
    using namespace Silenzio;
    using clock = std::chrono::steady_clock;

    if (!Init()) return 1;
    if (!g_renderer.Create(L"Silenzio")) { Shutdown(); return 1; }

    HWND overlayHwnd = g_renderer.Hwnd();
    if (overlayHwnd)
        g_originalWndProc = (WNDPROC)SetWindowLongPtrW(
            overlayHwnd, GWLP_WNDPROC, (LONG_PTR)Input::WndProcHook);

    if (g_renderer.Device()) Chams::InitDeviceObjects(g_renderer.Device());

    bool attached      = false;
    auto lastAttachTry = clock::now() - std::chrono::seconds(2);
    auto lastFrame     = clock::now();

    while (g_renderer.Pump()) {
        const auto now = clock::now();
        const float dt = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;

        if (!attached) {
            if (now - lastAttachTry >= std::chrono::seconds(1)) {
                lastAttachTry = now;
                attached = AttachCS2();
            }
        } else if (!g_proc.IsAttached()) {
            g_proc.Close(); g_clientBase = 0; attached = false; Log("cs2 lost");
        }

        const EspConfig ecfg = MakeEspConfig(g_renderer.cfg);

        if (attached) {
            g_esp.Update(g_proc, g_clientBase, ecfg, g_offs);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

            if (ecfg.showChams)
                g_esp.ApplyChams(g_proc, g_clientBase, ecfg, g_offs);

            UpdateTrigger(g_renderer.cfg, g_esp,
                          g_renderer.Width(), g_renderer.Height(), dt);

            if (IsCS2Foreground(g_proc.Pid()))
                Aimbot::Run(g_esp, g_renderer.cfg,
                            g_renderer.Width(), g_renderer.Height());

            // second project — latest matrix, zero-lag ESP
            g_esp.RefreshViewMatrix(g_proc, g_clientBase, g_offs);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());
        }

        g_renderer.BeginFrame();
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        if (attached && IsCS2Foreground(g_proc.Pid()))
            g_esp.Draw(draw, g_renderer.Width(), g_renderer.Height(), ecfg);
        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
