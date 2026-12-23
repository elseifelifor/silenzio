#include "Gui.h"

#include <imgui.h>
#include <imgui_internal.h>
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
#include <vector>
#include <filesystem>
#include <type_traits>
#include <unordered_map>
#include <cstdint>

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

static const char* KeyName(int key, bool ru = false) {
    static char name[32];
    if (key == VK_XBUTTON1) return "Mouse 4";
    if (key == VK_XBUTTON2) return "Mouse 5";
    if (key == VK_LBUTTON) return ru ? "ЛКМ" : "LMB";
    if (key == VK_RBUTTON) return ru ? "ПКМ" : "RMB";
    if (key == VK_MBUTTON) return ru ? "СКМ" : "MMB";
    if (key >= 'A' && key <= 'Z') { snprintf(name, sizeof(name), "%c", key); return name; }
    if (key >= '0' && key <= '9') { snprintf(name, sizeof(name), "%c", key); return name; }
    if (key >= VK_F1 && key <= VK_F24) { snprintf(name, sizeof(name), "F%d", key - VK_F1 + 1); return name; }
    if (key == VK_SPACE) return "Space";
    if (key == VK_SHIFT ||
        key == VK_LSHIFT || key == VK_RSHIFT) return "Shift";
    if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL) return "Ctrl";
    if (key == VK_MENU || key == VK_LMENU || key == VK_RMENU) return "Alt";
    if (key == VK_DELETE) return "DEL";
    if (key == VK_INSERT) return "INS";
    if (key == VK_HOME) return "HOME";
    if (key == VK_END) return "END";
    if (key == VK_PRIOR) return "PGUP";
    if (key == VK_NEXT) return "PGDN";
    if (key == VK_TAB) return "TAB";
    if (key == VK_BACK) return "BKSP";
    if (key == VK_RETURN) return "ENTER";
    if (key == VK_CAPITAL) return "CAPS";
    if (key == VK_OEM_3) return "`";
    if (key == VK_OEM_MINUS) return "-";
    if (key == VK_OEM_PLUS) return "=";
    if (key == VK_OEM_4) return "[";
    if (key == VK_OEM_6) return "]";
    if (key == VK_OEM_5) return "\\";
    if (key == VK_OEM_1) return ";";
    if (key == VK_OEM_7) return "'";
    if (key == VK_OEM_COMMA) return ",";
    if (key == VK_OEM_PERIOD) return ".";
    if (key == VK_OEM_2) return "/";
    if (key == VK_NUMPAD0) return "NUM0";
    if (key >= VK_NUMPAD1 && key <= VK_NUMPAD9) {
        snprintf(name, sizeof(name), "NUM%d", key - VK_NUMPAD0);
        return name;
    }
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

// Set on every frame a bind control is waiting for a key (reset at the top of
// DrawMenu). Read by the main loop so the captured key cannot toggle the menu
// or fire a feature while it is being assigned.
static bool g_keyCaptureActive = false;
static KeyBind* g_captureTarget = nullptr;
static bool g_captureWaitRelease = false;
static bool g_captureDrawn = false;

static void CancelBindCapture() {
    g_captureTarget = nullptr;
    g_captureWaitRelease = false;
    g_captureDrawn = false;
    g_keyCaptureActive = false;
}

static void StartBindCapture(KeyBind* bind) {
    if (!bind) return;
    g_captureTarget = bind;
    g_captureWaitRelease = true;
    g_captureDrawn = true;
    g_keyCaptureActive = true;
}

// Chip text: `X2 · Hold`, `ЛКМ · Toggle`, or `—` when unbound.
static void FormatBindChip(const KeyBind& bind, bool ru, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    if (!KeyBindValidVk(bind.vk)) {
        std::snprintf(out, outSz, "%s", "—");
        return;
    }
    const char* key  = KeyName(bind.vk, ru);
    const char* mode = (bind.mode == BindMode::Toggle) ? "Toggle" : "Hold";
    std::snprintf(out, outSz, "%s · %s", key, mode);
}

static void BindContextMenuContents(KeyBind* bind, bool ru) {
    if (!bind) return;
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    char cur[64];
    FormatBindChip(*bind, ru, cur, sizeof(cur));
    ImGui::TextDisabled("%s: %s", T("Текущая привязка", "Current bind"), cur);
    ImGui::Separator();
    if (ImGui::MenuItem(T("Назначить клавишу", "Assign key")))
        StartBindCapture(bind);
    if (ImGui::MenuItem(T("Удержание", "Hold"), nullptr, bind->mode == BindMode::Hold))
        bind->mode = BindMode::Hold;
    if (ImGui::MenuItem(T("Нажатие", "Toggle"), nullptr, bind->mode == BindMode::Toggle))
        bind->mode = BindMode::Toggle;
    ImGui::Separator();
    if (ImGui::MenuItem(T("Очистить", "Clear")))
        ClearKeyBind(*bind);
}

// Polls the keyboard once per frame while `bind` is the capture target.
// Click-to-arm waits for LMB/RMB release; ESC cancels; Backspace/Delete clear;
// LMB/RMB/MMB are never captured as a key.
static void ProcessBindCapture(KeyBind* bind) {
    if (!bind || g_captureTarget != bind) return;
    if (GetAsyncKeyState(VK_ESCAPE) & 1) {
        CancelBindCapture();
        return;
    }
    if (g_captureWaitRelease) {
        const bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool rmb = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        if (!lmb && !rmb) g_captureWaitRelease = false;
        return;
    }
    if ((GetAsyncKeyState(VK_BACK) & 1) || (GetAsyncKeyState(VK_DELETE) & 1)) {
        ClearKeyBind(*bind);
        CancelBindCapture();
        return;
    }
    for (int k = 1; k < 256; ++k) {
        if (k == VK_ESCAPE || k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON)
            continue;
        if (GetAsyncKeyState(k) & 1) {
            bind->vk = k;
            CancelBindCapture();
            break;
        }
    }
}

// Compact bind chip with capture + right-click context menu.
static bool DrawBindChip(const char* id, KeyBind* bind, bool ru, float width, float height) {
    if (!bind) return false;
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    width  = std::max(1.f, width);
    height = std::max(1.f, height);
    ImGui::InvisibleButton("##chip", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;

    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !disabled)
        ImGui::OpenPopup("##bind_ctx");
    if (ImGui::BeginPopup("##bind_ctx")) {
        BindContextMenuContents(bind, ru);
        ImGui::EndPopup();
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && g_captureTarget != bind && !disabled)
        StartBindCapture(bind);
    if (g_captureTarget == bind) {
        g_captureDrawn = true;
        g_keyCaptureActive = true;
        ProcessBindCapture(bind);
    }

    const bool capturing = (g_captureTarget == bind);
    const float dim = disabled ? 0.45f : 1.f;
    ImU32 bg = ImGui::GetColorU32(ImGuiCol_Button, dim);
    if (capturing)      bg = ImGui::GetColorU32(ImGuiCol_CheckMark, 0.22f * dim);
    else if (held)      bg = ImGui::GetColorU32(ImGuiCol_ButtonActive, dim);
    else if (hovered)   bg = ImGui::GetColorU32(ImGuiCol_ButtonHovered, 0.30f * dim);
    const ImU32 border = capturing ? ImGui::GetColorU32(ImGuiCol_CheckMark, dim)
                       : hovered   ? ImGui::GetColorU32(ImGuiCol_CheckMark, 0.65f * dim)
                                   : ImGui::GetColorU32(ImGuiCol_Border, dim);
    const ImU32 fg = capturing ? ImGui::GetColorU32(ImGuiCol_CheckMark, dim)
                               : ImGui::GetColorU32(ImGuiCol_Text, dim);
    const float rounding = std::min(height * 0.5f, 5.f * std::clamp(ImGui::GetStyle().FontScaleMain, 0.75f, 1.5f));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), bg, rounding);
    dl->AddRect(p, ImVec2(p.x + width, p.y + height), border, rounding, 0, 1.f);

    char chip[64];
    FormatBindChip(*bind, ru, chip, sizeof(chip));
    const char* txt = capturing ? (ru ? "Нажмите..." : "Press...") : chip;
    const ImVec2 ts = ImGui::CalcTextSize(txt);
    dl->PushClipRect(p, ImVec2(p.x + width - 3.f, p.y + height), true);
    dl->AddText(ImVec2(p.x + (width - ts.x) * 0.5f, p.y + (height - ts.y) * 0.5f), fg, txt);
    dl->PopClipRect();

    ImGui::PopID();
    return hovered;
}

static bool DrawKeyBind(const char* id, KeyBind* bind, bool ru) {
    if (!bind) return false;
    ImGui::PushID(id);
    const float gs = std::clamp(ImGui::GetStyle().FontScaleMain, 0.75f, 1.5f);
    const bool hovered = DrawBindChip("chip", bind, ru, 112.f * gs, ImGui::GetFrameHeight());
    ImGui::PopID();
    return hovered;
}

