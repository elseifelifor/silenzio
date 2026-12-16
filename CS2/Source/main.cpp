// Silenzio CS2 external — entry | C++17 | Windows 10/11

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"
#include "Silenzio/ESP/Chams.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Triggerbot.h"
#include "Silenzio/Misc/GrenadeHelper.h"
#include "Silenzio/Misc/Spectators.h"
#include "Silenzio/Input.h"

#include <imgui.h>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>
#include <cstdlib>
#include <algorithm>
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
// Module active: enabled && (bind==0 || key held)
static bool FeatOn(bool enabled, int key) {
    if (!enabled) return false;
    if (key == 0) return true;
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

static Silenzio::EspConfig MakeEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::EspConfig ec;
    ec.enabled       = FeatOn(rc.espEnabled, rc.bindEsp);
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
    ec.showChams    = FeatOn(rc.chamsEnabled, rc.bindChams);
    ec.chamsMode    = rc.chamsVisStyle;
    ec.chamsOccMode = rc.chamsOccStyle;
    // Sound ESP
    ec.soundEsp           = FeatOn(rc.soundEsp, rc.bindSoundEsp);
    ec.soundEspChamsBurst = rc.soundEspChamsBurst;
    ec.soundEspMaxDist    = rc.soundEspMaxDist;
    ec.soundEspMinSpeed   = rc.soundEspMinSpeed;
    ec.soundEspRadius     = rc.soundEspRadius;
    for (int i = 0; i < 4; ++i) ec.soundEspColor[i] = rc.soundEspColor[i];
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
    // pulsed trigger: one click cycles, not hold-until-mag-empty
    // works with RCS (RCS runs while LMB is down during the pulse)
    if (!cfg.triggerMaster) {
        if (g_trig.firing) Triggerbot::Shutdown();
    TriggerFire(false);
        g_trig.firing = false;
        g_trig.cooldown = 0.f;
        g_trig.delayTimer = 0.f;
        return;
    }

    const bool keyHeld = (GetAsyncKeyState(cfg.triggerKey) & 0x8000) != 0;
    if (!keyHeld) {
        if (g_trig.firing) Triggerbot::Shutdown();
    TriggerFire(false);
        g_trig.firing = false;
        g_trig.delayTimer = 0.f;
        return;
    }

    g_trig.cooldown = (std::max)(0.f, g_trig.cooldown - dt);
    if (g_trig.cooldown > 0.f) {
        if (g_trig.firing) { Triggerbot::Shutdown();
    TriggerFire(false); g_trig.firing = false; }
        return;
    }

    const int sel = cfg.triggerSelected;
    const float delayBefore =
        (sel >= 0 && sel < Silenzio::OverlayConfig::kTrigWeaponCount)
        ? cfg.triggerWeapons[sel].delayBeforeMs : 0.f;
    // after-shot gap: use delayAfter, clamped so we don't dump the mag
    float delayAfter =
        (sel >= 0 && sel < Silenzio::OverlayConfig::kTrigWeaponCount)
        ? cfg.triggerWeapons[sel].delayAfterMs : 80.f;
    if (delayAfter < 40.f) delayAfter = 40.f; // min ~40ms between pulses

    const bool onTarget = CrosshairOnTarget(esp, cfg.triggerHitboxMask, W, H);

    if (onTarget) {
        if (!g_trig.firing) {
            if (g_trig.delayTimer <= 0.f) g_trig.delayTimer = delayBefore / 1000.f;
            g_trig.delayTimer -= dt;
            if (g_trig.delayTimer > 0.f) return;
            // pulse: down this frame, up after short hold (~25-45ms)
            TriggerFire(true);
            g_trig.firing = true;
            g_trig.delayTimer = 0.030f + (rand() % 16) * 0.001f; // hold time
        } else {
            g_trig.delayTimer -= dt;
            if (g_trig.delayTimer <= 0.f) {
                Triggerbot::Shutdown();
    TriggerFire(false);
                g_trig.firing = false;
                g_trig.cooldown = delayAfter / 1000.f;
            }
        }
    } else {
        if (g_trig.firing) {
            Triggerbot::Shutdown();
    TriggerFire(false);
            g_trig.firing = false;
        }
        g_trig.delayTimer = 0.f;
    }
}


} // namespace

