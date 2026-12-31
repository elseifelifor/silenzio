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
#include "Silenzio/Misc/GrenadeTrajectory.h"
#include "Silenzio/Misc/GrenadeCollision.h"
#include <fstream>
#include <iterator>
#include "Silenzio/Input/BindRegistry.h"
#include "Silenzio/Input/OverlayGate.h"
#include "Silenzio/Misc/MatchmakingRuntime.h"
#include "Silenzio/Nn/Recorder.h"
#include "Silenzio/Nn/SelfRecorder.h"
#include "Silenzio/Combat/MeleeRunner.h"
#include "Silenzio/Skins/SkinChanger.h"
#include "Silenzio/Skins/SkinRuntime.h"
#include "Silenzio/ESP/KillFx.h"
#include "Silenzio/ESP/WorldEsp.h"
#include "Silenzio/ESP/VisualsRuntime.h"
#include "Silenzio/ESP/MaterialChams.h"
#include "Silenzio/ESP/ViewRuntime.h"
#include "Silenzio/ESP/GameRadar.h"
#include "Silenzio/ESP/AudioRuntime.h"
#include "Silenzio/Gui/OverlayWidgets.h"

#include <imgui.h>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <vector>
#include <cstdlib>
#include <algorithm>
#include <unordered_map>
#include <Windows.h>
#include <dwmapi.h>

using namespace Silenzio;

namespace {

Silenzio::Memory::Process g_proc;
Silenzio::Renderer        g_renderer;
Silenzio::EspSystem       g_esp;
Silenzio::Skins::Runtime  g_skins;
Silenzio::Skins::RealRuntime g_realSkins;
Silenzio::WorldEsp::System   g_worldEsp;
Silenzio::OverlayWidgets::DragState g_widgetDrag;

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
    // Real runtime modules (fail closed when signatures are unavailable).
    const bool skinInit = g_realSkins.Init(g_proc, g_clientBase);
    Silenzio::Log("skin runtime: %s (%s)", skinInit ? "ready" : "unavailable",
                  g_realSkins.Status().c_str());
    Silenzio::VisRuntime::Init(g_proc, g_clientBase);
    Silenzio::MatChams::Init(g_proc, g_clientBase);
    Silenzio::ViewRuntime::Init(g_proc, g_clientBase);
    Silenzio::AudioRuntime::Init(g_proc, g_clientBase);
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
// World FX — rain / snow / sparks (overlay-only weather particles).
// -----------------------------------------------------------------------
struct FxParticle {
    float x, y, vx, vy, life, maxLife;
    int   kind; // 0 rain 1 snow 2 spark
};
std::vector<FxParticle> g_fx;

void UpdateAndDrawFx(ImDrawList* dl, int W, int H,
                     const Silenzio::OverlayConfig& cfg, float dt)
{
    if (!dl) return;
    const float inten = cfg.fxIntensity;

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
        } else {
            dl->AddCircleFilled(ImVec2(p.x, p.y), 1.6f, col4(cfg.fxSparksColor, a), 5);
        }
        ++i;
    }

    if (g_fx.size() > 800) g_fx.erase(g_fx.begin(), g_fx.begin() + (g_fx.size()-600));
}

void DrawCrosshairShape(ImDrawList* dl, int W, int H, float s, float g, float th, ImU32 col) {
    const float cx = W * 0.5f, cy = H * 0.5f;
    dl->AddLine(ImVec2(cx - g - s, cy), ImVec2(cx - g, cy), col, th);
    dl->AddLine(ImVec2(cx + g, cy), ImVec2(cx + g + s, cy), col, th);
    dl->AddLine(ImVec2(cx, cy - g - s), ImVec2(cx, cy - g), col, th);
    dl->AddLine(ImVec2(cx, cy + g), ImVec2(cx, cy + g + s), col, th);
    dl->AddCircleFilled(ImVec2(cx, cy), 1.2f, col, 8);
}

void DrawCustomCrosshair(ImDrawList* dl, int W, int H, const Silenzio::OverlayConfig& cfg) {
    if (!cfg.crosshairCustom) return;
    const ImU32 col = IM_COL32(
        (int)(cfg.crosshairColor[0]*255),
        (int)(cfg.crosshairColor[1]*255),
        (int)(cfg.crosshairColor[2]*255),
        (int)(cfg.crosshairColor[3]*255));
    DrawCrosshairShape(dl, W, H, cfg.crosshairSize, cfg.crosshairGap, cfg.crosshairThick, col);
}

// CS2 default look on snipers: a green 4-line cross with a gap while the sniper
// is held unscoped (the game hides its own crosshair for snipers).
void DrawSniperCrosshair(ImDrawList* dl, int W, int H, const Silenzio::OverlayConfig& cfg,
                         bool sniperHeld, bool scoped) {
    if (!cfg.crosshairSniper || !sniperHeld || scoped) return;
    if (cfg.crosshairCustom) return; // custom crosshair is already drawn
    DrawCrosshairShape(dl, W, H, 6.f, 3.f, 1.5f, IM_COL32(0, 255, 0, 255));
}

float g_hitFlash = 0.f;
float g_lastDamage = 0.f;
int   g_lastKill = 0;
std::unordered_map<uintptr_t, int> g_prevHp;
int  g_round = 1;
bool g_hadAlive = false;