// Label + bind field row; right-click on either opens the bind context menu.
static bool DrawBindRow(const char* id, const char* label, KeyBind* bind, bool ru,
                        const char* tip = nullptr) {
    if (!bind) return false;
    ImGui::PushID(id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ImGui::OpenPopup("##bind_ctx");
    if (ImGui::BeginPopup("##bind_ctx")) {
        BindContextMenuContents(bind, ru);
        ImGui::EndPopup();
    }
    ImGui::SameLine(0.f, 8.f);
    const bool hovered = DrawKeyBind("chip", bind, ru);
    if (tip && hovered) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return hovered;
}

void StyleDarkBase() {
    // Rebuild from a pristine style so ScaleAllSizes() in ApplyTheme never
    // compounds on repeated theme/scale switches.
    ImGuiStyle& s = ImGui::GetStyle();
    const float fontScaleMain = s.FontScaleMain;
    const float fontScaleDpi  = s.FontScaleDpi;
    const float fontSizeBase  = s.FontSizeBase;
    s = ImGuiStyle();
    s.FontScaleMain = fontScaleMain;
    s.FontScaleDpi  = fontScaleDpi;
    s.FontSizeBase  = fontSizeBase;
    ImGui::StyleColorsDark();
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
    c[ImGuiCol_SliderGrab]        = ImVec4(0.12f, 0.78f, 0.74f, 1.00f);
    c[ImGuiCol_SliderGrabActive]  = ImVec4(0.32f, 0.94f, 0.88f, 1.00f);
    c[ImGuiCol_Button]            = ImVec4(0.15f, 0.15f, 0.17f, 1.00f);
    c[ImGuiCol_Header]            = ImVec4(0.18f, 0.18f, 0.20f, 1.00f);
    c[ImGuiCol_Separator]         = ImVec4(0.22f, 0.22f, 0.24f, 1.00f);
    c[ImGuiCol_Text]              = ImVec4(0.92f, 0.92f, 0.94f, 1.00f);
    c[ImGuiCol_TextDisabled]      = ImVec4(0.45f, 0.45f, 0.48f, 1.00f);
}

void StyleLightBase() {
    ImGuiStyle& s = ImGui::GetStyle();
    const float fontScaleMain = s.FontScaleMain;
    const float fontScaleDpi  = s.FontScaleDpi;
    const float fontSizeBase  = s.FontSizeBase;
    s = ImGuiStyle();
    s.FontScaleMain = fontScaleMain;
    s.FontScaleDpi  = fontScaleDpi;
    s.FontSizeBase  = fontSizeBase;
    ImGui::StyleColorsLight();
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
    c[ImGuiCol_SliderGrab]   = ImVec4(0.08f, 0.65f, 0.60f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.10f, 0.80f, 0.75f, 1.00f);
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
    // No visible lower-right resize triangle; edge/corner resizing still works.
    c[ImGuiCol_ResizeGrip]        = ImVec4(0.f, 0.f, 0.f, 0.f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(0.f, 0.f, 0.f, 0.f);
    c[ImGuiCol_ResizeGripActive]  = ImVec4(0.f, 0.f, 0.f, 0.f);
}

void Renderer::ApplyColorPreset(int preset) {
    cfg.colorPreset = preset;
    auto set4 = [](float* d, float r, float g, float b, float a) {
        d[0] = r; d[1] = g; d[2] = b; d[3] = a;
    };
    switch (preset) {
    case 0: // default teal
        set4(cfg.accentColor, 0.10f, 0.78f, 0.74f, 1.f);
        set4(cfg.espBoxColor, 0.10f, 0.78f, 0.74f, 1.f);
        set4(cfg.chamsVisColor, 0.10f, 0.78f, 0.74f, 1.f);
        set4(cfg.chamsOccColor, 0.05f, 0.48f, 0.46f, 1.f);
        break;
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
    const float gs = std::clamp(std::isfinite(cfg.guiScale) ? cfg.guiScale : 1.f, 0.75f, 1.5f);
    cfg.guiScale = gs;
    if (dark) StyleDarkBase(); else StyleLightBase();
    ImGuiStyle& s = ImGui::GetStyle();
    s.FontScaleMain = gs;
    s.FontScaleDpi  = 1.0f;
    if (std::fabs(gs - 1.f) > 0.001f)
        s.ScaleAllSizes(gs);
    ApplyAccent();
    lastDark_     = dark;
    lastScale_    = gs;
    themeApplied_ = true;
}

bool Renderer::IsCapturingKey() const {
    return g_keyCaptureActive;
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
    constexpr int kConfigVersion = 3;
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
    auto kb = [&](const char* k, const KeyBind& bind) {
        char key[64];
        snprintf(key, sizeof(key), "%sVk", k);
        i(key, bind.vk);
        snprintf(key, sizeof(key), "%sMode", k);
        i(key, static_cast<int>(bind.mode));
    };

    b("darkTheme", c.darkTheme);
    fl("guiScale", c.guiScale);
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
    i("aimActivation", static_cast<int>(c.aimActivation));
    kb("aimBind", c.aimBind);
    kb("triggerBind", c.triggerBind);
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

    kb("bindMenu", c.bindMenu);
    kb("bindEsp", c.bindEsp);
    kb("bindChams", c.bindChams);
    kb("bindBhop", c.bindBhop);
    kb("bindRadar", c.bindRadar);
    kb("bindNoFlash", c.bindNoFlash);
    kb("bindGrenadeTraj", c.bindGrenadeTraj);
    kb("bindSoundEsp", c.bindSoundEsp);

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

    CancelBindCapture();

    // v2 int binds are migrated to KeyBind { vk, mode = Hold }.
    enum LegacyBindIdx {
        LB_Menu = 0, LB_Esp, LB_Chams, LB_Bhop, LB_Radar,
        LB_NoFlash, LB_Grenade, LB_SoundEsp, LB_Count
    };
    int  legacyAimKey = -1;
    int  legacyTriggerKey = -1;
    int  legacyBinds[LB_Count] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    bool sawAimActivation = false;
    bool sawAimBindVk = false;
    bool sawTriggerBindVk = false;
    bool sawBindVk[LB_Count] = {};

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
        else if (!strcmp(key, "guiScale")) fl(nc.guiScale);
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
        else if (!strcmp(key, "aimActivation")) {
            int v = 0; i(v);
            nc.aimActivation = static_cast<AimActivation>(v);
            sawAimActivation = true;
        }
        else if (!strcmp(key, "aimBindVk")) { i(nc.aimBind.vk); sawAimBindVk = true; }
        else if (!strcmp(key, "aimBindMode")) {
            int v = 0; i(v);
            nc.aimBind.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold;
        }
        else if (!strcmp(key, "triggerBindVk")) { i(nc.triggerBind.vk); sawTriggerBindVk = true; }
        else if (!strcmp(key, "triggerBindMode")) {
            int v = 0; i(v);
            nc.triggerBind.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold;
        }
        else if (!strcmp(key, "aimbotKey")) i(legacyAimKey);
        else if (!strcmp(key, "triggerKey")) i(legacyTriggerKey);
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
        else if (!strcmp(key, "bindMenuVk")) { i(nc.bindMenu.vk); sawBindVk[LB_Menu] = true; }
        else if (!strcmp(key, "bindMenuMode")) { int v = 0; i(v); nc.bindMenu.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindEspVk")) { i(nc.bindEsp.vk); sawBindVk[LB_Esp] = true; }
        else if (!strcmp(key, "bindEspMode")) { int v = 0; i(v); nc.bindEsp.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindChamsVk")) { i(nc.bindChams.vk); sawBindVk[LB_Chams] = true; }
        else if (!strcmp(key, "bindChamsMode")) { int v = 0; i(v); nc.bindChams.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindBhopVk")) { i(nc.bindBhop.vk); sawBindVk[LB_Bhop] = true; }
        else if (!strcmp(key, "bindBhopMode")) { int v = 0; i(v); nc.bindBhop.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindRadarVk")) { i(nc.bindRadar.vk); sawBindVk[LB_Radar] = true; }
        else if (!strcmp(key, "bindRadarMode")) { int v = 0; i(v); nc.bindRadar.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindNoFlashVk")) { i(nc.bindNoFlash.vk); sawBindVk[LB_NoFlash] = true; }
        else if (!strcmp(key, "bindNoFlashMode")) { int v = 0; i(v); nc.bindNoFlash.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindGrenadeTrajVk")) { i(nc.bindGrenadeTraj.vk); sawBindVk[LB_Grenade] = true; }
        else if (!strcmp(key, "bindGrenadeTrajMode")) { int v = 0; i(v); nc.bindGrenadeTraj.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindSoundEspVk")) { i(nc.bindSoundEsp.vk); sawBindVk[LB_SoundEsp] = true; }
        else if (!strcmp(key, "bindSoundEspMode")) { int v = 0; i(v); nc.bindSoundEsp.mode = (v == 1) ? BindMode::Toggle : BindMode::Hold; }
        else if (!strcmp(key, "bindMenu")) i(legacyBinds[LB_Menu]);
        else if (!strcmp(key, "bindEsp")) i(legacyBinds[LB_Esp]);
        else if (!strcmp(key, "bindChams")) i(legacyBinds[LB_Chams]);
        else if (!strcmp(key, "bindBhop")) i(legacyBinds[LB_Bhop]);
        else if (!strcmp(key, "bindRadar")) i(legacyBinds[LB_Radar]);
        else if (!strcmp(key, "bindNoFlash")) i(legacyBinds[LB_NoFlash]);
        else if (!strcmp(key, "bindGrenadeTraj")) i(legacyBinds[LB_Grenade]);
        else if (!strcmp(key, "bindSoundEsp")) i(legacyBinds[LB_SoundEsp]);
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

    // Legacy v2 int bind migration.
    if (!sawAimBindVk && legacyAimKey >= 0) {
        nc.aimBind.mode = BindMode::Hold;
        if (KeyBindValidVk(legacyAimKey)) {
            nc.aimBind.vk = legacyAimKey;
            if (!sawAimActivation) nc.aimActivation = AimActivation::OnKey;
        } else {
            nc.aimBind.vk = 0;
            if (!sawAimActivation) nc.aimActivation = AimActivation::Always;
        }
    }
    if (!sawTriggerBindVk && legacyTriggerKey >= 0) {
        nc.triggerBind.vk = KeyBindValidVk(legacyTriggerKey) ? legacyTriggerKey : 0;
        nc.triggerBind.mode = BindMode::Hold;
    }
    {
        struct BindRef { int idx; KeyBind* bind; bool isMenu; };
        const BindRef refs[LB_Count] = {
            { LB_Menu, &nc.bindMenu, true },
            { LB_Esp, &nc.bindEsp, false },
            { LB_Chams, &nc.bindChams, false },
            { LB_Bhop, &nc.bindBhop, false },
            { LB_Radar, &nc.bindRadar, false },
            { LB_NoFlash, &nc.bindNoFlash, false },
            { LB_Grenade, &nc.bindGrenadeTraj, false },
            { LB_SoundEsp, &nc.bindSoundEsp, false },
        };
        for (const auto& r : refs) {
            if (sawBindVk[r.idx] || legacyBinds[r.idx] < 0) continue;
            const int v = legacyBinds[r.idx];
            r.bind->mode = BindMode::Hold;
            if (r.isMenu) r.bind->vk = KeyBindValidVk(v) ? v : VK_DELETE;
            else r.bind->vk = KeyBindValidVk(v) ? v : 0;
        }
    }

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
    LockEspEnemyBox(nc.espLayout);
    ClampWeaponEspLayout(nc.espWeaponLayout);
    if (!std::isfinite(nc.guiScale)) nc.guiScale = 1.0f;
    nc.guiScale = std::clamp(nc.guiScale, 0.75f, 1.5f);
    {
        const int act = static_cast<int>(nc.aimActivation);
        if (act < static_cast<int>(AimActivation::Always) ||
            act > static_cast<int>(AimActivation::OnAttack))
            nc.aimActivation = AimActivation::OnKey;
    }
    auto sanitizeBind = [](KeyBind& bind, int fallbackVk) {
        if (bind.vk < 0 || bind.vk >= 256) bind.vk = fallbackVk;
        const int mode = static_cast<int>(bind.mode);
        if (mode != static_cast<int>(BindMode::Hold) &&
            mode != static_cast<int>(BindMode::Toggle))
            bind.mode = BindMode::Hold;
    };
    sanitizeBind(nc.aimBind, 0);
    sanitizeBind(nc.triggerBind, 0);
    sanitizeBind(nc.bindMenu, VK_DELETE);
    sanitizeBind(nc.bindEsp, 0);
    sanitizeBind(nc.bindChams, 0);
    sanitizeBind(nc.bindBhop, 0);
    sanitizeBind(nc.bindRadar, 0);
    sanitizeBind(nc.bindNoFlash, 0);
    sanitizeBind(nc.bindGrenadeTraj, 0);
    sanitizeBind(nc.bindSoundEsp, 0);
    if (nc.activeTab < 0 || nc.activeTab > 5) nc.activeTab = 0;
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

namespace {

struct ToggleAnim {
    float t = 0.f;
    float hover = 0.f;
    float press = 0.f;
    bool  init = false;
};

inline float Approach(float cur, float target, float dt, float tau) {
    if (dt <= 0.f) return cur;
    const float k = 1.f - std::exp(-dt / tau);
    cur += (target - cur) * k;
    if (std::fabs(target - cur) < 0.0012f) cur = target;
    return cur;
}

} // namespace

// Animated switch row with optional small color swatch and optional bind chip.
bool Renderer::ToggleRow(const char* label, bool* v, float* color,
                         KeyBind* bindCtx, bool ru, bool compact) {
    if (!v) return false;
    ImGui::PushID(label ? label : "");
    ImGui::PushID(static_cast<const void*>(v));
    ImGui::PushID(static_cast<const void*>(bindCtx));

    const float gs = std::clamp(cfg.guiScale, 0.75f, 1.5f);
    const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
    const float rowW = std::max(40.f, ImGui::GetContentRegionAvail().x);
    const float textH = ImGui::GetTextLineHeight();
    const float frameH = ImGui::GetFrameHeight();
    const float h = compact ? frameH * 0.70f : frameH * 0.86f;
    const float sw = h * 1.78f;
    const float rowH = std::max(h, textH);
    const float gap = 6.f * gs;
    const float colorSz = textH * 0.95f;

    // Reserve the full row in the layout, remember where the next line starts.
    ImGui::Dummy(ImVec2(rowW, rowH));
    const ImVec2 nextCursor = ImGui::GetCursorScreenPos();

    const float chipW = bindCtx ? 112.f * gs : 0.f;
    float rightReserve = sw + gap;
    if (bindCtx) rightReserve += chipW + gap;
    if (color)   rightReserve += colorSz + gap;
    const float labelW = std::max(1.f, rowW - rightReserve);
    const char* shown = label ? label : "";
    const char* labelEnd = ImGui::FindRenderedTextEnd(shown);
    const float labelTextW = std::min(labelW, ImGui::CalcTextSize(shown, labelEnd).x);
    const float labelItemW = std::max(1.f, labelTextW);

    // Label hit target (right-click opens the bind context menu).
    ImGui::SetCursorScreenPos(rowOrigin);
    ImGui::InvisibleButton("##row_label", ImVec2(labelItemW, rowH));
    const bool labelDisabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    if (bindCtx) {
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            ImGui::OpenPopup("##bind_ctx");
        if (ImGui::BeginPopup("##bind_ctx")) {
            BindContextMenuContents(bindCtx, ru);
            ImGui::EndPopup();
        }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float textY = rowOrigin.y + (rowH - textH) * 0.5f;
    const ImU32 textCol = labelDisabled ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
                                        : ImGui::GetColorU32(ImGuiCol_Text);
    dl->PushClipRect(rowOrigin, ImVec2(rowOrigin.x + labelW, rowOrigin.y + rowH), true);
    dl->AddText(ImVec2(rowOrigin.x, textY), textCol, shown, labelEnd);
    dl->PopClipRect();

    // Optional color swatch right after the label text.
    if (color) {
        const float swX = rowOrigin.x + labelTextW + gap;
        const float swY = rowOrigin.y + (rowH - colorSz) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(swX, swY));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.f);
        if (ImGui::ColorButton("##swatch", ImVec4(color[0], color[1], color[2], color[3]),
                ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_NoTooltip,
                ImVec2(colorSz, colorSz)))
            ImGui::OpenPopup("##color_popup");
        if (ImGui::BeginPopup("##color_popup")) {
            ImGui::SetNextItemWidth(180.f);
            ImGui::ColorPicker4("##picker", color,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview |
                ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueBar);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

    // Optional bind chip left of the switch.
    if (bindCtx) {
        const float chipX = rowOrigin.x + rowW - sw - gap - chipW;
        const float chipY = rowOrigin.y + (rowH - h) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(chipX, chipY));
        DrawBindChip("bind", bindCtx, ru, chipW, h);
    }

    // Switch hit target.
    const ImVec2 swPos(rowOrigin.x + rowW - sw, rowOrigin.y + (rowH - h) * 0.5f);
    ImGui::SetCursorScreenPos(swPos);
    const ImGuiID swId = ImGui::GetID("##sw");
    ImGui::InvisibleButton("##sw", ImVec2(sw, h));
    const bool swHovered = ImGui::IsItemHovered();
    const bool swHeld = ImGui::IsItemActive();
    const bool swDisabled = ((ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0) || labelDisabled;
    bool changed = false;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !swDisabled) {
        *v = !*v;
        changed = true;
    }

    static std::unordered_map<ImGuiID, ToggleAnim> s_toggleAnims;
    ToggleAnim& an = s_toggleAnims[swId];
    if (!an.init) {
        an.init = true;
        an.t = *v ? 1.f : 0.f;
        an.hover = 0.f;
        an.press = 0.f;
    }
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.05f);
    an.t     = Approach(an.t,     *v ? 1.f : 0.f,                    dt, 0.050f);
    an.hover = Approach(an.hover, (swHovered && !swDisabled) ? 1.f : 0.f, dt, 0.055f);
    an.press = Approach(an.press, (swHeld && !swDisabled) ? 1.f : 0.f,   dt, 0.035f);

    const float dim = swDisabled ? 0.42f : 1.f;
    const bool dark = cfg.darkTheme;
    const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImVec4 offV = dark ? ImVec4(0.20f, 0.22f, 0.26f, 1.f)
                             : ImVec4(0.76f, 0.78f, 0.82f, 1.f);
    ImVec4 trackV(offV.x + (acc.x - offV.x) * an.t,
                  offV.y + (acc.y - offV.y) * an.t,
                  offV.z + (acc.z - offV.z) * an.t, dim);
    const float lift = 0.10f * an.hover + 0.06f * an.press;
    if (dark)
        trackV = ImVec4(trackV.x + (1.f - trackV.x) * lift,
                        trackV.y + (1.f - trackV.y) * lift,
                        trackV.z + (1.f - trackV.z) * lift, dim);
    else
        trackV = ImVec4(trackV.x * (1.f - lift * 0.6f),
                        trackV.y * (1.f - lift * 0.6f),
                        trackV.z * (1.f - lift * 0.6f), dim);

    // Soft glow while on / hovered.
    const float glowT = an.t;
    if (glowT > 0.01f) {
        const float ga = (0.16f * glowT + 0.10f * an.hover * glowT) * (swDisabled ? 0.4f : 1.f);
        const float g = 2.5f * gs;
        dl->AddRectFilled(ImVec2(swPos.x - g, swPos.y - g),
                          ImVec2(swPos.x + sw + g, swPos.y + h + g),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, ga)),
                          h * 0.5f + g);
    }
    dl->AddRectFilled(swPos, ImVec2(swPos.x + sw, swPos.y + h),
                      ImGui::ColorConvertFloat4ToU32(trackV), h * 0.5f);

    // Knob: eases between ends, grows slightly on hover and compresses on press.
    const float eased = an.t * an.t * (3.f - 2.f * an.t);
    const float inset = std::max(2.2f, h * 0.12f);
    const float krBase = h * 0.5f - inset;
    const float kr = krBase * (1.f + 0.09f * an.hover - 0.08f * an.press);
    const float kx = swPos.x + h * 0.5f + (sw - h) * eased;
    const float ky = swPos.y + h * 0.5f;
    dl->AddCircleFilled(ImVec2(kx, ky + 0.8f), kr + 0.4f,
                        IM_COL32(0, 0, 0, swDisabled ? 18 : 55), 24);
    const ImVec4 knobV = dark ? ImVec4(0.96f, 0.97f, 0.985f, dim)
                              : ImVec4(1.f, 1.f, 1.f, dim);
    dl->AddCircleFilled(ImVec2(kx, ky), kr, ImGui::ColorConvertFloat4ToU32(knobV), 24);
    if (an.t > 0.05f) {
        dl->AddCircleFilled(ImVec2(kx, ky), kr * 0.34f * an.t,
            ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, (swDisabled ? 0.45f : 1.f) * an.t)), 16);
    }

    // Restore the next row's cursor. ImGui's boundary checker requires a real
    // item after a SetCursorScreenPos() that moves past the previous content
    // bounds, so submit a zero-size dummy first and then re-anchor the cursor.
    ImGui::SetCursorScreenPos(nextCursor);
    ImGui::Dummy(ImVec2(0.f, 0.f));
    ImGui::SetCursorScreenPos(nextCursor);
    ImGui::PopID(); // bindCtx
    ImGui::PopID(); // v
    ImGui::PopID(); // label
    return changed;
}

namespace {
struct MiniCheckAnim { float t = 0.f; float hover = 0.f; bool init = false; };
}

bool Renderer::MiniCheckbox(const char* label, bool* v) {
    if (!v) return false;
    ImGui::PushID(label ? label : "");
    ImGui::PushID(static_cast<const void*>(v));
    const float gs = std::clamp(cfg.guiScale, 0.75f, 1.5f);
    const float textH = ImGui::GetTextLineHeight();
    const char* shown = label ? label : "";
    const char* labelEnd = ImGui::FindRenderedTextEnd(shown);
    const float textW = ImGui::CalcTextSize(shown, labelEnd).x;
    const float boxSz = 14.f * gs;
    const float hit = 22.f * gs;
    const float gap = 3.f * gs;
    const float rowH = std::max(hit, textH);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImGuiID id = ImGui::GetID("##mini");

    ImGui::InvisibleButton("##mini", ImVec2(hit + gap + textW, rowH));
    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    bool changed = false;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !disabled) {
        *v = !*v;
        changed = true;
    }

    static std::unordered_map<ImGuiID, MiniCheckAnim> s_miniAnims;
    MiniCheckAnim& an = s_miniAnims[id];
    if (!an.init) {
        an.init = true;
        an.t = *v ? 1.f : 0.f;
    }
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.05f);
    an.t = Approach(an.t, *v ? 1.f : 0.f, dt, 0.045f);
    an.hover = Approach(an.hover, (ImGui::IsItemHovered() && !disabled) ? 1.f : 0.f, dt, 0.055f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool dark = cfg.darkTheme;
    const float bx = origin.x + (hit - boxSz) * 0.5f;
    const float by = origin.y + (rowH - boxSz) * 0.5f;
    const ImVec2 b0(bx, by), b1(bx + boxSz, by + boxSz);
    const float rounding = 3.f * gs;
    const float dim = disabled ? 0.42f : 1.f;
    const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImVec4 offFill = dark ? ImVec4(0.12f, 0.13f, 0.16f, 1.f)
                                : ImVec4(0.94f, 0.95f, 0.97f, 1.f);
    const ImVec4 fillV(offFill.x + (acc.x - offFill.x) * an.t,
                       offFill.y + (acc.y - offFill.y) * an.t,
                       offFill.z + (acc.z - offFill.z) * an.t, dim);
    dl->AddRectFilled(b0, b1, ImGui::ColorConvertFloat4ToU32(fillV), rounding);

    const ImVec4 borderOff = dark ? ImVec4(0.40f, 0.43f, 0.48f, 1.f)
                                  : ImVec4(0.56f, 0.59f, 0.64f, 1.f);
    const float bm = std::clamp(std::max(an.t, an.hover * 0.6f), 0.f, 1.f);
    ImVec4 borderV(borderOff.x + (acc.x - borderOff.x) * bm,
                   borderOff.y + (acc.y - borderOff.y) * bm,
                   borderOff.z + (acc.z - borderOff.z) * bm, dim);
    if (an.hover > 0.f && an.t < 0.5f) {
        borderV.x = std::min(1.f, borderV.x + 0.14f * an.hover);
        borderV.y = std::min(1.f, borderV.y + 0.14f * an.hover);
        borderV.z = std::min(1.f, borderV.z + 0.14f * an.hover);
    }
    dl->AddRect(b0, b1, ImGui::ColorConvertFloat4ToU32(borderV), rounding, 0, 1.1f * gs);

    // Animated check stroke: short down-stroke then longer up-stroke, with a
    // rounded joint so the tick reads clearly at 14 px instead of a slash.
    if (an.t > 0.02f) {
        const float cp = std::clamp((an.t - 0.15f) / 0.85f, 0.f, 1.f);
        const ImVec2 p0(b0.x + boxSz * 0.19f, b0.y + boxSz * 0.51f);
        const ImVec2 p1(b0.x + boxSz * 0.42f, b0.y + boxSz * 0.76f);
        const ImVec2 p2(b0.x + boxSz * 0.83f, b0.y + boxSz * 0.23f);
        const ImU32 checkCol = IM_COL32(255, 255, 255, static_cast<int>(255.f * dim));
        const float thick = 2.0f * gs;
        if (cp > 0.01f) {
            if (cp <= 0.40f) {
                const float u = cp / 0.40f;
                dl->AddLine(p0, ImVec2(p0.x + (p1.x - p0.x) * u, p0.y + (p1.y - p0.y) * u),
                            checkCol, thick);
            } else {
                const float u = (cp - 0.40f) / 0.60f;
                const ImVec2 end(p1.x + (p2.x - p1.x) * u, p1.y + (p2.y - p1.y) * u);
                dl->AddLine(p0, p1, checkCol, thick);
                dl->AddLine(p1, end, checkCol, thick);
                dl->AddCircleFilled(p1, thick * 0.5f, checkCol, 10);
            }
        }
    }

    const float textX = origin.x + hit + gap;
    const float textY = origin.y + (rowH - textH) * 0.5f;
    const ImU32 textCol = disabled ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
                                   : ImGui::GetColorU32(ImGuiCol_Text);
    dl->AddText(ImVec2(textX, textY), textCol, shown, labelEnd);

    ImGui::PopID(); // v
    ImGui::PopID(); // label
    return changed;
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
    Log("renderer up — menu key toggles the overlay");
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
    // Menu key is handled once per frame in main.cpp (edge-detected, global).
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
    const float k  = sz / 26.f; // title font is 26px at 100% GUI scale
    const ImU32 logoCol = ImGui::ColorConvertFloat4ToU32(red);
    const ImVec2 lc(pos.x + 10.f * k, pos.y + sz * .5f);
    ImVec2 ring[6] = {
        { lc.x, lc.y - 10.f * k }, { lc.x + 9.f * k, lc.y - 5.f * k }, { lc.x + 9.f * k, lc.y + 5.f * k },
        { lc.x, lc.y + 10.f * k }, { lc.x - 9.f * k, lc.y + 5.f * k }, { lc.x - 9.f * k, lc.y - 5.f * k }
    };
    dl->AddConvexPolyFilled(ring, 6, (logoCol & 0x00FFFFFFu) | (36u << 24));
    dl->AddPolyline(ring, 6, logoCol, ImDrawFlags_Closed, std::max(1.2f, 1.8f * k));
    // Stylised S monogram inside the hexagon.
    auto P = [&](float x, float y) { return ImVec2(lc.x + x * k, lc.y + y * k); };
    dl->PathLineTo(P(3.4f, -4.8f));
    dl->PathBezierCubicCurveTo(P(0.6f, -6.2f), P(-3.8f, -5.4f), P(-3.4f, -2.2f));
    dl->PathBezierCubicCurveTo(P(-3.1f, 0.4f), P(3.6f, -0.2f), P(3.4f, 2.8f));
    dl->PathBezierCubicCurveTo(P(3.2f, 5.4f), P(-1.0f, 6.2f), P(-3.4f, 4.8f));
    dl->PathStroke(logoCol, 0, std::max(1.2f, 2.f * k));
    pos.x += 28.f * k;

    const char* part1 = "SILEN";
    const char* part2 = "ZIO";
    ImVec2 s1 = ImGui::CalcTextSize(part1);
    ImVec2 s2 = ImGui::CalcTextSize(part2);

    dl->AddText(pos, ImGui::ColorConvertFloat4ToU32(red), part1);
    dl->AddText(ImVec2(pos.x + s1.x, pos.y),
                ImGui::ColorConvertFloat4ToU32(white), part2);

    ImGui::Dummy(ImVec2(s1.x + s2.x + 32.f * k, sz));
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
        { ICON_FA_FOLDER,    "Конфиги",        "Configs"   },
        { ICON_FA_GEAR,      "Настройки",      "Settings"  },
    };
    (void)fillW;
    constexpr int kTabCount = 6;
    const float gs = cfg.guiScale;
    const float gap = 6.f * gs;
    const float height = 42.f * gs;
    const float baseW = 48.f * gs;
    const float padX = 8.f * gs;
    const float padY = 6.f * gs;
    const float iconX = 14.f * gs;
    const float labelX = 40.f * gs;
    const ImVec4 a(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    static float widths[kTabCount] = { 48.f, 48.f, 48.f, 48.f, 48.f, 48.f };
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.05f);
    const float speed = 1.f - std::exp(-dt * 14.f);

    ImGui::PushFont(fontBold_);
    float totalW = (float)kTabCount * baseW + (float)(kTabCount - 1) * gap;
    for (int i = 0; i < kTabCount; ++i) totalW += widths[i] - baseW;
    ImGui::SetCursorPosX((ImGui::GetWindowWidth() - totalW - 16.f * gs) * .5f);
    const ImVec2 capsulePos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 capsuleEnd(capsulePos.x + totalW + 16.f * gs, capsulePos.y + height + 12.f * gs);
    dl->AddRectFilled(capsulePos, capsuleEnd,
                      cfg.darkTheme ? IM_COL32(18, 20, 23, 245) : IM_COL32(235, 238, 240, 245), 28.f * gs);
    dl->AddRect(capsulePos, capsuleEnd,
                cfg.darkTheme ? IM_COL32(48, 55, 60, 255) : IM_COL32(205, 211, 215, 255), 28.f * gs, 0, 1.f);
    ImGui::SetCursorScreenPos(ImVec2(capsulePos.x + padX, capsulePos.y + padY));
    for (int i = 0; i < kTabCount; ++i) {
        const bool active = cfg.activeTab == i;
        const char* name = ru ? tabs[i].nameRU : tabs[i].nameEN;
        const float target = active ? (baseW + ImGui::CalcTextSize(name).x + 12.f * gs) : baseW;
        widths[i] += (target - widths[i]) * speed;
        if (i) ImGui::SameLine(0.f, gap);

        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##nav", ImVec2(widths[i], height));
        if (ImGui::IsItemClicked()) cfg.activeTab = i;
        if (active || ImGui::IsItemHovered()) {
            const ImU32 fill = active
                ? ImGui::ColorConvertFloat4ToU32(ImVec4(a.x, a.y, a.z, .24f))
                : IM_COL32(255,255,255,14);
            dl->AddRectFilled(p, ImVec2(p.x + widths[i], p.y + height), fill, height * .5f);
        }
        const ImU32 textCol = active
            ? (cfg.darkTheme ? IM_COL32(235, 255, 252, 255) : IM_COL32(8, 96, 92, 255))
            : (cfg.darkTheme ? IM_COL32(145, 153, 160, 255) : IM_COL32(96, 104, 110, 255));
        const float textY = p.y + (height - ImGui::GetTextLineHeight()) * .5f;
        dl->AddText(ImVec2(p.x + iconX, textY), textCol, tabs[i].icon);
        if (active) dl->AddText(ImVec2(p.x + labelX, textY), textCol, name);
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(totalW, height + 12.f * gs));
    ImGui::PopFont();
}

namespace {

struct SliderAnim {
    float t = 0.f;
    float hover = 0.f;
    float active = 0.f;
    bool  init = false;
};

bool DrawMinimalSlider(const OverlayConfig& cfg, const char* label, ImGuiDataType type,
                       void* p_data, const void* p_min, const void* p_max, const char* format) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (!window || window->SkipItems) return false;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label ? label : "");
    const bool isFloat = (type == ImGuiDataType_Float || type == ImGuiDataType_Double);
    if (!format) format = isFloat ? "%.3f" : "%d";
    const float gs = std::clamp(cfg.guiScale, 0.75f, 1.5f);
    const float w = std::max(24.f, ImGui::CalcItemWidth());
    const float textH = ImGui::GetTextLineHeight();
    const float trackZoneH = 12.f * gs;
    const float totalH = textH + 1.f * gs + trackZoneH;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImRect totalBB(start, ImVec2(start.x + w, start.y + totalH));
    const float inputW = std::min(w, 104.f * gs);
    const ImRect valueBB(ImVec2(start.x + w - inputW, start.y),
                         ImVec2(start.x + w, start.y + style.FramePadding.y * 2.f + textH));
    const ImRect trackBB(ImVec2(start.x, start.y + textH + 1.f * gs),
                         ImVec2(start.x + w, start.y + totalH));

    ImGui::ItemSize(totalBB, 0.f);
    if (!ImGui::ItemAdd(totalBB, id, &totalBB, ImGuiItemFlags_Inputable))
        return false;

    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    const bool hovered = !disabled && ImGui::ItemHoverable(totalBB, id, g.LastItemData.ItemFlags);
    bool temp_input_is_active = ImGui::TempInputIsActive(id);
    if (!temp_input_is_active) {
        const bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left, ImGuiInputFlags_None, id);
        const bool make_active = !disabled && (clicked || g.NavActivateId == id);
        if (make_active && clicked)
            ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
        if (make_active)
            if ((clicked && g.IO.KeyCtrl) ||
                (g.NavActivateId == id && (g.NavActivateFlags & ImGuiActivateFlags_PreferInput)))
                temp_input_is_active = true;
        if (make_active)
            std::memcpy(&g.ActiveIdValueOnActivation, p_data, ImGui::DataTypeGetInfo(type)->Size);
        if (make_active && !temp_input_is_active) {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
            g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
        }
    }
    if (temp_input_is_active)
        return ImGui::TempInputScalar(valueBB, id, label ? label : "##slider", type, p_data, format, p_min, p_max);

    ImRect grabBB;
    bool changed = ImGui::SliderBehavior(trackBB, id, type, p_data, p_min, p_max, format,
                                         ImGuiSliderFlags_None, &grabBB);
    if (changed && !g.IO.KeyAlt) {
        if (type == ImGuiDataType_Float) {
            float* fv = static_cast<float*>(p_data);
            const float fmin = *static_cast<const float*>(p_min);
            const float fmax = *static_cast<const float*>(p_max);
            if (std::isfinite(*fv)) {
                const float range = fmax - fmin;
                const float step = (range >= 10.f) ? 5.f : ((range >= 1.f) ? 0.1f : 0.05f);
                const float snapped = std::round(*fv / step) * step;
                const float radius = std::max(range * 0.018f, step * 0.25f);
                if (std::fabs(*fv - snapped) <= radius) *fv = std::clamp(snapped, fmin, fmax);
            }
        } else if (type == ImGuiDataType_S32) {
            int* iv = static_cast<int*>(p_data);
            const int imin = *static_cast<const int*>(p_min);
            const int imax = *static_cast<const int*>(p_max);
            const int snapped = ((*iv + 2) / 5) * 5;
            if (std::abs(*iv - snapped) <= 2) *iv = std::clamp(snapped, imin, imax);
        }
    }
    if (changed) ImGui::MarkItemEdited(id);

    double v = 0.0, vmin = 0.0, vmax = 0.0;
    if (type == ImGuiDataType_Float) {
        v = *static_cast<const float*>(p_data);
        vmin = *static_cast<const float*>(p_min);
        vmax = *static_cast<const float*>(p_max);
    } else {
        v = *static_cast<const int*>(p_data);
        vmin = *static_cast<const int*>(p_min);
        vmax = *static_cast<const int*>(p_max);
    }
    const float ratio = (vmax > vmin) ? std::clamp(static_cast<float>((v - vmin) / (vmax - vmin)), 0.f, 1.f) : 0.f;

    static std::unordered_map<ImGuiID, SliderAnim> s_sliderAnims;
    SliderAnim& an = s_sliderAnims[id];
    if (!an.init) {
        an.init = true;
        an.t = ratio;
        an.hover = 0.f;
        an.active = 0.f;
    }
    const float dt = std::clamp(g.IO.DeltaTime, 0.f, 0.05f);
    const bool nowActive = (g.ActiveId == id);
    an.t      = Approach(an.t, ratio, dt, 0.045f);
    an.hover  = Approach(an.hover, (hovered || nowActive) ? 1.f : 0.f, dt, 0.055f);
    an.active = Approach(an.active, nowActive ? 1.f : 0.f, dt, 0.040f);

    ImDrawList* dl = window->DrawList;
    const float dim = disabled ? 0.42f : 1.f;
    const bool dark = cfg.darkTheme;
    const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImU32 textCol = ImGui::GetColorU32(disabled ? ImGuiCol_TextDisabled : ImGuiCol_Text);

    char valueBuf[64];
    ImGui::DataTypeFormatString(valueBuf, IM_ARRAYSIZE(valueBuf), type, p_data, format);
    const ImVec2 valueSz = ImGui::CalcTextSize(valueBuf);
    const float valueX = totalBB.Max.x - valueSz.x;
    const float labelMaxX = std::max(totalBB.Min.x, valueX - 8.f * gs);

    const char* shown = label ? label : "";
    const char* labelEnd = ImGui::FindRenderedTextEnd(shown);
    dl->PushClipRect(ImVec2(totalBB.Min.x, totalBB.Min.y),
                     ImVec2(labelMaxX, totalBB.Min.y + textH), true);
    dl->AddText(ImVec2(totalBB.Min.x, totalBB.Min.y), textCol, shown, labelEnd);
    dl->PopClipRect();

    const ImVec4 valueV(an.active > 0.4f ? acc.x : (dark ? 0.86f : 0.24f),
                        an.active > 0.4f ? acc.y : (dark ? 0.87f : 0.25f),
                        an.active > 0.4f ? acc.z : (dark ? 0.90f : 0.28f), dim);
    dl->AddText(ImVec2(valueX, totalBB.Min.y), ImGui::ColorConvertFloat4ToU32(valueV), valueBuf);

    // Track geometry matches SliderBehavior(bb) so clicking under the cursor does
    // not jump: usable knob range sits GrabMinSize/2 inside the track.
    const float bbW = trackBB.Max.x - trackBB.Min.x;
    const float sliderSz = std::max(0.f, bbW - 4.f);
    const float grabSz = std::min(style.GrabMinSize, sliderSz);
    const float usableSz = std::max(0.f, sliderSz - grabSz);
    const float usableMinX = trackBB.Min.x + 2.f + grabSz * 0.5f;
    const float cy = trackBB.Min.y + trackZoneH * 0.5f;
    const float x0 = trackBB.Min.x + 2.f * gs;
    const float x1 = trackBB.Max.x - 2.f * gs;
    const float thick = 2.4f * gs;
    const float knobX = std::clamp(usableMinX + usableSz * an.t, x0, x1);

    const float kr = (3.2f + 1.3f * an.hover + 0.7f * an.active) * gs;
    if (an.hover > 0.01f || an.active > 0.01f) {
        const float ga = (0.16f * an.hover + 0.14f * an.active) * dim;
        dl->AddCircleFilled(ImVec2(knobX, cy), kr + 3.2f * gs,
                            ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, ga)), 24);
    }
    const ImU32 bgCol = dark ? IM_COL32(58, 62, 70, static_cast<int>(255.f * dim))
                             : IM_COL32(205, 209, 216, static_cast<int>(255.f * dim));
    dl->AddRectFilled(ImVec2(x0, cy - thick * 0.5f), ImVec2(x1, cy + thick * 0.5f), bgCol, thick * 0.5f);
    if (knobX > x0 + 0.5f) {
        dl->AddRectFilled(ImVec2(x0, cy - thick * 0.5f), ImVec2(knobX, cy + thick * 0.5f),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, dim)), thick * 0.5f);
    }
    const ImVec4 knobV(acc.x + (1.f - acc.x) * 0.28f,
                       acc.y + (1.f - acc.y) * 0.28f,
                       acc.z + (1.f - acc.z) * 0.28f, dim);
    dl->AddCircleFilled(ImVec2(knobX, cy), kr, ImGui::ColorConvertFloat4ToU32(knobV), 24);

    return changed;
}

} // namespace