namespace Silenzio {
bool Init() { return true; }
void Shutdown() {
    Triggerbot::Shutdown();
    TriggerFire(false);
    g_renderer.Destroy();
    g_proc.Close();
    Log("shutdown");
}
} // namespace Silenzio


// -----------------------------------------------------------------------
// Movement helpers — external SendInput (no write to process)
// -----------------------------------------------------------------------
static void SendKeyDown(WORD vk) {
    INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk; SendInput(1, &in, sizeof(INPUT));
}
static void SendKeyUp(WORD vk) {
    INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk; in.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(INPUT));
}

static void UpdateMovement(const Silenzio::OverlayConfig& cfg, float dt) {
    static float bhopCd = 0.f;
    static float stopT  = 0.f;
    static bool  stopHeld = false;
    bhopCd = (std::max)(0.f, bhopCd - dt);
    stopT  = (std::max)(0.f, stopT  - dt);

    // Банихоп: тап Space пока кнопка зажата — легитный темп
    if (cfg.bhop) {
        const bool wantJump = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        if (wantJump && bhopCd <= 0.f) {
            SendKeyUp(VK_SPACE);
            SendKeyDown(VK_SPACE);
            bhopCd = 0.045f + (rand() % 20) * 0.001f; // 45-65ms jitter
        }
    }

    // Автострейф: в воздухе (Space held) лёгкий A/D рывок по направлению мыши
    if (cfg.autoStrafe) {
        static float strafePhase = 0.f;
        const bool airish = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        if (airish) {
            strafePhase += dt * 9.f;
            const bool left = (std::sin(strafePhase) > 0.f);
            // pulse opposite key briefly
            static float pulse = 0.f;
            pulse -= dt;
            if (pulse <= 0.f) {
                SendKeyUp('A'); SendKeyUp('D');
                if (left) SendKeyDown('A'); else SendKeyDown('D');
                pulse = 0.03f;
            }
        } else {
            // release when grounded
            static bool wasAir = false;
            if (wasAir) { SendKeyUp('A'); SendKeyUp('D'); }
            wasAir = airish;
        }
    }

    // Автостоп легит: при зажатом aim-key и движении — короткий отпуск WASD
    if (cfg.autoStop) {
        const int aimKey = cfg.aimbotKey > 0 ? cfg.aimbotKey : VK_XBUTTON1;
        const bool aiming = (GetAsyncKeyState(aimKey) & 0x8000) != 0;
        const bool moving = (GetAsyncKeyState('W')|GetAsyncKeyState('A')|GetAsyncKeyState('S')|GetAsyncKeyState('D')) & 0x8000;
        if (aiming && moving && stopT <= 0.f && !stopHeld) {
            // micro-stop window
            SendKeyUp('W'); SendKeyUp('A'); SendKeyUp('S'); SendKeyUp('D');
            stopHeld = true;
            stopT = 0.055f + (rand() % 15) * 0.001f;
        }
        if (stopHeld && stopT <= 0.f) {
            stopHeld = false;
            // keys return to player physical state next frame via OS
        }
    }
}

// -----------------------------------------------------------------------
// World FX — rain / snow / sparks + kill burst
// -----------------------------------------------------------------------
struct FxParticle {
    float x, y, vx, vy, life, maxLife;
    int   kind; // 0 rain 1 snow 2 spark 3 kill
};
static std::vector<FxParticle> g_fx;
static float g_killFlash = 0.f;
static int   g_lastAlive = -1;

static void SpawnKillBurst(float cx, float cy) {
    for (int i = 0; i < 48; ++i) {
        const float ang = (float)i / 48.f * 6.28318f;
        const float spd = 80.f + (rand() % 160);
        g_fx.push_back({ cx, cy, std::cos(ang)*spd, std::sin(ang)*spd - 40.f,
                         0.55f + (rand()%20)*0.01f, 0.7f, 3 });
    }
    g_killFlash = 0.35f;
}

