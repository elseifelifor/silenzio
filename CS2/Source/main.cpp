// Silenzio CS2 external — entry | C++17 | Windows 11

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"

#include <imgui.h>
#include <thread>
#include <chrono>
#include <cmath>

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
    const auto engine      = g_proc.ModuleBase(L"engine2.dll");
    const auto clientSize  = g_proc.ModuleSize(L"client.dll");
    Silenzio::Log("attached pid=%lu client=0x%llX (%.1fMB) engine2=0x%llX",
                  static_cast<unsigned long>(g_proc.Pid()),
                  static_cast<unsigned long long>(g_clientBase),
                  clientSize / 1024.f / 1024.f,
                  static_cast<unsigned long long>(engine));
    if (!g_clientBase) return false;

    Silenzio::Offsets dumped{};
    const bool dumpOk = Silenzio::DumpOffsets(g_proc, g_clientBase, clientSize, dumped);

    g_offs.dwEntityList      = Silenzio::off::dwEntityList;
    g_offs.dwViewMatrix      = Silenzio::off::dwViewMatrix;
    g_offs.dwLocalPlayerPawn = Silenzio::off::dwLocalPlayerPawn;
    (void)dumped;

    Silenzio::Log("offsets final: entityList=0x%llX viewMatrix=0x%llX localPawn=0x%llX (dump=%s)",
                  (unsigned long long)g_offs.dwEntityList,
                  (unsigned long long)g_offs.dwViewMatrix,
                  (unsigned long long)g_offs.dwLocalPlayerPawn,
                  dumpOk ? "ok" : "hardcode");
    return true;
}

Silenzio::EspConfig MakeEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::EspConfig ec;
    ec.enabled       = rc.espEnabled;
    ec.onlyEnemy     = rc.espOnlyEnemy;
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
    ec.showFovCircle = false;
    ec.fovRadius     = rc.fovRadius;
    for (int i = 0; i < 4; ++i) {
        ec.espColor[i]    = rc.espBoxColor[i];
        ec.skelColor[i]   = rc.espSkelColor[i];
        ec.nameColor[i]   = rc.espNameColor[i];
        ec.weaponColor[i] = rc.espWeaponColor[i];
        ec.chamsColor[i]  = rc.chamsVisColor[i];
        ec.chamsOccColor[i] = rc.chamsOccColor[i];
    }
    ec.showChams       = rc.chamsEnabled;
    if      (rc.chamsVisGlow)   ec.chamsMode = 0;
    else if (rc.chamsVisFlat)   ec.chamsMode = 1;
    else if (rc.chamsVisWire)   ec.chamsMode = 2;
    else if (rc.chamsVisShaded) ec.chamsMode = 0;
    else                        ec.chamsMode = 0;
    ec.showWeaponWorld = rc.espEnabled && rc.espWeaponWorld;
    ec.showWeaponBox   = rc.espWeaponBox;
    ec.showWeaponDist  = rc.espWeaponDist;
    ec.showWeaponName  = rc.espWeaponName;
    for (int i = 0; i < 4; ++i) ec.weaponWorldColor[i] = rc.espWeaponWorldColor[i];
    return ec;
}

// -----------------------------------------------------------------------
// Triggerbot — реальный SendInput LMB
// target: 0=голова 1=тело 2=ноги 3=руки (любая кость)
// -----------------------------------------------------------------------
static bool s_lmbDown = false;

static void TriggerFire(bool down) {
    if (s_lmbDown == down) return;
    s_lmbDown = down;
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

struct TriggerState {
    bool  firing       = false;
    float delayTimer   = 0.f;  // countdown before first shot
    float cooldown     = 0.f;  // countdown after shot
    int   lastSelected = -1;
};

static TriggerState g_trigState;

// screen-space crosshair → bone hitbox check
// uses projected ESP players, читает кости по targetHitbox выбору
static bool CrosshairOnTarget(const Silenzio::EspSystem& esp,
                               int targetHitbox,   // 0 head 1 body 2 legs 3 arms
                               int screenW, int screenH,
                               float fovPx)
{
    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen) continue;

        // per-hitbox: check corresponding bone screen positions
        // bone layout (kBoneIndex order):
        // 0 head, 1 neck, 2 spine2, 3 spine, 4 pelvis
        // 5-7 L arm, 8-10 R arm, 11-13 L leg, 14-15 R leg
        auto boneInFov = [&](int boneIdx) -> bool {
            if (!p.hasBones || !p.boneOk[boneIdx]) {
                // fallback to box region
                const float bx = p.hx - p.boxW * 0.5f;
                const float by = p.hy;
                const float bw = p.boxW;
                const float bh = p.boxH;
                // regions as fraction of box height
                float y0, y1;
                switch (targetHitbox) {
                case 0: y0 = 0.0f; y1 = 0.20f; break;
                case 1: y0 = 0.20f; y1 = 0.65f; break;
                case 2: y0 = 0.65f; y1 = 1.0f; break;
                case 3: y0 = 0.15f; y1 = 0.60f; break; // arms ≈ upper body
                default: y0 = 0.0f; y1 = 1.0f; break;
                }
                const float rx0 = bx, rx1 = bx + bw;
                const float ry0 = by + bh * y0, ry1 = by + bh * y1;
                return (cx >= rx0 && cx <= rx1 && cy >= ry0 && cy <= ry1);
            }
            const float dx = cx - p.boneSx[boneIdx];
            const float dy = cy - p.boneSy[boneIdx];
            return (dx*dx + dy*dy) < fovPx * fovPx;
        };

        bool hit = false;
        switch (targetHitbox) {
        case 0: // голова
            hit = boneInFov(0);
            break;
        case 1: // тело — spine bones
            hit = boneInFov(1) || boneInFov(2) || boneInFov(3) || boneInFov(4);
            break;
        case 2: // ноги
            hit = boneInFov(11) || boneInFov(12) || boneInFov(13)
               || boneInFov(14) || boneInFov(15);
            break;
        case 3: // руки
            hit = boneInFov(5) || boneInFov(6) || boneInFov(7)
               || boneInFov(8) || boneInFov(9) || boneInFov(10);
            break;
        default:
            hit = p.onScreen; // любой хитбокс
            break;
        }
        if (hit) return true;
    }
    return false;
}