bool Renderer::MinimalSliderFloat(const char* label, float* value, float min, float max,
                                  const char* format) {
    if (!value) return false;
    return DrawMinimalSlider(cfg, label, ImGuiDataType_Float, value, &min, &max, format);
}

bool Renderer::MinimalSliderInt(const char* label, int* value, int min, int max,
                                const char* format) {
    if (!value) return false;
    return DrawMinimalSlider(cfg, label, ImGuiDataType_S32, value, &min, &max, format);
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
        cfg.activeTab = 5;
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
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap * 2.f) * 0.34f;
    const float c1 = (avail - gap * 2.f) * 0.33f;

    // ---- Col 0: aimbot ----
    ImGui::BeginChild("##aim_c0", ImVec2(c0, 0), true);
    SectionHeader(T("Аимбот", "Aimbot"));
    ToggleRow(T("Включить", "Enable"), &cfg.aimbotEnabled);
    {
        bool keyOn = (cfg.aimActivation == AimActivation::OnKey);
        if (ToggleRow(T("Аим по кнопке", "Aim on key"), &keyOn)) {
            if (keyOn) cfg.aimActivation = AimActivation::OnKey;
            else if (cfg.aimActivation == AimActivation::OnKey) cfg.aimActivation = AimActivation::Always;
        }
        bool atkOn = (cfg.aimActivation == AimActivation::OnAttack);
        if (ToggleRow(T("Аим при атаке", "Aim on attack"), &atkOn)) {
            if (atkOn) cfg.aimActivation = AimActivation::OnAttack;
            else if (cfg.aimActivation == AimActivation::OnAttack) cfg.aimActivation = AimActivation::Always;
        }
        if (cfg.aimActivation == AimActivation::OnAttack) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            ImGui::TextWrapped("%s", T("При атаке · случайно со 2–4 пули", "On attack · random 2–4 bullets"));
            ImGui::PopStyleColor();
            ImGui::TextDisabled("%s", T("Порог берётся заново на каждое нажатие ЛКМ.",
                                        "Threshold is re-rolled on every LMB press."));
        } else if (cfg.aimActivation == AimActivation::OnKey) {
            ImGui::TextDisabled("%s", T("Режим: По кнопке", "Mode: On key"));
        } else {
            ImGui::TextDisabled("%s", T("Режим: Всегда", "Mode: Always"));
        }
    }
    if (cfg.aimActivation == AimActivation::OnKey) {
        DrawBindRow("aim_bind", T("Клавиша", "Key"), &cfg.aimBind, ru,
                    T("Пусто = всегда при включённом аиме", "Unbound = always while enabled"));
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Плавность", "Smooth"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##smooth", &cfg.aimbotSmooth, 1.f, 30.f, "%.2f");
    ImGui::TextUnformatted("FOV");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##fov", &cfg.aimbotFov, 0.5f, 30.f, "%.2f");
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
        if (MiniCheckbox(ru ? "Голова##aim" : "Head##aim", &hHead))
            cfg.aimbotHitboxMask = hHead ? (cfg.aimbotHitboxMask | 1) : (cfg.aimbotHitboxMask & ~1);
        ImGui::SameLine();
        if (MiniCheckbox(ru ? "Тело##aim" : "Body##aim", &hBody))
            cfg.aimbotHitboxMask = hBody ? (cfg.aimbotHitboxMask | 2) : (cfg.aimbotHitboxMask & ~2);
        if (MiniCheckbox(ru ? "Ноги##aim" : "Legs##aim", &hLegs))
            cfg.aimbotHitboxMask = hLegs ? (cfg.aimbotHitboxMask | 4) : (cfg.aimbotHitboxMask & ~4);
        ImGui::SameLine();
        if (MiniCheckbox(ru ? "Руки##aim" : "Arms##aim", &hArms))
            cfg.aimbotHitboxMask = hArms ? (cfg.aimbotHitboxMask | 8) : (cfg.aimbotHitboxMask & ~8);
        ImGui::PopStyleVar();
    }
    ImGui::TextUnformatted(T("Радиусы (юниты)", "Radii (units)"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Голова##hr" : "Head##hr", &cfg.hitHeadRadius, 1.f, 16.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Тело##br" : "Body##br", &cfg.hitBodyRadius, 2.f, 30.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Ноги##lr" : "Legs##lr", &cfg.hitLegsRadius, 1.f, 20.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Руки##ar" : "Arms##ar", &cfg.hitArmsRadius, 1.f, 16.f, "%.1f");

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Смена цели", "Target switch"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##tsw", &cfg.aimbotTargetSwitchDelay, 0.f, 500.f, "%.0fms");

    ImGui::Spacing();
    SectionHeader(T("Гейт видимости", "Visibility gate"));
    ToggleRow(T("Жёсткий гейт", "Hard gate"), &cfg.gateVisibility);
    ImGui::BeginDisabled(!cfg.gateVisibility);
    ImGui::TextUnformatted(T("Память (мс)", "Memory (ms)"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##gatemem", &cfg.gateMemoryMs, 0, 1000, "%d ms");
    ToggleRow(T("Дым", "Smoke"), &cfg.gateSmoke);
    ImGui::TextUnformatted(T("Радиус дыма", "Smoke radius"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##smoker", &cfg.smokeRadius, 40.f, 300.f, "%.0f");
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
    MinimalSliderFloat("##nnrank", &cfg.nnRankerThreshold, 0.25f, 1.f, "%.2f");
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
    DrawBindRow("trigger_bind", T("Клавиша", "Key"), &cfg.triggerBind, ru,
                T("Пусто = всегда при включённом триггере", "Unbound = always while enabled"));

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
        if (MiniCheckbox(ru ? "Голова##trig" : "Head##trig", &tHead))
            cfg.triggerHitboxMask = tHead ? (cfg.triggerHitboxMask | 1) : (cfg.triggerHitboxMask & ~1);
        ImGui::SameLine();
        if (MiniCheckbox(ru ? "Тело##trig" : "Body##trig", &tBody))
            cfg.triggerHitboxMask = tBody ? (cfg.triggerHitboxMask | 2) : (cfg.triggerHitboxMask & ~2);
        if (MiniCheckbox(ru ? "Ноги##trig" : "Legs##trig", &tLegs))
            cfg.triggerHitboxMask = tLegs ? (cfg.triggerHitboxMask | 4) : (cfg.triggerHitboxMask & ~4);
        ImGui::SameLine();
        if (MiniCheckbox(ru ? "Руки##trig" : "Arms##trig", &tArms))
            cfg.triggerHitboxMask = tArms ? (cfg.triggerHitboxMask | 8) : (cfg.triggerHitboxMask & ~8);
        ImGui::PopStyleVar();
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Задержка перед", "Delay before"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##tdb", &tw.delayBeforeMs, 0.f, 200.f, "%.0fms");
    ImGui::TextUnformatted(T("Задержка после", "Delay after"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##tda", &tw.delayAfterMs, 0.f, 300.f, "%.0fms");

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
    // Enemy box frame is fixed: layout slot is locked at load and on every draw.
    LockEspEnemyBox(cfg.espLayout);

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
        : !EspOffsetIsZero(cfg.espLayout[EspElemSkeleton]);
    if (breaksPinning) {
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
            T("Ручной сдвиг скелета ломает привязку к модели",
              "Manual skeleton shift breaks model pinning"));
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
            // EspElemBox is intentionally not a draggable marker (fixed frame).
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
    if (!weaponTab && s_dragElem == EspElemBox) s_dragElem = -1;
    if (!weaponTab && s_dragElem >= EspElemCount) s_dragElem = -1;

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

    if (frameOk && s_dragElem >= 0 && s_dragWeapon == weaponTab && !dragFresh &&
        (weaponTab || s_dragElem != EspElemBox)) {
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
    ToggleRow(T("Включить ESP", "Enable ESP"), &cfg.espEnabled, nullptr, &cfg.bindEsp, ru);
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
    ToggleRow(T("Sound ESP", "Sound ESP"), &cfg.soundEsp, cfg.soundEspColor, &cfg.bindSoundEsp, ru);
    if (cfg.soundEsp) {
        ToggleRow(T("Чамсы на шаг", "Chams on step"), &cfg.soundEspChamsBurst);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Пока враг топает — чамсы вспыхивают (даже only-visible)",
                "While enemy steps — chams flash (even only-visible)"));
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Дистанция##snd", "Distance##snd"), &cfg.soundEspMaxDist, 200.f, 2500.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Мин. скорость", "Min speed"), &cfg.soundEspMinSpeed, 10.f, 200.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Радиус кольца", "Ring radius"), &cfg.soundEspRadius, 6.f, 90.f, "%.0f");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Время жизни", "Lifetime"), &cfg.soundEspDuration, 0.25f, 2.5f, "%.2f s");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Толщина", "Thickness"), &cfg.soundEspThickness, 0.8f, 6.f, "%.1f px");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderInt(T("Колец", "Rings"), &cfg.soundEspRingCount, 1, 3);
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
    const float chAvail = ImGui::GetContentRegionAvail().x;
    const float previewW = std::clamp(chAvail * 0.30f, 170.f * cfg.guiScale, 260.f * cfg.guiScale);
    ImGui::BeginChild("##chams_left", ImVec2(-previewW - 8.f, 0), false);

    ToggleRow(T("Включить Chams", "Enable Chams"), &cfg.chamsEnabled, nullptr, &cfg.bindChams, ru);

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
            if (ImGui::Button(ru ? stylesRU[i] : stylesEN[i], ImVec2(w, 28.f * cfg.guiScale)))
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
    ToggleRow(T("Траектории гранат", "Grenade trajectory"), &cfg.grenadeTrajectory,
              nullptr, &cfg.bindGrenadeTraj, ru);

    ImGui::Spacing();
    SectionHeader(T("Погода", "Weather"));
    ToggleRow(T("Дождь", "Rain"), &cfg.fxRain, cfg.fxRainColor);
    ToggleRow(T("Снег", "Snow"), &cfg.fxSnow, cfg.fxSnowColor);
    ToggleRow(T("Искры / пыль", "Sparks / dust"), &cfg.fxSparks, cfg.fxSparksColor);
    ToggleRow(T("Анимация убийства", "Kill animation"), &cfg.fxKillAnim, cfg.fxKillColor);
    ImGui::SetNextItemWidth(180.f);
    MinimalSliderFloat(T("Сила FX", "FX strength"), &cfg.fxIntensity, 0.1f, 1.f, "%.2f");
    ImGui::TextDisabled(T("цвет по умолчанию = натуральный", "default color = natural look"));
}

void Renderer::DrawHudPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float previewW = std::clamp(avail * 0.30f, 170.f * cfg.guiScale, 260.f * cfg.guiScale);
    const float c0 = (std::max)(170.f * cfg.guiScale, avail - previewW - gap);

    // ---- left: settings ----
    ImGui::BeginChild("##hud_left_col", ImVec2(c0, 0), true);
    SectionHeader(T("HUD", "HUD"));
    ToggleRow(T("Watermark", "Watermark"), &cfg.showWatermark);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputText(T("Ник##hud_wm", "Nick##hud_wm"), cfg.watermarkNick, sizeof(cfg.watermarkNick));
    {
        char menuChip[64];
        FormatBindChip(cfg.bindMenu, ru, menuChip, sizeof(menuChip));
        ImGui::TextDisabled("%s: %s", T("Открыть/закрыть меню", "Toggle menu"), menuChip);
    }

    ImGui::Spacing();
    SectionHeader(T("Прицел", "Crosshair"));
    ToggleRow(T("Кастом прицел", "Custom crosshair"), &cfg.crosshairCustom, cfg.crosshairColor);
    ImGui::BeginDisabled(!cfg.crosshairCustom);
    ImGui::TextUnformatted(T("Размер", "Size"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##xh_size", &cfg.crosshairSize, 2.f, 20.f, "%.1f");
    ImGui::TextUnformatted(T("Зазор", "Gap"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##xh_gap", &cfg.crosshairGap, 0.f, 12.f, "%.1f");
    ImGui::TextUnformatted(T("Толщина", "Thickness"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##xh_thick", &cfg.crosshairThick, 0.5f, 4.f, "%.1f");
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
        if (ImGui::Button(ru ? subsRU[i] : subsEN[i], ImVec2(100.f * cfg.guiScale, 0)))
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
        const float visAvail = ImGui::GetContentRegionAvail().x;
        const float previewW = std::clamp(visAvail * 0.30f, 170.f * cfg.guiScale, 260.f * cfg.guiScale);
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
        SectionHeader(T("Движение", "Movement"));
        ToggleRow(T("Банихоп", "Bunny hop"), &cfg.bhop, nullptr, &cfg.bindBhop, ru);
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
        SectionHeader(T("Помощь", "Assists"));
        ToggleRow(T("Без ослепления", "No flash"), &cfg.noFlash, nullptr, &cfg.bindNoFlash, ru);
        ToggleRow(T("Радар", "Radar"), &cfg.radarHack, nullptr, &cfg.bindRadar, ru);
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
    const float avail = ImGui::GetContentRegionAvail().x;
    const float cWeap = std::clamp(avail * 0.30f, 200.f * cfg.guiScale, 270.f * cfg.guiScale);
    const float cCtrl = std::clamp(avail * 0.27f, 190.f * cfg.guiScale, 250.f * cfg.guiScale);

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
    MinimalSliderFloat("##rcsy", &rc.strengthY, 0.f, 100.f, "%.0f%%");
    ImGui::TextUnformatted(T("Горизонталь", "Horizontal"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##rcsx", &rc.strengthX, 0.f, 100.f, "%.0f%%");
    ImGui::TextUnformatted(T("С какой пули", "Start bullet"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##rcsb", &rc.startBullet, 1, 10);

    ImGui::Spacing();
    SectionHeader(T("Погрешность", "Error"));
    ImGui::TextUnformatted(T("Амплитуда, °", "Amplitude, deg"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##rcserrdeg", &rc.errorDeg, 0.f, 2.f, "%.2f°");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Плавное отклонение контроля отдачи (0 = идеально).",
                                   "Smooth recoil-control wander (0 = perfect)."));
    ImGui::TextUnformatted(T("Частота, Гц", "Frequency, Hz"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##rcserrhz", &rc.errorHz, 0.1f, 10.f, "%.1f Hz");
    ImGui::TextUnformatted(T("Случайный джиттер, °", "Random jitter, deg"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##rcserrjit", &rc.errorJitter, 0.f, 0.5f, "%.3f°");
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
    MinimalSliderFloat("##nnstr", &cfg.nnRecoilStrength, 0.f, 1.f, "%.2f");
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
    const float gs    = cfg.guiScale;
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
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs)) && !on) {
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
            if (ImGui::Button(name, ImVec2(pw, 30.f * gs))) {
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
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs))) cfg.lang = lang;
            if (on) ImGui::PopStyleColor(2);
        };
        langBtn("Русский", 0);
        ImGui::SameLine(0.f, 6.f);
        langBtn("English", 1);
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Размер GUI", "GUI scale"));
    {
        static const float kScales[] = { 0.85f, 1.00f, 1.15f, 1.30f };
        const float bgap = 6.f;
        const float bw = (ImGui::GetContentRegionAvail().x - bgap * 3.f) / 4.f;
        for (int i = 0; i < 4; ++i) {
            char label[16];
            std::snprintf(label, sizeof(label), "%d%%", (int)std::lround(kScales[i] * 100.f));
            const bool on = std::fabs(cfg.guiScale - kScales[i]) < 0.001f;
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            }
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs))) {
                if (!on) {
                    cfg.guiScale = kScales[i];
                    ApplyTheme(cfg.darkTheme);
                    PushToast(label, 1.2f);
                }
            }
            if (on) ImGui::PopStyleColor(2);
            if (i < 3) ImGui::SameLine(0.f, bgap);
        }
    }
    ImGui::TextDisabled("%s", T("По умолчанию 100%", "100% by default"));
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 2: menu keybind ----
    ImGui::BeginChild("##set_c2", ImVec2(0, 0), true);
    SectionHeader(T("Меню", "Menu"));
    DrawBindRow("bind_menu", T("Клавиша меню", "Menu key"), &cfg.bindMenu, ru,
                T("Нажмите, затем нажмите новую клавишу", "Click, then press a new key"));
    ImGui::Spacing();
    ImGui::TextWrapped("%s", T(
        "По умолчанию DEL. Нажмите на клавишу и затем на любую другую — бинд изменится на нажатую.",
        "DEL by default. Click the key and press another one to rebind."));
    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Открывает и закрывает меню, работает и вне CS2.",
                                "Opens and closes the menu, works outside CS2 too."));
    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Конфиги — во вкладке «Конфиги».", "Configs live in the Configs tab."));
    ImGui::TextDisabled("%s", T("Watermark — Визуал → Худ.", "Watermark — Visual → HUD."));
    ImGui::EndChild();
}

void Renderer::DrawTabConfigs(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap = 8.f;
    const float gs = cfg.guiScale;
    const float leftW = std::clamp(avail * .42f, 250.f * gs, 380.f * gs);

    ImGui::BeginChild("##cfg_list", ImVec2(leftW, 0), true);
    SectionHeader(T("Конфиги", "Configs"));
    ImGui::TextDisabled("%s", T("Папка рядом с exe", "Folder next to the exe"));
    std::vector<std::string> configs;
    char exePath[MAX_PATH]{};
    BuildExeRelative(exePath, sizeof(exePath), ".");
    std::string folder(exePath);
    const std::size_t slash = folder.find_last_of("\\/");
    if (slash != std::string::npos) folder.resize(slash);
    try {
        for (const auto& entry : std::filesystem::directory_iterator(folder))
            if (entry.is_regular_file() && entry.path().extension() == ".cfg")
                configs.push_back(entry.path().filename().string());
    } catch (...) {}
    std::sort(configs.begin(), configs.end());

    // Keep generated config files inside the exe folder even if the text field
    // contains separators or otherwise invalid filename characters.
    auto currentFileName = [&]() {
        std::string name(configName_);
        const std::size_t sep = name.find_last_of("\\/");
        if (sep != std::string::npos) name.erase(0, sep + 1);
        std::string clean;
        for (char ch : name) {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (u >= 32 && ch != '<' && ch != '>' && ch != ':' && ch != '"' &&
                ch != '|' && ch != '?' && ch != '*')
                clean.push_back(ch);
        }
        while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
        if (clean.empty()) clean = "silenzio";
        if (clean.size() < 4 || clean.substr(clean.size() - 4) != ".cfg") clean += ".cfg";
        return clean;
    };

    const float listH = std::clamp(ImGui::GetContentRegionAvail().y * 0.38f, 90.f * gs, 170.f * gs);
    ImGui::BeginChild("##cfg_files", ImVec2(0, listH), true);
    for (int i = 0; i < static_cast<int>(configs.size()); ++i) {
        const bool selected = selectedConfig_ == i;
        if (selected) ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], .45f));
        if (ImGui::Selectable(configs[i].c_str(), selected)) {
            selectedConfig_ = i;
            std::snprintf(configName_, sizeof(configName_), "%s", configs[i].c_str());
        }
        if (selected) ImGui::PopStyleColor();
    }
    if (configs.empty()) ImGui::TextDisabled("%s", T("Файлы .cfg не найдены", "No .cfg files found"));
    ImGui::EndChild();
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##cfg_name", T("Имя нового конфига", "New config name"),
                             configName_, sizeof(configName_));
    if (ImGui::Button(T("Создать копию", "Create copy"), ImVec2(-1.f, 32.f * gs))) {
        const std::string name = currentFileName();
        char path[MAX_PATH]{};
        BuildExeRelative(path, sizeof(path), name.c_str());
        PushToast(SaveConfig(path) ? T("Конфиг создан", "Config created")
                                   : T("Ошибка создания", "Create failed"), 2.f);
    }
    ImGui::Spacing();
    if (ImGui::Button(T("Обновить имя", "Normalize name"), ImVec2(-1.f, 32.f * gs))) {
        std::snprintf(configName_, sizeof(configName_), "%s", currentFileName().c_str());
        selectedConfig_ = -1;
    }
    ImGui::Spacing();
    if (ImGui::Button(T(ICON_FA_FLOPPY "  Сохранить текущий", ICON_FA_FLOPPY "  Save current"), ImVec2(-1.f, 32.f * gs))) {
        const std::string name = currentFileName();
        char path[MAX_PATH]{};
        BuildExeRelative(path, sizeof(path), name.c_str());
        PushToast(SaveConfig(path) ? T("Сохранено", "Saved") : T("Ошибка сохранения", "Save failed"), 2.f);
    }
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    ImGui::BeginChild("##cfg_actions", ImVec2(0, 0), true);
    SectionHeader(T("Действия", "Actions"));
    if (ImGui::Button(T(ICON_FA_FOLDER "  Загрузить выбранный", ICON_FA_FOLDER "  Load selected"), ImVec2(-1.f, 34.f * gs))) {
        const std::string name = currentFileName();
        char path[MAX_PATH]{};
        BuildExeRelative(path, sizeof(path), name.c_str());
        PushToast(LoadConfig(path) ? T("Загружено", "Loaded") : T("Ошибка загрузки", "Load failed"), 2.f);
    }
    ImGui::Spacing();
    if (ImGui::Button(ICON_FA_FLOPPY "  Сохранить как выбранный", ImVec2(-1.f, 34.f * gs))) {
        const std::string name = currentFileName();
        char path[MAX_PATH]{};
        BuildExeRelative(path, sizeof(path), name.c_str());
        PushToast(SaveConfig(path) ? T("Сохранено", "Saved") : T("Ошибка сохранения", "Save failed"), 2.f);
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(selectedConfig_ < 0 ||
                         selectedConfig_ >= static_cast<int>(configs.size()) ||
                         configs[selectedConfig_] == "silenzio.cfg");
    if (ImGui::Button(T("Удалить выбранный", "Delete selected"), ImVec2(-1.f, 34.f * gs))) {
        if (selectedConfig_ >= 0 && selectedConfig_ < static_cast<int>(configs.size())) {
            char path[MAX_PATH]{};
            BuildExeRelative(path, sizeof(path), configs[selectedConfig_].c_str());
            std::error_code ec;
            const bool ok = std::filesystem::remove(path, ec) && !ec;
            PushToast(ok ? T("Конфиг удалён", "Config deleted") : T("Ошибка удаления", "Delete failed"), 2.f);
            selectedConfig_ = -1;
        }
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    if (ImGui::Button(T("Сбросить изменения", "Reset changes"), ImVec2(-1.f, 34.f * gs))) {
        const bool ok = LoadConfig();
        PushToast(ok ? T("Изменения сброшены", "Changes reset")
                     : T("silenzio.cfg не найден", "silenzio.cfg not found"), 1.8f);
    }
    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Файл по умолчанию: silenzio.cfg", "Default file: silenzio.cfg"));
    ImGui::TextDisabled("%s", T("Все .cfg лежат рядом с exe.", "All .cfg files live next to the exe."));
    ImGui::EndChild();
}

// -----------------------------------------------------------------------
// DrawMenu
// -----------------------------------------------------------------------
void Renderer::DrawMenu() {
    const bool ru = (cfg.lang == 0);
    // Capture stays armed across frames while its control is visible; controls
    // mark g_captureDrawn each frame they render. If the target disappears (tab
    // switch, search change, menu close) the capture is cancelled below.
    g_keyCaptureActive = false;
    g_captureDrawn = false;

    if (!themeApplied_ || lastDark_ != cfg.darkTheme || lastScale_ != cfg.guiScale)
        ApplyTheme(cfg.darkTheme);

    const float gs = cfg.guiScale;
    const float navH = 68.f * gs;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float defW = std::min(900.f * gs, std::max(560.f, disp.x - 40.f));
    const float defH = std::min(560.f * gs, std::max(360.f, disp.y - 40.f));

    ImGui::SetNextWindowSize(ImVec2(defW, defH), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(700.f * gs, 420.f * gs),
                                        ImVec2(1400.f * gs, 900.f * gs));

    ImGui::Begin("##sil_main", nullptr,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);

    // One-time centering inside the monitor work area, computed after the real
    // window size is known. Never repositioned on reopen or after the user drags.
    if (!menuCentered_) {
        RECT wr{};
        if (hwnd_ && GetWindowRect(hwnd_, &wr)) {
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            RECT work{};
            if (mon && GetMonitorInfoW(mon, &mi)) {
                work = mi.rcWork;
            } else {
                work = RECT{ 0, 0, width_, height_ };
            }
            const ImVec2 sz = ImGui::GetWindowSize();
            const float ox = static_cast<float>(wr.left);
            const float oy = static_cast<float>(wr.top);
            const float wx = static_cast<float>(work.left) - ox;
            const float wy = static_cast<float>(work.top) - oy;
            const float ww = static_cast<float>(work.right - work.left);
            const float wh = static_cast<float>(work.bottom - work.top);
            menuCenterX_ = wx + std::max(0.f, (ww - sz.x) * 0.5f);
            menuCenterY_ = wy + std::max(0.f, (wh - sz.y) * 0.5f);
            ImGui::SetWindowPos(ImVec2(menuCenterX_, menuCenterY_), ImGuiCond_Always);
            menuCentered_ = true;
        }
    }
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        if (menuCentered_ && !menuUserMoved_ &&
            (std::fabs(wp.x - menuCenterX_) > 0.5f || std::fabs(wp.y - menuCenterY_) > 0.5f)) {
            menuUserMoved_ = true;
        }
        // Track the resting position so drag detection only compares real moves.
        if (menuCentered_) {
            menuCenterX_ = wp.x;
            menuCenterY_ = wp.y;
        }
    }

    const ImVec2 mainPos = ImGui::GetWindowPos();
    const ImVec2 mainSize = ImGui::GetWindowSize();
    const float contentH = std::max(120.f, mainSize.y - navH);
    ImDrawList* mainDraw = ImGui::GetWindowDrawList();
    const ImU32 mainBg = cfg.darkTheme ? IM_COL32(15,16,19,250) : IM_COL32(246,247,248,250);
    const ImU32 mainBorder = cfg.darkTheme ? IM_COL32(45,50,56,255) : IM_COL32(205,211,215,255);
    mainDraw->AddRectFilled(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + contentH), mainBg, 10.f * gs);
    mainDraw->AddRect(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + contentH), mainBorder, 10.f * gs, 0, 1.f);

    const float brandStart = ImGui::GetCursorPosX();
    DrawBrand();
    const float brandW = ImGui::GetItemRectSize().x;

    const float btnW = ImGui::GetFrameHeight() + 8.f;
    const float icoGap = 4.f;
    const float iconRowW = btnW * 5.f + icoGap * 4.f; // theme, lang, search, settings, power
    const float contentMaxX = ImGui::GetWindowContentRegionMax().x;
    ImGui::SameLine(contentMaxX - iconRowW);
    DrawToolbar(ru);
    (void)brandStart;
    (void)brandW;

    if (searchOpen_) {
        ImGui::Spacing();
        DrawSearchBar(ru);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (cfg.activeTab < 0 || cfg.activeTab > 5)
        cfg.activeTab = 0;
    // tab mapping: 0=Aimbot 1=Visual 2=Recoil 3=Misc 4=Configs 5=Settings

    // Content child stops above the bottom strip reserved for the capsule
    // navigation, which is drawn below inside this same window. Keeping both in
    // one window preserves input/z-order after the window has been dragged.
    const float contentChildH = std::max(80.f, contentH - (ImGui::GetCursorScreenPos().y - mainPos.y) - 10.f * gs);
    ImGui::BeginChild("##menu_content", ImVec2(0, contentChildH), false,
                      ImGuiWindowFlags_NoBackground);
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
        case 4: DrawTabConfigs(ru);   break;
        case 5: DrawTabSettings(ru);  break;
        default: break;
        }
    }
    ImGui::PopFont();
    ImGui::EndChild();

    // Navigation capsule: same window, own background only (main bg ends at contentH).
    ImGui::SetCursorScreenPos(ImVec2(mainPos.x, mainPos.y + contentH + 7.f * gs));
    DrawHeaderTabs(ru, 0.f);

    // A capture whose control was not rendered this frame is no longer valid.
    if (g_captureTarget && !g_captureDrawn)
        CancelBindCapture();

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
        CancelBindCapture();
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
        // The menu toggle key is owned by the frame loop edge detector in main.cpp so it
        // never toggles twice per press and works globally (including before CS2 attach).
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