static void UpdateAndDrawFx(ImDrawList* dl, int W, int H,
                            const Silenzio::OverlayConfig& cfg,
                            const Silenzio::EspSystem& esp, float dt)
{
    if (!dl) return;
    const float inten = cfg.fxIntensity;

    // detect kill: local alive count drop while ESP has data
    int alive = 0;
    for (const auto& p : esp.Players()) if (p.valid && p.health > 0) ++alive;
    if (cfg.fxKillAnim && g_lastAlive >= 0 && alive < g_lastAlive) {
        // burst at screen center of a recently invalid / low-hp player if possible
        float cx = W * 0.5f, cy = H * 0.4f;
        for (const auto& p : esp.Players()) {
            if (p.valid && p.onScreen) { cx = p.hx; cy = p.hy + p.boxH * 0.35f; break; }
        }
        SpawnKillBurst(cx, cy);
    }
    g_lastAlive = alive;

    // seed ambient
    auto seed = [&](int kind, int count) {
        for (int i = 0; i < count; ++i) {
            FxParticle p{};
            p.kind = kind;
            p.x = (float)(rand() % (W + 40) - 20);
            p.y = kind == 2 ? (float)(rand() % H) : -10.f - (rand() % 40);
            if (kind == 0) { // rain
                p.vx = -20.f - (rand()%30); p.vy = 420.f + (rand()%180);
                p.life = p.maxLife = 1.2f + (rand()%40)*0.01f;
            } else if (kind == 1) { // snow
                p.vx = -30.f + (rand()%60); p.vy = 40.f + (rand()%50);
                p.life = p.maxLife = 2.5f + (rand()%50)*0.02f;
            } else { // sparks
                p.vx = -40.f + (rand()%80); p.vy = -20.f - (rand()%40);
                p.life = p.maxLife = 0.6f + (rand()%20)*0.01f;
                p.y = (float)(H - 40 - rand()%120);
            }
            g_fx.push_back(p);
        }
    };
    if (cfg.fxRain  && (int)g_fx.size() < 600) seed(0, (int)(4 * inten));
    if (cfg.fxSnow  && (int)g_fx.size() < 600) seed(1, (int)(3 * inten));
    if (cfg.fxSparks&& (int)g_fx.size() < 600) seed(2, (int)(2 * inten));

    // integrate + draw
    for (size_t i = 0; i < g_fx.size(); ) {
        auto& p = g_fx[i];
        p.life -= dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.kind == 1) p.x += std::sin(p.y * 0.02f) * 12.f * dt;
        if (p.life <= 0.f || p.y > H + 20.f || p.x < -40.f || p.x > W + 40.f) {
            g_fx[i] = g_fx.back(); g_fx.pop_back();
            continue;
        }
        const float a = (p.life / p.maxLife);
        // LWA_COLORKEY kills pure magenta (255,0,255) and low-alpha fringes → pink garbage.
        // Force RGB off the key and keep alpha high enough to not punch through.
        auto col4 = [&](const float c[4], float mul) -> ImU32 {
            int r = (int)(c[0]*255.f);
            int g = (int)(c[1]*255.f);
            int b = (int)(c[2]*255.f);
            int a8 = (int)(c[3]*255.f * mul * inten);
            if (a8 < 40) a8 = 40; // floor so AA fringe never becomes key
            // if near magenta key, nudge green up
            if (r > 200 && b > 200 && g < 40) g = 40;
            if (r > 240 && g < 10 && b > 240) { g = 48; b = 200; }
            return IM_COL32(r, g, b, a8);
        };
        if (p.kind == 0) {
            const ImU32 c = col4(cfg.fxRainColor, a);
            dl->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + p.vx*0.02f, p.y + 14.f), c, 1.4f);
        } else if (p.kind == 1) {
            const ImU32 c = col4(cfg.fxSnowColor, a);
            dl->AddCircleFilled(ImVec2(p.x, p.y), 1.8f + a, c, 6);
        } else if (p.kind == 2) {
            const ImU32 c = col4(cfg.fxSparksColor, a);
            dl->AddCircleFilled(ImVec2(p.x, p.y), 1.6f, c, 5);
        } else { // kill burst — no full-screen wash
            const ImU32 c = col4(cfg.fxKillColor, a);
            dl->AddCircleFilled(ImVec2(p.x, p.y), 2.2f + (1.f-a)*3.f, c, 8);
        }
        ++i;
    }

    if (g_killFlash > 0.f) {
        g_killFlash -= dt;
        // no full-screen fill (was punching magenta key → whole screen pink)
        const float k = (std::max)(0.f, g_killFlash) / 0.35f;
        const float tt = 1.f - k;
        int r = (int)(cfg.fxKillColor[0]*255); if (r > 240) r = 220;
        int g = (int)(cfg.fxKillColor[1]*255); if (g < 20) g = 30;
        int b = (int)(cfg.fxKillColor[2]*255); if (b > 240) b = 180;
        const int aRing = (int)(200.f * k);
        dl->AddCircle(ImVec2(W*0.5f, H*0.4f), 40.f + tt*180.f,
            IM_COL32(r, g, b, aRing), 48, 2.5f);
        dl->AddCircle(ImVec2(W*0.5f, H*0.4f), 20.f + tt*90.f,
            IM_COL32(r, g, b, aRing/2), 32, 1.5f);
    }

    // soft cap
    if (g_fx.size() > 800) g_fx.erase(g_fx.begin(), g_fx.begin() + (g_fx.size()-600));
}