void UpdateHitDetection(const Silenzio::EspSystem& esp) {
    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    int alive = 0;
    g_lastDamage = 0.f;
    g_lastKill = 0;
    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.pawn) continue;
        if (p.health > 0) ++alive;
        auto it = g_prevHp.find(p.pawn);
        if (it != g_prevHp.end() && it->second > 0 && p.health < it->second) {
            g_hitFlash = 1.f;
            g_lastDamage += static_cast<float>(it->second - p.health);
            if (p.health <= 0) g_lastKill = 1;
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

[[maybe_unused]] void DrawHitmarker(ImDrawList* dl, int W, int H, float dt, const Silenzio::OverlayConfig& cfg) {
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

// Projects one predicted grenade point with the same row-major CS2 view matrix
// used by the ESP (row 3 is the W row). Points behind the camera fail closed.
bool ProjectGrenadePoint(const Silenzio::Matrix4x4& vm,
                         const Silenzio::GrenadeTrajectory::Vec3& p,
                         int W, int H, ImVec2& out) {
    const float cx = vm.m[0][0] * p.x + vm.m[0][1] * p.y + vm.m[0][2] * p.z + vm.m[0][3];
    const float cy = vm.m[1][0] * p.x + vm.m[1][1] * p.y + vm.m[1][2] * p.z + vm.m[1][3];
    const float cw = vm.m[3][0] * p.x + vm.m[3][1] * p.y + vm.m[3][2] * p.z + vm.m[3][3];
    if (!(cw > 0.05f)) return false;
    const float inv = 1.f / cw;
    out.x = W * 0.5f + cx * inv * (W * 0.5f);
    out.y = H * 0.5f - cy * inv * (H * 0.5f);
    return std::isfinite(out.x) && std::isfinite(out.y);
}

// Liang-Barsky clip of one 2D segment to the screen rectangle. Keeps big
// world-space coordinates from producing degenerate off-screen geometry.
bool ClipGrenadeSegment(ImVec2& a, ImVec2& b, float xmin, float ymin, float xmax, float ymax) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    float t0 = 0.f, t1 = 1.f;
    auto clip = [&](float p, float q) -> bool {
        if (p == 0.f) return q >= 0.f;
        const float t = q / p;
        if (p < 0.f) {
            if (t > t1) return false;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return false;
            if (t < t1) t1 = t;
        }
        return true;
    };
    if (!clip(-dx, a.x - xmin)) return false;
    if (!clip(dx, xmax - a.x)) return false;
    if (!clip(-dy, a.y - ymin)) return false;
    if (!clip(dy, ymax - a.y)) return false;
    const ImVec2 a2{ a.x + t0 * dx, a.y + t0 * dy };
    const ImVec2 b2{ a.x + t1 * dx, a.y + t1 * dy };
    a = a2;
    b = b2;
    return true;
}

int GrenadePaletteSlot(int def) {
    switch (def) {
    case 45: return 0;          // smoke
    case 46: case 48: return 1; // molotov / incendiary
    case 43: return 2;          // flashbang
    case 44: return 3;          // HE
    case 47: return 4;          // decoy
    default: return 3;
    }
}

void GrenadePaletteColor(const Silenzio::OverlayConfig& cfg, int def, float out[4]) {
    const int slot = std::clamp(GrenadePaletteSlot(def), 0, 4);
    for (int i = 0; i < 4; ++i)
        out[i] = std::clamp(cfg.grenadeColors[slot][i], 0.f, 1.f);
}

// Highlighted ground area for molotov fire / flashbang blind / decoy sound
// radius after the predicted grenade comes to rest.
void DrawGrenadeImpactRadius(ImDrawList* dl, const Silenzio::Matrix4x4& vm,
                             const Silenzio::GrenadeTrajectory::Result& res,
                             int def, int W, int H, const Silenzio::OverlayConfig& cfg) {
    if (!dl || !res.valid || !res.stopped) return;
    const float radius = Silenzio::GrenadeTrajectory::ImpactRadiusForDefIndex(def);
    if (!(radius > 0.f)) return;
    constexpr int kSegs = 48;
    ImVec2 pts[kSegs];
    for (int i = 0; i < kSegs; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(kSegs) * 6.2831853f;
        Silenzio::GrenadeTrajectory::Vec3 wp{
            res.restPos.x + std::cos(a) * radius,
            res.restPos.y + std::sin(a) * radius,
            res.restPos.z + 2.f
        };
        if (!ProjectGrenadePoint(vm, wp, W, H, pts[i])) return;
    }
    float col[4]{};
    GrenadePaletteColor(cfg, def, col);
    const int r = static_cast<int>(col[0] * 255.f + 0.5f);
    const int g = static_cast<int>(col[1] * 255.f + 0.5f);
    const int b = static_cast<int>(col[2] * 255.f + 0.5f);
    const ImU32 fill = IM_COL32(r, g, b, static_cast<int>(55.f * col[3]));
    const ImU32 line = IM_COL32(r, g, b, static_cast<int>(235.f * col[3]));
    dl->AddConvexPolyFilled(pts, kSegs, fill);
    dl->AddPolyline(pts, kSegs, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, 3.2f);
    dl->AddPolyline(pts, kSegs, line, ImDrawFlags_Closed, 1.8f);
}

void DrawGrenadeTrajectory(ImDrawList* dl, const Silenzio::Matrix4x4& vm,
                           const Silenzio::GrenadeTrajectory::Result& res,
                           int def, int W, int H, const Silenzio::OverlayConfig& cfg) {
    if (!dl || !res.valid || res.pointCount < 2) return;
    float col[4]{ 0.9f, 0.9f, 0.95f, 1.f };
    GrenadePaletteColor(cfg, def, col);
    const int cr = static_cast<int>(col[0] * 255.f + 0.5f);
    const int cg = static_cast<int>(col[1] * 255.f + 0.5f);
    const int cb = static_cast<int>(col[2] * 255.f + 0.5f);
    const ImU32 mainCol = IM_COL32(cr, cg, cb, static_cast<int>(235.f * col[3]));
    const ImU32 shadowCol = IM_COL32(0, 0, 0, 120);
    const ImU32 dotCol = IM_COL32(cr, cg, cb, static_cast<int>(200.f * col[3]));

    ImVec2 prev{};
    bool havePrev = false;
    for (int i = 0; i < res.pointCount; ++i) {
        ImVec2 pt{};
        if (!ProjectGrenadePoint(vm, res.points[i], W, H, pt)) {
            havePrev = false;
            continue;
        }
        if (havePrev) {
            ImVec2 a = prev, b = pt;
            if (ClipGrenadeSegment(a, b, -32.f, -32.f, static_cast<float>(W) + 32.f,
                                   static_cast<float>(H) + 32.f)) {
                dl->AddLine(a, b, shadowCol, 4.6f);
                dl->AddLine(a, b, mainCol, 2.2f);
            }
        }
        // Point spacing is 1/64 s; dot every 8th sample (~1/8 s) as a flight guide.
        if ((i % 8) == 0 && pt.x > -32.f && pt.y > -32.f &&
            pt.x < static_cast<float>(W) + 32.f && pt.y < static_cast<float>(H) + 32.f)
            dl->AddCircleFilled(pt, 2.0f, dotCol, 8);
        prev = pt;
        havePrev = true;
    }

    // Bounce markers.
    for (int i = 0; i < res.bounceCount; ++i) {
        ImVec2 pt{};
        if (!ProjectGrenadePoint(vm, res.bounces[i].pos, W, H, pt)) continue;
        if (pt.x < -48.f || pt.y < -48.f || pt.x > W + 48.f || pt.y > H + 48.f) continue;
        dl->AddCircleFilled(pt, 4.2f, IM_COL32(255, 255, 255, 235), 12);
        dl->AddCircle(pt, 5.4f, mainCol, 14, 1.8f);
    }

    // Landing / rest marker: a ring with a white centre.
    ImVec2 rest{};
    if (res.stopped && ProjectGrenadePoint(vm, res.restPos, W, H, rest) &&
        rest.x > -48.f && rest.y > -48.f && rest.x < W + 48.f && rest.y < H + 48.f) {
        dl->AddCircle(rest, 9.5f, shadowCol, 24, 4.0f);
        dl->AddCircle(rest, 9.0f, mainCol, 24, 2.2f);
        dl->AddCircleFilled(rest, 3.0f, IM_COL32(255, 255, 255, 240), 12);
    }
}

// Optional per-map wall/prop colliders for the grenade trajectory predictor.
// Loaded from Resources/grenade_collision.json when present; missing file or
// map simply keeps the ground-plane fallback.
std::vector<Silenzio::GrenadeTrajectory::Box> g_grenadeBoxes;
std::string g_grenadeBoxMap;

void RefreshGrenadeColliders(const std::string& mapId) {
    if (mapId.empty() || mapId == g_grenadeBoxMap) return;
    g_grenadeBoxMap = mapId;
    g_grenadeBoxes.clear();
    const char* candidates[] = {
        "Resources/grenade_collision.json",
        "CS2/Resources/grenade_collision.json",
        "../Resources/grenade_collision.json",
        nullptr
    };
    for (int i = 0; candidates[i]; ++i) {
        std::ifstream f(candidates[i], std::ios::binary);
        if (!f) continue;
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (Silenzio::GrenadeCollision::ParseBoxesForMap(text, mapId, g_grenadeBoxes) > 0)
            break;
    }
}

// Finds the main visible CS2 window belonging to the attached process. The game
// can own several hidden SDL/helper windows, so title/class lookup by FindWindow
// is not reliable: enumerate the process windows and pick the largest visible one
// (preferring the one titled "Counter-Strike 2").
HWND FindGameWindow(DWORD pid) {
    if (!pid) return nullptr;
    struct Ctx { DWORD pid; HWND best; long long bestScore; } ctx{ pid, nullptr, -1 };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        DWORD wpid = 0;
        GetWindowThreadProcessId(h, &wpid);
        if (wpid != c->pid) return TRUE;
        if (!IsWindowVisible(h)) return TRUE;
        if (GetWindow(h, GW_OWNER) != nullptr) return TRUE;
        RECT cr{};
        if (!GetClientRect(h, &cr)) return TRUE;
        const long long w = cr.right - cr.left;
        const long long hh = cr.bottom - cr.top;
        if (w <= 0 || hh <= 0) return TRUE;
        long long score = w * hh;
        wchar_t title[128]{};
        if (GetWindowTextW(h, title, 128) > 0 && wcscmp(title, L"Counter-Strike 2") == 0)
            score += 1000000000000LL;
        if (score > c->bestScore) { c->bestScore = score; c->best = h; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

// Client rect of the game in screen pixels (DPI/multi-monitor aware).
bool GameClientScreenRect(HWND game, RECT& out) {
    if (!game || !IsWindowVisible(game) || IsIconic(game)) return false;
    RECT r{};
    if (!GetClientRect(game, &r)) return false;
    POINT tl{ r.left, r.top }, br{ r.right, r.bottom };
    if (!ClientToScreen(game, &tl) || !ClientToScreen(game, &br)) return false;
    out.left = tl.x; out.top = tl.y; out.right = br.x; out.bottom = br.y;
    return out.right > out.left && out.bottom > out.top;
}

// Keeps the overlay aligned with the CS2 client rect on its monitor. Runs even
// while the overlay is hidden so a stale window rect can never keep the gate shut.
void FollowGameWindow(HWND overlay, HWND game) {
    if (!overlay || !game) return;
    RECT cr{};
    if (!GameClientScreenRect(game, cr)) return;
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    RECT ow{};
    if (GetWindowRect(overlay, &ow) &&
        ow.left == cr.left && ow.top == cr.top &&
        (ow.right - ow.left) == w && (ow.bottom - ow.top) == h)
        return;
    SetWindowPos(overlay, HWND_TOPMOST, cr.left, cr.top, w, h,
                 SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

bool ClientRectMatchesOverlay(HWND game, HWND overlay) {
    if (!game || !overlay) return false;
    RECT cr{};
    if (!GameClientScreenRect(game, cr)) return false;
    RECT ow{};
    if (!GetWindowRect(overlay, &ow)) return false;
    const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
    const int owW = ow.right - ow.left, owH = ow.bottom - ow.top;
    if (cw <= 0 || ch <= 0 || owW <= 0 || owH <= 0) return false;
    const int tol = 4;
    return std::abs(cw - owW) <= tol && std::abs(ch - owH) <= tol &&
           std::abs(cr.left - ow.left) <= tol && std::abs(cr.top - ow.top) <= tol;
}

bool IsCS2Foreground(DWORD pid) {
    HWND active = GetForegroundWindow();
    if (!active || !pid) return false;
    HWND root = GetAncestor(active, GA_ROOT);
    if (root) active = root;
    DWORD activePid = 0;
    GetWindowThreadProcessId(active, &activePid);
    return activePid == pid;
}

bool IsOverlayForeground(HWND overlay) {
    if (!overlay) return false;
    HWND active = GetForegroundWindow();
    return active && active == overlay;
}

// ---------------------------------------------------------------------------
// Config adapters for the runtime modules ported from the reference project.
// ---------------------------------------------------------------------------
Silenzio::Skins::Settings BuildSkinSettings(const Silenzio::OverlayConfig& rc) {
    Silenzio::Skins::Settings s{};
    // Binds: the runtime config is already the bind-gated effective copy.
    s.enabled = rc.skinsEnabled;
    s.hideThirdPersonGloves = true;
    const Silenzio::Skins::Catalog& cat = Silenzio::Skins::Shared();
    const Silenzio::Skins::WeaponInfo* knifeInfo = cat.WeaponByKey("knife");
    const int knifeId = knifeInfo ? knifeInfo->id : 34;
    const int knifePkCT = (knifeId >= 0 && knifeId < Silenzio::Skins::kWeaponCount)
                              ? rc.skinSelections[knifeId] : 0;
    float knifeWearCT = (knifeId >= 0 && knifeId < Silenzio::Skins::kWeaponCount)
                            ? rc.skinWear[knifeId] : 0.0001f;
    int knifeSeedCT = (knifeId >= 0 && knifeId < Silenzio::Skins::kWeaponCount)
                          ? rc.skinSeed[knifeId] : 0;
    if (!(knifeWearCT > 0.f)) knifeWearCT = 0.0001f;
    knifeWearCT = std::clamp(knifeWearCT, 0.0001f, 1.f);
    knifeSeedCT = std::clamp(knifeSeedCT, 0, 1000);
    float knifeWearT = rc.skinKnifeWearT > 0.f ? rc.skinKnifeWearT : 0.0001f;
    knifeWearT = std::clamp(knifeWearT, 0.0001f, 1.f);
    const int knifeSeedT = std::clamp(rc.skinKnifeSeedT, 0, 1000);
    // Per-team knife: CT uses the existing fields, T has its own model/finish.
    s.knifeDefIndexCT = (rc.skinKnifeType > 0 && Silenzio::Skins::IsSupportedKnifeType(rc.skinKnifeType))
                            ? rc.skinKnifeType : 0;
    s.knifePaintKitCT = knifePkCT;
    s.knifeWearCT = knifeWearCT;
    s.knifeSeedCT = knifeSeedCT;
    s.knifeDefIndexT = (rc.skinKnifeTypeT > 0 && Silenzio::Skins::IsSupportedKnifeType(rc.skinKnifeTypeT))
                           ? rc.skinKnifeTypeT : 0;
    s.knifePaintKitT = rc.skinKnifePaintT;
    s.knifeWearT = knifeWearT;
    s.knifeSeedT = knifeSeedT;
    // Legacy mirror (CT values).
    s.knifeDefIndex = s.knifeDefIndexCT;
    s.knifePaintKit = s.knifePaintKitCT;
    s.knifeWear = s.knifeWearCT;
    s.knifeSeed = s.knifeSeedCT;
    s.gloveDefIndex = (rc.skinGloveType > 0 && Silenzio::Skins::IsSupportedGloveType(rc.skinGloveType))
                          ? rc.skinGloveType : 0;
    for (const auto& w : cat.Weapons()) {
        const int id = w.id;
        const int pk = (id >= 0 && id < Silenzio::Skins::kWeaponCount) ? rc.skinSelections[id] : 0;
        if (pk <= 0) continue;
        float wear = (id >= 0 && id < Silenzio::Skins::kWeaponCount) ? rc.skinWear[id] : 0.0001f;
        int seed = (id >= 0 && id < Silenzio::Skins::kWeaponCount) ? rc.skinSeed[id] : 0;
        if (!(wear > 0.f)) wear = 0.0001f;
        wear = std::clamp(wear, 0.0001f, 1.f);
        seed = std::clamp(seed, 0, 1000);
        if (w.key == "gloves") {
            s.glovePaintKit = pk;
            s.gloveWear = wear;
            s.gloveSeed = seed;
        } else if (w.key == "knife") {
            // Handled per team above.
        } else {
            Silenzio::Skins::WeaponSelection ws{};
            ws.defIndex = w.defindex;
            ws.paintKit = pk;
            ws.wear = wear;
            ws.seed = seed;
            s.weapons.push_back(ws);
        }
    }
    return s;
}

Silenzio::KillFx::Config MakeKillFxConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::KillFx::Config c{};
    c.killEffectsEnabled = rc.killEffects;
    c.killEffectIndex = rc.killEffect;
    c.gravity = rc.killEffectGravity;
    c.hitCrosshair = rc.hitmarker;
    c.hitWorld = rc.hitmarker && rc.hitmarkerWorld;
    c.hitDamage = rc.hitmarkerDamage;
    c.hitDuration = rc.hitmarkerDuration;
    c.hitSize = rc.hitmarkerSize;
    for (int i = 0; i < 4; ++i) {
        c.hitColor[i] = rc.hitmarkerColor[i];
        c.killColor[i] = rc.hitmarkerKillColor[i];
    }
    c.selfEffectEnabled = rc.selfEffect;
    c.selfEffectIndex = rc.selfEffectIndex;
    return c;
}

Silenzio::OverlayWidgets::Config MakeWidgetConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::OverlayWidgets::Config c{};
    c.velocityEnabled = rc.velocityGraph;
    c.velocitySampleRate = rc.velocitySampleRate;
    c.velocitySampleLength = rc.velocitySampleLength;
    c.velocityPosX = rc.velocityPosX;
    c.velocityPosY = rc.velocityPosY;
    c.radarEnabled = rc.radarOverlay;
    c.radarNoRotate = rc.radarOverlayNoRotate;
    c.radarShowTeam = rc.radarOverlayTeam;
    c.radarRange = rc.radarOverlayRange;
    c.radarPosX = rc.radarPosX;
    c.radarPosY = rc.radarPosY;
    for (int i = 0; i < 4; ++i) c.accentColor[i] = rc.accentColor[i];
    return c;
}

Silenzio::WorldEsp::Config MakeWorldEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::WorldEsp::Config c{};
    c.grenadesEnabled = rc.worldEspGrenades;
    c.grenadeTrails = rc.worldEspGrenadeTrails;
    c.grenadeTimers = rc.worldEspGrenadeTimers;
    c.grenadeLanding = rc.worldEspGrenadeLanding;
    c.grenadeSmokeArea = rc.worldEspGrenadeSmokeArea;
    c.grenadeFireArea = rc.worldEspGrenadeFireArea;
    c.grenadeIconsNames = rc.worldEspGrenadeNames;
    c.grenadeNames = rc.worldEspGrenadeNames;
    c.grenadeTimerBars = rc.worldEspGrenadeTimers;
    c.grenadeGlow = rc.worldEspGrenadeSmokeArea || rc.worldEspGrenadeFireArea;
    c.grenadeMaxDistance = 0.f;
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) c.grenadeColors[i][j] = rc.grenadeColors[i][j];
    c.itemsEnabled = rc.worldEspItems;
    c.showWeapons = rc.worldEspItemWeapons;
    c.showUtility = rc.worldEspItemUtility;
    c.showBomb = rc.worldEspItemBomb;
    c.showKits = rc.worldEspItemKits;
    c.itemNames = rc.worldEspItemNames;
    c.itemAmmo = rc.worldEspItemAmmo;
    c.itemIcons = rc.worldEspItemIcons;
    c.itemBox = rc.worldEspItemBox;
    c.itemIconSize = rc.worldEspItemIconSize;
    c.itemTextSize = rc.worldEspItemTextSize;
    c.itemDistance = rc.worldEspItemNames;
    c.itemBox = rc.worldEspItemBox || rc.worldEspItemIcons;
    c.bombBox = rc.worldEspItemBomb;
    return c;
}

Silenzio::VisRuntime::Config MakeVisConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::VisRuntime::Config c{};
    c.noFlash = FeatOn(rc.noFlash, BindSlot::NoFlash, rc.bindNoFlash);
    c.flashMaxAlpha = rc.flashMaxAlpha;
    c.noSmoke = rc.noSmoke;
    c.noScopeOverlay = rc.noScopeOverlay;
    c.noScopeBlur = rc.noScopeBlur;
    c.glowBomb = rc.glowBomb;
    c.glowItems = rc.glowItems;
    c.glowUtility = rc.glowUtility;
    c.glowDroppedBomb = rc.glowDroppedBomb;
    c.glowThrown = rc.glowThrown;
    c.oldChams = false;
    return c;
}

