#include "Gui.h"

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <string>
#include <cstdio>
#include <ctime>
#include <cctype>
#include <cmath>
#include <algorithm>

#include "Silenzio/Silenzio.h"
#include "Silenzio/Gui/Preview3D.h"
#include "Silenzio/Gui/Preview3D_ImGui.h"
#include "Silenzio/ESP/EspDraw.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Nn/Recorder.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace Silenzio {

namespace {

constexpr wchar_t kClassName[] = L"SilenzioOverlayClass";

static bool FileExists(const char* p) {
    if (!p || !p[0]) return false;
    FILE* f = fopen(p, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// Resolves a path relative to the running .exe (Resources/ next to it, or ../Resources).
static void BuildExeRelative(char* out, size_t outSz, const char* rel) {
    out[0] = 0;
    char mod[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return;
    char* slash = strrchr(mod, '\\');
    if (!slash) slash = strrchr(mod, '/');
    if (slash) *slash = 0;
    snprintf(out, outSz, "%s\\%s", mod, rel);
}

// Looks for a resource next to the exe, one level up, and in the build tree.
// Writes the first existing path into `out`; returns false when it is nowhere.
static bool ResourcePath(const char* fileName, char* out, size_t outSz) {
    static const char* const kRels[] = {
        "Resources\\%s", "..\\Resources\\%s", "CS2\\Resources\\%s",
        "..\\CS2\\Resources\\%s", "%s"
    };
    for (const char* rel : kRels) {
        char relBuf[MAX_PATH];
        snprintf(relBuf, sizeof(relBuf), rel, fileName);
        BuildExeRelative(out, outSz, relBuf);
        if (FileExists(out)) return true;
    }
    if (FileExists(fileName)) {
        snprintf(out, outSz, "%s", fileName);
        return true;
    }
    out[0] = 0;
    return false;
}

static bool StrContainsI(const char* hay, const char* needle) {
    if (!needle || !needle[0]) return true;
    if (!hay) return false;
    auto lower = [](unsigned char c) { return (char)std::tolower(c); };
    const size_t n = std::strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t i = 0;
        while (i < n && p[i] && lower((unsigned char)p[i]) == lower((unsigned char)needle[i]))
            ++i;
        if (i == n) return true;
    }
    return false;
}

static const char* KeyName(int key) {
    static char name[32];
    if (key == VK_XBUTTON1) return "Mouse 4";
    if (key == VK_XBUTTON2) return "Mouse 5";
    if (key == VK_LBUTTON) return "LMB";
    if (key == VK_RBUTTON) return "RMB";
    if (key >= 'A' && key <= 'Z') { snprintf(name, sizeof(name), "%c", key); return name; }
    if (key >= VK_F1 && key <= VK_F24) { snprintf(name, sizeof(name), "F%d", key - VK_F1 + 1); return name; }
    if (key == VK_SPACE) return "Space";
    if (key == VK_SHIFT) return "Shift";
    if (key == VK_CONTROL) return "Ctrl";
    if (key == VK_MENU) return "Alt";
    return "Unbound";
}

// Hard cursor rule: menu open -> visible, menu closed -> hidden. GetCursorInfo
// avoids decrementing/incrementing the display counter every frame.
static void ForceCursorVisible() {
    CURSORINFO ci{}; ci.cbSize = sizeof(CURSORINFO);
    if (GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING))
        while (ShowCursor(TRUE) < 0) {}
}
static void ForceCursorHidden() {
    CURSORINFO ci{}; ci.cbSize = sizeof(CURSORINFO);
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING))
        while (ShowCursor(FALSE) >= 0) {}
}

static HWND FindGameWindow() {
    HWND game = FindWindowW(nullptr, L"Counter-Strike 2");
    if (!game) game = FindWindowW(L"SDL_app", nullptr);
    return game;
}

// Hand focus back to CS2 after the menu closes, otherwise combat stays gated off
// because the overlay still owns the foreground window.
static void FocusGameWindow() {
    HWND game = FindGameWindow();
    if (!game) return;
    HWND fg = GetForegroundWindow();
    if (fg == game) return;
    DWORD fgTid = 0, gameTid = 0;
    if (fg) GetWindowThreadProcessId(fg, &fgTid);
    GetWindowThreadProcessId(game, &gameTid);
    if (fgTid && fgTid != gameTid) AttachThreadInput(fgTid, gameTid, TRUE);
    if (gameTid) AttachThreadInput(GetCurrentThreadId(), gameTid, TRUE);
    SetForegroundWindow(game);
    BringWindowToTop(game);
    if (gameTid) AttachThreadInput(GetCurrentThreadId(), gameTid, FALSE);
    if (fgTid && fgTid != gameTid) AttachThreadInput(fgTid, gameTid, FALSE);
}

// Feature is active when enabled AND (no bind assigned OR bind key is held).
// key == 0 means "always on while enabled".
inline bool FeatureActive(bool enabled, int key) {
    if (!enabled) return false;
    if (key == 0) return true;
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

static void DrawKeyBind(const char* id, int* key, bool* capture) {
    ImGui::PushID(id);
    // click only arms capture; actual LMB of the click is ignored until release
    if (ImGui::Button(*capture ? "..." : KeyName(*key), ImVec2(76, 0))) {
        *capture = true;
    }
    if (*capture) {
        // wait until LMB is fully up so the activating click never binds
        const bool lmbHeld = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool rmbHeld = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        if (!lmbHeld && !rmbHeld) {
            // keyboard + side mouse only — never ESC / LMB / RMB / MMB
            for (int k = 1; k < 256; ++k) {
                if (k == VK_ESCAPE || k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON)
                    continue;
                if (GetAsyncKeyState(k) & 1) {
                    *key = k;
                    *capture = false;
                    break;
                }
            }
        }
        // ESC cancels without binding
        if (GetAsyncKeyState(VK_ESCAPE) & 1)
            *capture = false;
        ImGui::SameLine();
        ImGui::TextDisabled("press key (not LMB/RMB/ESC)");
    }
    ImGui::PopID();
}

void StyleDarkBase() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 8.f;  s.FrameRounding     = 5.f;
    s.ScrollbarRounding = 5.f;  s.GrabRounding      = 5.f;
    s.ChildRounding     = 6.f;  s.PopupRounding     = 6.f;
    s.WindowBorderSize  = 1.f;  s.FrameBorderSize   = 0.f;
    s.Alpha             = 0.98f;
    s.ItemSpacing       = ImVec2(10, 8);
    s.WindowPadding     = ImVec2(12, 10);
    s.FramePadding      = ImVec2(8,  5);
    s.PopupBorderSize   = 1.f;
    // No visible scrollbar track anywhere: the mouse wheel still scrolls, the layout
    // just never shows the bar itself.
    s.ScrollbarSize     = 0.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]          = ImVec4(0.06f, 0.06f, 0.07f, 0.99f);
    c[ImGuiCol_ChildBg]           = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
    c[ImGuiCol_PopupBg]           = ImVec4(0.08f, 0.08f, 0.09f, 0.98f);
    c[ImGuiCol_Border]            = ImVec4(0.20f, 0.20f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBg]           = ImVec4(0.13f, 0.13f, 0.15f, 1.00f);
    c[ImGuiCol_FrameBgHovered]    = ImVec4(0.19f, 0.19f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBgActive]     = ImVec4(0.24f, 0.24f, 0.28f, 1.00f);
    c[ImGuiCol_Button]            = ImVec4(0.15f, 0.15f, 0.17f, 1.00f);
    c[ImGuiCol_Header]            = ImVec4(0.18f, 0.18f, 0.20f, 1.00f);
    c[ImGuiCol_Separator]         = ImVec4(0.22f, 0.22f, 0.24f, 1.00f);
    c[ImGuiCol_Text]              = ImVec4(0.92f, 0.92f, 0.94f, 1.00f);
    c[ImGuiCol_TextDisabled]      = ImVec4(0.45f, 0.45f, 0.48f, 1.00f);
}

void StyleLightBase() {
    ImGui::StyleColorsLight();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 8.f;  s.FrameRounding     = 5.f;
    s.ScrollbarRounding = 5.f;  s.GrabRounding      = 5.f;
    s.ChildRounding     = 6.f;  s.PopupRounding     = 6.f;
    s.WindowBorderSize  = 1.f;  s.FrameBorderSize   = 1.f;
    s.Alpha             = 0.98f;
    s.ItemSpacing       = ImVec2(10, 8);
    s.WindowPadding     = ImVec2(12, 10);
    s.FramePadding      = ImVec2(8,  5);
    s.ScrollbarSize     = 0.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]     = ImVec4(0.96f, 0.96f, 0.97f, 0.98f);
    c[ImGuiCol_ChildBg]      = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
    c[ImGuiCol_Text]         = ImVec4(0.10f, 0.10f, 0.13f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.50f, 0.55f, 1.00f);
    c[ImGuiCol_FrameBg]      = ImVec4(0.90f, 0.90f, 0.92f, 1.00f);
    c[ImGuiCol_Separator]    = ImVec4(0.80f, 0.80f, 0.84f, 1.00f);
    c[ImGuiCol_Button]       = ImVec4(0.88f, 0.88f, 0.90f, 1.00f);
}

void SectionHeader(const char* label) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.55f, 0.60f, 1.f));
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Spacing();
}

// ---- shared weapon catalogue -------------------------------------------------------
// One list feeds the aimbot weapon picker, the triggerbot profile picker and the recoil
// tab, so a weapon is selected once and every module follows that selection.
struct WeaponDef {
    int         slot;
    const char* nameRU;
    const char* nameEN;
    const char* shortName;
};

inline const WeaponDef kWeapons[] = {
    { 0,  "Пистолеты", "Pistols",      "Pistol"   },
    { 1,  "AK-47",     "AK-47",        "AK-47"    },
    { 2,  "FAMAS",     "FAMAS",        "FAMAS"    },
    { 3,  "Galil AR",  "Galil AR",     "Galil"    },
    { 4,  "M249",      "M249",         "M249"     },
    { 5,  "M4A4",      "M4A4",         "M4A4"     },
    { 6,  "Negev",     "Negev",        "Negev"    },
    { 7,  "M4A1-S",    "M4A1-S",       "M4A1-S"   },
    { 8,  "AWP",       "AWP",          "AWP"      },
    { 9,  "SSG 08",    "SSG 08",       "SSG 08"   },
    { 10, "MP9",       "MP9",          "MP9"      },
    { 11, "Nova",      "Nova",         "Nova"     },
    { 12, "Desert Eagle", "Desert Eagle", "Deagle" },
    { 13, "R8 Revolver", "R8 Revolver", "R8"     },
};
constexpr int kWeaponDefCount = (int)(sizeof(kWeapons) / sizeof(kWeapons[0]));

struct WeaponGroup { const char* nameRU; const char* nameEN; int slots[7]; };

inline const WeaponGroup kWeaponGroups[] = {
    { "Пистолеты",  "Pistols",      { 12, 13, 0, -1 } },
    { "Винтовки",   "Rifles",       { 1, 2, 3, 5, 7, -1 } },
    { "Пулемёты",   "Machine guns", { 4, 6, -1 } },
    { "Снайперки",  "Snipers",      { 8, 9, -1 } },
    { "ПП",         "SMGs",         { 10, -1 } },
    { "Дробовики",  "Shotguns",     { 11, -1 } },
};
constexpr int kWeaponGroupCount = (int)(sizeof(kWeaponGroups) / sizeof(kWeaponGroups[0]));

inline const char* WeaponName(int slot, bool ru) {
    for (const auto& w : kWeapons)
        if (w.slot == slot) return ru ? w.nameRU : w.nameEN;
    return "?";
}

// Group a weapon slot belongs to, or -1. Used for the small group strip on chips.
inline int WeaponGroupOf(int slot) {
    for (int gi = 0; gi < kWeaponGroupCount; ++gi)
        for (int j = 0; kWeaponGroups[gi].slots[j] != -1; ++j)
            if (kWeaponGroups[gi].slots[j] == slot) return gi;
    return -1;
}

} // namespace

// -----------------------------------------------------------------------
// Accent / presets
// -----------------------------------------------------------------------
void Renderer::ApplyAccent() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImVec4* c = s.Colors;
    const ImVec4 a = ImVec4(cfg.accentColor[0], cfg.accentColor[1],
                            cfg.accentColor[2], cfg.accentColor[3]);
    const ImVec4 aDim(a.x * 0.75f, a.y * 0.75f, a.z * 0.75f, 1.f);
    const ImVec4 aHot(std::min(a.x * 1.15f, 1.f), std::min(a.y * 1.15f, 1.f),
                      std::min(a.z * 1.15f, 1.f), 1.f);

    c[ImGuiCol_CheckMark]         = a;
    c[ImGuiCol_SliderGrab]        = aDim;
    c[ImGuiCol_SliderGrabActive]  = a;
    c[ImGuiCol_ButtonHovered]     = a;
    c[ImGuiCol_ButtonActive]      = aDim;
    c[ImGuiCol_HeaderHovered]     = ImVec4(a.x, a.y, a.z, 0.45f);
    c[ImGuiCol_HeaderActive]      = ImVec4(a.x, a.y, a.z, 0.65f);
    c[ImGuiCol_TitleBg]           = aDim;
    c[ImGuiCol_TitleBgActive]     = a;
    c[ImGuiCol_TabHovered]        = ImVec4(a.x, a.y, a.z, 0.55f);
    c[ImGuiCol_TabSelected]       = aDim;
    c[ImGuiCol_ResizeGrip]        = ImVec4(a.x, a.y, a.z, 0.45f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(a.x, a.y, a.z, 0.75f);
    c[ImGuiCol_ResizeGripActive]  = a;
}

void Renderer::ApplyColorPreset(int preset) {
    cfg.colorPreset = preset;
    auto set4 = [](float* d, float r, float g, float b, float a) {
        d[0] = r; d[1] = g; d[2] = b; d[3] = a;
    };
    switch (preset) {
    case 1: // blood
        set4(cfg.accentColor, 0.90f, 0.16f, 0.18f, 1.f);
        set4(cfg.espBoxColor, 0.95f, 0.20f, 0.22f, 1.f);
        set4(cfg.chamsVisColor, 0.95f, 0.25f, 0.28f, 1.f);
        set4(cfg.chamsOccColor, 0.85f, 0.10f, 0.12f, 1.f);
        break;
    case 2: // neon
        set4(cfg.accentColor, 0.15f, 0.95f, 0.45f, 1.f);
        set4(cfg.espBoxColor, 0.20f, 1.00f, 0.55f, 1.f);
        set4(cfg.chamsVisColor, 0.15f, 0.95f, 0.50f, 1.f);
        set4(cfg.chamsOccColor, 0.10f, 0.70f, 0.40f, 1.f);
        break;
    case 3: // ice
        set4(cfg.accentColor, 0.30f, 0.65f, 1.00f, 1.f);
        set4(cfg.espBoxColor, 0.40f, 0.75f, 1.00f, 1.f);
        set4(cfg.chamsVisColor, 0.35f, 0.70f, 1.00f, 1.f);
        set4(cfg.chamsOccColor, 0.20f, 0.45f, 0.90f, 1.f);
        break;
    default:
        cfg.colorPreset = 0;
        break;
    }
    ApplyAccent();
}

void Renderer::ApplyTheme(bool dark) {
    if (dark) StyleDarkBase(); else StyleLightBase();
    ApplyAccent();
    lastDark_     = dark;
    themeApplied_ = true;
}

void Renderer::PushToast(const char* msg, float seconds) {
    if (!msg || !msg[0]) return;
    for (int i = 0; i < kMaxToasts; ++i) {
        if (!toasts_[i].active) {
            std::snprintf(toasts_[i].text, sizeof(toasts_[i].text), "%s", msg);
            toasts_[i].life    = seconds;
            toasts_[i].maxLife = seconds;
            toasts_[i].active  = true;
            return;
        }
    }
    // overwrite oldest
    int oldest = 0;
    for (int i = 1; i < kMaxToasts; ++i)
        if (toasts_[i].life < toasts_[oldest].life) oldest = i;
    std::snprintf(toasts_[oldest].text, sizeof(toasts_[oldest].text), "%s", msg);
    toasts_[oldest].life = toasts_[oldest].maxLife = seconds;
    toasts_[oldest].active = true;
}

