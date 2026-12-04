// Silenzio CS2 external — entry

#include "Silenzio/Silenzio.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/ESP/ESP.h"

#include <imgui.h>
#include <thread>
#include <chrono>

namespace {

Silenzio::Memory::Process g_proc;
Silenzio::Renderer        g_renderer;
Silenzio::EspSystem       g_esp;

uintptr_t g_clientBase = 0;

bool AttachCS2() {
    if (!g_proc.Attach(L"cs2.exe")) {
        Silenzio::Log("cs2.exe not found — waiting");
        return false;
    }
    g_clientBase = g_proc.ModuleBase(L"client.dll");
    const auto engine = g_proc.ModuleBase(L"engine2.dll");
    Silenzio::Log("attached pid=%lu client=0x%llX engine2=0x%llX",
                  static_cast<unsigned long>(g_proc.Pid()),
                  static_cast<unsigned long long>(g_clientBase),
                  static_cast<unsigned long long>(engine));
    return g_clientBase != 0;
}

Silenzio::EspConfig MakeEspConfig(const Silenzio::OverlayConfig& rc) {
    Silenzio::EspConfig ec;
    ec.enabled       = rc.espEnabled;
    ec.showBox       = rc.espBox;
    ec.showHealth    = rc.espHealth;
    ec.showName      = rc.espName;
    ec.showSnapline  = false;
    ec.showFovCircle = false;
    ec.fovRadius     = rc.fovRadius;
    ec.espColor[0]   = rc.espBoxColor[0];
    ec.espColor[1]   = rc.espBoxColor[1];
    ec.espColor[2]   = rc.espBoxColor[2];
    ec.espColor[3]   = rc.espBoxColor[3];
    ec.showChams     = rc.chamsEnabled;
    ec.chamsColor[0] = rc.chamsVisColor[0];
    ec.chamsColor[1] = rc.chamsVisColor[1];
    ec.chamsColor[2] = rc.chamsVisColor[2];
    ec.chamsColor[3] = rc.chamsVisColor[3];
    if      (rc.chamsVisGlow) ec.chamsMode = 0;
    else if (rc.chamsVisFlat) ec.chamsMode = 1;
    else if (rc.chamsVisWire) ec.chamsMode = 2;
    else                      ec.chamsMode = 0;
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
            g_esp.Update(g_proc, g_clientBase, ecfg);
            g_esp.ProjectToScreen(g_renderer.Width(), g_renderer.Height());

            // debug — раз в 2 секунды
            auto nowD = clock::now();
            if (nowD - lastDebugLog >= std::chrono::seconds(2)) {
                lastDebugLog = nowD;
                const auto& players = g_esp.Players();
                Log("players=%d screen=%dx%d esp=%d",
                    (int)players.size(),
                    g_renderer.Width(), g_renderer.Height(),
                    (int)ecfg.enabled);
                for (int i = 0; i < (int)players.size(); ++i) {
                    const auto& p = players[i];
                    Log("  [%d] hp=%d team=%d onScreen=%d "
                        "origin=(%.0f,%.0f,%.0f) "
                        "head=(%.0f,%.0f,%.0f) "
                        "screen=(%.0f,%.0f) box=%.0fx%.0f",
                        i, p.health, p.team, (int)p.onScreen,
                        p.origin.x, p.origin.y, p.origin.z,
                        p.head.x,   p.head.y,   p.head.z,
                        p.hx, p.hy, p.boxW, p.boxH);
                }
            }

            if (ecfg.showChams)
                g_esp.ApplyChams(g_proc, g_clientBase, ecfg);
        }

        g_renderer.BeginFrame();

        // Fullscreen invisible background window для ESP draw
        ImGui::SetNextWindowPos({0.f, 0.f});
        ImGui::SetNextWindowSize({(float)g_renderer.Width(),
                                  (float)g_renderer.Height()});
        ImGui::SetNextWindowBgAlpha(0.f);
        ImGui::Begin("##esp_bg", nullptr,
            ImGuiWindowFlags_NoDecoration          |
            ImGuiWindowFlags_NoInputs              |
            ImGuiWindowFlags_NoNav                 |
            ImGuiWindowFlags_NoMove                |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoSavedSettings);

        g_esp.Draw(ImGui::GetWindowDrawList(),
                   g_renderer.Width(), g_renderer.Height(), ecfg);

        ImGui::End();

        g_renderer.EndFrame();
    }

    Shutdown();
    return 0;
}