Silenzio::ViewRuntime::Config MakeViewConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::ViewRuntime::Config c{};
    c.fovEnabled = rc.viewFovEnabled;
    c.fov = rc.viewFov;
    c.thirdPerson = rc.viewThirdPerson;
    c.thirdPersonKey = rc.viewThirdPersonKey;
    c.thirdPersonMode = rc.viewThirdPersonMode;
    c.thirdPersonScopedOff = rc.viewThirdPersonScopedOff;
    c.viewmodelEnabled = rc.viewmodelEnabled;
    c.viewmodelFov = rc.viewmodelFov;
    c.viewmodelX = rc.viewmodelX;
    c.viewmodelY = rc.viewmodelY;
    c.viewmodelZ = rc.viewmodelZ;
    return c;
}

Silenzio::MatChams::Config MakeMatChamsConfig(const Silenzio::OverlayConfig& rc,
                                              bool soundBurstActive) {
    Silenzio::MatChams::Config c{};
    // bindChams is the Material Chams key bind (replaces the old regular chams bind).
    c.master = FeatOn(rc.matChamsEnabled, BindSlot::Chams, rc.bindChams);
    Silenzio::MatChams::Group* groups[6] = { &c.enemy, &c.team, &c.bomb, &c.items, &c.local, &c.weapon };
    for (int g = 0; g < 6; ++g) {
        const auto& s = rc.matChams[g];
        groups[g]->visibleMaterial = s.visibleMaterial;
        groups[g]->hiddenMaterial  = s.hiddenMaterial;
        groups[g]->visible.enabled = s.visibleEnabled;
        groups[g]->hidden.enabled = s.hiddenEnabled;
        for (int i = 0; i < 4; ++i) {
            groups[g]->visible.color[i] = s.visibleColor[i];
            groups[g]->hidden.color[i] = s.hiddenColor[i];
        }
    }
    // Sound ESP step highlight: transient behind-walls flat chams in ring colour.
    c.soundBurst = soundBurstActive;
    c.soundBurstMaterial = Silenzio::MatChams::kMaterialFlat;
    for (int i = 0; i < 4; ++i) c.soundBurstColor[i] = rc.soundEspColor[i];
    return c;
}