namespace {

std::string DefaultConfigPath() {
    char mod[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, mod, MAX_PATH))
        return "silenzio.cfg";
    char* slash = strrchr(mod, '\\');
    if (!slash) slash = strrchr(mod, '/');
    if (slash) *slash = 0;
    return std::string(mod) + "\\silenzio.cfg";
}

} // namespace

bool Renderer::SaveConfig(const char* path) {
    const std::string file = (path && path[0]) ? std::string(path) : DefaultConfigPath();
    FILE* f = fopen(file.c_str(), "wb");
    if (!f) return false;
    const OverlayConfig& c = cfg;
    constexpr int kConfigVersion = 2;
    fprintf(f, "cfgVersion %d\n", kConfigVersion);

    auto b = [&](const char* k, bool v) { fprintf(f, "%s %d\n", k, v ? 1 : 0); };
    auto i = [&](const char* k, int v) { fprintf(f, "%s %d\n", k, v); };
    auto fl = [&](const char* k, float v) { fprintf(f, "%s %.6g\n", k, v); };
    auto col = [&](const char* k, const float v[4]) {
        fprintf(f, "%s %.6g %.6g %.6g %.6g\n", k, v[0], v[1], v[2], v[3]);
    };
    auto off = [&](const char* k, const EspElementOffset& o) {
        fprintf(f, "%s %.6g %.6g %.6g %.6g\n", k, o.nx, o.ny, o.px, o.py);
    };

    b("darkTheme", c.darkTheme);
    i("lang", c.lang);
    i("colorPreset", c.colorPreset);
    col("accentColor", c.accentColor);

    b("espEnabled", c.espEnabled);
    b("espOnlyVisible", c.espOnlyVisible);
    b("espBox", c.espBox);
    b("espSkeleton", c.espSkeleton);
    b("espHead", c.espHead);
    b("espHealth", c.espHealth);
    b("espName", c.espName);
    b("espWeapon", c.espWeapon);
    b("espDistance", c.espDistance);
    b("espSnapline", c.espSnapline);
    col("espBoxColor", c.espBoxColor);
    col("espSkelColor", c.espSkelColor);
    col("espNameColor", c.espNameColor);
    col("espWeaponColor", c.espWeaponColor);

    b("espWeaponWorld", c.espWeaponWorld);
    b("espWeaponBox", c.espWeaponBox);
    b("espWeaponDist", c.espWeaponDist);
    b("espWeaponName", c.espWeaponName);
    col("espWeaponWorldColor", c.espWeaponWorldColor);
    for (int e = 0; e < EspElemCount; ++e) {
        char k[64];
        snprintf(k, sizeof(k), "espLayout_%s", kEspElementNames[e]);
        off(k, c.espLayout[e]);
    }
    off("espWeaponLayout_box", c.espWeaponLayout.box);
    off("espWeaponLayout_name", c.espWeaponLayout.name);
    off("espWeaponLayout_distance", c.espWeaponLayout.distance);

    b("chamsEnabled", c.chamsEnabled);
    col("chamsVisColor", c.chamsVisColor);
    col("chamsOccColor", c.chamsOccColor);
    i("chamsVisStyle", c.chamsVisStyle);
    i("chamsOccStyle", c.chamsOccStyle);

    b("aimbotEnabled", c.aimbotEnabled);
    i("aimbotKey", c.aimbotKey);
    i("triggerKey", c.triggerKey);
    b("aimbotDrawFov", c.aimbotDrawFov);
    b("aimbotDrawTarget", c.aimbotDrawTarget);
    b("aimbotFlashCheck", c.aimbotFlashCheck);
    b("aimbotOnlyVisible", c.aimbotOnlyVisible);
    b("triggerOnlyVisible", c.triggerOnlyVisible);
    fl("aimbotFov", c.aimbotFov);
    fl("aimbotSmooth", c.aimbotSmooth);
    i("aimbotBone", c.aimbotBone);
    i("aimbotHitboxMask", c.aimbotHitboxMask);
    fl("aimbotTargetSwitchDelay", c.aimbotTargetSwitchDelay);
    fl("hitHeadRadius", c.hitHeadRadius);
    fl("hitBodyRadius", c.hitBodyRadius);
    fl("hitLegsRadius", c.hitLegsRadius);
    fl("hitArmsRadius", c.hitArmsRadius);

    b("gateVisibility", c.gateVisibility);
    i("gateMemoryMs", c.gateMemoryMs);
    b("gateSmoke", c.gateSmoke);
    fl("smokeRadius", c.smokeRadius);
    b("gateFailOpen", c.gateFailOpen);
    b("nnRecoil", c.nnRecoil);
    fl("nnRecoilStrength", c.nnRecoilStrength);
    b("nnRecord", c.nnRecord);
    b("nnRanker", c.nnRanker);
    fl("nnRankerThreshold", c.nnRankerThreshold);

    i("weaponSelected", c.weaponSelected);
    i("triggerHitboxMask", c.triggerHitboxMask);
    for (int w = 0; w < OverlayConfig::kWeaponCount; ++w) {
        char k[64];
        const auto& t = c.triggerWeapons[w];
        snprintf(k, sizeof(k), "aimw%d_enabled", w);   b(k, c.aimWeapons[w]);
        snprintf(k, sizeof(k), "trig%d_enabled", w);   b(k, t.enabled);
        snprintf(k, sizeof(k), "trig%d_useAim", w);    b(k, t.useAim);
        snprintf(k, sizeof(k), "trig%d_sticky", w);    b(k, t.sticky);
        snprintf(k, sizeof(k), "trig%d_delayBefore", w); fl(k, t.delayBeforeMs);
        snprintf(k, sizeof(k), "trig%d_delayAfter", w);  fl(k, t.delayAfterMs);
    }

    for (int w = 0; w < OverlayConfig::kWeaponCount; ++w) {
        char k[64];
        const auto& r = c.rcsWeapons[w];
        snprintf(k, sizeof(k), "rcs%d_enabled", w);  b(k, r.enabled);
        snprintf(k, sizeof(k), "rcs%d_strengthX", w); fl(k, r.strengthX);
        snprintf(k, sizeof(k), "rcs%d_strengthY", w); fl(k, r.strengthY);
        snprintf(k, sizeof(k), "rcs%d_startBullet", w); i(k, r.startBullet);
        snprintf(k, sizeof(k), "rcs%d_errorDeg", w); fl(k, r.errorDeg);
        snprintf(k, sizeof(k), "rcs%d_errorHz", w); fl(k, r.errorHz);
        snprintf(k, sizeof(k), "rcs%d_errorJitter", w); fl(k, r.errorJitter);
    }

    b("bhop", c.bhop);
    b("autoStrafe", c.autoStrafe);
    b("autoStop", c.autoStop);
    b("radarHack", c.radarHack);
    b("noFlash", c.noFlash);
    b("obsBypass", c.obsBypass);

    i("bindEsp", c.bindEsp);
    i("bindChams", c.bindChams);
    i("bindBhop", c.bindBhop);
    i("bindRadar", c.bindRadar);
    i("bindNoFlash", c.bindNoFlash);
    i("bindGrenadeTraj", c.bindGrenadeTraj);
    i("bindSoundEsp", c.bindSoundEsp);

    b("fxRain", c.fxRain);
    b("fxSnow", c.fxSnow);
    b("fxSparks", c.fxSparks);
    b("fxKillAnim", c.fxKillAnim);
    fl("fxIntensity", c.fxIntensity);
    col("fxRainColor", c.fxRainColor);
    col("fxSnowColor", c.fxSnowColor);
    col("fxSparksColor", c.fxSparksColor);
    col("fxKillColor", c.fxKillColor);

    b("soundEsp", c.soundEsp);
    b("soundEspChamsBurst", c.soundEspChamsBurst);
    col("soundEspColor", c.soundEspColor);
    fl("soundEspMaxDist", c.soundEspMaxDist);
    fl("soundEspMinSpeed", c.soundEspMinSpeed);
    fl("soundEspRadius", c.soundEspRadius);
    fl("soundEspDuration", c.soundEspDuration);
    fl("soundEspThickness", c.soundEspThickness);
    i("soundEspRingCount", c.soundEspRingCount);
    b("soundEspFill", c.soundEspFill);

    b("hitmarker", c.hitmarker);
    b("crosshairCustom", c.crosshairCustom);
    col("crosshairColor", c.crosshairColor);
    fl("crosshairSize", c.crosshairSize);
    fl("crosshairGap", c.crosshairGap);
    fl("crosshairThick", c.crosshairThick);
    b("spectatorList", c.spectatorList);
    b("grenadeTrajectory", c.grenadeTrajectory);

    b("showWatermark", c.showWatermark);
    fprintf(f, "watermarkNick %s\n", c.watermarkNick);

    const bool ok = ferror(f) == 0;
    fclose(f);
    Log("config saved: %s", file.c_str());
    return ok;
}

bool Renderer::LoadConfig(const char* path) {
    const std::string file = (path && path[0]) ? std::string(path) : DefaultConfigPath();
    FILE* f = fopen(file.c_str(), "rb");
    if (!f) return false;
    OverlayConfig nc; // keep defaults for unknown keys
    nc.darkTheme = cfg.darkTheme;
    int fileVersion = 1;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char key[64]{};
        if (sscanf(line, "%63s", key) != 1) continue;
        const char* rest = line + strlen(key);
        auto b = [&](bool& dst) { int v = 0; if (sscanf(rest, "%d", &v) == 1) dst = v != 0; };
        auto i = [&](int& dst) { int v = 0; if (sscanf(rest, "%d", &v) == 1) dst = v; };
        auto fl = [&](float& dst) { float v = 0.f; if (sscanf(rest, "%f", &v) == 1) dst = v; };
        auto col = [&](float dst[4]) {
            float a[4]{};
            if (sscanf(rest, "%f %f %f %f", &a[0], &a[1], &a[2], &a[3]) == 4)
                for (int j = 0; j < 4; ++j) dst[j] = a[j];
        };
        auto off = [&](EspElementOffset& dst) {
            float a[4]{};
            if (sscanf(rest, "%f %f %f %f", &a[0], &a[1], &a[2], &a[3]) == 4) {
                dst.nx = a[0]; dst.ny = a[1]; dst.px = a[2]; dst.py = a[3];
                ClampEspOffset(dst);
            }
        };

        if (!strcmp(key, "cfgVersion")) i(fileVersion);
        else if (!strcmp(key, "darkTheme")) b(nc.darkTheme);
        else if (!strcmp(key, "lang")) i(nc.lang);
        else if (!strcmp(key, "colorPreset")) i(nc.colorPreset);
        else if (!strcmp(key, "accentColor")) col(nc.accentColor);
        else if (!strcmp(key, "espEnabled")) b(nc.espEnabled);
        else if (!strcmp(key, "espOnlyVisible")) b(nc.espOnlyVisible);
        else if (!strcmp(key, "espBox")) b(nc.espBox);
        else if (!strcmp(key, "espSkeleton")) b(nc.espSkeleton);
        else if (!strcmp(key, "espHead")) b(nc.espHead);
        else if (!strcmp(key, "espHealth")) b(nc.espHealth);
        else if (!strcmp(key, "espName")) b(nc.espName);
        else if (!strcmp(key, "espWeapon")) b(nc.espWeapon);
        else if (!strcmp(key, "espDistance")) b(nc.espDistance);
        else if (!strcmp(key, "espSnapline")) b(nc.espSnapline);
        else if (!strcmp(key, "espBoxColor")) col(nc.espBoxColor);
        else if (!strcmp(key, "espSkelColor")) col(nc.espSkelColor);
        else if (!strcmp(key, "espNameColor")) col(nc.espNameColor);
        else if (!strcmp(key, "espWeaponColor")) col(nc.espWeaponColor);
        else if (!strcmp(key, "espWeaponWorld")) b(nc.espWeaponWorld);
        else if (!strcmp(key, "espWeaponBox")) b(nc.espWeaponBox);
        else if (!strcmp(key, "espWeaponDist")) b(nc.espWeaponDist);
        else if (!strcmp(key, "espWeaponName")) b(nc.espWeaponName);
        else if (!strcmp(key, "espWeaponWorldColor")) col(nc.espWeaponWorldColor);
        else if (!strcmp(key, "chamsEnabled")) b(nc.chamsEnabled);
        else if (!strcmp(key, "chamsVisColor")) col(nc.chamsVisColor);
        else if (!strcmp(key, "chamsOccColor")) col(nc.chamsOccColor);
        else if (!strcmp(key, "chamsVisStyle")) i(nc.chamsVisStyle);
        else if (!strcmp(key, "chamsOccStyle")) i(nc.chamsOccStyle);
        else if (!strcmp(key, "aimbotEnabled")) b(nc.aimbotEnabled);
        else if (!strcmp(key, "aimbotKey")) i(nc.aimbotKey);
        else if (!strcmp(key, "triggerKey")) i(nc.triggerKey);
        else if (!strcmp(key, "aimbotDrawFov")) b(nc.aimbotDrawFov);
        else if (!strcmp(key, "aimbotDrawTarget")) b(nc.aimbotDrawTarget);
        else if (!strcmp(key, "aimbotFlashCheck")) b(nc.aimbotFlashCheck);
        else if (!strcmp(key, "aimbotOnlyVisible")) b(nc.aimbotOnlyVisible);
        else if (!strcmp(key, "triggerOnlyVisible")) b(nc.triggerOnlyVisible);
        else if (!strcmp(key, "aimbotFov")) fl(nc.aimbotFov);
        else if (!strcmp(key, "aimbotSmooth")) fl(nc.aimbotSmooth);
        else if (!strcmp(key, "aimbotBone")) i(nc.aimbotBone);
        else if (!strcmp(key, "aimbotHitboxMask")) i(nc.aimbotHitboxMask);
        else if (!strcmp(key, "aimbotTargetSwitchDelay")) fl(nc.aimbotTargetSwitchDelay);
        else if (!strcmp(key, "hitHeadRadius")) fl(nc.hitHeadRadius);
        else if (!strcmp(key, "hitBodyRadius")) fl(nc.hitBodyRadius);
        else if (!strcmp(key, "hitLegsRadius")) fl(nc.hitLegsRadius);
        else if (!strcmp(key, "hitArmsRadius")) fl(nc.hitArmsRadius);
        else if (!strncmp(key, "espLayout_", 10)) {
            for (int e = 0; e < EspElemCount; ++e)
                if (!strcmp(key + 10, kEspElementNames[e])) off(nc.espLayout[e]);
        }
        else if (!strncmp(key, "espWeaponLayout_", 16)) {
            const char* field = key + 16;
            if (!strcmp(field, "box")) off(nc.espWeaponLayout.box);
            else if (!strcmp(field, "name")) off(nc.espWeaponLayout.name);
            else if (!strcmp(field, "distance")) off(nc.espWeaponLayout.distance);
        }
        else if (!strcmp(key, "gateVisibility")) b(nc.gateVisibility);
        else if (!strcmp(key, "gateMemoryMs")) i(nc.gateMemoryMs);
        else if (!strcmp(key, "gateSmoke")) b(nc.gateSmoke);
        else if (!strcmp(key, "smokeRadius")) fl(nc.smokeRadius);
        else if (!strcmp(key, "gateFailOpen")) b(nc.gateFailOpen);
        else if (!strcmp(key, "nnRecoil")) b(nc.nnRecoil);
        else if (!strcmp(key, "nnRecoilStrength")) fl(nc.nnRecoilStrength);
        else if (!strcmp(key, "nnRecord")) b(nc.nnRecord);
        else if (!strcmp(key, "nnRanker")) b(nc.nnRanker);
        else if (!strcmp(key, "nnRankerThreshold")) fl(nc.nnRankerThreshold);
        else if (!strcmp(key, "weaponSelected")) i(nc.weaponSelected);
        else if (!strcmp(key, "triggerHitboxMask")) i(nc.triggerHitboxMask);
        else if (!strcmp(key, "bhop")) b(nc.bhop);
        else if (!strcmp(key, "autoStrafe")) b(nc.autoStrafe);
        else if (!strcmp(key, "autoStop")) b(nc.autoStop);
        else if (!strcmp(key, "radarHack")) b(nc.radarHack);
        else if (!strcmp(key, "noFlash")) b(nc.noFlash);
        else if (!strcmp(key, "obsBypass")) b(nc.obsBypass);
        else if (!strcmp(key, "bindEsp")) i(nc.bindEsp);
        else if (!strcmp(key, "bindChams")) i(nc.bindChams);
        else if (!strcmp(key, "bindBhop")) i(nc.bindBhop);
        else if (!strcmp(key, "bindRadar")) i(nc.bindRadar);
        else if (!strcmp(key, "bindNoFlash")) i(nc.bindNoFlash);
        else if (!strcmp(key, "bindGrenadeTraj")) i(nc.bindGrenadeTraj);
        else if (!strcmp(key, "bindSoundEsp")) i(nc.bindSoundEsp);
        else if (!strcmp(key, "fxRain")) b(nc.fxRain);
        else if (!strcmp(key, "fxSnow")) b(nc.fxSnow);
        else if (!strcmp(key, "fxSparks")) b(nc.fxSparks);
        else if (!strcmp(key, "fxKillAnim")) b(nc.fxKillAnim);
        else if (!strcmp(key, "fxIntensity")) fl(nc.fxIntensity);
        else if (!strcmp(key, "fxRainColor")) col(nc.fxRainColor);
        else if (!strcmp(key, "fxSnowColor")) col(nc.fxSnowColor);
        else if (!strcmp(key, "fxSparksColor")) col(nc.fxSparksColor);
        else if (!strcmp(key, "fxKillColor")) col(nc.fxKillColor);
        else if (!strcmp(key, "soundEsp")) b(nc.soundEsp);
        else if (!strcmp(key, "soundEspChamsBurst")) b(nc.soundEspChamsBurst);
        else if (!strcmp(key, "soundEspColor")) col(nc.soundEspColor);
        else if (!strcmp(key, "soundEspMaxDist")) fl(nc.soundEspMaxDist);
        else if (!strcmp(key, "soundEspMinSpeed")) fl(nc.soundEspMinSpeed);
        else if (!strcmp(key, "soundEspRadius")) fl(nc.soundEspRadius);
        else if (!strcmp(key, "soundEspDuration")) fl(nc.soundEspDuration);
        else if (!strcmp(key, "soundEspThickness")) fl(nc.soundEspThickness);
        else if (!strcmp(key, "soundEspRingCount")) i(nc.soundEspRingCount);
        else if (!strcmp(key, "soundEspFill")) b(nc.soundEspFill);
        else if (!strcmp(key, "hitmarker")) b(nc.hitmarker);
        else if (!strcmp(key, "crosshairCustom")) b(nc.crosshairCustom);
        else if (!strcmp(key, "crosshairColor")) col(nc.crosshairColor);
        else if (!strcmp(key, "crosshairSize")) fl(nc.crosshairSize);
        else if (!strcmp(key, "crosshairGap")) fl(nc.crosshairGap);
        else if (!strcmp(key, "crosshairThick")) fl(nc.crosshairThick);
        else if (!strcmp(key, "spectatorList")) b(nc.spectatorList);
        else if (!strcmp(key, "grenadeTrajectory")) b(nc.grenadeTrajectory);
        else if (!strcmp(key, "showWatermark")) b(nc.showWatermark);
        else if (!strcmp(key, "watermarkNick")) {
            char nick[32]{};
            if (sscanf(rest, " %31[^\r\n]", nick) == 1)
                snprintf(nc.watermarkNick, sizeof(nc.watermarkNick), "%s", nick);
        }
        else {
            int w = -1;
            char field[32]{};
            if (sscanf(key, "aimw%d_%31s", &w, field) == 2 &&
                w >= 0 && w < OverlayConfig::kWeaponCount) {
                if (!strcmp(field, "enabled")) b(nc.aimWeapons[w]);
            } else if (sscanf(key, "trig%d_%31s", &w, field) == 2 &&
                w >= 0 && w < OverlayConfig::kWeaponCount) {
                auto& t = nc.triggerWeapons[w];
                if (!strcmp(field, "enabled")) b(t.enabled);
                else if (!strcmp(field, "useAim")) b(t.useAim);
                else if (!strcmp(field, "sticky")) b(t.sticky);
                else if (!strcmp(field, "delayBefore")) fl(t.delayBeforeMs);
                else if (!strcmp(field, "delayAfter")) fl(t.delayAfterMs);
            } else if (sscanf(key, "rcs%d_%31s", &w, field) == 2 &&
                       w >= 0 && w < OverlayConfig::kWeaponCount) {
                auto& r = nc.rcsWeapons[w];
                if (!strcmp(field, "enabled")) b(r.enabled);
                else if (!strcmp(field, "strengthX")) fl(r.strengthX);
                else if (!strcmp(field, "strengthY")) fl(r.strengthY);
                else if (!strcmp(field, "startBullet")) i(r.startBullet);
                else if (!strcmp(field, "errorDeg")) fl(r.errorDeg);
                else if (!strcmp(field, "errorHz")) fl(r.errorHz);
                else if (!strcmp(field, "errorJitter")) fl(r.errorJitter);
            }
        }
    }
    fclose(f);
    if (fileVersion < 2) {
        // v2: RCS now tracks the exact extrapolated PunchAt instead of the raw base
        // snapshot. Reset the stale half-strength / 50%-horizontal values (and the
        // NN blend) that users saved while compensating for the old estimator bug.
        for (int w = 0; w < OverlayConfig::kWeaponCount; ++w) {
            auto& r = nc.rcsWeapons[w];
            r.strengthX = 100.f;
            r.strengthY = 100.f;
            r.startBullet = 1;
            r.errorDeg = 0.f;
            r.errorHz = 1.2f;
            r.errorJitter = 0.f;
        }
        nc.nnRecoil = false;
        nc.nnRecoilStrength = 0.f;
    }
    if (nc.weaponSelected < 0 || nc.weaponSelected >= OverlayConfig::kWeaponCount)
        nc.weaponSelected = 0;
    auto clampRadius = [](float& r) {
        if (!std::isfinite(r)) r = 4.f;
        r = std::clamp(r, 0.5f, 40.f);
    };
    clampRadius(nc.hitHeadRadius);
    clampRadius(nc.hitBodyRadius);
    clampRadius(nc.hitLegsRadius);
    clampRadius(nc.hitArmsRadius);
    ClampEspLayout(nc.espLayout);
    ClampWeaponEspLayout(nc.espWeaponLayout);
    if (nc.activeTab < 0 || nc.activeTab > 4) nc.activeTab = 0;
    if (nc.visualSubTab < 0 || nc.visualSubTab > 4) nc.visualSubTab = 0;
    cfg = nc;
    ApplyTheme(cfg.darkTheme);
    Log("config loaded: %s", file.c_str());
    return true;
}