static void DrawCustomCrosshair(ImDrawList* dl, int W, int H, const Silenzio::OverlayConfig& cfg) {
    if (!cfg.crosshairCustom && !cfg.sniperCrosshair) return;
    const float cx = W * 0.5f, cy = H * 0.5f;
    const ImU32 col = IM_COL32(
        (int)(cfg.crosshairColor[0]*255),
        (int)(cfg.crosshairColor[1]*255),
        (int)(cfg.crosshairColor[2]*255),
        (int)(cfg.crosshairColor[3]*255));
    const float s = cfg.crosshairSize;
    const float g = cfg.crosshairGap;
    const float th = cfg.crosshairThick;
    // four lines
    dl->AddLine(ImVec2(cx - g - s, cy), ImVec2(cx - g, cy), col, th);
    dl->AddLine(ImVec2(cx + g, cy), ImVec2(cx + g + s, cy), col, th);
    dl->AddLine(ImVec2(cx, cy - g - s), ImVec2(cx, cy - g), col, th);
    dl->AddLine(ImVec2(cx, cy + g), ImVec2(cx, cy + g + s), col, th);
    dl->AddCircleFilled(ImVec2(cx, cy), 1.2f, col, 8);
}

static float g_hitFlash = 0.f;
static void DrawHitmarker(ImDrawList* dl, int W, int H, float dt, const Silenzio::OverlayConfig& cfg) {
    // crude: detect HP drop of nearest-to-crosshair enemy
    static int lastHp[128];
    static bool inited = false;
    if (!inited) { memset(lastHp, -1, sizeof(lastHp)); inited = true; }
    // hit flash decay
    if (g_hitFlash > 0.f) g_hitFlash = (std::max)(0.f, g_hitFlash - dt * 3.5f);
    if (!cfg.hitmarker) return;
    if (g_hitFlash > 0.f) {
        const float cx = W * 0.5f, cy = H * 0.5f;
        const float a = g_hitFlash;
        const ImU32 col = IM_COL32(255, 255, 255, (int)(a * 230));
        const float o = 4.f + (1.f - a) * 6.f;
        const float len = 8.f;
        dl->AddLine(ImVec2(cx - o - len, cy - o - len), ImVec2(cx - o, cy - o), col, 2.f);
        dl->AddLine(ImVec2(cx + o, cy - o), ImVec2(cx + o + len, cy - o - len), col, 2.f);
        dl->AddLine(ImVec2(cx - o - len, cy + o + len), ImVec2(cx - o, cy + o), col, 2.f);
        dl->AddLine(ImVec2(cx + o, cy + o), ImVec2(cx + o + len, cy + o + len), col, 2.f);
    }
}


// -----------------------------------------------------------------------
// RCS — mouse-move compensation (external, no viewangle write)
// Uses m_aimPunchAngle delta * strength, same approach as Titled-Gui RCS.cs
// -----------------------------------------------------------------------
namespace {
struct RcsState {
    float oldPunchX = 0.f;
    float oldPunchY = 0.f;
    int   lastShots = 0;
};
static RcsState g_rcs;

// schema-ish; FILL from dumper if punch reads zero
static constexpr uintptr_t kAimPunchAngle = 0x16E4; // C_CSPlayerPawn::m_aimPunchAngle (Vec3)
static constexpr uintptr_t kShotsFired    = 0x270C; // m_iShotsFired

static void RunRcsExternal(Silenzio::Memory::Process& proc,
                           uintptr_t localPawn,
                           const Silenzio::OverlayConfig& cfg)
{
    if (!localPawn) return;
    const int sel = cfg.rcsSelected;
    if (sel < 0 || sel >= Silenzio::OverlayConfig::kRcsWeaponCount) return;
    const auto& rc = cfg.rcsWeapons[sel];
    if (!rc.enabled) {
        g_rcs.oldPunchX = g_rcs.oldPunchY = 0.f;
        return;
    }

    // only while attacking (LMB) — works with pulsed trigger too
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
        g_rcs.oldPunchX = g_rcs.oldPunchY = 0.f;
        return;
    }