std::vector<Silenzio::MatChams::Target> CollectMatChamsTargets(
    const Silenzio::Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
    uintptr_t localPawn, int localTeam, const Silenzio::EspSystem& esp,
    bool soundBurstAllowed)
{
    std::vector<Silenzio::MatChams::Target> out;
    auto addUnique = [&](uintptr_t ent, int cls, bool visible, bool soundBurst = false) {
        if (!ent) return;
        for (auto& t : out)
            if (t.entity == ent) return;
        Silenzio::MatChams::Target t{};
        t.entity = ent;
        t.groupClass = cls;
        t.visible = visible;
        t.soundBurst = soundBurst;
        out.push_back(t);
    };
    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0 || !p.pawn) continue;
        const int cls = (p.team == localTeam) ? Silenzio::MatChams::kClassTeam
                                              : Silenzio::MatChams::kClassEnemy;
        addUnique(p.pawn, cls, p.visible, soundBurstAllowed && p.stepChams);
    }
    if (entityList && localTeam) {
        for (int i = 1; i < 64; ++i) {
            const uintptr_t ctrl = Silenzio::GameState::EntityByIndex(proc, entityList, (uint32_t)i);
            if (!ctrl) continue;
            uint32_t h = 0;
            if (!proc.Read(ctrl + Silenzio::bo::m_hPlayerPawn, h)) continue;
            const uintptr_t pawn = Silenzio::GameState::ResolveHandle(proc, entityList, h);
            if (!pawn || pawn == localPawn) continue;
            int hp = 0;
            uint8_t team = 0;
            if (!proc.Read(pawn + Silenzio::bo::m_iHealth, hp) || hp <= 0 || hp > 100) continue;
            if (!proc.Read(pawn + Silenzio::bo::m_iTeamNum, team)) continue;
            if ((int)team != localTeam) continue;
            addUnique(pawn, Silenzio::MatChams::kClassTeam, false);
        }
    }
    if (localPawn) addUnique(localPawn, Silenzio::MatChams::kClassLocal, false);
    if (clientBase && Silenzio::GameState::PlausiblePtr(entityList)) {
        uintptr_t bomb = proc.Read<uintptr_t>(clientBase + Silenzio::bo::dwPlantedC4);
        if (Silenzio::GameState::PlausiblePtr(bomb))
            addUnique(bomb, Silenzio::MatChams::kClassBomb, false);
    }
    for (const auto& item : g_worldEsp.Items())
        addUnique(item.entity, Silenzio::MatChams::kClassItems, false);
    for (const auto& gr : g_worldEsp.Grenades())
        addUnique(gr.entity, Silenzio::MatChams::kClassItems, false);
    return out;
}