bool Renderer::PassSearch(const char* label) const {
    if (!searchOpen_ || searchBuf_[0] == '\0') return true;
    return StrContainsI(label, searchBuf_);
}

bool Renderer::CompactColorEdit(const char* label, float col[4]) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 2));
    const bool changed = ImGui::ColorEdit4(label, col,
        ImGuiColorEditFlags_NoInputs |
        ImGuiColorEditFlags_AlphaBar |
        ImGuiColorEditFlags_NoSidePreview |
        ImGuiColorEditFlags_DisplayHex);
    ImGui::PopStyleVar(2);
    return changed;
}

// toggle + optional small color square on the right of label (icon size == letter height)
bool Renderer::ToggleRow(const char* label, bool* v, float* color) {
    // hash label + color ptr so every row is unique even with same text
    ImGui::PushID(label);
    ImGui::PushID((void*)color);
    ImGui::PushID((void*)v);
    const float h  = ImGui::GetFrameHeight() * 0.90f;
    const float sw = h * 1.80f;
    const float colorSz = ImGui::GetTextLineHeight(); // match letter size
    const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);

    const float rowStart = ImGui::GetCursorPosX();
    const float rowW = ImGui::GetContentRegionAvail().x;
    const float rowY = ImGui::GetCursorPosY();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);

    if (color) {
        ImGui::SameLine(0.f, 6.f);
        const float labelH = ImGui::GetItemRectSize().y;
        const float yOff = (labelH - colorSz) * 0.5f;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + yOff);

        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.f);
        // unique IDs per row — avoids "2 visible items with conflicting ID"
        if (ImGui::ColorButton("##swatch", ImVec4(color[0], color[1], color[2], color[3]),
                ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_NoTooltip,
                ImVec2(colorSz, colorSz))) {
            ImGui::OpenPopup("##color_popup");
        }
        if (ImGui::BeginPopup("##color_popup")) {
            ImGui::SetNextItemWidth(180.f);
            ImGui::ColorPicker4("##picker", color,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview |
                ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueBar);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        ImGui::SetCursorPosY(rowY);
    }

    // switch at right edge
    ImGui::SameLine(rowStart + rowW - sw);
    ImGui::SetCursorPosY(rowY);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::InvisibleButton("##sw", ImVec2(sw, h));
    if (ImGui::IsItemClicked())
        *v = !*v;
    const bool hovered = ImGui::IsItemHovered();
    const float rad = h * 0.5f;
    ImU32 track = *v ? ImGui::ColorConvertFloat4ToU32(acc) : IM_COL32(55, 55, 62, 255);
    if (hovered && !*v) track = IM_COL32(70, 70, 80, 255);
    dl->AddRectFilled(p, ImVec2(p.x + sw, p.y + h), track, rad);
    const float knob = h - 4.f;
    const float kx = *v ? (p.x + sw - knob - 2.f) : (p.x + 2.f);
    dl->AddCircleFilled(ImVec2(kx + knob * 0.5f, p.y + h * 0.5f), knob * 0.5f,
        IM_COL32(245, 245, 248, 255));

    ImGui::PopID(); // v
    ImGui::PopID(); // color
    ImGui::PopID(); // label
    return false;
}


// -----------------------------------------------------------------------
// Create
// -----------------------------------------------------------------------
bool Renderer::Create(const wchar_t* title) {
    Destroy();
    instance_ = GetModuleHandleW(nullptr);

    // Per-monitor DPI awareness so screen coordinates match game pixels on scaled displays.
    // Resolved dynamically: older SDK headers do not declare the API or the context constant.
    {
        using SetDpiCtxFn = BOOL(WINAPI*)(void*);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        FARPROC raw = user32 ? GetProcAddress(user32, "SetProcessDpiAwarenessContext") : nullptr;
        auto fn = reinterpret_cast<SetDpiCtxFn>(reinterpret_cast<void*>(raw));
        if (fn) fn(reinterpret_cast<void*>(-4)); // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = Renderer::WndProc;
    wc.hInstance     = instance_;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    width_  = GetSystemMetrics(SM_CXSCREEN);
    height_ = GetSystemMetrics(SM_CYSCREEN);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED |
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClassName, title ? title : L"Silenzio", WS_POPUP,
        0, 0, width_, height_, nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;

    // Colorkey transparency: the layered window needs SetLayeredWindowAttributes or it is
    // never painted at all. Clear colour is pure black, so the key is black too: cleared
    // areas become click-through and antialiased glyph edges fade to a dark fringe instead
    // of the magenta halo the old RGB(255,0,255) key produced.
    SetLayeredWindowAttributes(hwnd_, RGB(0, 0, 0), 0, LWA_COLORKEY);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);

    if (!InitD3D()) { Log("D3D11 init failed"); return false; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename  = nullptr;

    static const ImWchar textRanges[] = { 0x0020,0x00FF, 0x0400,0x04FF, 0 };
    static const ImWchar iconRanges[] = { 0xE000, 0xF8FF, 0 };

    char regPath[MAX_PATH]{}, boldPath[MAX_PATH]{}, iconPath[MAX_PATH]{};
    const bool haveReg  = ResourcePath("Roboto-Regular.ttf", regPath, sizeof(regPath));
    const bool haveBold = ResourcePath("Roboto-Bold.ttf", boldPath, sizeof(boldPath));
    const bool haveIcon = ResourcePath("fa-solid-900.ttf", iconPath, sizeof(iconPath));

    // body — larger + denser
    {
        ImFontConfig fc;
        fc.OversampleH = 3; fc.OversampleV = 3;
        fc.RasterizerMultiply = 1.22f;
        if (haveReg) {
            fontBody_ = io.Fonts->AddFontFromFileTTF(regPath, 18.f, &fc, textRanges);
            Log("Regular: %s", regPath);
        }
        if (!fontBody_) {
            Log("Roboto-Regular missing — default");
            fontBody_ = io.Fonts->AddFontDefault();
        }
        if (haveIcon) {
            ImFontConfig ic;
            ic.OversampleH = 2; ic.OversampleV = 2;
            ic.MergeMode = true; ic.GlyphMinAdvanceX = 18.f;
            fontIcons_ = io.Fonts->AddFontFromFileTTF(iconPath, 16.f, &ic, iconRanges);
            Log("Icons: %s", iconPath);
        }
    }

    // bold tabs
    {
        ImFontConfig fc;
        fc.OversampleH = 3; fc.OversampleV = 3;
        if (haveBold) {
            fontBold_ = io.Fonts->AddFontFromFileTTF(boldPath, 19.f, &fc, textRanges);
            Log("Bold: %s", boldPath);
        } else if (haveReg) {
            fc.RasterizerMultiply = 1.40f;
            fontBold_ = io.Fonts->AddFontFromFileTTF(regPath, 19.f, &fc, textRanges);
        }
        if (!fontBold_) fontBold_ = fontBody_;
        if (haveIcon) {
            ImFontConfig ic;
            ic.OversampleH = 2; ic.OversampleV = 2;
            ic.MergeMode = true; ic.GlyphMinAdvanceX = 19.f;
            io.Fonts->AddFontFromFileTTF(iconPath, 17.f, &ic, iconRanges);
        }
    }

    // title brand
    {
        ImFontConfig fc;
        fc.OversampleH = 4; fc.OversampleV = 4;
        if (haveBold)
            fontTitle_ = io.Fonts->AddFontFromFileTTF(boldPath, 26.f, &fc, textRanges);
        else if (haveReg) {
            fc.RasterizerMultiply = 1.45f;
            fontTitle_ = io.Fonts->AddFontFromFileTTF(regPath, 26.f, &fc, textRanges);
        }
        if (!fontTitle_) fontTitle_ = fontBold_;
    }

    io.FontDefault = fontBody_;

    // Load the saved config at startup. Without this every launch came up with
    // OverlayConfig defaults, so features saved as enabled (chams, ESP) stayed off
    // until the user pressed "Load" by hand.
    if (!LoadConfig()) Log("config: %s not found — defaults", DefaultConfigPath().c_str());

    ApplyColorPreset(cfg.colorPreset);
    ApplyTheme(cfg.darkTheme);
    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(device_, ctx_);
    running_.store(true);
    Log("renderer up — DEL toggles menu");
    return true;
}

// -----------------------------------------------------------------------
// D3D
// -----------------------------------------------------------------------
bool Renderer::InitD3D() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width  = (UINT)width_;
    sd.BufferDesc.Height = (UINT)height_;
    // RGBA8 + DWM frame extension: the swapchain alpha channel composites per pixel, so
    // antialiased glyph edges fade to transparent instead of picking up a colorkey tint.
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags        = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage  = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.Windowed     = TRUE;
    sd.SwapEffect   = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
        &swapchain_, &device_, &fl, &ctx_))) return false;
    return CreateRenderTarget();
}

bool Renderer::CreateRenderTarget() {
    ID3D11Texture2D* buf = nullptr;
    swapchain_->GetBuffer(0, IID_PPV_ARGS(&buf));
    if (!buf) return false;
    device_->CreateRenderTargetView(buf, nullptr, &rtv_);
    buf->Release();
    return rtv_ != nullptr;
}

void Renderer::CleanupRenderTarget() {
    if (rtv_) { rtv_->Release(); rtv_ = nullptr; }
}

void Renderer::CleanupD3D() {
    CleanupRenderTarget();
    if (swapchain_) { swapchain_->Release(); swapchain_ = nullptr; }
    if (ctx_)       { ctx_->Release();       ctx_       = nullptr; }
    if (device_)    { device_->Release();    device_    = nullptr; }
}

void Renderer::Destroy() {
    running_.store(false);
    if (ImGui::GetCurrentContext()) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    CleanupD3D();
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
    if (instance_) UnregisterClassW(kClassName, instance_);
    fontBody_ = fontBold_ = fontTitle_ = fontIcons_ = nullptr;
}

bool Renderer::Pump() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_QUIT) { running_.store(false); return false; }
    }
    // DEL is handled once, in WndProc (overlay window) and edge-detected in the frame loop.
    return running_.load();
}