    const int shots = proc.Read<int>(localPawn + Silenzio::off::m_iShotsFired);
    if (shots <= 1) {
        g_rcs.oldPunchX = g_rcs.oldPunchY = 0.f;
        g_rcs.lastShots = shots;
        return;
    }

    // punch is QAngle-ish: x=pitch, y=yaw
    const float punchX = proc.Read<float>(localPawn + Silenzio::off::m_aimPunchAngle + 0);
    const float punchY = proc.Read<float>(localPawn + Silenzio::off::m_aimPunchAngle + 4);

    const float strY = rc.strengthY / 100.f; // vertical
    const float strX = rc.strengthX / 100.f; // horizontal

    const float dx = (punchY - g_rcs.oldPunchY) * 2.f * strX;
    const float dy = (punchX - g_rcs.oldPunchX) * 2.f * strY;

    // convert angle delta → mouse ticks (approx CS sens curve)
    // 0.022 is default m_yaw; external can't read sens cheaply → fixed scale
    constexpr float kSens = 1.0f;
    constexpr float kYaw  = 0.022f;
    const int mx = (int)(dx / (kYaw * kSens));
    const int my = (int)(-dy / (kYaw * kSens));

    if (mx != 0 || my != 0) {
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = mx;
        in.mi.dy = my;
        in.mi.dwFlags = MOUSEEVENTF_MOVE;
        SendInput(1, &in, sizeof(INPUT));
    }

