// Silenzio CS2 external — entry | C++17 | Windows 10/11

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"
#include "Silenzio/ESP/Chams.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Triggerbot.h"
#include "Silenzio/Gameplay.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Misc/BombReader.h"
#include "Silenzio/Input/BindRegistry.h"
#include "Silenzio/Nn/Recorder.h"

#include <imgui.h>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>
#include <cstdlib>
#include <algorithm>
#include <unordered_map>
#include <Windows.h>

using namespace Silenzio;

namespace {

Silenzio::Memory::Process g_proc;
Silenzio::Renderer        g_renderer;
Silenzio::EspSystem       g_esp;

uintptr_t g_clientBase = 0;
size_t    g_clientSize = 0;
Silenzio::Offsets g_offs{};

bool AttachCS2() {
    if (!g_proc.Attach(L"cs2.exe")) {
        Silenzio::Log("cs2.exe not found — waiting");
        return false;
    }
    g_clientBase = g_proc.ModuleBase(L"client.dll");
    g_clientSize = g_proc.ModuleSize(L"client.dll");
    if (!g_clientBase) return false;

    // Per-field: the dumper cannot pattern-find dwLocalPlayerPawn on this build, so a
    // single missing value must not discard the offsets it did find.
    Silenzio::Offsets dumped{};
    Silenzio::DumpOffsets(g_proc, g_clientBase, g_clientSize, dumped);
    g_offs.dwEntityList      = dumped.dwEntityList      ? dumped.dwEntityList      : off::dwEntityList;
    g_offs.dwViewMatrix      = dumped.dwViewMatrix      ? dumped.dwViewMatrix      : off::dwViewMatrix;
    g_offs.dwLocalPlayerPawn = dumped.dwLocalPlayerPawn ? dumped.dwLocalPlayerPawn : off::dwLocalPlayerPawn;

    Silenzio::Log("offsets: entityList=0x%llX viewMatrix=0x%llX localPawn=0x%llX",
                  (unsigned long long)g_offs.dwEntityList,
                  (unsigned long long)g_offs.dwViewMatrix,
                  (unsigned long long)g_offs.dwLocalPlayerPawn);
    // Restart the glow writer on the new process handle / entity list.
    g_esp.StopGlowWriter();
    g_esp.StartGlowWriter(g_proc, g_clientBase, g_offs);
    return true;
}

// -----------------------------------------------------------------------
// RCS now lives inside Aimbot::Run (same degree-space pass as the aim correction).
// -----------------------------------------------------------------------

// Re-checks the entity-list RVA once a local pawn exists. Attach time often happens in
// the CS2 main menu, where there is no pawn to validate against, so a bad pattern hit
// would otherwise keep the whole ESP/aim pipeline blind for the session.
void ValidateEntityListRva() {
    if (!g_clientBase || !g_offs.dwEntityList) return;
    const uintptr_t localPawn =
        g_proc.Read<uintptr_t>(g_clientBase + g_offs.dwLocalPlayerPawn);
    if (!Silenzio::GameState::PlausiblePtr(localPawn)) return;

    auto Resolves = [&](uintptr_t rva) {
        if (!rva) return false;
        const uintptr_t list = Silenzio::GameState::ReadEntityList(g_proc, g_clientBase, rva);
        return Silenzio::GameState::ValidateEntityList(g_proc, list, localPawn);
    };

    if (Resolves(g_offs.dwEntityList)) return;

    for (uintptr_t rva : Silenzio::bo::dwEntityListCandidates) {
        if (!rva || rva == g_offs.dwEntityList || !Resolves(rva)) continue;
        Silenzio::Log("dwEntityList 0x%llX rejected, using 0x%llX",
                      (unsigned long long)g_offs.dwEntityList, (unsigned long long)rva);
        g_offs.dwEntityList = rva;
        return;
    }
}

// -----------------------------------------------------------------------
// World FX — rain / snow / sparks + kill burst
// -----------------------------------------------------------------------
struct FxParticle {
    float x, y, vx, vy, life, maxLife;
    int   kind; // 0 rain 1 snow 2 spark 3 kill
};
std::vector<FxParticle> g_fx;
float g_killFlash = 0.f;
int   g_lastAlive = -1;

void SpawnKillBurst(float cx, float cy) {
    for (int i = 0; i < 48; ++i) {
        const float ang = (float)i / 48.f * 6.28318f;
        const float spd = 80.f + (rand() % 160);
        g_fx.push_back({ cx, cy, std::cos(ang)*spd, std::sin(ang)*spd - 40.f,
                         0.55f + (rand()%20)*0.01f, 0.7f, 3 });
    }
    g_killFlash = 0.35f;
}

void UpdateAndDrawFx(ImDrawList* dl, int W, int H,
                     const Silenzio::OverlayConfig& cfg,
                     const Silenzio::EspSystem& esp, float dt)
{
    if (!dl) return;
    const float inten = cfg.fxIntensity;

    int alive = 0;
    for (const auto& p : esp.Players()) if (p.valid && p.health > 0) ++alive;
    if (cfg.fxKillAnim && g_lastAlive >= 0 && alive < g_lastAlive) {
        float cx = W * 0.5f, cy = H * 0.4f;
        for (const auto& p : esp.Players()) {
            if (p.valid && p.onScreen) { cx = p.hx; cy = p.hy + p.boxH * 0.35f; break; }
        }
        SpawnKillBurst(cx, cy);
    }
    g_lastAlive = alive;

    auto seed = [&](int kind, int count) {
        for (int i = 0; i < count; ++i) {
            FxParticle p{};
            p.kind = kind;
            p.x = (float)(rand() % (W + 40) - 20);
            p.y = kind == 2 ? (float)(rand() % H) : -10.f - (rand() % 40);
            if (kind == 0) {
                p.vx = -20.f - (rand()%30); p.vy = 420.f + (rand()%180);
                p.life = p.maxLife = 1.2f + (rand()%40)*0.01f;
            } else if (kind == 1) {
                p.vx = -30.f + (rand()%60); p.vy = 40.f + (rand()%50);
                p.life = p.maxLife = 2.5f + (rand()%50)*0.02f;
            } else {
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
        auto col4 = [&](const float c[4], float mul) -> ImU32 {
            int r = (int)(c[0]*255.f);
            int g = (int)(c[1]*255.f);
            int b = (int)(c[2]*255.f);
            int a8 = (int)(c[3]*255.f * mul * inten);
            if (a8 < 40) a8 = 40;
            if (r > 200 && b > 200 && g < 40) g = 40;
            if (r > 240 && g < 10 && b > 240) { g = 48; b = 200; }
            return IM_COL32(r, g, b, a8);
        };
        if (p.kind == 0) {
            dl->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + p.vx*0.02f, p.y + 14.f), col4(cfg.fxRainColor, a), 1.4f);
        } else if (p.kind == 1) {
            dl->AddCircleFilled(ImVec2(p.x, p.y), 1.8f + a, col4(cfg.fxSnowColor, a), 6);
        } else if (p.kind == 2) {
            dl->AddCircleFilled(ImVec2(p.x, p.y), 1.6f, col4(cfg.fxSparksColor, a), 5);
        } else {
            dl->AddCircleFilled(ImVec2(p.x, p.y), 2.2f + (1.f-a)*3.f, col4(cfg.fxKillColor, a), 8);
        }
        ++i;
    }

    if (g_killFlash > 0.f) {
        g_killFlash -= dt;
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

    if (g_fx.size() > 800) g_fx.erase(g_fx.begin(), g_fx.begin() + (g_fx.size()-600));
}

void DrawCustomCrosshair(ImDrawList* dl, int W, int H, const Silenzio::OverlayConfig& cfg) {
    if (!cfg.crosshairCustom) return;
    const float cx = W * 0.5f, cy = H * 0.5f;
    const ImU32 col = IM_COL32(
        (int)(cfg.crosshairColor[0]*255),
        (int)(cfg.crosshairColor[1]*255),
        (int)(cfg.crosshairColor[2]*255),
        (int)(cfg.crosshairColor[3]*255));
    const float s = cfg.crosshairSize;
    const float g = cfg.crosshairGap;
    const float th = cfg.crosshairThick;
    dl->AddLine(ImVec2(cx - g - s, cy), ImVec2(cx - g, cy), col, th);
    dl->AddLine(ImVec2(cx + g, cy), ImVec2(cx + g + s, cy), col, th);
    dl->AddLine(ImVec2(cx, cy - g - s), ImVec2(cx, cy - g), col, th);
    dl->AddLine(ImVec2(cx, cy + g), ImVec2(cx, cy + g + s), col, th);
    dl->AddCircleFilled(ImVec2(cx, cy), 1.2f, col, 8);
}

float g_hitFlash = 0.f;
std::unordered_map<uintptr_t, int> g_prevHp;
int  g_round = 1;
bool g_hadAlive = false;

void UpdateHitDetection(const Silenzio::EspSystem& esp) {
    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    int alive = 0;
    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.pawn) continue;
        if (p.health > 0) ++alive;
        auto it = g_prevHp.find(p.pawn);
        if (it != g_prevHp.end() && it->second > 0 && p.health < it->second) {
            g_hitFlash = 1.f;
            // Module B label: damage landed on this pawn inside the 250 ms window after
            // our shot (the sample itself was queued by the aimbot earlier this frame).
            Silenzio::Nn::Recorder::Get().OnHit(p.pawn, nowMs);
        }
        g_prevHp[p.pawn] = p.health;
    }
    // Round heuristic (no verified round counter offset): living enemies going 0 -> >0
    // marks a new round, which is the group unit for the ranker split.
    if (alive > 0 && !g_hadAlive) Silenzio::Nn::Recorder::Get().SetRound(++g_round);
    g_hadAlive = alive > 0;
    // drop entries for pawns no longer present
    for (auto it = g_prevHp.begin(); it != g_prevHp.end(); ) {
        bool seen = false;
        for (const auto& p : esp.Players())
            if (p.pawn == it->first) { seen = true; break; }
        if (!seen) it = g_prevHp.erase(it); else ++it;
    }
}