// -----------------------------------------------------------------------
// Brand
// -----------------------------------------------------------------------
void Renderer::DrawBrand() {
    ImGui::PushFont(fontTitle_);

    const ImVec4 red = ImVec4(cfg.accentColor[0], cfg.accentColor[1],
                              cfg.accentColor[2], 1.f);
    const ImVec4 white = cfg.darkTheme
        ? ImVec4(0.96f, 0.96f, 0.98f, 1.f)
        : ImVec4(0.12f, 0.12f, 0.14f, 1.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    const float sz = ImGui::GetFontSize();

    const char* part1 = "SILEN";
    const char* part2 = "ZIO";
    ImVec2 s1 = ImGui::CalcTextSize(part1);
    ImVec2 s2 = ImGui::CalcTextSize(part2);

    dl->AddText(pos, ImGui::ColorConvertFloat4ToU32(red), part1);
    dl->AddText(ImVec2(pos.x + s1.x, pos.y),
                ImGui::ColorConvertFloat4ToU32(white), part2);

    ImGui::Dummy(ImVec2(s1.x + s2.x + 4.f, sz));
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Header tabs
// -----------------------------------------------------------------------
void Renderer::DrawHeaderTabs(bool ru, float fillW) {
    struct TabDef { const char* icon; const char* nameRU; const char* nameEN; };
    static const TabDef tabs[] = {
        { ICON_FA_CROSSHAIR, "Аимбот",         "Aimbot"    },
        { ICON_FA_EYE,       "Визуал",         "Visual"    },
        { ICON_FA_SLIDERS,   "Отдача",         "Recoil"    },
        { ICON_FA_BOLT,      "Разное",         "Misc"      },
        { ICON_FA_GEAR,      "Настройки",      "Settings"  },
    };
    constexpr int kTabCount = 5;
    const float gap = 4.f;
    // weighted widths so "Отдача"/"Recoil" and "Инвентарь" fit
    static const float kWeight[kTabCount] = { 1.05f, 1.05f, 1.15f, 1.00f, 1.20f };
    float wSum = 0.f; for (float w : kWeight) wSum += w;
    const float unit = (fillW > 0.f)
        ? (fillW - gap * (kTabCount - 1)) / wSum
        : 0.f;

    const ImVec4 a(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);

    ImGui::PushFont(fontBold_);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(gap, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.f);

    for (int i = 0; i < kTabCount; ++i) {
        const bool active = (cfg.activeTab == i);
        const char* name  = ru ? tabs[i].nameRU : tabs[i].nameEN;
        std::string label = std::string(tabs[i].icon) + "  " + name;

        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button,        a);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(a.x*1.1f, a.y*1.1f, a.z*1.1f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(a.x*0.85f, a.y*0.85f, a.z*0.85f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text,          ImVec4(1.f, 1.f, 1.f, 1.f));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.f, 0.f, 0.f, 0.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(a.x, a.y, a.z, 0.35f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(a.x, a.y, a.z, 0.55f));
            ImGui::PushStyleColor(ImGuiCol_Text,          ImVec4(0.72f, 0.72f, 0.76f, 1.f));
        }

        char id[64];
        snprintf(id, sizeof(id), "%s##ht%d", label.c_str(), i);
        const float tabW = unit * kWeight[i];
        if (ImGui::Button(id, ImVec2(tabW > 8.f ? tabW : 0.f, 0)))
            cfg.activeTab = i;
        ImGui::PopStyleColor(4);

        if (i + 1 < kTabCount)
            ImGui::SameLine(0.f, gap);
    }

    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Toolbar
// -----------------------------------------------------------------------
void Renderer::DrawToolbar(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    ImGui::PushFont(fontBold_);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 5));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(4, 0));

    const float btnW = ImGui::GetFrameHeight() + 8.f;

    if (ImGui::Button(cfg.darkTheme ? ICON_FA_MOON : ICON_FA_SUN, ImVec2(btnW, 0))) {
        cfg.darkTheme = !cfg.darkTheme;
        ApplyTheme(cfg.darkTheme);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Тема", "Theme"));
    ImGui::SameLine();

    if (ImGui::Button(ICON_FA_LANGUAGE, ImVec2(btnW, 0)))
        cfg.lang = ru ? 1 : 0;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s (%s)", T("Язык", "Language"), ru ? "EN" : "RU");
    ImGui::SameLine();

    if (ImGui::Button(ICON_FA_FLOPPY, ImVec2(btnW, 0))) {
        const bool ok = SaveConfig();
        PushToast(ok ? T("Конфиг сохранён", "Config saved")
                     : T("Не удалось сохранить", "Save failed"), 2.f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Сохранить", "Save"));
    ImGui::SameLine();

    if (ImGui::Button(ICON_FA_FOLDER, ImVec2(btnW, 0))) {
        const bool ok = LoadConfig();
        PushToast(ok ? T("Конфиг загружен", "Config loaded")
                     : T("Не удалось загрузить", "Load failed"), 2.f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Загрузить", "Load"));
    ImGui::SameLine();

    {
        const bool on = searchOpen_;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1,1,1,1));
        }
        if (ImGui::Button(ICON_FA_SEARCH, ImVec2(btnW, 0))) {
            searchOpen_ = !searchOpen_;
            if (!searchOpen_) searchBuf_[0] = '\0';
        }
        if (on) ImGui::PopStyleColor(2);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Поиск", "Search"));
    ImGui::SameLine();

    if (ImGui::Button(ICON_FA_GEAR, ImVec2(btnW, 0)))
        cfg.activeTab = 4;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Настройки", "Settings"));
    ImGui::SameLine();

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.08f, 0.10f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.12f, 0.14f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.08f, 0.10f, 1.f));
    if (ImGui::Button(ICON_FA_POWER, ImVec2(btnW, 0))) {
        RequestQuit();
        PostQuitMessage(0);
    }
    ImGui::PopStyleColor(3);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Выключить клиент", "Quit client"));

    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Search bar under header
// -----------------------------------------------------------------------
void Renderer::DrawSearchBar(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::PushFont(fontBody_);
    if (ImGui::InputTextWithHint("##search",
            T("Поиск функций...", "Search features..."),
            searchBuf_, sizeof(searchBuf_))) {
        // live filter — PassSearch reads searchBuf_
    }
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere(-1);
    ImGui::PopFont();
    ImGui::PopStyleVar();
}

// -----------------------------------------------------------------------
// Watermark (always, outside menu)
// -----------------------------------------------------------------------
void Renderer::DrawWatermark() {
    if (!cfg.showWatermark) return;

    const float fps = ImGui::GetIO().Framerate;
    // ping stub — real value needs game read; show placeholder
    const int ping = 0;

    char timeBuf[16];
    {
        time_t now = time(nullptr);
        tm t{};
#if defined(_MSC_VER)
        localtime_s(&t, &now);
#else
        localtime_s(&t, &now); // mingw-w64
#endif
        std::snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
    }

    char line[160];
    std::snprintf(line, sizeof(line), "SILENZIO  |  %s  |  FPS %.0f  |  ping %d  |  %s",
        cfg.watermarkNick[0] ? cfg.watermarkNick : "player",
        fps, ping, timeBuf);

    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::SetNextWindowPos(ImVec2(12.f, 10.f), ImGuiCond_Always);
    ImGui::PushFont(fontBold_);
    ImGui::Begin("##wm", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBackground);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    // crisp white text with a soft neutral shadow (no colour tint on the shadow)
    dl->AddText(ImVec2(p.x + 1.f, p.y + 1.f), IM_COL32(0, 0, 0, 170), line);
    dl->AddText(ImVec2(p.x, p.y), IM_COL32(255, 255, 255, 255), line);
    ImGui::Dummy(ImGui::CalcTextSize(line));

    ImGui::End();
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Toasts top-right
// -----------------------------------------------------------------------
void Renderer::DrawToasts() {
    const float dt = ImGui::GetIO().DeltaTime;
    const float pad = 12.f;
    float y = pad;

    ImGui::PushFont(fontBody_);
    for (int i = 0; i < kMaxToasts; ++i) {
        Toast& t = toasts_[i];
        if (!t.active) continue;
        t.life -= dt;
        if (t.life <= 0.f) { t.active = false; continue; }

        const float alpha = (std::min)(1.f, t.life / 0.35f); // fade last 0.35s
        ImVec2 textSz = ImGui::CalcTextSize(t.text);
        const float w = textSz.x + 28.f;
        const float h = textSz.y + 16.f;
        const float x = (float)width_ - w - pad;

        ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, h));
        ImGui::SetNextWindowBgAlpha(0.88f * alpha);

        char wid[32];
        snprintf(wid, sizeof(wid), "##toast%d", i);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 8));
        ImGui::PushStyleColor(ImGuiCol_WindowBg,
            ImVec4(0.08f, 0.08f, 0.10f, 0.92f * alpha));
        ImGui::PushStyleColor(ImGuiCol_Border,
            ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 0.7f * alpha));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.95f, 0.97f, alpha));

        ImGui::Begin(wid, nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextUnformatted(t.text);
        ImGui::End();

        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        y += h + 8.f;
    }
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Tabs content
// -----------------------------------------------------------------------
// -----------------------------------------------------------------------
// Shared weapon picker — one selection drives aim, trigger and recoil
// -----------------------------------------------------------------------
void Renderer::WeaponPicker(const char* id, int* selected, bool ru,
                            const bool* enabledFlags, float width) {
    ImGui::PushID(id);
    const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImU32 accU32 = ImGui::ColorConvertFloat4ToU32(acc);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float avail = (width > 20.f) ? width : ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    // Narrow columns fall back to a single per-row chip so labels never clip and the
    // list never overflows horizontally; wide columns use two per row.
    const int   cols  = (avail >= 200.f) ? 2 : 1;
    const float chipW = (avail - gap * (float)(cols - 1)) / (float)cols;
    const float chipH = ImGui::GetFrameHeight() * 1.25f;

    for (int gi = 0; gi < kWeaponGroupCount; ++gi) {
        const auto& g = kWeaponGroups[gi];

        bool anyOn = false;
        if (enabledFlags)
            for (int j = 0; g.slots[j] != -1; ++j)
                if (enabledFlags[g.slots[j]]) { anyOn = true; break; }

        ImGui::PushStyleColor(ImGuiCol_Text, anyOn
            ? ImVec4(acc.x, acc.y, acc.z, 1.f)
            : ImVec4(0.58f, 0.58f, 0.63f, 1.f));
        ImGui::TextUnformatted(ru ? g.nameRU : g.nameEN);
        ImGui::PopStyleColor();

        for (int j = 0, col = 0; g.slots[j] != -1; ++j, ++col) {
            const int slot = g.slots[j];
            const bool on = (*selected == slot);
            const bool hasProfile = enabledFlags ? enabledFlags[slot] : false;

            if (col > 0) {
                if (col % cols != 0) ImGui::SameLine(0.f, gap);
            }

            ImGui::PushID(slot);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##chip", ImVec2(chipW, chipH));
            const bool hovered = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) *selected = slot;

            const ImVec2 q(p.x + chipW, p.y + chipH);
            ImU32 bg = on ? IM_COL32((int)(acc.x * 255 * 0.32f), (int)(acc.y * 255 * 0.32f),
                                     (int)(acc.z * 255 * 0.32f), 255)
                          : IM_COL32(26, 26, 31, 255);
            if (hovered && !on) bg = IM_COL32(40, 40, 48, 255);
            dl->AddRectFilled(p, q, bg, 5.f);
            dl->AddRect(p, q, on ? accU32 : IM_COL32(52, 52, 60, 255), 5.f, 0, on ? 1.6f : 1.f);

            const char* name = WeaponName(slot, ru);
            const char* shortLabel = "?";
            for (const auto& w : kWeapons)
                if (w.slot == slot) { shortLabel = w.shortName; break; }
            // use the short label when the full name would not fit the chip
            if (ImGui::CalcTextSize(name).x + 20.f > chipW) name = shortLabel;
            const ImVec2 ts = ImGui::CalcTextSize(name);
            // clip long names so a narrow chip can never paint past its border
            const float textMaxX = q.x - (hasProfile ? 18.f : 8.f);
            dl->PushClipRect(p, ImVec2(textMaxX, q.y), true);
            dl->AddText(ImVec2(p.x + 8.f, p.y + (chipH - ts.y) * 0.5f),
                        on ? IM_COL32(255, 255, 255, 255) : IM_COL32(205, 205, 212, 255), name);
            dl->PopClipRect();

            if (hasProfile) {
                dl->AddCircleFilled(ImVec2(q.x - 9.f, p.y + chipH * 0.5f), 3.2f, accU32, 10);
            }
            ImGui::PopID();
        }
        ImGui::Spacing();
    }
    ImGui::PopID();
}