static void UpdateTrigger(const Silenzio::OverlayConfig& cfg,
                           const Silenzio::EspSystem& esp,
                           int screenW, int screenH,
                           float dt)
{
    const int sel = cfg.triggerSelected;
    if (sel < 0 || sel >= Silenzio::OverlayConfig::kTrigWeaponCount) {
        TriggerFire(false);
        return;
    }

    // reset state if weapon changed
    if (g_trigState.lastSelected != sel) {
        g_trigState = {};
        g_trigState.lastSelected = sel;
    }

    const auto& tw = cfg.triggerWeapons[sel];
    if (!tw.enabled) {
        TriggerFire(false);
        g_trigState.firing = false;
        g_trigState.delayTimer = 0.f;
        g_trigState.cooldown = 0.f;
        return;
    }

    // cooldown после выстрела
    if (g_trigState.cooldown > 0.f) {
        g_trigState.cooldown -= dt;
        if (g_trigState.cooldown > 0.f) {
            TriggerFire(false);
            return;
        }
    }

    // fov для триггера — 8px фиксировано, достаточно для перекрестия
    const float trigFovPx = 8.f;
    const bool onTarget = CrosshairOnTarget(esp, cfg.triggerTargetHitbox,
                                             screenW, screenH, trigFovPx);

    if (onTarget) {
        if (!g_trigState.firing) {
            // начинаем задержку перед выстрелом
            if (g_trigState.delayTimer <= 0.f)
                g_trigState.delayTimer = tw.delayBeforeMs / 1000.f;
            g_trigState.delayTimer -= dt;
            if (g_trigState.delayTimer > 0.f) return;

            // жмём
            TriggerFire(true);
            g_trigState.firing = true;
        }
    } else {
        if (g_trigState.firing) {
            TriggerFire(false);
            g_trigState.firing  = false;
            g_trigState.cooldown = tw.delayAfterMs / 1000.f;
        }
        g_trigState.delayTimer = 0.f;
    }
}

} // namespace

namespace Silenzio {

bool Init() {
    Log("init %s", SILENZIO_VERSION);
    return true;
}

void Shutdown() {
    TriggerFire(false); // lift LMB on exit
    g_renderer.Destroy();
    g_proc.Close();
    Log("shutdown");
}

bool IsCS2Running() {
    return g_proc.IsAttached()
        || FindWindowW(nullptr, L"Counter-Strike 2") != nullptr;
}

} // namespace Silenzio

int main() {
    using namespace Silenzio;
    using clock = std::chrono::steady_clock;

    if (!Init()) return 1;

    if (!g_renderer.Create(L"Silenzio")) {
        Log("renderer create failed");
        Shutdown();
        return 1;
    }

    bool attached      = false;
    auto lastAttachTry = clock::now() - std::chrono::seconds(2);
    auto lastDebugLog  = clock::now() - std::chrono::seconds(10);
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
            g_proc.Close();
            g_clientBase = 0;
            attached     = false;
            Log("cs2 lost");
        }

        const EspConfig ecfg = MakeEspConfig(g_renderer.cfg);

        if (attached) {
            // ESP Update + project
            g_esp.Update(g_proc, g_clientBase, ecfg, g_offs);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

            if (now - lastDebugLog >= std::chrono::seconds(2)) {
                lastDebugLog = now;
                Log("players=%d screen=%dx%d esp=%d chams=%d trigger=%d",
                    (int)g_esp.Players().size(),
                    g_renderer.Width(), g_renderer.Height(),
                    (int)ecfg.enabled, (int)ecfg.showChams,
                    (int)g_renderer.cfg.triggerMaster);
            }

            if (ecfg.showChams)
                g_esp.ApplyChams(g_proc, g_clientBase, ecfg, g_offs);

            // Triggerbot — до рендера, после ProjectToScreen
            UpdateTrigger(g_renderer.cfg, g_esp,
                          g_renderer.Width(), g_renderer.Height(), dt);
        }

        // --- ESP читает viewMatrix ещё раз прямо перед рендером ---
        // Убирает визуальный lag: кости проецированы по свежей матрице того же тика
        if (attached) {
            g_esp.RefreshViewMatrix(g_proc, g_clientBase, g_offs);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());
        }

        g_renderer.BeginFrame();

        // ForegroundDrawList — поверх всего, включая меню
        g_esp.Draw(ImGui::GetForegroundDrawList(),
                   g_renderer.Width(), g_renderer.Height(), ecfg);

        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