bool IsSniperDef(int def) {
    return def == 9 || def == 11 || def == 38 || def == 40;
}

bool IsLocalSniperScoped(const Silenzio::Memory::Process& proc, uintptr_t localPawn, int def) {
    if (!localPawn) return false;
    if (!IsSniperDef(def)) return false;
    uint8_t scoped = 0;
    if (!proc.Read(localPawn + 0x1EA0, scoped)) return false;
    return scoped != 0;
}

} // namespace

namespace Silenzio {
bool Init() {
    Log("init %s", SILENZIO_VERSION);
    return true;
}
void Shutdown() {
    Nn::SelfRecorder::Get().Configure(false, true);
    MeleeRunner::Shutdown();
    g_realSkins.Shutdown();
    Silenzio::VisRuntime::Shutdown();
    Silenzio::MatChams::Shutdown();
    Silenzio::ViewRuntime::Shutdown();
    Silenzio::AudioRuntime::Shutdown();
    Silenzio::KillFx::Reset();
    g_worldEsp.Reset();
    Silenzio::OverlayWidgets::Reset();
    Silenzio::GameRadar::Reset();
    g_skins.Reset();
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

    // Launched from the loader with --silent: stay invisible until the menu key
    // toggles the overlay UI (no menu window popping up at startup).
    {
        const wchar_t* cmd = GetCommandLineW();
        if (cmd && (wcsstr(cmd, L"--silent") || wcsstr(cmd, L"-silent")))
            g_renderer.cfg.showMenu = false;
    }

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
            if (!g_renderer.IsQuitAnimating() &&
                Silenzio::EvalKeyBindPressed(Silenzio::BindSlot::Menu, menuBind))
                rcEarly.showMenu = !rcEarly.showMenu;
        }

        if (!attached) {
            if (now - lastAttachTry >= std::chrono::seconds(1)) {
                lastAttachTry = now;
                attached = AttachCS2();
            }
            // Before CS2 is attached still show the menu (so it can be configured).
            g_renderer.SetHeldWeapon(0, -1);
            g_renderer.SetOverlayActive(true);
            g_renderer.BeginFrame();
            g_renderer.EndFrame();
            continue;
        } else if (!g_proc.IsAttached()) {
            g_realSkins.Shutdown();
            Silenzio::VisRuntime::Shutdown();
            Silenzio::MatChams::Shutdown();
            Silenzio::ViewRuntime::Shutdown();
            Silenzio::AudioRuntime::Shutdown();
            Silenzio::KillFx::Reset();
            g_worldEsp.Reset();
            Silenzio::OverlayWidgets::Reset();
            g_skins.Reset();
            g_esp.SetGlowTargets({});
            g_esp.StopGlowWriter();
            Triggerbot::Shutdown();
            MeleeRunner::Shutdown();
            Silenzio::ResetBindStates();
            Silenzio::GameRadar::Reset();
            g_proc.Close(); g_clientBase = 0; g_clientSize = 0; attached = false; Log("cs2 lost");
            g_renderer.SetHeldWeapon(0, -1);
            g_renderer.SetOverlayActive(true);
            g_renderer.BeginFrame();
            g_renderer.EndFrame();
            continue;
        }

        const bool cs2Fg = IsCS2Foreground(g_proc.Pid());
        const bool overlayFg = IsOverlayForeground(g_renderer.Hwnd());
        Silenzio::OverlayConfig& rc = g_renderer.cfg;
        // Effective runtime copy: every feature toggle gated by its bind
        // (Hold/Toggle). The menu keeps editing the unmodified rc.
        Silenzio::OverlayConfig eff = rc;
        Silenzio::ApplyFeatureBinds(eff, rc);