void Renderer::DrawTabAimbot(bool ru) {
    static bool captureAimKey = false;
    static bool captureTriggerKey = false;
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap * 2.f) * 0.34f;
    const float c1 = (avail - gap * 2.f) * 0.33f;

    // ---- Col 0: aimbot ----
    ImGui::BeginChild("##aim_c0", ImVec2(c0, 0), true);
    SectionHeader(T("Аимбот", "Aimbot"));
    ToggleRow(T("Включить", "Enable"), &cfg.aimbotEnabled);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Клавиша", "Key"));
    ImGui::SameLine();
    DrawKeyBind("aim_key", &cfg.aimbotKey, &captureAimKey);

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Плавность", "Smooth"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##smooth", &cfg.aimbotSmooth, 1.f, 30.f, "%.2f");
    ImGui::TextUnformatted("FOV");
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##fov", &cfg.aimbotFov, 0.5f, 30.f, "%.2f");
    ToggleRow(T("Показать FOV", "Show FOV"), &cfg.aimbotDrawFov, cfg.accentColor);
    ToggleRow(T("Показать цель", "Show target"), &cfg.aimbotDrawTarget, cfg.accentColor);
    ToggleRow(T("Проверка ослепления", "Flash check"), &cfg.aimbotFlashCheck);
    ToggleRow(T("Только видимые (аим)", "Only visible (aim)"), &cfg.aimbotOnlyVisible);

    ImGui::Spacing();
    SectionHeader(T("Хитбокс аима", "Aim hitbox"));
    {
        bool hHead = (cfg.aimbotHitboxMask & 1) != 0;
        bool hBody = (cfg.aimbotHitboxMask & 2) != 0;
        bool hLegs = (cfg.aimbotHitboxMask & 4) != 0;
        bool hArms = (cfg.aimbotHitboxMask & 8) != 0;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
        if (ImGui::Checkbox(ru ? "Голова##aim" : "Head##aim", &hHead))
            cfg.aimbotHitboxMask = hHead ? (cfg.aimbotHitboxMask | 1) : (cfg.aimbotHitboxMask & ~1);
        ImGui::SameLine();
        if (ImGui::Checkbox(ru ? "Тело##aim" : "Body##aim", &hBody))
            cfg.aimbotHitboxMask = hBody ? (cfg.aimbotHitboxMask | 2) : (cfg.aimbotHitboxMask & ~2);
        if (ImGui::Checkbox(ru ? "Ноги##aim" : "Legs##aim", &hLegs))
            cfg.aimbotHitboxMask = hLegs ? (cfg.aimbotHitboxMask | 4) : (cfg.aimbotHitboxMask & ~4);
        ImGui::SameLine();
        if (ImGui::Checkbox(ru ? "Руки##aim" : "Arms##aim", &hArms))
            cfg.aimbotHitboxMask = hArms ? (cfg.aimbotHitboxMask | 8) : (cfg.aimbotHitboxMask & ~8);
        ImGui::PopStyleVar();
    }
    ImGui::TextUnformatted(T("Радиусы (юниты)", "Radii (units)"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat(ru ? "Голова##hr" : "Head##hr", &cfg.hitHeadRadius, 1.f, 16.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat(ru ? "Тело##br" : "Body##br", &cfg.hitBodyRadius, 2.f, 30.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat(ru ? "Ноги##lr" : "Legs##lr", &cfg.hitLegsRadius, 1.f, 20.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat(ru ? "Руки##ar" : "Arms##ar", &cfg.hitArmsRadius, 1.f, 16.f, "%.1f");

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Смена цели", "Target switch"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##tsw", &cfg.aimbotTargetSwitchDelay, 0.f, 500.f, "%.0fms");

    ImGui::Spacing();
    SectionHeader(T("Гейт видимости", "Visibility gate"));
    ToggleRow(T("Жёсткий гейт", "Hard gate"), &cfg.gateVisibility);
    ImGui::BeginDisabled(!cfg.gateVisibility);
    ImGui::TextUnformatted(T("Память (мс)", "Memory (ms)"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderInt("##gatemem", &cfg.gateMemoryMs, 0, 1000, "%d ms");
    ToggleRow(T("Дым", "Smoke"), &cfg.gateSmoke);
    ImGui::TextUnformatted(T("Радиус дыма", "Smoke radius"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##smoker", &cfg.smokeRadius, 40.f, 300.f, "%.0f");
    ToggleRow(T("Fail-open", "Fail-open"), &cfg.gateFailOpen);
    ImGui::EndDisabled();
    if (Aimbot::MaskUnavailable()) {
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
                           T("Маска пуста — гейт открыт", "Mask empty — gate is open"));
    }

    ImGui::Spacing();
    SectionHeader(T("NN ранжирование", "NN ranker"));
    ToggleRow(T("Включить ранкер", "Enable ranker"), &cfg.nnRanker);
    ImGui::BeginDisabled(!cfg.nnRanker);
    ImGui::TextUnformatted(T("Порог уверенности", "Confidence"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##nnrank", &cfg.nnRankerThreshold, 0.25f, 1.f, "%.2f");
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Сквозь стены не целится — только по видимым.",
                                "Never aims through walls — visible targets only."));
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: triggerbot ----
    ImGui::BeginChild("##aim_c1", ImVec2(c1, 0), true);
    SectionHeader(T("Триггербот", "Triggerbot"));
    auto& tw = cfg.triggerWeapons[cfg.weaponSelected];
    ToggleRow(T("Включить", "Enable"), &tw.enabled);
    cfg.triggerMaster = tw.enabled;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Клавиша", "Key"));
    ImGui::SameLine();
    DrawKeyBind("trigger_key", &cfg.triggerKey, &captureTriggerKey);

    ToggleRow(T("Использовать хитбокс аима", "Use aim hitbox"), &tw.useAim);
    ToggleRow(T("Липкий режим", "Sticky"), &tw.sticky);
    ToggleRow(T("Только видимые (триггер)", "Only visible (trigger)"), &cfg.triggerOnlyVisible);

    ImGui::Spacing();
    SectionHeader(T("Хитбокс триггера", "Trigger hitbox"));
    {
        bool tHead = (cfg.triggerHitboxMask & 1) != 0;
        bool tBody = (cfg.triggerHitboxMask & 2) != 0;
        bool tLegs = (cfg.triggerHitboxMask & 4) != 0;
        bool tArms = (cfg.triggerHitboxMask & 8) != 0;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
        if (ImGui::Checkbox(ru ? "Голова##trig" : "Head##trig", &tHead))
            cfg.triggerHitboxMask = tHead ? (cfg.triggerHitboxMask | 1) : (cfg.triggerHitboxMask & ~1);
        ImGui::SameLine();
        if (ImGui::Checkbox(ru ? "Тело##trig" : "Body##trig", &tBody))
            cfg.triggerHitboxMask = tBody ? (cfg.triggerHitboxMask | 2) : (cfg.triggerHitboxMask & ~2);
        if (ImGui::Checkbox(ru ? "Ноги##trig" : "Legs##trig", &tLegs))
            cfg.triggerHitboxMask = tLegs ? (cfg.triggerHitboxMask | 4) : (cfg.triggerHitboxMask & ~4);
        ImGui::SameLine();
        if (ImGui::Checkbox(ru ? "Руки##trig" : "Arms##trig", &tArms))
            cfg.triggerHitboxMask = tArms ? (cfg.triggerHitboxMask | 8) : (cfg.triggerHitboxMask & ~8);
        ImGui::PopStyleVar();
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Задержка перед", "Delay before"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##tdb", &tw.delayBeforeMs, 0.f, 200.f, "%.0fms");
    ImGui::TextUnformatted(T("Задержка после", "Delay after"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##tda", &tw.delayAfterMs, 0.f, 300.f, "%.0fms");

    ImGui::Spacing();
    const float halfW = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
    if (ImGui::Button(T("Копировать", "Copy"), ImVec2(halfW, 0))) {
        cfg.triggerClipboard = tw;
        cfg.triggerClipboardValid = true;
    }
    ImGui::SameLine(0.f, 6.f);
    ImGui::BeginDisabled(!cfg.triggerClipboardValid);
    if (ImGui::Button(T("Вставить", "Paste"), ImVec2(halfW, 0)))
        tw = cfg.triggerClipboard;
    ImGui::EndDisabled();
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 2: shared weapon selection ----
    ImGui::BeginChild("##aim_c2", ImVec2(0, 0), true);
    SectionHeader(T("Оружие (общее)", "Weapon (shared)"));

    bool trigEnabled[Silenzio::OverlayConfig::kWeaponCount];
    for (int i = 0; i < Silenzio::OverlayConfig::kWeaponCount; ++i)
        trigEnabled[i] = cfg.triggerWeapons[i].enabled;
    WeaponPicker("aim_weapons", &cfg.weaponSelected, ru, trigEnabled, 0.f);

    ImGui::Spacing();
    SectionHeader(WeaponName(cfg.weaponSelected, ru));
    const int sel = cfg.weaponSelected;
    ToggleRow(T("Аим на этом оружии", "Aim on this weapon"), &cfg.aimWeapons[sel]);
    ToggleRow(T("Триггер на этом оружии", "Trigger on this weapon"), &cfg.triggerWeapons[sel].enabled);
    ToggleRow(T("Отдача на этом оружии", "Recoil on this weapon"), &cfg.rcsWeapons[sel].enabled);
    ImGui::TextDisabled("%s", T("Один выбор — аим, триггер и отдача.",
                                "One selection drives aim, trigger and recoil."));
    ImGui::EndChild();
}


void Renderer::DrawEspPreview(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const bool weaponTab = (cfg.visualSubTab == 2);

    static p3d::CharacterPreview playerPreview;
    static p3d::D3D11PreviewTexture playerTexture;
    static bool playerLookupDone = false;
    static bool playerModelLoaded = false;

    static p3d::CharacterPreview weaponPreview;
    static p3d::D3D11PreviewTexture weaponTexture;
    static bool weaponLookupDone = false;
    static bool weaponModelLoaded = false;

    if (!playerLookupDone) {
        playerLookupDone = true;
        char a1[MAX_PATH], a2[MAX_PATH], a3[MAX_PATH], a4[MAX_PATH];
        BuildExeRelative(a1, sizeof(a1), "Resources\\cs2_standard.obj");
        BuildExeRelative(a2, sizeof(a2), "CS2\\Resources\\cs2_standard.obj");
        BuildExeRelative(a3, sizeof(a3), "..\\Resources\\cs2_standard.obj");
        BuildExeRelative(a4, sizeof(a4), "..\\CS2\\Resources\\cs2_standard.obj");
        const char* candidates[] = {
            a1, a2, a3, a4,
            "Resources/cs2_standard.obj",
            "CS2/Resources/cs2_standard.obj",
            ".\\Resources\\cs2_standard.obj",
            "C:\\silenzio\\CS2\\Resources\\cs2_standard.obj",
            nullptr
        };
        for (int i = 0; candidates[i]; ++i) {
            if (candidates[i][0] && FileExists(candidates[i]) && playerPreview.loadObj(candidates[i])) {
                playerModelLoaded = true;
                Log("player obj loaded: %s", candidates[i]);
                break;
            }
        }
    }

    if (!weaponLookupDone) {
        weaponLookupDone = true;
        char a1[MAX_PATH], a2[MAX_PATH], a3[MAX_PATH], a4[MAX_PATH];
        BuildExeRelative(a1, sizeof(a1), "Resources\\ak47_counter_strike_2.obj");
        BuildExeRelative(a2, sizeof(a2), "CS2\\Resources\\ak47_counter_strike_2.obj");
        BuildExeRelative(a3, sizeof(a3), "..\\Resources\\ak47_counter_strike_2.obj");
        BuildExeRelative(a4, sizeof(a4), "..\\CS2\\Resources\\ak47_counter_strike_2.obj");
        const char* candidates[] = {
            a1, a2, a3, a4,
            "Resources/ak47_counter_strike_2.obj",
            "CS2/Resources/ak47_counter_strike_2.obj",
            ".\\Resources\\ak47_counter_strike_2.obj",
            "C:\\silenzio\\CS2\\Resources\\ak47_counter_strike_2.obj",
            nullptr
        };
        for (int i = 0; candidates[i]; ++i) {
            if (candidates[i][0] && FileExists(candidates[i]) && weaponPreview.loadObj(candidates[i])) {
                weaponModelLoaded = true;
                weaponPreview.setZoom(5.2f); // farther = smaller in frame
                Log("weapon obj loaded: %s", candidates[i]);
                break;
            }
        }
    }

    p3d::CharacterPreview& preview = weaponTab ? weaponPreview : playerPreview;
    p3d::D3D11PreviewTexture& texture = weaponTab ? weaponTexture : playerTexture;
    const bool modelLoaded = weaponTab ? weaponModelLoaded : playerModelLoaded;

    ImGui::BeginChild("##esp_preview", ImVec2(0, 0), true, ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushFont(fontBold_);
    ImGui::TextUnformatted(weaponTab ? T("Превью оружия", "Weapon preview") : T("Превью", "Preview"));
    ImGui::PopFont();
    ImGui::SameLine();
    if (ImGui::SmallButton(T("Сброс раскладки", "Reset layout"))) {
        if (weaponTab) ResetWeaponEspLayout(cfg.espWeaponLayout);
        else ResetEspLayout(cfg.espLayout);
    }
    ImGui::Separator();

    const bool breaksPinning = weaponTab
        ? !EspOffsetIsZero(cfg.espWeaponLayout.box)
        : (!EspOffsetIsZero(cfg.espLayout[EspElemBox]) ||
           !EspOffsetIsZero(cfg.espLayout[EspElemSkeleton]));
    if (breaksPinning) {
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
            T("Ручной сдвиг бокса/скелета ломает привязку к модели",
              "Manual box/skeleton shift breaks model pinning"));
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 100.f) avail.x = 100.f;
    if (avail.y < 160.f) avail.y = 160.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 panelMin = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(panelMin, ImVec2(panelMin.x + avail.x, panelMin.y + avail.y),
                      IM_COL32(28, 28, 32, 255), 6.f);

    preview.setSkeletonVisible(false); // the shared ESP overlay draws the skeleton

    static float pvBoneX[Silenzio::Player::kMaxBones]{};
    static float pvBoneY[Silenzio::Player::kMaxBones]{};
    static bool  pvBoneOk[Silenzio::Player::kMaxBones]{};

    auto BuildPreviewFrame = [&](const ImVec2& origin,
                                 EspDraw::PlayerView& pvOut,
                                 EspDraw::WeaponView& wvOut) -> bool {
        pvOut = {};
        wvOut = {};
        const int pw = preview.width();
        const int ph = preview.height();
        if (pw <= 0 || ph <= 0) return false;
        const p3d::ScreenBounds b = preview.projectedBounds();
        if (!b.valid) return false;
        const float sx = avail.x / static_cast<float>(pw);
        const float sy = avail.y / static_cast<float>(ph);
        auto mapX = [&](float x) { return origin.x + x * sx; };
        auto mapY = [&](float y) { return origin.y + y * sy; };
        const float x0 = mapX(b.minX), x1 = mapX(b.maxX);
        const float y0 = mapY(b.minY), y1 = mapY(b.maxY);
        if (!(x1 - x0 > 1.f) || !(y1 - y0 > 1.f)) return false;

        pvOut.hx = (x0 + x1) * 0.5f;
        pvOut.hy = y0;
        pvOut.boxW = x1 - x0;
        pvOut.boxH = y1 - y0;
        pvOut.sx = pvOut.hx;
        pvOut.sy = y1;
        pvOut.health = 75;
        pvOut.name = cfg.watermarkNick[0] ? cfg.watermarkNick : "enemy";
        pvOut.weapon = "AK-47";
        pvOut.distance = 18.f;

        // Preview rig joints -> CS2 skeleton slots used by the shared ESP drawing.
        static constexpr int kRigToSlot[Silenzio::Player::kMaxBones] = {
            4, 3, 2, 1, 0, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
        };
        const auto& joints = preview.projectedJoints();
        for (int i = 0; i < Silenzio::Player::kMaxBones; ++i) {
            pvBoneX[i] = pvBoneY[i] = 0.f;
            pvBoneOk[i] = false;
            const int rig = kRigToSlot[i];
            if (rig >= 0 && rig < static_cast<int>(joints.size()) && joints[rig].visible) {
                pvBoneX[i] = mapX(joints[rig].x);
                pvBoneY[i] = mapY(joints[rig].y);
                pvBoneOk[i] = true;
            }
        }
        pvOut.boneX = pvBoneX;
        pvOut.boneY = pvBoneY;
        pvOut.boneOk = pvBoneOk;
        pvOut.boneCount = Silenzio::Player::kMaxBones;
        pvOut.hasBones = joints.size() >= 16;

        wvOut.name = "AK-47";
        wvOut.sx = pvOut.hx;
        wvOut.sy = pvOut.hy + pvOut.boxH * 0.5f;
        wvOut.boxW = pvOut.boxW;
        wvOut.boxH = pvOut.boxH;
        wvOut.distanceM = 12.f;
        return true;
    };

    struct PreviewMarker { int elem = 0; ImVec2 center{}; };
    auto BuildMarkers = [&](const EspDraw::PlayerView& pv, const EspDraw::WeaponView& wv,
                            PreviewMarker* out, int cap) -> int {
        int n = 0;
        auto add = [&](int elem, ImVec2 c) {
            if (n < cap) out[n++] = PreviewMarker{ elem, c };
        };
        if (weaponTab) {
            if (!cfg.espWeaponWorld) return 0;
            if (cfg.espWeaponBox) add(0, EspDraw::WeaponCenter(wv, 0, cfg.espWeaponLayout));
            if (cfg.espWeaponName) add(1, EspDraw::WeaponCenter(wv, 1, cfg.espWeaponLayout));
            if (cfg.espWeaponDist) add(2, EspDraw::WeaponCenter(wv, 2, cfg.espWeaponLayout));
        } else {
            if (!cfg.espEnabled) return 0;
            if (cfg.espBox) add(EspElemBox, EspDraw::ElementCenter(pv, EspElemBox, cfg.espLayout));
            if (cfg.espSkeleton) add(EspElemSkeleton, EspDraw::ElementCenter(pv, EspElemSkeleton, cfg.espLayout));
            if (cfg.espHead) add(EspElemHead, EspDraw::ElementCenter(pv, EspElemHead, cfg.espLayout));
            if (cfg.espHealth) add(EspElemHealth, EspDraw::ElementCenter(pv, EspElemHealth, cfg.espLayout));
            if (cfg.espName) add(EspElemName, EspDraw::ElementCenter(pv, EspElemName, cfg.espLayout));
            if (cfg.espWeapon) add(EspElemWeapon, EspDraw::ElementCenter(pv, EspElemWeapon, cfg.espLayout));
            if (cfg.espDistance) add(EspElemDistance, EspDraw::ElementCenter(pv, EspElemDistance, cfg.espLayout));
            if (cfg.espSnapline) add(EspElemSnapline, EspDraw::ElementCenter(pv, EspElemSnapline, cfg.espLayout));
        }
        return n;
    };

    EspDraw::PlayerView pvBefore;
    EspDraw::WeaponView wvBefore;
    const bool frameOk = BuildPreviewFrame(panelMin, pvBefore, wvBefore);
    PreviewMarker markers[EspElemCount];
    const int markerCount = frameOk ? BuildMarkers(pvBefore, wvBefore, markers, EspElemCount) : 0;

    static int  s_dragElem = -1;
    static bool s_dragWeapon = false;
    if (s_dragElem >= 0 && (s_dragWeapon != weaponTab || !ImGui::IsMouseDown(ImGuiMouseButton_Left)))
        s_dragElem = -1;

    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 canvasEnd(panelMin.x + avail.x, panelMin.y + avail.y);
    const bool mouseInCanvas = io.MousePos.x >= panelMin.x && io.MousePos.x <= canvasEnd.x &&
                               io.MousePos.y >= panelMin.y && io.MousePos.y <= canvasEnd.y;
    bool overMarker = false;
    bool dragFresh = false;
    if (frameOk && mouseInCanvas) {
        for (int i = 0; i < markerCount; ++i) {
            const float dx = io.MousePos.x - markers[i].center.x;
            const float dy = io.MousePos.y - markers[i].center.y;
            if (dx * dx + dy * dy > 10.f * 10.f) continue;
            overMarker = true;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && s_dragElem < 0) {
                s_dragElem = markers[i].elem;
                s_dragWeapon = weaponTab;
                dragFresh = true;
            }
            break;
        }
    }

    if (frameOk && s_dragElem >= 0 && s_dragWeapon == weaponTab && !dragFresh) {
        const float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
        if (dx != 0.f || dy != 0.f) {
            const float bw = weaponTab ? wvBefore.boxW : pvBefore.boxW;
            const float bh = weaponTab ? wvBefore.boxH : pvBefore.boxH;
            const ImVec2 baseC = weaponTab
                ? EspDraw::WeaponBaseCenter(wvBefore, s_dragElem)
                : EspDraw::BaseCenter(pvBefore, s_dragElem);
            EspElementOffset& o = weaponTab ? cfg.espWeaponLayout[s_dragElem]
                                            : cfg.espLayout[s_dragElem];
            NudgeEspOffset(o, dx, dy, bw, bh);
            ClampEspOffsetToRect(o, baseC.x, baseC.y, bw, bh,
                                 panelMin.x + 4.f, panelMin.y + 4.f,
                                 canvasEnd.x - 4.f, canvasEnd.y - 4.f);
        }
    }

    const bool blockCamera = (s_dragElem >= 0) || overMarker;
    preview.setAutoRotate(!blockCamera);
    const char* canvasId = weaponTab ? "esp-preview-weapon-3d" : "esp-preview-3d";
    p3d::drawCharacterPreview(canvasId, preview, texture, device_, ctx_, avail, 180.f, true, blockCamera);
    const ImVec2 canvasMin = ImGui::GetItemRectMin();

    EspDraw::PlayerView pv;
    EspDraw::WeaponView wv;
    const bool drawOk = BuildPreviewFrame(canvasMin, pv, wv);

    auto colU32 = [](const float c[4]) -> ImU32 {
        return IM_COL32(static_cast<int>(c[0] * 255.f), static_cast<int>(c[1] * 255.f),
                        static_cast<int>(c[2] * 255.f), static_cast<int>(c[3] * 255.f));
    };
    const ImU32 accU32 = colU32(cfg.accentColor);

    if (drawOk) {
        if (weaponTab) {
            EspDraw::WeaponView view = wv;
            const bool on = cfg.espWeaponWorld;
            view.showBox = on && cfg.espWeaponBox;
            view.showName = on && cfg.espWeaponName;
            view.showDistance = on && cfg.espWeaponDist;
            view.boxColor = colU32(cfg.espWeaponWorldColor);
            view.textColor = IM_COL32(255, 255, 255, 255);
            EspDraw::DrawWeapon(dl, view, cfg.espWeaponLayout);
        } else {
            EspDraw::PlayerStyle st;
            const bool on = cfg.espEnabled;
            st.showBox = on && cfg.espBox;
            st.showSkeleton = on && cfg.espSkeleton;
            st.showHead = on && cfg.espHead;
            st.showHealth = on && cfg.espHealth;
            st.showName = on && cfg.espName;
            st.showWeapon = on && cfg.espWeapon;
            st.showDistance = on && cfg.espDistance;
            st.showSnapline = on && cfg.espSnapline;
            st.colBox = colU32(cfg.espBoxColor);
            st.colSkel = colU32(cfg.espSkelColor);
            st.colName = IM_COL32(255, 255, 255, 255);
            st.colWeapon = colU32(cfg.espWeaponColor);
            st.colDistance = IM_COL32(255, 255, 255, 255);
            st.colHealthText = IM_COL32(255, 255, 255, 200);
            EspDraw::DrawPlayer(dl, pv, st, cfg.espLayout,
                                static_cast<int>(avail.x), static_cast<int>(avail.y), canvasMin);
        }

        PreviewMarker drawMarkers[EspElemCount];
        const int dn = BuildMarkers(pv, wv, drawMarkers, EspElemCount);
        for (int i = 0; i < dn; ++i) {
            dl->AddCircleFilled(drawMarkers[i].center, 5.f, IM_COL32(20, 20, 24, 170));
            dl->AddCircle(drawMarkers[i].center, 7.f, accU32, 14, 2.f);
            dl->AddCircleFilled(drawMarkers[i].center, 2.2f, accU32);
        }
    }

    if (!modelLoaded) {
        const char* note = weaponTab
            ? T("OBJ оружия не найден: Resources/ak47_counter_strike_2.obj",
                "Weapon OBJ not found: Resources/ak47_counter_strike_2.obj")
            : T("OBJ персонажа не найден: Resources/cs2_standard.obj",
                "Player OBJ not found: Resources/cs2_standard.obj");
        dl->AddText(ImVec2(panelMin.x + 6.f, panelMin.y + avail.y - ImGui::GetTextLineHeightWithSpacing()),
                    IM_COL32(230, 190, 110, 230), note);
    }
    ImGui::EndChild();
}

void Renderer::DrawEspEnemies(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    SectionHeader(T("ESP", "ESP"));
    ToggleRow(T("Включить ESP", "Enable ESP"), &cfg.espEnabled);
    ImGui::SameLine();
    {
        static bool capEsp = false;
        ImGui::TextUnformatted(T("Бинд", "Bind"));
        ImGui::SameLine();
        DrawKeyBind("bind_esp", &cfg.bindEsp, &capEsp);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T("0 / Unbound = всегда при включении", "Unbound = always on while enabled"));
    }
    ToggleRow(T("Только видимые", "Only visible"), &cfg.espOnlyVisible);

    ImGui::Spacing();
    SectionHeader(T("Игрок", "Player"));
    ToggleRow(T("Рамка", "Box"), &cfg.espBox, cfg.espBoxColor);
    ToggleRow(T("Скелет", "Skeleton"), &cfg.espSkeleton, cfg.espSkelColor);
    ToggleRow(T("Голова", "Head"), &cfg.espHead);

    ImGui::Spacing();
    SectionHeader(T("Инфо", "Info"));
    ToggleRow(T("Здоровье", "Health"), &cfg.espHealth);
    ToggleRow(T("Оружие", "Weapon"), &cfg.espWeapon, cfg.espWeaponColor);
    ToggleRow(T("Ник", "Name"), &cfg.espName, cfg.espNameColor);
    ToggleRow(T("Дистанция", "Distance"), &cfg.espDistance);
    ToggleRow(T("Линия до цели", "Snapline"), &cfg.espSnapline, cfg.espBoxColor);

    ImGui::Spacing();
    SectionHeader(T("Sound ESP", "Sound ESP"));
    ToggleRow(T("Sound ESP", "Sound ESP"), &cfg.soundEsp, cfg.soundEspColor);
    if (cfg.soundEsp) {
        ToggleRow(T("Чамсы на шаг", "Chams on step"), &cfg.soundEspChamsBurst);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Пока враг топает — чамсы вспыхивают (даже only-visible)",
                "While enemy steps — chams flash (even only-visible)"));
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderFloat(T("Дистанция##snd", "Distance##snd"), &cfg.soundEspMaxDist, 200.f, 2500.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderFloat(T("Мин. скорость", "Min speed"), &cfg.soundEspMinSpeed, 10.f, 200.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderFloat(T("Радиус кольца", "Ring radius"), &cfg.soundEspRadius, 6.f, 90.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderFloat(T("Время жизни", "Lifetime"), &cfg.soundEspDuration, 0.25f, 2.5f, "%.2f s");
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderFloat(T("Толщина", "Thickness"), &cfg.soundEspThickness, 0.8f, 6.f, "%.1f px");
        ImGui::SetNextItemWidth(160.f);
        ImGui::SliderInt(T("Колец", "Rings"), &cfg.soundEspRingCount, 1, 3);
        ToggleRow(T("Заливка", "Fill"), &cfg.soundEspFill, cfg.soundEspColor);
    }
}

void Renderer::DrawEspWeapons(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    SectionHeader(T("ESP оружия", "Weapon ESP"));
    ToggleRow(T("Включить", "Enable"), &cfg.espWeaponWorld);
    if (!cfg.espEnabled) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.70f, 0.30f, 1.f));
        ImGui::TextWrapped("%s", T("Мастер ESP выключен — оружие в мире тоже не рисуется",
                                   "Master ESP is off — world weapons stay hidden"));
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    SectionHeader(T("Выкинутое оружие", "Dropped weapons"));
    ImGui::BeginDisabled(!cfg.espWeaponWorld);
    ToggleRow(T("Рамка", "Box"), &cfg.espWeaponBox, cfg.espWeaponWorldColor);
    ToggleRow(T("Название", "Name"), &cfg.espWeaponName, cfg.espWeaponWorldColor);
    ToggleRow(T("Дистанция", "Distance"), &cfg.espWeaponDist);
    ImGui::EndDisabled();

    ImGui::Spacing();
    SectionHeader(T("Отображение", "Display"));
    ImGui::TextDisabled("%s", T("Цвет общий для рамки и названия",
                                "One color for the box and the name"));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::ColorEdit4("##weap_col", cfg.espWeaponWorldColor,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar |
        ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayHex);
    ImGui::PopStyleVar();
    ImGui::SameLine();
    ImGui::TextDisabled(T("палитра", "palette"));
}

void Renderer::DrawChamsPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const char* stylesRU[] = { "Плоский", "Затенённый", "Каркас", "Свечение", "Металл" };
    const char* stylesEN[] = { "Flat", "Shaded", "Wire", "Glow", "Metallic" };
    const char* styleTipsRU[] = {
        "Сплошная заливка модели",
        "Заливка с затенением по граням",
        "Только контур (wireframe)",
        "Яркая заливка со свечением",
        "Заливка с металлическим отливом",
    };
    const char* styleTipsEN[] = {
        "Solid mesh fill",
        "Mesh fill with shaded faces",
        "Outline only (wireframe)",
        "Bright fill with glow",
        "Fill with metallic sheen",
    };

    // left controls + right 3D model (same layout as ESP enemies tab)
    const float previewW = 260.f;
    ImGui::BeginChild("##chams_left", ImVec2(-previewW - 8.f, 0), false);

    ToggleRow(T("Включить Chams", "Enable Chams"), &cfg.chamsEnabled);
    ImGui::SameLine();
    {
        static bool capChams = false;
        ImGui::TextUnformatted(T("Бинд", "Bind"));
        ImGui::SameLine();
        DrawKeyBind("bind_chams", &cfg.bindChams, &capChams);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T("Unbound = всегда при вкл", "Unbound = always while on"));
    }

    auto StyleChips = [&](const char* id, int* style) {
        ImGui::PushID(id);
        const float gap = 6.f;
        const float w = (ImGui::GetContentRegionAvail().x - gap * 4.f) / 5.f;
        for (int i = 0; i < 5; ++i) {
            const bool on = (*style == i);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.14f, 0.16f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.78f, 0.82f, 1.f));
            }
            if (ImGui::Button(ru ? stylesRU[i] : stylesEN[i], ImVec2(w, 28.f)))
                *style = i;
            if (on) ImGui::PopStyleColor(2);
            else ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", ru ? styleTipsRU[i] : styleTipsEN[i]);
            if (i + 1 < 5) ImGui::SameLine(0.f, gap);
        }
        ImGui::PopID();
    };

    ImGui::Spacing();
    SectionHeader(T("Видимые", "Visible"));
    StyleChips("vis_styles", &cfg.chamsVisStyle);
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Цвет заливки", "Fill color"));
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::ColorEdit4("##vis_col", cfg.chamsVisColor,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview);
    ImGui::PopStyleVar();

    ImGui::Spacing();
    SectionHeader(T("За стенами", "Through walls"));
    StyleChips("occ_styles", &cfg.chamsOccStyle);
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Цвет заливки", "Fill color"));
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::ColorEdit4("##occ_col", cfg.chamsOccColor,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview);
    ImGui::PopStyleVar();

    ImGui::Spacing();
    ImGui::TextDisabled("%s", T(
        "0/1/3/4 = сплошная заливка модели. 2 = контур.",
        "0/1/3/4 = solid mesh fill. 2 = outline."));

    ImGui::EndChild();

    ImGui::SameLine();

    // right — 3D character preview (reuse ESP player model)
    ImGui::BeginChild("##chams_right", ImVec2(previewW, 0), false);

    static p3d::CharacterPreview chamsPreview;
    static p3d::D3D11PreviewTexture chamsTexture;
    static bool chamsLookupDone = false;
    if (!chamsLookupDone) {
        chamsLookupDone = true;
        char a1[MAX_PATH], a2[MAX_PATH], a3[MAX_PATH], a4[MAX_PATH];
        BuildExeRelative(a1, sizeof(a1), "Resources\\cs2_standard.obj");
        BuildExeRelative(a2, sizeof(a2), "CS2\\Resources\\cs2_standard.obj");
        BuildExeRelative(a3, sizeof(a3), "..\\Resources\\cs2_standard.obj");
        BuildExeRelative(a4, sizeof(a4), "..\\CS2\\Resources\\cs2_standard.obj");
        const char* candidates[] = {
            a1, a2, a3, a4,
            "Resources/cs2_standard.obj",
            "CS2/Resources/cs2_standard.obj",
            ".\\Resources\\cs2_standard.obj",
            "C:\\silenzio\\CS2\\Resources\\cs2_standard.obj",
            nullptr
        };
        for (int i = 0; candidates[i]; ++i) {
            if (candidates[i][0] && FileExists(candidates[i]) && chamsPreview.loadObj(candidates[i])) {
                Log("chams player obj loaded: %s", candidates[i]);
                break;
            }
        }
    }

    ImGui::PushFont(fontBold_);
    ImGui::TextUnformatted(T("Превью чамсов", "Chams preview"));
    ImGui::PopFont();
    ImGui::Separator();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 100.f) avail.x = 100.f;
    if (avail.y < 160.f) avail.y = 160.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 panelMin = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(panelMin, ImVec2(panelMin.x + avail.x, panelMin.y + avail.y),
                      IM_COL32(28, 28, 32, 255), 6.f);

    // style → different mesh look (not one flat tint for everything)
    const float* tint = cfg.chamsVisColor;
    float tr = tint[0], tg = tint[1], tb = tint[2];
    const int st = cfg.chamsVisStyle;
    // 0 flat 1 shaded 2 wire 3 glow 4 metallic
    if (st == 2) { // wire — desaturated dark base, lines drawn on top
        tr = 0.18f; tg = 0.18f; tb = 0.20f;
    } else if (st == 3) { // glow
        tr = std::min(1.f, tr * 1.25f);
        tg = std::min(1.f, tg * 1.25f);
        tb = std::min(1.f, tb * 1.25f);
    } else if (st == 1) {
        tr *= 0.88f; tg *= 0.88f; tb *= 0.88f;
    } else if (st == 4) { // metallic — lift midtones
        tr = std::min(1.f, tr * 0.7f + 0.35f);
        tg = std::min(1.f, tg * 0.7f + 0.35f);
        tb = std::min(1.f, tb * 0.7f + 0.35f);
    }
    if (!cfg.chamsEnabled) { tr *= 0.30f; tg *= 0.30f; tb *= 0.30f; }
    chamsPreview.setMeshTint(tr, tg, tb);
    chamsPreview.setAutoRotate(true);
    chamsPreview.setSkeletonVisible(st == 2); // wire shows bones
    p3d::drawCharacterPreview("chams-preview-3d", chamsPreview, chamsTexture,
                              device_, ctx_, avail, 180.f, true);

    // style-specific overlay on the preview canvas (like spurdo/memesense style previews)
    {
        const ImVec2 cmin = ImGui::GetItemRectMin();
        const ImVec2 cmax = ImGui::GetItemRectMax();
        const float cx = (cmin.x + cmax.x) * 0.5f;
        const float cy = (cmin.y + cmax.y) * 0.52f;
        const float h  = (cmax.y - cmin.y);
        const float tAnim = (float)ImGui::GetTime();
        const ImU32 col = IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 220);
        const ImU32 colSoft = IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 90);

        if (st == 3 && cfg.chamsEnabled) {
            // glow pulse rings
            float pulse = 0.5f + 0.5f * sinf(tAnim * 3.2f);
            dl->AddCircle(ImVec2(cx, cy - h * 0.18f), 18.f + pulse * 8.f, colSoft, 32, 3.f);
            dl->AddCircle(ImVec2(cx, cy - h * 0.18f), 28.f + pulse * 12.f,
                IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 40), 32, 2.f);
        } else if (st == 2 && cfg.chamsEnabled) {
            // wireframe limb outline sample
            auto limb = [&](float x0, float y0, float x1, float y1, float w) {
                ImVec2 a(cx + x0, cy + y0), b(cx + x1, cy + y1);
                float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx*dx+dy*dy);
                if (len < 1.f) return;
                float nx = -dy / len * w, ny = dx / len * w;
                dl->AddLine(ImVec2(a.x+nx, a.y+ny), ImVec2(b.x+nx, b.y+ny), col, 1.2f);
                dl->AddLine(ImVec2(a.x-nx, a.y-ny), ImVec2(b.x-nx, b.y-ny), col, 1.2f);
                dl->AddLine(ImVec2(a.x+nx, a.y+ny), ImVec2(a.x-nx, a.y-ny), col, 1.0f);
                dl->AddLine(ImVec2(b.x+nx, b.y+ny), ImVec2(b.x-nx, b.y-ny), col, 1.0f);
            };
            limb(0, -h*0.28f, 0, -h*0.05f, 10.f);   // torso
            limb(0, -h*0.22f, -28, 0, 6.f);          // arm L
            limb(0, -h*0.22f,  28, 0, 6.f);          // arm R
            limb(0, -h*0.05f, -12, h*0.28f, 7.f);   // leg L
            limb(0, -h*0.05f,  12, h*0.28f, 7.f);   // leg R
            dl->AddCircle(ImVec2(cx, cy - h*0.34f), 11.f, col, 16, 1.4f);
        } else if (st == 0 && cfg.chamsEnabled) {
            // flat — soft silhouette fill accent
            dl->AddCircleFilled(ImVec2(cx, cy - h*0.08f), h*0.22f,
                IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 35), 24);
        } else if (st == 4 && cfg.chamsEnabled) {
            // metallic sheen sweep
            float sweep = fmodf(tAnim * 0.35f, 1.f);
            float sx = cmin.x + (cmax.x - cmin.x) * sweep;
            dl->AddRectFilledMultiColor(
                ImVec2(sx - 18.f, cmin.y), ImVec2(sx + 18.f, cmax.y),
                IM_COL32(255,255,255,0), IM_COL32(255,255,255,55),
                IM_COL32(255,255,255,55), IM_COL32(255,255,255,0));
        }
    }

    ImGui::EndChild();
}