void DrawHitmarker(ImDrawList* dl, int W, int H, float dt, const Silenzio::OverlayConfig& cfg) {
    if (g_hitFlash > 0.f) g_hitFlash = (std::max)(0.f, g_hitFlash - dt * 3.5f);
    if (!cfg.hitmarker || g_hitFlash <= 0.f) return;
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

// Keeps the overlay aligned with the monitor the game window is on.
void FollowGameWindow(HWND overlay) {
    static auto lastCheck = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    const auto now = std::chrono::steady_clock::now();
    if (now - lastCheck < std::chrono::milliseconds(500)) return;
    lastCheck = now;

    HWND game = FindWindowW(nullptr, L"Counter-Strike 2");
    if (!game) return;
    RECT r{};
    if (!GetClientRect(game, &r)) return;
    POINT tl{ r.left, r.top }, br{ r.right, r.bottom };
    ClientToScreen(game, &tl);
    ClientToScreen(game, &br);
    SetWindowPos(overlay, HWND_TOPMOST, tl.x, tl.y, br.x - tl.x, br.y - tl.y,
                 SWP_NOACTIVATE);
}

bool IsCS2Foreground(DWORD pid) {
    HWND active = GetForegroundWindow();
    if (!active) return false;
    DWORD activePid = 0;
    GetWindowThreadProcessId(active, &activePid);
    return activePid == pid;
}

bool IsOverlayForeground(HWND overlay) {
    if (!overlay) return false;
    HWND active = GetForegroundWindow();
    return active && active == overlay;
}

} // namespace