        // Keep CS2 audible while the overlay menu owns focus: temporarily force
        // snd_mute_losefocus to 0 and restore the player's value when it closes.
        Silenzio::AudioRuntime::Update(g_proc, rc.showMenu);

        // OverlayGate: render/act only while CS2 is the healthy game window under us.
        // Resolve the game window by PID and sync the overlay rect first: the overlay
        // must track CS2 even while hidden so windowed / non-native resolutions do
        // not deadlock the client-rect check.
        HWND cs2Wnd = FindGameWindow(g_proc.Pid());
        if (cs2Wnd) FollowGameWindow(g_renderer.Hwnd(), cs2Wnd);
        const bool cs2Visible = cs2Wnd && IsWindowVisible(cs2Wnd);
        const bool cs2Minimized = cs2Wnd && IsIconic(cs2Wnd);
        bool cs2Cloaked = false;
        if (cs2Wnd) {
            DWORD cl = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(cs2Wnd, DWMWA_CLOAKED, &cl, sizeof(cl))))
                cs2Cloaked = cl != 0;
        }
        const bool clientMatches = ClientRectMatchesOverlay(cs2Wnd, g_renderer.Hwnd());
        static bool menuInitiatedFromCs2 = false;
        static bool prevMenuOpen = false;
        const bool menuNow = rc.showMenu;
        if (menuNow && !prevMenuOpen && (cs2Fg || overlayFg)) menuInitiatedFromCs2 = true;
        if (!menuNow) menuInitiatedFromCs2 = false;
        prevMenuOpen = menuNow;
        Silenzio::OverlayGate::Input gi{};
        gi.cs2Foreground = cs2Fg;
        gi.cs2Visible = cs2Visible;
        gi.cs2Minimized = cs2Minimized;
        gi.cs2Cloaked = cs2Cloaked;
        gi.cs2ClientMatchesOverlay = clientMatches;
        gi.overlayForeground = overlayFg;
        gi.menuOpen = menuNow;
        gi.menuInitiatedFromCs2 = menuInitiatedFromCs2;
        const Silenzio::OverlayGate::Result gate = Silenzio::OverlayGate::Resolve(gi);
        {
            static int s_lastGateLog = -1;
            const int gl = gate.hideOverlay ? 0 : (gate.menuOverCs2 ? 2 : 1);
            if (gl != s_lastGateLog) {
                s_lastGateLog = gl;
                Silenzio::Log("overlay gate: %s (cs2fg=%d overlayfg=%d visible=%d iconic=%d cloaked=%d rect=%d menu=%d)",
                    gl == 0 ? "hidden" : (gl == 2 ? "menu-over-cs2" : "active"),
                    (int)cs2Fg, (int)overlayFg, (int)cs2Visible, (int)cs2Minimized,
                    (int)cs2Cloaked, (int)clientMatches, (int)menuNow);
            }
        }
        if (gate.hideOverlay) {
            g_renderer.SetOverlayActive(false);
            Triggerbot::Shutdown();
            MeleeRunner::Shutdown();
            Aimbot::Reset();
            Silenzio::ResetFeatureBindStates();
            Silenzio::GameRadar::Reset();
            g_esp.SetGlowTargets({});
            g_esp.ResetSoundEsp();
            g_skins.Reset();
            Silenzio::KillFx::Reset();
            g_worldEsp.Reset();
            Silenzio::OverlayWidgets::Reset();
            g_fx.clear();
            g_hitFlash = 0.f;
            menuInitiatedFromCs2 = false;
            continue;
        }
        g_renderer.SetOverlayActive(true);

        // Focus loss clears every feature's toggle state (the menu edge tracker is kept).
        {
            static bool wasCs2Fg = false;
            if (!gate.cs2Foreground && wasCs2Fg) Silenzio::ResetFeatureBindStates();
            wasCs2Fg = gate.cs2Foreground;
        }

        // Combat only while CS2 itself owns focus; menu input must not fire.
        const bool combatOk = gate.cs2Foreground;

        // Triggerbot master is an independent global switch; the UI weapon
        // selection only chooses which profile is being edited.

        // OBS bypass: exclude the overlay from capture APIs (OBS/Game Bar). Applied only
        // when the state actually changes so we never thrash the window styles.
        {
            static int lastObs = -1;
            const bool glassExclude = rc.liquidGlassMenu && g_renderer.LiquidGlassActive();
            const int want = (eff.obsBypass || glassExclude) ? 1 : 0;
            if (want != lastObs) {
                lastObs = want;
                SetWindowDisplayAffinity(g_renderer.Hwnd(),
                    want ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
            }
        }

        static auto lastMonitorCheck = clock::now() - std::chrono::seconds(2);
        if (now - lastMonitorCheck >= std::chrono::milliseconds(500)) {
            lastMonitorCheck = now;
            ValidateEntityListRva();
        }

        // Read the view matrix, scan entities, then project with that same matrix so
        // ESP and combat share one consistent screen state for the frame.
        g_esp.RefreshViewMatrix(g_proc, g_clientBase, g_offs);
        const uintptr_t entityList =
            g_proc.IsAttached() ? GameState::ReadEntityList(g_proc, g_clientBase, g_offs.dwEntityList) : 0;
        EspConfig ecfg = MakeEspConfig(eff, g_esp.ViewMatrix(), g_renderer.Width());
        // FOV circle follows the held weapon's Aimbot profile, same as the runtime.
        if (ecfg.showFovCircle && entityList && g_esp.LocalPawn()) {
            const int def = GameState::ReadActiveWeaponDefIndex(g_proc, entityList, g_esp.LocalPawn());
            const int pid = WeaponProfiles::ProfileForDefIndex(def);
            const float fovDeg = pid >= 0 ? eff.aimWeapons[pid].fov : eff.aimbotFov;
            ecfg.fovRadiusPx = AimMath::FovDegToPx(&g_esp.ViewMatrix().m[0][0], fovDeg,
                                                   g_renderer.Width());
        }

        g_esp.Update(g_proc, g_clientBase, ecfg, g_offs);
        g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

        Silenzio::KillFx::Update(g_esp, dt, &g_proc, g_clientBase, &g_offs);
        g_worldEsp.Update(g_proc, g_clientBase, entityList, g_offs, g_esp.LocalPawn(), dt);

        // Real material chams (reference DrawArray hook). Regular glow chams are removed.
        {
            if (!Silenzio::MatChams::Available()) {
                static auto nextInit = clock::now();
                if (now >= nextInit) {
                    nextInit = now + std::chrono::seconds(3);
                    Silenzio::MatChams::Init(g_proc, g_clientBase);
                }
            }
            const bool soundBurstOn = ecfg.soundEsp && rc.soundEspChamsBurst;
            const auto mcfg = MakeMatChamsConfig(eff, soundBurstOn);
            Silenzio::MatChams::SetEntityList(entityList);
            if (mcfg.master || mcfg.soundBurst) {
                auto targets = CollectMatChamsTargets(g_proc, g_clientBase, entityList,
                                                      g_esp.LocalPawn(), g_esp.LocalTeam(), g_esp,
                                                      soundBurstOn);
                Silenzio::MatChams::Update(g_proc, g_clientBase, targets, mcfg);
            } else {
                static const std::vector<Silenzio::MatChams::Target> none;
                Silenzio::MatChams::Update(g_proc, g_clientBase, none, mcfg);
            }
        }
        UpdateRadar(g_esp, g_proc, g_clientBase, eff, g_offs);
        Silenzio::VisRuntime::Update(g_proc, g_clientBase, entityList, g_offs, MakeVisConfig(eff));
        Silenzio::ViewRuntime::Update(g_proc, g_clientBase, g_esp.LocalPawn(), MakeViewConfig(eff));

        // Skins runtime: the old pure tracker + the real reference-style writer.
        {
            const uintptr_t localPawn = g_esp.LocalPawn();
            const int rawTeam = g_esp.LocalTeam(); // CS2: 2 = T, 3 = CT
            const int skinTeam = (rawTeam == 3) ? Silenzio::Skins::kTeamCT
                               : (rawTeam == 2) ? Silenzio::Skins::kTeamT : 0;
            int health = 0;
            if (localPawn) health = g_proc.Read<int>(localPawn + Silenzio::off::m_iHealth);
            const int def = (entityList && localPawn)
                ? Silenzio::GameState::ReadActiveWeaponDefIndex(g_proc, entityList, localPawn) : 0;
            const Silenzio::Skins::WeaponInfo* wi =
                def ? Silenzio::Skins::Shared().WeaponByDefIndex(def) : nullptr;
            const int selectedPk = wi ? eff.skinSelections[wi->id] : 0;
            const bool connected = localPawn != 0 && (health > 0 || rawTeam == 2 || rawTeam == 3);
            g_skins.Update(eff.skinsEnabled, cs2Fg || overlayFg, connected, localPawn,
                           skinTeam, health, def, g_round, selectedPk);
            g_realSkins.Tick(g_proc, g_clientBase, BuildSkinSettings(eff));
        }

        // Additional reference overlays (velocity graph + overlay radar).
        Silenzio::OverlayWidgets::Config widgetCfg = MakeWidgetConfig(eff);
        Silenzio::OverlayWidgets::Update(dt, g_proc, g_clientBase, entityList,
                                         g_esp.LocalPawn(), g_offs, g_esp, widgetCfg);

        // Triggerbot injects LMB: run only while CS2 or the overlay holds focus.
        if (combatOk) Triggerbot::Update(eff, g_esp, g_proc, g_clientBase,
                                         g_renderer.Width(), g_renderer.Height(), dt, combatOk);
        else Triggerbot::Shutdown();

        if (eff.spectatorList)
            Silenzio::Spectators::Update(g_proc, g_clientBase, g_esp.LocalPawn(), g_offs);

        // Bomb timer: reads game curtime + planted C4 through verified offsets and
        // shares the result with the HUD card (fails closed on any bad read).
        {
            Silenzio::BombTimer::Input bombIn{};
            Silenzio::BombTimerRuntime::Read(g_proc, g_clientBase, entityList,
                                             g_esp.LocalPawn(), bombIn);
        }

        // Keep the grenade helper on the map the game is actually running.
        static auto lastMapCheck = clock::now() - std::chrono::seconds(5);
        if (now - lastMapCheck >= std::chrono::seconds(2)) {
            lastMapCheck = now;
            const std::string mapId = GameState::ReadMapName(g_proc, g_clientBase);
            if (!mapId.empty()) {
                Silenzio::GrenadeHelper::SetMap(mapId);
                RefreshGrenadeColliders(mapId);
            }
        }

        // Matchmaking: auto-accept the found-match prompt and the cancel-search
        // button. Both are bind-gated through eff; the screen scan runs only
        // while CS2 holds focus and no map is loaded (lobby / queue screens).
        {
            static Silenzio::MatchmakingRuntime::Runtime mmRuntime;
            static double mmClock = 0.0;
            mmClock += dt;
            const bool inLobby = g_esp.LocalPawn() == 0;
            mmRuntime.TrackCancel(eff.cancelMatchButton);
            mmRuntime.Update(eff.autoAcceptMatch, eff.cancelMatchButton,
                             cs2Wnd, combatOk, inLobby, mmClock);
        }
        if (combatOk) {
            const float sens = GameState::ReadSensitivity(g_proc, g_clientBase);
            const float fovAdj = GameState::ReadFovAdjust(g_proc, g_esp.LocalPawn());
            const bool flashed = GameState::ReadLocalFlashed(g_proc, g_esp.LocalPawn());
            Aimbot::Run(g_esp, eff, g_proc, g_clientBase, entityList,
                        g_renderer.Width(), g_renderer.Height(),
                        sens, fovAdj, flashed, cs2Fg, dt);
        } else {
            Aimbot::Reset();
        }
        if (combatOk)
            MeleeRunner::Run(eff, g_esp, g_proc, g_clientBase, entityList,
                             g_renderer.Width(), g_renderer.Height(), combatOk);
        else
            MeleeRunner::Shutdown();

        UpdateHitDetection(g_esp);

        // Opt-in own-experience recording: compact features/actions/visibility/
        // shots/hits/damage only (.slzt), never video and never network.
        {
            Silenzio::Nn::SelfRecorder& sr = Silenzio::Nn::SelfRecorder::Get();
            sr.Configure(rc.aiRecordSelf, rc.aiKeepFeaturesInMemory);
            if (rc.aiRecordSelf) {
                Silenzio::Nn::SelfCombatRow row{};
                const uintptr_t lp = g_esp.LocalPawn();
                row.dt = dt;
                if (lp) {
                    row.shots = g_proc.Read<int>(lp + Silenzio::off::m_iShotsFired);
                    row.sens = GameState::ReadSensitivity(g_proc, g_clientBase);
                    row.fovAdjust = GameState::ReadFovAdjust(g_proc, lp);
                }
                const auto& players = g_esp.Players();
                float best = 1e9f;
                for (const auto& p : players) {
                    if (!p.valid || p.health <= 0) continue;
                    const float dx = p.hx - g_renderer.Width() * 0.5f;
                    const float dy = p.hy - g_renderer.Height() * 0.5f;
                    const float d = dx * dx + dy * dy;
                    if (!p.visible || d >= best) continue;
                    best = d;
                    row.targetVisible = 1;
                    row.aimDx = dx / (g_renderer.Width() * 0.5f);
                    row.aimDy = dy / (g_renderer.Height() * 0.5f);
                    row.targetAngle = Silenzio::AimMath::AnglesToPoint(
                        &g_esp.ViewMatrix().m[0][0], p.head.x, p.head.y, p.head.z).angleDeg;
                }
                if (lp && entityList)
                    row.weaponDef = GameState::ReadActiveWeaponDefIndex(g_proc, entityList, lp);
                row.hit = g_lastDamage > 0.f ? 1 : 0;
                row.kill = g_lastKill;
                row.damage = g_lastDamage;
                sr.Push(row);
            }
        }

        UpdateMovement(eff, g_proc, g_esp.LocalPawn(), dt, combatOk);

        // Mirror the weapon actually held so the Aimbot / Trigger / Recoil
        // weapon lists follow it automatically.
        {
            int heldDef = 0;
            if (entityList && g_esp.LocalPawn())
                heldDef = GameState::ReadActiveWeaponDefIndex(g_proc, entityList, g_esp.LocalPawn());
            g_renderer.SetHeldWeapon(heldDef, WeaponProfiles::ProfileForDefIndex(heldDef));
        }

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

        // World ESP: grenade trails/timers/areas/landing + dropped items/C4.
        if (eff.worldEspGrenades || eff.worldEspItems || eff.worldEspItemBomb) {
            auto worldCfg = MakeWorldEspConfig(eff);
            worldCfg.device = g_renderer.Device();
            g_worldEsp.Draw(draw, g_renderer.Width(), g_renderer.Height(),
                            g_esp.ViewMatrix(), worldCfg);
        }
        if (FeatOn(rc.grenadeTrajectory, BindSlot::GrenadeTraj, rc.bindGrenadeTraj)) {
            const auto& vm = g_esp.ViewMatrix();
            const Silenzio::Vec3 lo = g_esp.LocalOrigin();
            auto cfgNade = rc;
            cfgNade.grenadeTrajectory = true;
            Silenzio::GrenadeHelper::Draw(draw, vm, lo.x, lo.y, lo.z,
                g_renderer.Width(), g_renderer.Height(), cfgNade);

            // Live prediction while a grenade is in hand: arc, bounces, rest.
            const uintptr_t localPawn = g_esp.LocalPawn();
            if (localPawn && entityList) {
                const int def = Silenzio::GameState::ReadActiveWeaponDefIndex(
                    g_proc, entityList, localPawn);
                if (Silenzio::GrenadeTrajectory::IsGrenadeDefIndex(def)) {
                    static bool  s_trajGroundValid = false;
                    static float s_trajGroundZ = 0.f;
                    static float s_trajGroundX = 0.f, s_trajGroundY = 0.f;
                    uint32_t flags = 0;
                    const bool flagsOk = g_proc.Read<uint32_t>(
                        localPawn + Silenzio::bo::m_fFlags, flags);
                    const bool grounded = flagsOk && (flags & 1u) != 0;
                    if (grounded) {
                        s_trajGroundZ = lo.z;
                        s_trajGroundX = lo.x;
                        s_trajGroundY = lo.y;
                        s_trajGroundValid = true;
                    }
                    float groundZ = lo.z;
                    if (!grounded && s_trajGroundValid) {
                        const float dx = lo.x - s_trajGroundX;
                        const float dy = lo.y - s_trajGroundY;
                        if (dx * dx + dy * dy < 600.f * 600.f) groundZ = s_trajGroundZ;
                    }
                    Silenzio::Vec3 pv{};
                    if (!g_proc.Read(localPawn + Silenzio::bo::m_vecVelocity, pv)) pv = {};
                    const float vmag2 = pv.x * pv.x + pv.y * pv.y + pv.z * pv.z;
                    if (!std::isfinite(vmag2) || vmag2 > 5000.f * 5000.f) pv = {};

                    Silenzio::GrenadeTrajectory::Params gp{};
                    if (Silenzio::GrenadeTrajectory::CameraFromViewMatrix(&vm.m[0][0], gp.eye, gp.forward)) {
                        gp.playerVel = { pv.x, pv.y, pv.z };
                        // LMB = full, RMB = underhand, both = medium throw.
                        const bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                        const bool rmb = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
                        gp.throwStrength = (lmb && rmb) ? 0.5f : (rmb ? 0.0f : 1.0f);
                        gp.groundZ = groundZ;
                        if (!g_grenadeBoxes.empty()) {
                            gp.boxes = g_grenadeBoxes.data();
                            gp.boxCount = static_cast<int>(g_grenadeBoxes.size());
                        }
                        const auto res = Silenzio::GrenadeTrajectory::Compute(gp);
                        DrawGrenadeTrajectory(draw, vm, res, def,
                                              g_renderer.Width(), g_renderer.Height(), eff);
                        DrawGrenadeImpactRadius(draw, vm, res, def,
                                                g_renderer.Width(), g_renderer.Height(), eff);
                    }
                }
            }
        }
        if (combatOk) {
            DrawCustomCrosshair(draw, g_renderer.Width(), g_renderer.Height(), eff);
            const uintptr_t cLp = g_esp.LocalPawn();
            const int cDef = (entityList && cLp)
                ? Silenzio::GameState::ReadActiveWeaponDefIndex(g_proc, entityList, cLp) : 0;
            DrawSniperCrosshair(draw, g_renderer.Width(), g_renderer.Height(), eff,
                                IsSniperDef(cDef), IsLocalSniperScoped(g_proc, cLp, cDef));
        }
        // Reference kill finishers + hitmarkers + self aura (overlay-only).
        Silenzio::KillFx::Draw(draw, g_renderer.Width(), g_renderer.Height(),
                               g_esp.ViewMatrix(), MakeKillFxConfig(eff));
        // Velocity graph + overlay radar (HUD widgets: while the menu is open
        // they are only shown on the Visual -> HUD tab, hidden on other tabs).
        const bool hudWidgetsVisible =
            !rc.showMenu || (rc.activeTab == 1 && rc.visualSubTab == 4);
        if (hudWidgetsVisible &&
            Silenzio::OverlayWidgets::Draw(draw, g_renderer.Width(), g_renderer.Height(),
                                           g_esp, widgetCfg, rc.showMenu, g_widgetDrag,
                                           g_renderer.MenuRectX(), g_renderer.MenuRectY(),
                                           g_renderer.MenuRectW(), g_renderer.MenuRectH())) {
            rc.velocityPosX = widgetCfg.velocityPosX;
            rc.velocityPosY = widgetCfg.velocityPosY;
            rc.radarPosX = widgetCfg.radarPosX;
            rc.radarPosY = widgetCfg.radarPosY;
        }
        // Scope overlay drawn by us when the game's scope layer is hidden.
        if (eff.noScopeOverlay || eff.noScopeBlur) {
            const uintptr_t lp = g_esp.LocalPawn();
            const int ldef = (entityList && lp)
                ? Silenzio::GameState::ReadActiveWeaponDefIndex(g_proc, entityList, lp) : 0;
            Silenzio::VisRuntime::DrawScopeOverlay(
                draw, g_renderer.Width(), g_renderer.Height(),
                IsLocalSniperScoped(g_proc, lp, ldef), MakeVisConfig(eff));
        }
        UpdateAndDrawFx(ImGui::GetForegroundDrawList(), g_renderer.Width(),
                        g_renderer.Height(), eff, dt);
        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