void Renderer::DrawWorldPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    SectionHeader(T("Объекты", "Objects"));
    ToggleRow(T("Траектории гранат", "Grenade trajectory"), &cfg.grenadeTrajectory);
    ImGui::SameLine();
    { static bool c = false; DrawKeyBind("bind_nade", &cfg.bindGrenadeTraj, &c); }

    ImGui::Spacing();
    SectionHeader(T("Погода", "Weather"));
    ToggleRow(T("Дождь", "Rain"), &cfg.fxRain, cfg.fxRainColor);
    ToggleRow(T("Снег", "Snow"), &cfg.fxSnow, cfg.fxSnowColor);
    ToggleRow(T("Искры / пыль", "Sparks / dust"), &cfg.fxSparks, cfg.fxSparksColor);
    ToggleRow(T("Анимация убийства", "Kill animation"), &cfg.fxKillAnim, cfg.fxKillColor);
    ImGui::SetNextItemWidth(180.f);
    ImGui::SliderFloat(T("Сила FX", "FX strength"), &cfg.fxIntensity, 0.1f, 1.f, "%.2f");
    ImGui::TextDisabled(T("цвет по умолчанию = натуральный", "default color = natural look"));
}

void Renderer::DrawHudPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float previewW = 260.f;
    const float c0 = (std::max)(220.f, avail - previewW - gap);

    // ---- left: settings ----
    ImGui::BeginChild("##hud_left_col", ImVec2(c0, 0), true);
    SectionHeader(T("HUD", "HUD"));
    ToggleRow(T("Watermark", "Watermark"), &cfg.showWatermark);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputText(T("Ник##hud_wm", "Nick##hud_wm"), cfg.watermarkNick, sizeof(cfg.watermarkNick));
    ImGui::TextDisabled("%s", T("Открыть/закрыть меню: DEL", "Toggle menu: DEL"));

    ImGui::Spacing();
    SectionHeader(T("Прицел", "Crosshair"));
    ToggleRow(T("Кастом прицел", "Custom crosshair"), &cfg.crosshairCustom, cfg.crosshairColor);
    ImGui::BeginDisabled(!cfg.crosshairCustom);
    ImGui::TextUnformatted(T("Размер", "Size"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##xh_size", &cfg.crosshairSize, 2.f, 20.f, "%.1f");
    ImGui::TextUnformatted(T("Зазор", "Gap"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##xh_gap", &cfg.crosshairGap, 0.f, 12.f, "%.1f");
    ImGui::TextUnformatted(T("Толщина", "Thickness"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##xh_thick", &cfg.crosshairThick, 0.5f, 4.f, "%.1f");
    ImGui::EndDisabled();

    ImGui::Spacing();
    SectionHeader(T("Бой", "Combat"));
    ToggleRow(T("Хитмаркер", "Hitmarker"), &cfg.hitmarker);
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- right: live crosshair preview ----
    ImGui::BeginChild("##hud_prev", ImVec2(0, 0), true);
    ImGui::PushFont(fontBold_);
    ImGui::TextUnformatted(T("Превью", "Preview"));
    ImGui::PopFont();
    ImGui::Separator();

    ImVec2 pa = ImGui::GetContentRegionAvail();
    if (pa.x < 80.f) pa.x = 80.f;
    if (pa.y < 120.f) pa.y = 120.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + pa.x, p0.y + pa.y);
    dl->AddRectFilled(p0, p1, IM_COL32(24, 24, 28, 255), 6.f);
    dl->AddRect(p0, p1, IM_COL32(52, 52, 60, 255), 6.f);

    const float cx = (p0.x + p1.x) * 0.5f;
    const float cy = (p0.y + p1.y) * 0.5f;
    const float scale = (std::min)(2.2f, (std::min)(pa.x, pa.y) / 120.f);
    dl->AddCircle(ImVec2(cx, cy), 1.5f, IM_COL32(120, 120, 130, 200), 8);

    if (cfg.crosshairCustom) {
        const ImU32 col = IM_COL32((int)(cfg.crosshairColor[0] * 255.f),
                                   (int)(cfg.crosshairColor[1] * 255.f),
                                   (int)(cfg.crosshairColor[2] * 255.f),
                                   (int)(cfg.crosshairColor[3] * 255.f));
        const float len = cfg.crosshairSize * scale;
        const float gapPx = cfg.crosshairGap * scale;
        const float th = (std::max)(1.f, cfg.crosshairThick * scale);
        dl->AddLine(ImVec2(cx - gapPx - len, cy), ImVec2(cx - gapPx, cy), col, th);
        dl->AddLine(ImVec2(cx + gapPx, cy), ImVec2(cx + gapPx + len, cy), col, th);
        dl->AddLine(ImVec2(cx, cy - gapPx - len), ImVec2(cx, cy - gapPx), col, th);
        dl->AddLine(ImVec2(cx, cy + gapPx), ImVec2(cx, cy + gapPx + len), col, th);
    } else {
        const char* off = T("прицел выключен", "crosshair off");
        const ImVec2 ts = ImGui::CalcTextSize(off);
        dl->AddText(ImVec2(cx - ts.x * 0.5f, cy + 18.f), IM_COL32(150, 150, 158, 220), off);
    }

    if (cfg.hitmarker) {
        const float hx = p1.x - 26.f, hy = p1.y - 26.f;
        const ImU32 hc = IM_COL32(240, 240, 245, 220);
        dl->AddLine(ImVec2(hx - 5, hy - 5), ImVec2(hx - 1, hy - 1), hc, 1.6f);
        dl->AddLine(ImVec2(hx + 1, hy - 1), ImVec2(hx + 5, hy - 5), hc, 1.6f);
        dl->AddLine(ImVec2(hx - 5, hy + 5), ImVec2(hx - 1, hy + 1), hc, 1.6f);
        dl->AddLine(ImVec2(hx + 1, hy + 1), ImVec2(hx + 5, hy + 5), hc, 1.6f);
    }
    ImGui::Dummy(pa);
    ImGui::EndChild();
}

void Renderer::DrawTabVisual(bool ru) {
    // sub-tabs: enemies / weapons / chams / world / hud
    ImGui::PushFont(fontBold_);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 0));
    const char* subsRU[] = { "Противники", "Чамсы", "Оружие", "Мир", "Худ" };
    const char* subsEN[] = { "Enemies", "Chams", "Weapons", "World", "HUD" };
    constexpr int kSubCount = 5;
    if (cfg.visualSubTab < 0 || cfg.visualSubTab >= kSubCount) cfg.visualSubTab = 0;

    // animated accent underline under active sub-tab
    static float s_tabAnimX = 0.f;
    static float s_tabAnimW = 100.f;
    static int   s_lastSub  = -1;
    static float s_contentAlpha = 1.f;
    if (s_lastSub != cfg.visualSubTab) {
        s_lastSub = cfg.visualSubTab;
        s_contentAlpha = 0.f; // fade-in on switch
    }
    s_contentAlpha = s_contentAlpha + (1.f - s_contentAlpha) * 0.18f;

    ImVec2 tabRowMin = ImGui::GetCursorScreenPos();
    for (int i = 0; i < kSubCount; ++i) {
        const bool on = (cfg.visualSubTab == i);
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1,1,1,1));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.12f, 0.14f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.75f, 0.75f, 0.78f, 1.f));
        }
        if (ImGui::Button(ru ? subsRU[i] : subsEN[i], ImVec2(100, 0)))
            cfg.visualSubTab = i;
        if (on) {
            ImVec2 mn = ImGui::GetItemRectMin();
            ImVec2 mx = ImGui::GetItemRectMax();
            s_tabAnimX += (mn.x - s_tabAnimX) * 0.22f;
            s_tabAnimW += ((mx.x - mn.x) - s_tabAnimW) * 0.22f;
        }
        ImGui::PopStyleColor(2);
        if (i + 1 < kSubCount) ImGui::SameLine();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    // sliding underline
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float y = tabRowMin.y + ImGui::GetFrameHeight() + 2.f;
        dl->AddRectFilled(ImVec2(s_tabAnimX, y), ImVec2(s_tabAnimX + s_tabAnimW, y + 2.5f),
            IM_COL32((int)(cfg.accentColor[0]*255), (int)(cfg.accentColor[1]*255),
                     (int)(cfg.accentColor[2]*255), 255), 1.f);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, s_contentAlpha);
    if (cfg.visualSubTab == 1) {
        // Чамсы — full width custom layout
        ImGui::BeginChild("##chams_root", ImVec2(0, 0), false);
        DrawChamsPanel(ru);
        ImGui::EndChild();
    } else if (cfg.visualSubTab == 3) {
        ImGui::BeginChild("##world_left", ImVec2(0, 0), false);
        DrawWorldPanel(ru);
        ImGui::EndChild();
    } else if (cfg.visualSubTab == 4) {
        ImGui::BeginChild("##hud_left", ImVec2(0, 0), false);
        DrawHudPanel(ru);
        ImGui::EndChild();
    } else {
        // enemies (0) or weapons (2) — left controls + right 3D preview
        const float previewW = 260.f;
        ImGui::BeginChild("##vis_left", ImVec2(-previewW - 8.f, 0), false);
        if (cfg.visualSubTab == 0)
            DrawEspEnemies(ru);
        else
            DrawEspWeapons(ru);
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##vis_right", ImVec2(previewW, 0), false);
        DrawEspPreview(ru);
        ImGui::EndChild();
    }
    ImGui::PopStyleVar(); // content alpha
}