namespace Silenzio {
bool Init() {
    Log("init %s", SILENZIO_VERSION);
    return true;
}
void Shutdown() {
    g_esp.SetGlowTargets({});
    g_esp.StopGlowWriter();
    Triggerbot::Shutdown();
    ResetBindStates();
    g_renderer.Destroy();
    g_proc.Close();
    Log("shutdown");
}
} // namespace Silenzio

int main() {
    using clock = std::chrono::steady_clock;

    if (!Init()) return 1;
    if (!g_renderer.Create(L"Silenzio")) { Shutdown(); return 1; }

    if (g_renderer.Device()) Chams::InitDeviceObjects(g_renderer.Device());

    bool attached      = false;
    auto lastAttachTry = clock::now() - std::chrono::seconds(2);
    auto lastFrame     = clock::now();

    while (g_renderer.Pump()) {
        const auto now = clock::now();
        const float dt = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame = now;

        // Menu key is global every frame — even while waiting for cs2.exe.
        // While a bind control is capturing a key, all bind evaluation is suppressed
        // and the captured key cannot toggle the menu or trigger a feature.
        {
            Silenzio::OverlayConfig& rcEarly = g_renderer.cfg;
            Silenzio::g_keyBindCapture = g_renderer.IsCapturingKey();
            Silenzio::KeyBind menuBind = rcEarly.bindMenu;
            if (!Silenzio::KeyBindValidVk(menuBind.vk)) menuBind.vk = VK_DELETE;
            // Menu is a press-edge toggle: it must not repeat while held.
            if (Silenzio::EvalKeyBindPressed(Silenzio::BindSlot::Menu, menuBind))
                rcEarly.showMenu = !rcEarly.showMenu;
        }

        if (!attached) {
            if (now - lastAttachTry >= std::chrono::seconds(1)) {
                lastAttachTry = now;
                attached = AttachCS2();
            }
            // Always paint the overlay (menu / watermark) while waiting.
            g_renderer.BeginFrame();
            g_renderer.EndFrame();
            if (!attached) continue;
        } else if (!g_proc.IsAttached()) {
            g_esp.SetGlowTargets({});
            g_esp.StopGlowWriter();
            Triggerbot::Shutdown();
            Silenzio::ResetBindStates();
            g_proc.Close(); g_clientBase = 0; g_clientSize = 0; attached = false; Log("cs2 lost");
            g_renderer.BeginFrame();
            g_renderer.EndFrame();
            continue;
        }

        const bool cs2Fg = IsCS2Foreground(g_proc.Pid());
        const bool overlayFg = IsOverlayForeground(g_renderer.Hwnd());
        Silenzio::OverlayConfig& rc = g_renderer.cfg;

        // Focus loss clears every feature's toggle state (the menu edge tracker is kept).
        {
            static bool wasCs2Fg = false;
            if (!cs2Fg && wasCs2Fg) Silenzio::ResetFeatureBindStates();
            wasCs2Fg = cs2Fg;
        }

        // Combat runs whenever CS2 or the overlay owns focus. It is NOT blocked while the
        // menu is open: toggling a feature in the menu must not disable aim/trigger/recoil.
        const bool combatOk = cs2Fg || overlayFg;

        // Triggerbot master is an independent global switch; the UI weapon
        // selection only chooses which profile is being edited.

        // OBS bypass: exclude the overlay from capture APIs (OBS/Game Bar). Applied only
        // when the state actually changes so we never thrash the window styles.
        {
            static int lastObs = -1;
            const int want = rc.obsBypass ? 1 : 0;
            if (want != lastObs) {
                lastObs = want;
                SetWindowDisplayAffinity(g_renderer.Hwnd(),
                    want ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
            }
        }

        static auto lastMonitorCheck = clock::now() - std::chrono::seconds(2);
        if (now - lastMonitorCheck >= std::chrono::milliseconds(500)) {
            lastMonitorCheck = now;
            FollowGameWindow(g_renderer.Hwnd());
            ValidateEntityListRva();
        }

        // Read the view matrix, scan entities, then project with that same matrix so
        // ESP and combat share one consistent screen state for the frame.
        g_esp.RefreshViewMatrix(g_proc, g_clientBase, g_offs);
        EspConfig ecfg = MakeEspConfig(rc, g_esp.ViewMatrix(), g_renderer.Width());

        g_esp.Update(g_proc, g_clientBase, ecfg, g_offs);
        g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

        // Chams run through the glow writer (the game clears the glow type in ~1 ms).
        // Sound ESP can also flash chams while an enemy steps.
        EspConfig ecfgChams = ecfg;
        if (ecfg.soundEsp && ecfg.soundEspChamsBurst && rc.chamsEnabled) {
            for (const auto& p : g_esp.Players())
                if (p.valid && (p.isMoving || p.stepPhase > 0.15f)) {
                    ecfgChams.showChams = true;
                    break;
                }
        }
        UpdateChams(g_esp, ecfgChams);
        UpdateRadar(g_esp, g_proc, g_clientBase, rc, g_offs);
        UpdateNoFlash(g_proc, g_esp.LocalPawn(), rc);

        // Triggerbot injects LMB: run only while CS2 or the overlay holds focus.
        if (combatOk) Triggerbot::Update(rc, g_esp, g_proc, g_clientBase,
                                         g_renderer.Width(), g_renderer.Height(), dt);
        else Triggerbot::Shutdown();

        if (rc.spectatorList)
            Silenzio::Spectators::Update(g_proc, g_clientBase, g_esp.LocalPawn(), g_offs);

        // Keep the grenade helper on the map the game is actually running.
        static auto lastMapCheck = clock::now() - std::chrono::seconds(5);
        if (now - lastMapCheck >= std::chrono::seconds(2)) {
            lastMapCheck = now;
            const std::string mapId = GameState::ReadMapName(g_proc, g_clientBase);
            if (!mapId.empty()) Silenzio::GrenadeHelper::SetMap(mapId);
        }

        if (combatOk) {
            const float sens = GameState::ReadSensitivity(g_proc, g_clientBase);
            const float fovAdj = GameState::ReadFovAdjust(g_proc, g_esp.LocalPawn());
            const bool flashed = GameState::ReadLocalFlashed(g_proc, g_esp.LocalPawn());
            const uintptr_t entityList =
                GameState::ReadEntityList(g_proc, g_clientBase, g_offs.dwEntityList);
            Aimbot::Run(g_esp, rc, g_proc, g_clientBase, entityList,
                        g_renderer.Width(), g_renderer.Height(),
                        sens, fovAdj, flashed, cs2Fg, dt);
        } else {
            Aimbot::Reset();
        }

        UpdateHitDetection(g_esp);
        UpdateMovement(rc, dt, combatOk);

        g_renderer.BeginFrame();
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        // FOV circle is drawn independently of the ESP master switch: it belongs to the
        // aimbot and uses the same AimMath conversion as the target selection.
        if (ecfg.showFovCircle && ecfg.fovRadiusPx > 0.f) {
            draw->AddCircle(ImVec2(g_renderer.Width() * 0.5f, g_renderer.Height() * 0.5f),
                            ecfg.fovRadiusPx,
                            IM_COL32((int)(ecfg.fovColor[0] * 255.f),
                                     (int)(ecfg.fovColor[1] * 255.f),
                                     (int)(ecfg.fovColor[2] * 255.f),
                                     (int)(ecfg.fovColor[3] * 255.f)),
                            64, 1.5f);
        }
        g_esp.Draw(draw, g_renderer.Width(), g_renderer.Height(), ecfg);
        if (FeatOn(rc.grenadeTrajectory, BindSlot::GrenadeTraj, rc.bindGrenadeTraj)) {
            const auto& vm = g_esp.ViewMatrix();
            const Silenzio::Vec3 lo = g_esp.LocalOrigin();
            auto cfgNade = rc;
            cfgNade.grenadeTrajectory = true;
            Silenzio::GrenadeHelper::Draw(draw, vm, lo.x, lo.y, lo.z,
                g_renderer.Width(), g_renderer.Height(), cfgNade);
        }
        if (combatOk) {
            DrawCustomCrosshair(draw, g_renderer.Width(), g_renderer.Height(), rc);
            DrawHitmarker(draw, g_renderer.Width(), g_renderer.Height(), dt, rc);
        }
        UpdateAndDrawFx(ImGui::GetForegroundDrawList(), g_renderer.Width(),
                        g_renderer.Height(), rc, g_esp, dt);
        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