    g_rcs.oldPunchX = punchX;
    g_rcs.oldPunchY = punchY;
    g_rcs.lastShots = shots;
}
} // namespace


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

            // Radar: force m_bSpotted so enemies show on minimap
            if (FeatOn(g_renderer.cfg.radarHack, g_renderer.cfg.bindRadar)) {
                for (const auto& pl : g_esp.Players()) {
                    if (!pl.valid || pl.health <= 0) continue;
                    // write via entity list again for live pawns
                }
                const uintptr_t entityList = g_proc.Read<uintptr_t>(g_clientBase + g_offs.dwEntityList);
                if (entityList) {
                    for (int i = 1; i < 64; ++i) {
                        const uintptr_t listEntry = g_proc.Read<uintptr_t>(entityList + 0x10 + 8 * (i >> 9));
                        if (!listEntry) continue;
                        const uintptr_t controller = g_proc.Read<uintptr_t>(listEntry + 0x70 * (i & 0x1FF));
                        if (!controller) continue;
                        const uint32_t pawnHandle = g_proc.Read<uint32_t>(controller + Silenzio::off::m_hPlayerPawn);
                        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;
                        const int pawnIdx = (int)(pawnHandle & 0x7FFF);
                        const uintptr_t le2 = g_proc.Read<uintptr_t>(entityList + 0x10 + 8 * (pawnIdx >> 9));
                        if (!le2) continue;
                        const uintptr_t pawn = g_proc.Read<uintptr_t>(le2 + 0x70 * (pawnIdx & 0x1FF));
                        if (!pawn || pawn == g_esp.LocalPawn()) continue;
                        const int hp = g_proc.Read<int>(pawn + Silenzio::off::m_iHealth);
                        if (hp <= 0 || hp > 100) continue;
                        g_proc.Write<bool>(pawn + Silenzio::off::m_entitySpottedState + Silenzio::off::m_bSpotted, true);
                    }
                }
            }

            // No flash — zero flash duration/alpha on local pawn
            if (FeatOn(g_renderer.cfg.noFlash, g_renderer.cfg.bindNoFlash)) {
                const uintptr_t lp = g_esp.LocalPawn();
                if (lp) {
                    // m_flFlashDuration / m_flFlashMaxAlpha (common CS2 layout near 0x1458)
                    g_proc.Write<float>(lp + 0x1458, 0.f); // duration
                    g_proc.Write<float>(lp + 0x145C, 0.f); // max alpha approx
                }
            }

            if (FeatOn(g_renderer.cfg.triggerMaster, g_renderer.cfg.bindTrigger ? g_renderer.cfg.bindTrigger : g_renderer.cfg.triggerKey))
                Triggerbot::Update(g_renderer.cfg, g_esp,
                                    g_renderer.Width(), g_renderer.Height(), dt);

            if (g_renderer.cfg.spectatorList) {
                // localController unknown here — pass 0; still finds observers of local pawn
                Silenzio::Spectators::Update(g_proc, g_clientBase, g_esp.LocalPawn(), 0, g_offs);
            }

            if (IsCS2Foreground(g_proc.Pid())) {
                Aimbot::Run(g_esp, g_renderer.cfg,
                            g_renderer.Width(), g_renderer.Height());
                // RCS on local pawn — mouse compensation, independent of trigger
                RunRcsExternal(g_proc, g_esp.LocalPawn(), g_renderer.cfg);
            }

            // zero-lag: matrix + transforms + project
            g_esp.RefreshViewMatrix(g_proc, g_clientBase, g_offs);
            g_esp.RefreshTransforms(g_proc);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());
        }

        if (attached && IsCS2Foreground(g_proc.Pid())) {
            // movement features respect binds (0 = always when toggled on)
            Silenzio::OverlayConfig mov = g_renderer.cfg;
            mov.bhop       = FeatOn(g_renderer.cfg.bhop, g_renderer.cfg.bindBhop);
            mov.autoStrafe = g_renderer.cfg.autoStrafe;
            mov.autoStop   = g_renderer.cfg.autoStop;
            UpdateMovement(mov, dt);
        }

        // hit detection: any enemy HP decrease while we held attack
        if (attached) {
            static int prevHp[128];
            static bool hpInit = false;
            if (!hpInit) { for (int i=0;i<128;++i) prevHp[i]=-1; hpInit=true; }
            int idx = 0;
            for (const auto& pl : g_esp.Players()) {
                if (!pl.valid) continue;
                const int slot = idx++ & 127;
                if (prevHp[slot] > 0 && pl.health > 0 && pl.health < prevHp[slot])
                    g_hitFlash = 1.f;
                prevHp[slot] = pl.health;
            }
            // Sound ESP → temporary chams override while enemy steps
            if (g_renderer.cfg.soundEsp && g_renderer.cfg.soundEspChamsBurst
                && g_renderer.cfg.chamsEnabled) {
                EspConfig burst = ecfg;
                bool anyStep = false;
                for (const auto& pl : g_esp.Players())
                    if (pl.valid && (pl.isMoving || pl.stepPhase > 0.15f)) { anyStep = true; break; }
                if (anyStep) {
                    burst.showChams = true;
                    // force visible-style so onlyVisible still lights them up briefly
                    g_esp.ApplyChams(g_proc, g_clientBase, burst, g_offs);
                }
            }
        }

        g_renderer.BeginFrame();
        if (attached) {
            ImDrawList* dlBg = ImGui::GetBackgroundDrawList();
            if (FeatOn(g_renderer.cfg.grenadeTrajectory, g_renderer.cfg.bindGrenadeTraj)) {
                const auto& vm = g_esp.ViewMatrix();
                Silenzio::Vec3 lo = g_esp.LocalOrigin();
                // force draw path open while FeatOn already gated
                auto cfgNade = g_renderer.cfg;
                cfgNade.grenadeTrajectory = true;
                Silenzio::GrenadeHelper::Draw(dlBg, vm, lo.x, lo.y, lo.z,
                    g_renderer.Width(), g_renderer.Height(), cfgNade);
                Silenzio::GrenadeHelper::DrawLiveNades(dlBg, g_proc, g_clientBase, g_offs,
                    vm, g_renderer.Width(), g_renderer.Height());
            }
            if (g_renderer.cfg.spectatorList)
                Silenzio::Spectators::Draw(g_renderer.Width(), g_renderer.cfg);
        }
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        if (attached && IsCS2Foreground(g_proc.Pid()))
            g_esp.Draw(draw, g_renderer.Width(), g_renderer.Height(), ecfg);
        // world particles + kill anim always over menu/esp
        UpdateAndDrawFx(draw, g_renderer.Width(), g_renderer.Height(),
                        g_renderer.cfg, g_esp, dt);
        if (attached && IsCS2Foreground(g_proc.Pid()) && !g_renderer.cfg.showMenu) {
            DrawCustomCrosshair(draw, g_renderer.Width(), g_renderer.Height(), g_renderer.cfg);
            DrawHitmarker(draw, g_renderer.Width(), g_renderer.Height(), dt, g_renderer.cfg);
        }
        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