void Renderer::DrawTabMisc(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap) * 0.5f;

    // ---- Col 0: movement ----
    ImGui::BeginChild("##misc_c0", ImVec2(c0, 0), true);
    if (PassSearch(T("Движение", "Movement")) || PassSearch("bhop") || PassSearch("strafe")) {
        static bool capBhop = false;
        SectionHeader(T("Движение", "Movement"));
        ToggleRow(T("Банихоп", "Bunny hop"), &cfg.bhop);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Клавиша банихопа", "Bhop key"));
        ImGui::SameLine();
        DrawKeyBind("bind_bhop", &cfg.bindBhop, &capBhop);
        ToggleRow(T("Автострейф", "Auto-strafe"), &cfg.autoStrafe);
        ToggleRow(T("Автостоп", "Auto-stop"), &cfg.autoStop);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Кратко гасит WASD при прицеливании — меньше разброс",
                "Briefly releases WASD while aiming — less spread"));
    }
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: assists ----
    ImGui::BeginChild("##misc_c1", ImVec2(0, 0), true);
    if (PassSearch(T("Помощь", "Assists")) || PassSearch("flash") || PassSearch("radar") ||
        PassSearch("obs")) {
        static bool capFlash = false;
        static bool capRadar = false;
        SectionHeader(T("Помощь", "Assists"));
        ToggleRow(T("Без ослепления", "No flash"), &cfg.noFlash);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Клавиша", "Key"));
        ImGui::SameLine();
        DrawKeyBind("bind_noflash", &cfg.bindNoFlash, &capFlash);
        ToggleRow(T("Радар", "Radar"), &cfg.radarHack);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Клавиша", "Key"));
        ImGui::SameLine();
        DrawKeyBind("bind_radar", &cfg.bindRadar, &capRadar);
        ToggleRow(T("Список наблюдателей", "Spectator list"), &cfg.spectatorList);
        ImGui::TextDisabled("%s", T("Бинд Unbound = работает без клавиши",
                                    "Unbound bind = works without key"));

        ImGui::Spacing();
        SectionHeader(T("Захват экрана", "Screen capture"));
        ToggleRow(T("OBS Bypass", "OBS Bypass"), &cfg.obsBypass);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Скрывает оверлей из OBS / Game Bar (WDA_EXCLUDEFROMCAPTURE)",
                "Hides the overlay from OBS / Game Bar (WDA_EXCLUDEFROMCAPTURE)"));
    }
    ImGui::EndChild();
}

