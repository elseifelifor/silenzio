// Silenzio CS2 external — entry | C++17 | Windows 11

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/ESP/OffsetDumper.h"

#include <imgui.h>
#include <thread>
#include <chrono>

namespace {

Silenzio::Memory::Process g_proc;
Silenzio::Renderer        g_renderer;
Silenzio::EspSystem       g_esp;

uintptr_t g_clientBase = 0;

// Задампленные оффсеты (паттернами или хардкод)
Silenzio::Offsets g_offs{};

bool AttachCS2() {
    if (!g_proc.Attach(L"cs2.exe")) {
        Silenzio::Log("cs2.exe not found — waiting");
        return false;
    }
    g_clientBase = g_proc.ModuleBase(L"client.dll");
    const auto engine = g_proc.ModuleBase(L"engine2.dll");
    const auto clientSize = g_proc.ModuleSize(L"client.dll");
    Silenzio::Log("attached pid=%lu client=0x%llX (%.1fMB) engine2=0x%llX",
                  static_cast<unsigned long>(g_proc.Pid()),
                  static_cast<unsigned long long>(g_clientBase),
                  clientSize / 1024.f / 1024.f,
                  static_cast<unsigned long long>(engine));
    if (!g_clientBase) return false;

    // Пытаемся задампить оффсеты паттернами
    Silenzio::Offsets dumped{};
    const bool dumpOk = Silenzio::DumpOffsets(g_proc, g_clientBase, clientSize, dumped);

    // Если паттерн нашёл — берём; иначе хардкод из off::
    g_offs.dwEntityList      = dumped.dwEntityList      ? dumped.dwEntityList      : Silenzio::off::dwEntityList;
    g_offs.dwViewMatrix      = dumped.dwViewMatrix      ? dumped.dwViewMatrix      : Silenzio::off::dwViewMatrix;
    g_offs.dwLocalPlayerPawn = dumped.dwLocalPlayerPawn ? dumped.dwLocalPlayerPawn : Silenzio::off::dwLocalPlayerPawn;

    Silenzio::Log("offsets final: entityList=0x%llX viewMatrix=0x%llX localPawn=0x%llX (dump=%s)",
                  (unsigned long long)g_offs.dwEntityList,
                  (unsigned long long)g_offs.dwViewMatrix,
                  (unsigned long long)g_offs.dwLocalPlayerPawn,
                  dumpOk ? "ok" : "hardcode");
    return true;
}

Silenzio::EspConfig MakeEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::EspConfig ec;
    // master ESP gate — when off, Draw() early-outs and nothing is painted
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
    // master chams gate
    ec.showChams     = rc.chamsEnabled;
    if      (rc.chamsVisGlow)     ec.chamsMode = 0;
    else if (rc.chamsVisFlat)     ec.chamsMode = 1;
    else if (rc.chamsVisWire)     ec.chamsMode = 2;
    else if (rc.chamsVisShaded)   ec.chamsMode = 0;
    else                          ec.chamsMode = 0;
    return ec;
}

} // namespace

namespace Silenzio {

bool Init() {
    Log("init %s", SILENZIO_VERSION);
    return true;
}

void Shutdown() {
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

    while (g_renderer.Pump()) {
        if (!attached) {
            auto now = clock::now();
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
            g_esp.Update(g_proc, g_clientBase, ecfg, g_offs);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

            auto nowD = clock::now();
            if (nowD - lastDebugLog >= std::chrono::seconds(2)) {
                lastDebugLog = nowD;
                const auto& players = g_esp.Players();
                Log("players=%d screen=%dx%d esp=%d chams=%d",
                    (int)players.size(),
                    g_renderer.Width(), g_renderer.Height(),
                    (int)ecfg.enabled, (int)ecfg.showChams);
                for (int i = 0; i < (int)players.size(); ++i) {
                    const auto& p = players[i];
                    Log("  [%d] hp=%d team=%d onScreen=%d "
                        "origin=(%.0f,%.0f,%.0f) head=(%.0f,%.0f,%.0f) "
                        "screen=(%.0f,%.0f) box=%.0fx%.0f",
                        i, p.health, p.team, (int)p.onScreen,
                        p.origin.x, p.origin.y, p.origin.z,
                        p.head.x,   p.head.y,   p.head.z,
                        p.hx, p.hy, p.boxW, p.boxH);
                }
            }

            if (ecfg.showChams)
                g_esp.ApplyChams(g_proc, g_clientBase, ecfg, g_offs);
        }

        g_renderer.BeginFrame();

        // ForegroundDrawList — рисуется поверх всего ImGui, включая меню
        g_esp.Draw(ImGui::GetForegroundDrawList(),
                   g_renderer.Width(), g_renderer.Height(), ecfg);

        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}