void Renderer::DrawTabRcs(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float gap   = 6.f;
    const float cWeap = 270.f;
    const float cCtrl = 240.f;

    // ---- Col 0: shared weapon selection ----
    ImGui::BeginChild("##rcs_weap", ImVec2(cWeap, 0), true);

    SectionHeader(T("Оружие (общее)", "Weapon (shared)"));
    bool rcsEnabled[Silenzio::OverlayConfig::kWeaponCount];
    for (int i = 0; i < Silenzio::OverlayConfig::kWeaponCount; ++i)
        rcsEnabled[i] = cfg.rcsWeapons[i].enabled;
    WeaponPicker("rcs_weapons", &cfg.weaponSelected, ru, rcsEnabled, 0.f);
    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Выбор общий с аимом и триггером.",
                                "Shared with aimbot and triggerbot."));
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: controls for selected weapon ----
    ImGui::BeginChild("##rcs_ctrl", ImVec2(cCtrl, 0), true);

    const int sel = cfg.weaponSelected;
    SectionHeader(WeaponName(sel, ru));

    auto& rc = cfg.rcsWeapons[sel];
    ToggleRow(T("Контроль отдачи", "Recoil control"), &rc.enabled);
    ImGui::Spacing();
    ImGui::BeginDisabled(!rc.enabled);
    ImGui::TextUnformatted(T("Вертикаль", "Vertical"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##rcsy", &rc.strengthY, 0.f, 100.f, "%.0f%%");
    ImGui::TextUnformatted(T("Горизонталь", "Horizontal"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##rcsx", &rc.strengthX, 0.f, 100.f, "%.0f%%");
    ImGui::TextUnformatted(T("С какой пули", "Start bullet"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderInt("##rcsb", &rc.startBullet, 1, 10);

    ImGui::Spacing();
    SectionHeader(T("Погрешность", "Error"));
    ImGui::TextUnformatted(T("Амплитуда, °", "Amplitude, deg"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##rcserrdeg", &rc.errorDeg, 0.f, 2.f, "%.2f°");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Плавное отклонение контроля отдачи (0 = идеально).",
                                   "Smooth recoil-control wander (0 = perfect)."));
    ImGui::TextUnformatted(T("Частота, Гц", "Frequency, Hz"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##rcserrhz", &rc.errorHz, 0.1f, 10.f, "%.1f Hz");
    ImGui::TextUnformatted(T("Случайный джиттер, °", "Random jitter, deg"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##rcserrjit", &rc.errorJitter, 0.f, 0.5f, "%.3f°");
    ImGui::TextDisabled("%s", T("Погрешность меняется каждый спрей.",
                                "Error is re-seeded on every spray."));

    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Отдача компенсируется только по видимым целям.",
                                "Recoil is compensated only for visible targets."));
    ImGui::EndDisabled();

    ImGui::Spacing();
    SectionHeader(T("NN отдача", "NN recoil"));
    ToggleRow(T("Включить NN", "Enable NN"), &cfg.nnRecoil);
    ImGui::BeginDisabled(!cfg.nnRecoil);
    ImGui::TextUnformatted(T("Смешивание NN (0 = анализ, 1 = NN)", "NN blend (0 = analytic, 1 = NN)"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::SliderFloat("##nnstr", &cfg.nnRecoilStrength, 0.f, 1.f, "%.2f");
    ImGui::TextDisabled("%s", T("Веса обучены; при 0 поведение как у аналитики.",
                                "Weights trained; 0 reproduces analytic RCS."));
    ImGui::EndDisabled();
    ToggleRow(T("Запись данных", "Record data"), &cfg.nnRecord);
    ImGui::TextDisabled("%s: %d / %d", T("Сэмплы (отдача/ранкер)", "Samples (recoil/ranker)"),
                        Silenzio::Nn::Recorder::Get().RecoilSamples(),
                        Silenzio::Nn::Recorder::Get().RankerSamples());
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 2: bullet pattern preview ----
    ImGui::BeginChild("##rcs_prev", ImVec2(0, 0), true);
    SectionHeader(T("Превью паттерна", "Pattern Preview"));

    const float pw = ImGui::GetContentRegionAvail().x;
    const float ph = ImGui::GetContentRegionAvail().y - 4.f;
    if (pw > 20.f && ph > 20.f) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        // dark canvas
        dl->AddRectFilled(p0, ImVec2(p0.x+pw, p0.y+ph),
            IM_COL32(18,18,22,255), 6.f);
        dl->AddRect(p0, ImVec2(p0.x+pw, p0.y+ph),
            IM_COL32(52,52,60,255), 6.f);

        // AK-47 like spray pattern base (30 bullets, unit coords)
        // x=horizontal drift, y=vertical climb — raw (no compensation)
        static constexpr float kSprayX[30] = {
            0.f,  0.f,  0.1f,-0.2f, 0.3f,-0.1f,-0.4f, 0.5f,-0.3f, 0.2f,
            0.4f,-0.5f, 0.6f,-0.2f, 0.3f,-0.6f, 0.5f,-0.3f, 0.7f,-0.4f,
            0.3f,-0.6f, 0.4f,-0.5f, 0.2f,-0.7f, 0.6f,-0.3f, 0.5f,-0.4f
        };
        static constexpr float kSprayY[30] = {
            0.f, 0.3f, 0.7f, 1.1f, 1.6f, 2.1f, 2.5f, 2.8f, 3.0f, 3.1f,
            3.3f, 3.4f, 3.5f, 3.6f, 3.7f, 3.8f, 3.9f, 4.0f, 4.1f, 4.2f,
            4.3f, 4.4f, 4.5f, 4.6f, 4.7f, 4.8f, 4.9f, 5.0f, 5.1f, 5.2f
        };
        constexpr int kBullets = 30;
        const float scaleX = (pw * 0.30f);  // spread ±30% of half-width
        const float scaleY = (ph * 0.80f) / 5.2f;
        const float cx2    = p0.x + pw * 0.5f;
        const float cy2    = p0.y + ph * 0.10f;  // start near top

        // crosshair guide at the origin of the spray
        dl->AddLine({ cx2 - 10.f, cy2 }, { cx2 + 10.f, cy2 }, IM_COL32(90, 90, 100, 160), 1.f);
        dl->AddLine({ cx2, cy2 - 10.f }, { cx2, cy2 + 12.f }, IM_COL32(90, 90, 100, 160), 1.f);

        const float compX  = rc.enabled ? rc.strengthX / 100.f : 0.f;
        const float compY  = rc.enabled ? rc.strengthY / 100.f : 0.f;

        const ImU32 colNoComp  = IM_COL32(226,84,84,210);
        const ImU32 colComp    = IM_COL32(96,210,130,220);

        // draw both paths
        for (int pass = 0; pass < 2; ++pass) {
            const float cxFactor = pass == 0 ? 0.f : compX;
            const float cyFactor = pass == 0 ? 0.f : compY;
            const ImU32 col = pass == 0 ? colNoComp : colComp;
            const ImU32 lineCol = pass == 0 ? IM_COL32(226,84,84,70) : IM_COL32(96,210,130,90);
            ImVec2 prev{};
            for (int b = 0; b < kBullets; ++b) {
                // compensated position = raw - compensation * raw
                const float bx = cx2 + kSprayX[b] * scaleX * (1.f - cxFactor);
                const float by = cy2 + kSprayY[b] * scaleY * (1.f - cyFactor * 0.6f);
                if (b > 0)
                    dl->AddLine(prev, {bx,by}, lineCol, 1.0f);
                dl->AddCircleFilled({bx,by}, b==0?4.5f:2.6f, col, 10);
                prev = {bx, by};
            }
        }

        // legend
        dl->AddCircleFilled({p0.x+12, p0.y+ph-28}, 4.f, colNoComp, 10);
        dl->AddText({p0.x+22, p0.y+ph-35}, colNoComp,
            ru ? "Без контроля" : "No control");
        dl->AddCircleFilled({p0.x+12, p0.y+ph-12}, 4.f, colComp, 10);
        dl->AddText({p0.x+22, p0.y+ph-19}, colComp,
            ru ? "С контролем" : "With control");

        ImGui::Dummy(ImVec2(pw, ph));
    }
    ImGui::EndChild();
}

void Renderer::DrawTabSettings(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap * 2.f) * 0.34f;
    const float c1 = (avail - gap * 2.f) * 0.33f;

    // ---- Col 0: appearance ----
    ImGui::BeginChild("##set_c0", ImVec2(c0, 0), true);
    SectionHeader(T("Внешний вид", "Appearance"));

    ImGui::TextUnformatted(T("Тема", "Theme"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto themeBtn = [&](const char* label, bool dark) {
            const bool on = (cfg.darkTheme == dark);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            }
            if (ImGui::Button(label, ImVec2(bw, 30)) && !on) {
                cfg.darkTheme = dark;
                ApplyTheme(dark);
            }
            if (on) ImGui::PopStyleColor(2);
        };
        themeBtn(T(ICON_FA_MOON " Тёмная", ICON_FA_MOON " Dark"), true);
        ImGui::SameLine(0.f, 6.f);
        themeBtn(T(ICON_FA_SUN " Светлая", ICON_FA_SUN " Light"), false);
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Палитра", "Color preset"));
    {
        const float pw = (ImGui::GetContentRegionAvail().x - 12.f) / 3.f;
        auto presetBtn = [&](const char* name, int id, float r, float g, float b) {
            const bool on = (cfg.colorPreset == id);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(r, g, b, on ? 1.f : 0.35f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (ImGui::Button(name, ImVec2(pw, 30))) {
                ApplyColorPreset(id);
                PushToast(name, 1.5f);
            }
            ImGui::PopStyleColor(2);
        };
        presetBtn("blood", 1, 0.90f, 0.16f, 0.18f); ImGui::SameLine(0.f, 6.f);
        presetBtn("neon",  2, 0.15f, 0.85f, 0.40f); ImGui::SameLine(0.f, 6.f);
        presetBtn("ice",   3, 0.30f, 0.60f, 0.95f);
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Свой акцент", "Custom accent"));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    if (ImGui::ColorEdit4("##accent", cfg.accentColor,
            ImGuiColorEditFlags_NoInputs |
            ImGuiColorEditFlags_AlphaBar |
            ImGuiColorEditFlags_NoSidePreview |
            ImGuiColorEditFlags_DisplayHex)) {
        cfg.colorPreset = 0;
        ApplyAccent();
    }
    ImGui::PopStyleVar();
    ImGui::TextDisabled("%s", T("GUI + ESP/Chams через палитру",
                                "GUI + ESP/Chams via preset"));
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: interface ----
    ImGui::BeginChild("##set_c1", ImVec2(c1, 0), true);
    SectionHeader(T("Интерфейс", "Interface"));

    ImGui::TextUnformatted(T("Язык", "Language"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto langBtn = [&](const char* label, int lang) {
            const bool on = (cfg.lang == lang);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            }
            if (ImGui::Button(label, ImVec2(bw, 30))) cfg.lang = lang;
            if (on) ImGui::PopStyleColor(2);
        };
        langBtn("Русский", 0);
        ImGui::SameLine(0.f, 6.f);
        langBtn("English", 1);
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Меню", "Menu"));
    ImGui::TextDisabled("%s", T("Открыть / закрыть: DEL", "Toggle menu: DEL"));

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Watermark", "Watermark"));
    ToggleRow(T("Показывать", "Show"), &cfg.showWatermark);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputText(T("Ник##set_wm", "Nick##set_wm"),
                     cfg.watermarkNick, sizeof(cfg.watermarkNick));
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 2: config ----
    ImGui::BeginChild("##set_c2", ImVec2(0, 0), true);
    SectionHeader(T("Конфиг", "Config"));

    if (ImGui::Button(T(ICON_FA_FLOPPY "  Сохранить", ICON_FA_FLOPPY "  Save"),
                      ImVec2(-1.f, 32))) {
        const bool ok = SaveConfig();
        PushToast(ok ? T("Конфиг сохранён", "Config saved")
                     : T("Не удалось сохранить", "Save failed"), 2.f);
    }
    ImGui::Spacing();
    if (ImGui::Button(T(ICON_FA_FOLDER "  Загрузить", ICON_FA_FOLDER "  Load"),
                      ImVec2(-1.f, 32))) {
        const bool ok = LoadConfig();
        PushToast(ok ? T("Конфиг загружен", "Config loaded")
                     : T("Не удалось загрузить", "Load failed"), 2.f);
    }
    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Файл: silenzio.cfg рядом с exe",
                                "File: silenzio.cfg next to the exe"));

    ImGui::Spacing();
    SectionHeader(T("Сборка", "Build"));
    ImGui::TextDisabled("Silenzio %s", SILENZIO_VERSION);
    ImGui::TextDisabled("%s", T("Оффсеты: дамп 2026-12-08",
                                "Offsets: 2026-12-08 dump"));
    ImGui::EndChild();
}

// -----------------------------------------------------------------------
// DrawMenu
// -----------------------------------------------------------------------
void Renderer::DrawMenu() {
    const bool ru = (cfg.lang == 0);

    if (!themeApplied_ || lastDark_ != cfg.darkTheme)
        ApplyTheme(cfg.darkTheme);

    ImGui::SetNextWindowSize(ImVec2(980, 540), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 40),    ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(760, 400), ImVec2(1400, 900));

    ImGui::Begin("##sil_main", nullptr,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    const float gapMid = 14.f;
    const float btnW   = ImGui::GetFrameHeight() + 8.f;
    const float icoGap = 4.f;
    const float iconRowW = btnW * 7 + icoGap * 6; // +power

    const float brandStart = ImGui::GetCursorPosX();
    DrawBrand();
    const float brandW = ImGui::GetItemRectSize().x;

    const float contentMaxX = ImGui::GetWindowContentRegionMax().x;
    const float tabsStartX  = brandStart + brandW + gapMid;
    const float tabsEndX    = contentMaxX - iconRowW - gapMid;
    float fillW = tabsEndX - tabsStartX;
    if (fillW < 200.f) fillW = 200.f;

    ImGui::SameLine(tabsStartX);
    DrawHeaderTabs(ru, fillW);

    ImGui::SameLine(contentMaxX - iconRowW);
    DrawToolbar(ru);

    if (searchOpen_) {
        ImGui::Spacing();
        DrawSearchBar(ru);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (cfg.activeTab < 0 || cfg.activeTab > 4)
        cfg.activeTab = 0;
    // tab mapping: 0=Aimbot 1=Visual 2=Recoil 3=Misc 4=Inventory

    ImGui::PushFont(fontBody_);
    // global search: render matching sections from all tabs
    if (searchOpen_ && searchBuf_[0]) {
        ImGui::TextDisabled(ru ? "Поиск по всему меню" : "Search across menu");
        ImGui::Separator();
        DrawTabAimbot(ru);
        ImGui::Spacing();
        DrawTabVisual(ru);
        ImGui::Spacing();
        DrawTabMisc(ru);
        ImGui::Spacing();
        DrawTabSettings(ru);
    } else {
        switch (cfg.activeTab) {
        case 0: DrawTabAimbot(ru);    break;
        case 1: DrawTabVisual(ru);    break;
        case 2: DrawTabRcs(ru);       break;
        case 3: DrawTabMisc(ru);      break;
        case 4: DrawTabSettings(ru);  break;
        default: break;
        }
    }
    ImGui::PopFont();

    ImGui::End();
}

// -----------------------------------------------------------------------
// BeginFrame / EndFrame
// -----------------------------------------------------------------------
void Renderer::BeginFrame() {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // always: watermark + toasts (menu or not)
    DrawWatermark();
    DrawToasts();

    if (cfg.showMenu) {
        // Open path runs once on edge: strip click-through, allow activate, bring to front.
        if (!menuWasOpen_) {
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            ex &= ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
            // AttachThreadInput dance so SetForegroundWindow actually works under focus rules.
            HWND fg = GetForegroundWindow();
            DWORD fgTid = 0, ourTid = GetCurrentThreadId();
            if (fg) GetWindowThreadProcessId(fg, &fgTid);
            if (fgTid && fgTid != ourTid)
                AttachThreadInput(fgTid, ourTid, TRUE);
            SetForegroundWindow(hwnd_);
            BringWindowToTop(hwnd_);
            if (fgTid && fgTid != ourTid)
                AttachThreadInput(fgTid, ourTid, FALSE);
            ForceCursorVisible();
            menuWasOpen_ = true;
        } else {
            // Keep styles correct if something re-applied TRANSPARENT.
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            if (ex & WS_EX_TRANSPARENT) {
                ex &= ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
                SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            }
            ForceCursorVisible();
        }

        DrawMenu();
    } else {
        // Hard rule: no menu -> cursor hidden. Apply every frame so CS2 cannot leave it showing.
        ForceCursorHidden();
        if (menuWasOpen_) {
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            ex |= WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            ClipCursor(nullptr);
            FocusGameWindow();
            menuWasOpen_ = false;
        }
    }
}

void Renderer::EndFrame() {
    ImGui::Render();
    // Clear to the colorkey (black): those pixels are transparent via LWA_COLORKEY.
    const float clear[4] = { 0.f, 0.f, 0.f, 1.f };
    ctx_->OMSetRenderTargets(1, &rtv_, nullptr);
    ctx_->ClearRenderTargetView(rtv_, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    // Present without vsync and pace ourselves: vsync on a layered overlay costs up to
    // a full refresh interval of latency, and blocking in Present also stalls the game.
    swapchain_->Present(0, 0);

    static LARGE_INTEGER freq{};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const double target = 1.0 / 144.0; // overlay redraw budget
    if (lastPresent_.QuadPart) {
        const double elapsed = double(now.QuadPart - lastPresent_.QuadPart) / double(freq.QuadPart);
        if (elapsed < target) {
            const DWORD ms = (DWORD)((target - elapsed) * 1000.0);
            if (ms > 0) Sleep(ms);
        }
    }
    QueryPerformanceCounter(&lastPresent_);
}

// -----------------------------------------------------------------------
// WndProc
// -----------------------------------------------------------------------
LRESULT CALLBACK Renderer::WndProc(HWND hwnd, UINT msg,
                                    WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return true;
    Renderer* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Renderer*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Renderer*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    switch (msg) {
    case WM_SIZE:
        if (self && self->device_ && wParam != SIZE_MINIMIZED) {
            self->CleanupRenderTarget();
            self->swapchain_->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam),
                DXGI_FORMAT_UNKNOWN, 0);
            self->CreateRenderTarget();
            self->width_  = LOWORD(lParam);
            self->height_ = HIWORD(lParam);
        }
        return 0;
    case WM_KEYDOWN:
        // DEL is owned by the frame loop edge detector in main.cpp so it never toggles
        // twice per press and only reacts while CS2 is foreground.
        return 0;
    case WM_DESTROY:
        if (self) self->running_.store(false);
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace Silenzio
