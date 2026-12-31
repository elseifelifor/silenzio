#include "Gui.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <dxgi.h>
#include <dwmapi.h>
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif
#include <string>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cctype>
#include <cmath>
#include <algorithm>
#include <vector>
#include <filesystem>
#include <type_traits>
#include <unordered_map>
#include <cstdint>
#include <cstdarg>

#include "Silenzio/Silenzio.h"
#include "Silenzio/Config/TrustedMode.h"
#include "Silenzio/Gui/UiAnim.h"
#include "Silenzio/Gui/MiscGroups.h"
#include "Silenzio/Input/KeyName.h"
#include "Silenzio/Input/BindRegistry.h"
#include "Silenzio/Gui/Preview3D.h"
#include "Silenzio/Gui/Preview3D_ImGui.h"
#include "Silenzio/Gui/UiIcons.h"
#include "Silenzio/ESP/EspDraw.h"
#include "Silenzio/ESP/KillFx.h"
#include "Silenzio/ESP/MaterialChams.h"
#include "Silenzio/Aimbot.h"
#include "Silenzio/Triggerbot.h"
#include "Silenzio/Combat/RecoilPreview.h"
#include "Silenzio/Combat/MeleeBot.h"
#include "Silenzio/Misc/Spectators.h"
#include "Silenzio/Misc/BombReader.h"
#include "Silenzio/Nn/Recorder.h"
#include "Silenzio/Nn/PolicyRuntime.h"
#include "Silenzio/Skins/SkinChanger.h"
#include "Silenzio/Skins/SkinRuntime.h"
#include "Silenzio/Skins/AgentCatalog.h"
#include "Silenzio/Studio/StudioShared.h"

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
    char mod[MAX_PATH];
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

// ---- real CS2 icon assets (white PNG silhouettes from Resources/weapons) ----
UiIcons::Texture* LoadUiIconTexture(ID3D11Device* device, const char* slug) {
    if (!device || !slug || !slug[0]) return nullptr;
    char rel[MAX_PATH];
    std::snprintf(rel, sizeof(rel), "weapons\\%s.png", slug);
    char path[MAX_PATH];
    if (!ResourcePath(rel, path, sizeof(path))) return nullptr;
    wchar_t wpath[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH)) return nullptr;
    return UiIcons::Get(device, slug, wpath);
}

UiIcons::Texture* WeaponIconTexture(ID3D11Device* device, int pid) {
    return LoadUiIconTexture(device, WeaponProfiles::Icon(pid));
}

std::string HeldWeaponCaption(int profile, int def, bool ru, bool knifeNote) {
    char buf[192];
    const char* held = ru ? "В руках" : "Held";
    if (profile >= 0) {
        std::snprintf(buf, sizeof(buf), "%s: %s", held, WeaponProfiles::Name(profile, ru));
    } else if (Silenzio::Melee::IsKnifeDef(def)) {
        if (knifeNote)
            std::snprintf(buf, sizeof(buf), "%s: %s — %s", held, ru ? "Нож" : "Knife",
                          ru ? "аим не целится" : "aim disabled");
        else
            std::snprintf(buf, sizeof(buf), "%s: %s", held, ru ? "Нож" : "Knife");
    } else if (def > 0) {
        std::snprintf(buf, sizeof(buf), "%s: #%d", held, def);
    } else {
        std::snprintf(buf, sizeof(buf), "%s: —", held);
    }
    return buf;
}

void DrawUiIcon(ImDrawList* dl, ID3D11Device* device, const char* slug, ImVec2 pos,
                float height, ImU32 tint) {
    UiIcons::Texture* t = LoadUiIconTexture(device, slug);
    if (!dl || !t || height <= 0.f) return;
    const float w = height * t->aspect();
    dl->AddImage(reinterpret_cast<ImTextureID>(t->srv), pos,
                 ImVec2(pos.x + w, pos.y + height), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), tint);
}

// Icon + bold profile name on one row (weapon profile cards).
void DrawWeaponProfileTitle(ID3D11Device* device, ImFont* font, int pid, bool ru, float gs) {
    UiIcons::Texture* tex = WeaponIconTexture(device, pid);
    const float textH = 16.f * gs;
    const float rowH = (std::max)(ImGui::GetTextLineHeight(), 24.f * gs);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    float x = p.x;
    if (tex) {
        float ih = rowH * 0.92f;
        float iw = ih * tex->aspect();
        const float maxW = 72.f * gs;
        if (iw > maxW) { iw = maxW; ih = iw / tex->aspect(); }
        const float iy = p.y + (rowH - ih) * 0.5f;
        dl->AddImage(reinterpret_cast<ImTextureID>(tex->srv), ImVec2(p.x, iy),
                     ImVec2(p.x + iw, iy + ih), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), col);
        x = p.x + iw + 8.f * gs;
    }
    if (font)
        dl->AddText(font, textH, ImVec2(x, p.y + (rowH - textH) * 0.5f), col,
                    WeaponProfiles::Name(pid, ru));
    else
        dl->AddText(ImVec2(x, p.y + (rowH - textH) * 0.5f), col, WeaponProfiles::Name(pid, ru));
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, rowH));
}

bool g_glassFrame = false; // current menu frame uses Liquid Glass child/card styling

using Silenzio::KeyName;

// Hard cursor rule: menu open -> visible, menu closed -> hidden. GetCursorInfo
// avoids decrementing/incrementing the display counter every frame.
static void ForceCursorVisible() {
    CURSORINFO ci; ci.cbSize = sizeof(CURSORINFO);
    if (GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING))
        while (ShowCursor(TRUE) < 0) {}
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}
static void ForceCursorHidden() {
    CURSORINFO ci; ci.cbSize = sizeof(CURSORINFO);
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING))
        while (ShowCursor(FALSE) >= 0) {}
}

static HWND FindGameWindow() {
    HWND game = FindWindowW(nullptr, L"Counter-Strike 2");
    if (game && IsWindowVisible(game)) return game;
    // Fall back to the largest visible SDL/CS2 top-level window; hidden helper
    // windows must never be focused instead of the actual game window.
    struct Ctx { HWND best; long long bestArea; } ctx{ nullptr, -1 };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(h)) return TRUE;
        RECT r;
        if (!GetClientRect(h, &r)) return TRUE;
        const long long w = r.right - r.left, hh = r.bottom - r.top;
        if (w <= 0 || hh <= 0) return TRUE;
        wchar_t cls[64];
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"SDL_app") != 0) return TRUE;
        if (w * hh > c->bestArea) { c->bestArea = w * hh; c->best = h; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best ? ctx.best : game;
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

static void TextDimWrapped(const char* text) {
    if (!text) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

static void TextDimWrappedFmt(const char* fmt, ...) {
    char buf[768];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';
    TextDimWrapped(buf);
}

// Effective feature state for menu-owned overlays (HUD cards) that are drawn
// directly from the renderer instead of the main loop's effective config copy.
static bool FeatGate(const OverlayConfig& cfg, FeatBind fb, bool enabled) {
    if (!enabled) {
        ResetKeyBindState(KeyBindStateFor(FeatureBindSlot(fb)));
        return false;
    }
    return EvalKeyBind(FeatureBindSlot(fb), cfg.featBinds[static_cast<int>(fb)]);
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
    const float fit = (ts.x > width - 6.f && ts.x > 0.f) ? (width - 6.f) / ts.x : 1.f;
    ImFont* chipFont = ImGui::GetFont();
    const float chipSize = ImGui::GetFontSize() * std::clamp(fit, 0.55f, 1.f);
    const ImVec2 tsFit = chipFont ? chipFont->CalcTextSizeA(chipSize, FLT_MAX, 0.f, txt) : ts;
    dl->PushClipRect(p, ImVec2(p.x + width - 3.f, p.y + height), true);
    if (chipFont)
        dl->AddText(chipFont, chipSize,
                    ImVec2(p.x + (width - tsFit.x) * 0.5f, p.y + (height - tsFit.y) * 0.5f),
                    fg, txt);
    else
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
    s.WindowRounding    = 32.f; s.FrameRounding    = 10.f;
    s.ScrollbarRounding = 8.f;  s.GrabRounding     = 8.f;
    s.ChildRounding     = 16.f; s.PopupRounding    = 16.f;
    s.WindowBorderSize  = 1.f;  s.FrameBorderSize  = 0.f;
    s.Alpha             = 1.00f;
    s.ItemSpacing       = ImVec2(12, 8);
    s.WindowPadding     = ImVec2(16, 12);
    s.FramePadding      = ImVec2(9, 5);
    s.PopupBorderSize   = 1.f;
    // No visible scrollbar track anywhere: the mouse wheel still scrolls.
    s.ScrollbarSize     = 0.f;

    // Burmalda's graphite surfaces, with the active config's accent.
    ImVec4* c = s.Colors;
    const auto rgb = [](ImU32 color) { return ImGui::ColorConvertU32ToFloat4(color); };
    c[ImGuiCol_WindowBg]       = rgb(IM_COL32(23, 23, 25, 255));
    c[ImGuiCol_ChildBg]        = rgb(IM_COL32(36, 36, 39, 255));
    c[ImGuiCol_PopupBg]        = c[ImGuiCol_ChildBg];
    c[ImGuiCol_Border]         = rgb(IM_COL32(54, 54, 57, 255));
    c[ImGuiCol_FrameBg]        = rgb(IM_COL32(30, 30, 33, 255));
    c[ImGuiCol_FrameBgHovered] = rgb(IM_COL32(45, 45, 49, 255));
    c[ImGuiCol_FrameBgActive]  = rgb(IM_COL32(56, 56, 60, 255));
    c[ImGuiCol_Button]         = c[ImGuiCol_ChildBg];
    c[ImGuiCol_Header]         = c[ImGuiCol_ChildBg];
    c[ImGuiCol_Separator]      = c[ImGuiCol_Border];
    c[ImGuiCol_Text]           = rgb(IM_COL32(245, 245, 247, 255));
    c[ImGuiCol_TextDisabled]   = rgb(IM_COL32(161, 161, 168, 255));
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
    s.WindowRounding    = 32.f; s.FrameRounding    = 10.f;
    s.ScrollbarRounding = 8.f;  s.GrabRounding     = 8.f;
    s.ChildRounding     = 16.f; s.PopupRounding    = 16.f;
    s.WindowBorderSize  = 1.f;  s.FrameBorderSize  = 1.f;
    s.Alpha             = 1.00f;
    s.ItemSpacing       = ImVec2(12, 8);
    s.WindowPadding     = ImVec2(16, 12);
    s.FramePadding      = ImVec2(9, 5);
    s.ScrollbarSize     = 0.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]         = ImVec4(0.965f, 0.973f, 0.969f, 0.99f);
    c[ImGuiCol_ChildBg]          = ImVec4(1.000f, 1.000f, 1.000f, 1.00f);
    c[ImGuiCol_PopupBg]          = ImVec4(1.000f, 1.000f, 1.000f, 0.99f);
    c[ImGuiCol_Border]           = ImVec4(0.824f, 0.855f, 0.847f, 1.00f);
    c[ImGuiCol_FrameBg]          = ImVec4(0.925f, 0.945f, 0.941f, 1.00f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(0.894f, 0.922f, 0.918f, 1.00f);
    c[ImGuiCol_FrameBgActive]    = ImVec4(0.863f, 0.898f, 0.894f, 1.00f);
    c[ImGuiCol_SliderGrab]       = ImVec4(0.102f, 0.780f, 0.741f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.075f, 0.690f, 0.651f, 1.00f);
    c[ImGuiCol_Button]           = ImVec4(0.925f, 0.945f, 0.941f, 1.00f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(0.894f, 0.922f, 0.918f, 1.00f);
    c[ImGuiCol_ButtonActive]     = ImVec4(0.863f, 0.898f, 0.894f, 1.00f);
    c[ImGuiCol_Header]           = ImVec4(0.925f, 0.945f, 0.941f, 1.00f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.894f, 0.922f, 0.918f, 1.00f);
    c[ImGuiCol_HeaderActive]     = ImVec4(0.863f, 0.898f, 0.894f, 1.00f);
    c[ImGuiCol_Separator]        = ImVec4(0.824f, 0.855f, 0.847f, 0.80f);
    c[ImGuiCol_Text]             = ImVec4(0.086f, 0.125f, 0.122f, 1.00f);
    c[ImGuiCol_TextDisabled]     = ImVec4(0.424f, 0.482f, 0.471f, 1.00f);
}

void SectionHeader(const char* label) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Spacing();
}

} // namespace

// -----------------------------------------------------------------------
// Accent / presets
// -----------------------------------------------------------------------
void Renderer::ApplyAccent() {
    // The accent marks selection, active state and check marks.
    ImGuiStyle& s = ImGui::GetStyle();
    ImVec4* c = s.Colors;
    const bool dark = cfg.darkTheme;
    const ImVec4 a = ImVec4(cfg.accentColor[0], cfg.accentColor[1],
                            cfg.accentColor[2], 1.f);
    const ImVec4 aDim(a.x * 0.86f, a.y * 0.86f, a.z * 0.86f, 1.f);

    c[ImGuiCol_CheckMark]         = a;
    c[ImGuiCol_SliderGrab]        = aDim;
    c[ImGuiCol_SliderGrabActive]  = a;
    c[ImGuiCol_TextSelectedBg]    = ImVec4(a.x, a.y, a.z, dark ? 0.22f : 0.16f);
    c[ImGuiCol_NavCursor]         = a;
    c[ImGuiCol_ButtonHovered]     = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_ButtonActive]      = c[ImGuiCol_FrameBgActive];
    c[ImGuiCol_HeaderHovered]     = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_HeaderActive]      = ImVec4(a.x, a.y, a.z, dark ? 0.20f : 0.14f);
    c[ImGuiCol_TitleBg]           = c[ImGuiCol_ChildBg];
    c[ImGuiCol_TitleBgActive]     = c[ImGuiCol_FrameBgActive];
    c[ImGuiCol_TabHovered]        = ImVec4(a.x, a.y, a.z, dark ? 0.14f : 0.10f);
    c[ImGuiCol_TabSelected]       = ImVec4(a.x, a.y, a.z, dark ? 0.20f : 0.14f);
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
    auto setMat = [&](float r, float g, float b, float hr, float hg, float hb) {
        for (int i = 0; i < 6; ++i) {
            set4(cfg.matChams[i].visibleColor, r, g, b, 1.f);
            set4(cfg.matChams[i].hiddenColor, hr, hg, hb, 1.f);
        }
    };
    switch (preset) {
    case 0: // default #0A84FF
        set4(cfg.accentColor, 10.f / 255.f, 132.f / 255.f, 1.f, 1.f);
        set4(cfg.espBoxColor, 26.f / 255.f, 199.f / 255.f, 189.f / 255.f, 1.f);
        setMat(26.f / 255.f, 199.f / 255.f, 189.f / 255.f, 0.06f, 0.42f, 0.40f);
        break;
    case 1: // blood
        set4(cfg.accentColor, 0.90f, 0.16f, 0.18f, 1.f);
        set4(cfg.espBoxColor, 0.95f, 0.20f, 0.22f, 1.f);
        setMat(0.95f, 0.25f, 0.28f, 0.85f, 0.10f, 0.12f);
        break;
    case 2: // neon
        set4(cfg.accentColor, 0.15f, 0.95f, 0.45f, 1.f);
        set4(cfg.espBoxColor, 0.20f, 1.00f, 0.55f, 1.f);
        setMat(0.15f, 0.95f, 0.50f, 0.10f, 0.70f, 0.40f);
        break;
    case 3: // ice
        set4(cfg.accentColor, 0.30f, 0.65f, 1.00f, 1.f);
        set4(cfg.espBoxColor, 0.40f, 0.75f, 1.00f, 1.f);
        setMat(0.35f, 0.70f, 1.00f, 0.20f, 0.45f, 0.90f);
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

namespace {
constexpr int kUndoLimit = 64;

// UI-only fields never create undo steps and are preserved when a snapshot is
// restored: tab/sub-tab navigation, profile-editor selections, copy buffers and
// the transient menu visibility flag.
OverlayConfig NormalizeForUndo(OverlayConfig c) {
    c.showMenu = true;
    c.activeTab = 0;
    c.visualSubTab = 0;
    c.miscSubTab = 0;
    c.weaponSelected = 0;
    c.skinsWeaponSelected = 0;
    c.triggerClipboard = OverlayConfig::TriggerWeaponCfg{};
    c.triggerClipboardValid = false;
    return c;
}
} // namespace

void Renderer::ApplyUndoSnapshot(const OverlayConfig& snap) {
    const OverlayConfig ui = cfg;
    cfg = snap;
    cfg.showMenu = ui.showMenu;
    cfg.activeTab = ui.activeTab;
    cfg.visualSubTab = ui.visualSubTab;
    cfg.miscSubTab = ui.miscSubTab;
    cfg.weaponSelected = ui.weaponSelected;
    cfg.skinsWeaponSelected = ui.skinsWeaponSelected;
    cfg.triggerClipboard = ui.triggerClipboard;
    cfg.triggerClipboardValid = ui.triggerClipboardValid;
    // Theme scale/dark are re-applied by DrawMenu on diff; accent colours are
    // read from cfg every frame, so refresh the style mapping immediately.
    ApplyAccent();
}

void Renderer::HandleUndoShortcuts() {
    // Global edge detection (works even when CS2 still owns keyboard focus
    // because the overlay uses WS_EX_NOACTIVATE until the menu is clicked).
    const bool ctrlDown  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool zRaw = (GetAsyncKeyState('Z') & 0x8000) != 0;
    const bool yRaw = (GetAsyncKeyState('Y') & 0x8000) != 0;
    static bool prevZ = false, prevY = false;
    const bool zPressed = zRaw && !prevZ;
    const bool yPressed = yRaw && !prevY;
    prevZ = zRaw;
    prevY = yRaw;

    ImGuiIO& io = ImGui::GetIO();
    if (g_keyCaptureActive || trustedModalOpen_ || trustedPending_ != 0) return;
    if (io.WantTextInput || ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left))
        return;
    if (!ctrlDown) return;

    const bool redo = yPressed || (zPressed && shiftDown);
    if (redo) {
        if (redoStack_.empty()) return;
        const OverlayConfig snap = redoStack_.back();
        redoStack_.pop_back();
        undoStack_.push_back(NormalizeForUndo(cfg));
        if (static_cast<int>(undoStack_.size()) > kUndoLimit) undoStack_.erase(undoStack_.begin());
        ApplyUndoSnapshot(snap);
        undoPrev_ = NormalizeForUndo(cfg);
        undoPrevValid_ = true;
        return;
    }
    if (!zPressed) return;
    if (undoStack_.empty()) {
        PushToast(cfg.lang == 0 ? "\xd0\x9d\xd0\xb5\xd1\x87\xd0\xb5\xd0\xb3\xd0\xbe \xd0\xbe\xd1\x82\xd0\xbc\xd0\xb5\xd0\xbd\xd1\x8f\xd1\x82\xd1\x8c"
                                : "Nothing to undo", 1.2f);
        return;
    }
    const OverlayConfig snap = undoStack_.back();
    undoStack_.pop_back();
    redoStack_.push_back(NormalizeForUndo(cfg));
    if (static_cast<int>(redoStack_.size()) > kUndoLimit) redoStack_.erase(redoStack_.begin());
    ApplyUndoSnapshot(snap);
    undoPrev_ = NormalizeForUndo(cfg);
    undoPrevValid_ = true;
    PushToast(cfg.lang == 0 ? "\xd0\x94\xd0\xb5\xd0\xb9\xd1\x81\xd1\x82\xd0\xb2\xd0\xb8\xd0\xb5 \xd0\xbe\xd1\x82\xd0\xbc\xd0\xb5\xd0\xbd\xd0\xb5\xd0\xbd\xd0\xbe (Ctrl+Z)"
                            : "Undone (Ctrl+Z)", 1.2f);
}

void Renderer::TrackUndoState() {
    OverlayConfig cur = NormalizeForUndo(cfg);
    if (!undoPrevValid_) {
        undoPrev_ = cur;
        undoPrevValid_ = true;
        return;
    }
    if (std::memcmp(&cur, &undoPrev_, sizeof(OverlayConfig)) == 0) return;
    // One gesture = one undo step: while a control is dragged/held or text is
    // being typed, wait until the interaction finishes before committing.
    if (ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
        ImGui::GetIO().WantTextInput || g_keyCaptureActive)
        return;
    undoStack_.push_back(undoPrev_);
    if (static_cast<int>(undoStack_.size()) > kUndoLimit) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
    undoPrev_ = cur;
}

void Renderer::PushToast(const char* msg, float seconds) {
    if (!msg || !msg[0] || !cfg.uiToasts) return;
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

std::string ExeDir() {
    char mod[MAX_PATH];
    if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return ".";
    char* slash = strrchr(mod, '\\');
    if (!slash) slash = strrchr(mod, '/');
    if (slash) *slash = 0;
    return std::string(mod);
}

bool ReadWholeFile(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[4096];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

bool WriteWholeFile(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    const size_t n = fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return n == data.size();
}

} // namespace

void Renderer::ApplyLoadedConfig(const OverlayConfig& c) {
    cfg = c;
    cfg.weaponSelected = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
    cfg.espHealthPlacement = EspHealthLeft; // fixed anchor; position is dragged in preview
    if (cfg.activeTab < 0 || cfg.activeTab > 7) cfg.activeTab = 0;
    if (cfg.visualSubTab < 0 || cfg.visualSubTab > 4) cfg.visualSubTab = 0;
    for (int w = 0; w < Skins::kWeaponCount; ++w)
        cfg.skinSelections[w] = Skins::Shared().SanitizePaintKit(w, cfg.skinSelections[w]);
    if (cfg.skinKnifeType != 0 && !Skins::IsSupportedKnifeType(cfg.skinKnifeType))
        cfg.skinKnifeType = 0;
    if (cfg.skinKnifeTypeT != 0 && !Skins::IsSupportedKnifeType(cfg.skinKnifeTypeT))
        cfg.skinKnifeTypeT = 0;
    {
        const Skins::WeaponInfo* kw = Skins::Shared().WeaponByKey("knife");
        const int kwid = kw ? kw->id : 34;
        cfg.skinKnifePaintT = Skins::Shared().SanitizePaintKit(kwid, cfg.skinKnifePaintT);
        if (!std::isfinite(cfg.skinKnifeWearT) || cfg.skinKnifeWearT < 0.f) cfg.skinKnifeWearT = 0.f;
        cfg.skinKnifeWearT = std::clamp(cfg.skinKnifeWearT, 0.f, 1.f);
        cfg.skinKnifeSeedT = std::clamp(cfg.skinKnifeSeedT, 0, 1000);
    }
    if (cfg.skinPreviewTeam != Skins::kTeamT) cfg.skinPreviewTeam = Skins::kTeamCT;
    if (cfg.skinsWeaponSelected < 0 || cfg.skinsWeaponSelected >= Skins::kWeaponCount)
        cfg.skinsWeaponSelected = 0;
    cfg.skinAgentCT = std::clamp(cfg.skinAgentCT, 0,
                                 std::max(0, Skins::AgentsForTeamCount(Skins::kTeamCT) - 1));
    cfg.skinAgentT = std::clamp(cfg.skinAgentT, 0,
                                std::max(0, Skins::AgentsForTeamCount(Skins::kTeamT) - 1));
    if (cfg.smokeRadius <= 0.f) cfg.smokeRadius = 144.f;
    ClampHudLayout(cfg.hudLayout);
    ApplyTheme(cfg.darkTheme);
    cfgBaselineText_ = SerializeConfigForComparison(cfg);
    cfgDirty_ = false;
    cfgDirtyTimer_ = 0.f;
    if (const ConfigEntry* e = cfgMgr_.Find(cfgSelectedId_))
        std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", e->name.c_str());
}

void Renderer::InitConfigLibrary() {
    cfgMgr_.Init();
    // One-time migration of legacy .cfg files next to the executable.
    if (cfgMgr_.Entries().empty()) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<std::string> legacyFiles;
        if (fs::exists(fs::path(ExeDir()), ec)) {
            for (const auto& de : fs::directory_iterator(fs::path(ExeDir()), ec)) {
                if (ec) break;
                if (!de.is_regular_file(ec)) continue;
                if (de.path().extension() != ".cfg") continue;
                legacyFiles.push_back(de.path().string());
            }
        }
        for (const std::string& path : legacyFiles) {
            std::string text;
            if (!ReadWholeFile(path, text)) continue;
            OverlayConfig tmp;
            std::string perr;
            if (!ParseConfigText(text, tmp, &perr)) continue;
            const fs::path fp(path);
            std::string id;
            if (cfgMgr_.CreateFromText(fp.stem().string(), text, &id, nullptr))
                ConfigManager::ArchiveLegacyFile(path);
        }
    }

    cfgSelectedId_ = cfgMgr_.ActiveId();
    OverlayConfig loaded;
    bool haveActive = !cfgSelectedId_.empty() && cfgMgr_.Apply(cfgSelectedId_, loaded, nullptr);
    if (!haveActive && !cfgMgr_.Entries().empty()) {
        cfgSelectedId_ = cfgMgr_.Entries().front().id;
        haveActive = cfgMgr_.Apply(cfgSelectedId_, loaded, nullptr);
    }
    if (haveActive) {
        ApplyLoadedConfig(loaded);
    } else {
        // First launch: persist the defaults as the active config.
        ApplyTheme(cfg.darkTheme);
        cfgMgr_.SaveActive(cfg, nullptr);
        cfgSelectedId_ = cfgMgr_.ActiveId();
    }
    if (const ConfigEntry* e = cfgMgr_.Find(cfgSelectedId_))
        std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", e->name.c_str());
    cfgBaselineText_ = SerializeConfigForComparison(cfg);
    cfgDirty_ = false;
    cfgDirtyTimer_ = 0.f;
    cfgInitialized_ = true;
    ApplyTheme(cfg.darkTheme);
    Log("config library: %s (%d configs)", cfgMgr_.Root().c_str(),
        static_cast<int>(cfgMgr_.Entries().size()));
}

void Renderer::TickConfigAutosave(float dt) {
    if (!cfgInitialized_) return;
    if (cfgSavedFlash_ > 0.f) cfgSavedFlash_ = (std::max)(0.f, cfgSavedFlash_ - dt);
    const float fdt = UiMotion::ClampDt(dt);
    const std::string now = SerializeConfigForComparison(cfg);
    if (now != cfgBaselineText_) {
        cfgDirty_ = true;
        if (!cfg.cfgAutosave) { cfgDirtyTimer_ = 0.f; return; }
        cfgDirtyTimer_ += fdt;
        if (cfgDirtyTimer_ >= 0.75f) {
            std::string err;
            if (cfgMgr_.SaveActive(cfg, &err)) {
                cfgBaselineText_ = now;
                cfgDirty_ = false;
                cfgDirtyTimer_ = 0.f;
                cfgSavedFlash_ = 1.4f;
                if (cfgSelectedId_.empty()) cfgSelectedId_ = cfgMgr_.ActiveId();
            } else if (!err.empty()) {
                std::snprintf(cfgStatusMsg_, sizeof(cfgStatusMsg_), "%s", err.c_str());
                cfgStatusFlash_ = 2.f;
            }
        }
    } else {
        cfgDirty_ = false;
        cfgDirtyTimer_ = 0.f;
    }
}

bool Renderer::SaveConfig(const char* path) {
    const std::string snapshot = SerializeConfigForComparison(cfg);
    if (path && path[0]) {
        if (!WriteWholeFile(path, SerializeConfig(cfg))) return false;
        cfgBaselineText_ = snapshot;
        return true;
    }
    std::string err;
    if (!cfgMgr_.SaveActive(cfg, &err)) return false;
    cfgBaselineText_ = snapshot;
    cfgDirty_ = false;
    cfgDirtyTimer_ = 0.f;
    cfgSavedFlash_ = 1.4f;
    return true;
}

bool Renderer::LoadConfig(const char* path) {
    if (path && path[0]) {
        std::string text;
        if (!ReadWholeFile(path, text)) return false;
        OverlayConfig nc;
        std::string perr;
        if (!ParseConfigText(text, nc, &perr)) return false;
        ApplyLoadedConfig(nc);
        return true;
    }
    const std::string id = cfgSelectedId_.empty() ? cfgMgr_.ActiveId() : cfgSelectedId_;
    if (id.empty()) return false;
    OverlayConfig nc;
    std::string perr;
    if (!cfgMgr_.Apply(id, nc, &perr)) return false;
    cfgSelectedId_ = id;
    ApplyLoadedConfig(nc);
    return true;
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
    return UiMotion::Approach(cur, target, dt, tau);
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
    const float rowH = std::max(32.f * gs, std::max(h, textH));
    const float gap = 6.f * gs;
    const float colorSz = textH * 0.95f;

    // Reserve the full row in the layout, remember where the next line starts.
    ImGui::Dummy(ImVec2(rowW, rowH));
    const ImVec2 nextCursor = ImGui::GetCursorScreenPos();

    const float chipW = bindCtx ? 92.f * gs : 0.f;
    float rightReserve = sw + gap;
    if (bindCtx) rightReserve += chipW + gap;
    if (color)   rightReserve += colorSz + gap;
    const float labelW = std::max(1.f, rowW - rightReserve);
    const char* shown = label ? label : "";
    const char* labelEnd = ImGui::FindRenderedTextEnd(shown);
    // Auto-fit the label: a long Russian caption shrinks slightly instead of
    // being clipped at the standard GUI size.
    ImFont* rowFont = ImGui::GetFont();
    const float baseFontSize = ImGui::GetFontSize();
    const float fullTextW = ImGui::CalcTextSize(shown, labelEnd).x;
    const float fitScale = (fullTextW > labelW && fullTextW > 0.f)
        ? std::max(0.70f, labelW / fullTextW) : 1.f;
    const float labelFontSize = baseFontSize * fitScale;
    const ImVec2 labelSize = rowFont
        ? rowFont->CalcTextSizeA(labelFontSize, FLT_MAX, 0.f, shown, labelEnd)
        : ImVec2(fullTextW * fitScale, textH * fitScale);
    const float labelTextW = std::min(labelW, labelSize.x);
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
    const float textY = rowOrigin.y + (rowH - labelSize.y) * 0.5f;
    const ImU32 textCol = labelDisabled ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
                                        : ImGui::GetColorU32(ImGuiCol_Text);
    dl->PushClipRect(rowOrigin, ImVec2(rowOrigin.x + labelW + 0.5f, rowOrigin.y + rowH), true);
    if (rowFont)
        dl->AddText(rowFont, labelFontSize, ImVec2(rowOrigin.x, textY), textCol, shown, labelEnd);
    else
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
    const ImVec4 acc(48.f / 255.f, 209.f / 255.f, 88.f / 255.f, 1.f);
    const ImVec4 offV = dark ? ImVec4(0.282f, 0.282f, 0.302f, 1.f)
                             : ImVec4(0.80f, 0.80f, 0.82f, 1.f);
    ImVec4 trackV(offV.x + (acc.x - offV.x) * an.t,
                  offV.y + (acc.y - offV.y) * an.t,
                  offV.z + (acc.z - offV.z) * an.t, dim);
    const float lift = 0.05f * an.hover;
    if (dark)
        trackV = ImVec4(trackV.x + (1.f - trackV.x) * lift,
                        trackV.y + (1.f - trackV.y) * lift,
                        trackV.z + (1.f - trackV.z) * lift, dim);
    else
        trackV = ImVec4(trackV.x * (1.f - lift * 0.6f),
                        trackV.y * (1.f - lift * 0.6f),
                        trackV.z * (1.f - lift * 0.6f), dim);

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
    const ImVec4 knobV = dark ? ImVec4(0.953f, 0.965f, 0.961f, dim)
                              : ImVec4(1.f, 1.f, 1.f, dim);
    dl->AddCircleFilled(ImVec2(kx, ky), kr, ImGui::ColorConvertFloat4ToU32(knobV), 24);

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
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // WIC icon loader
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
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW |
        WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
        kClassName, title ? title : L"Silenzio", WS_POPUP,
        0, 0, width_, height_, nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    // DirectComposition + WS_EX_NOREDIRECTIONBITMAP still needs WS_EX_LAYERED for
    // cross-process click-through (WS_EX_LAYERED | WS_EX_TRANSPARENT). A layered
    // window without attributes is never composed, so initialise LWA_ALPHA=255
    // (DComp keeps doing the real per-pixel alpha compositing).
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);

    // DirectComposition (premultiplied per-pixel alpha) is attempted in InitD3D;
    // if it is unavailable the renderer falls back to the legacy layered colorkey.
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

    char regPath[MAX_PATH], boldPath[MAX_PATH], iconPath[MAX_PATH];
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
    InitConfigLibrary();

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
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    // 1) DirectComposition swapchain with premultiplied per-pixel alpha. This is
    // what lets the menu, glass panels, modals and popups blend smoothly over the
    // game without a black colorkey fringe.
    if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                    levels, 2, D3D11_SDK_VERSION, &device_, &fl, &ctx_))) {
        IDXGIDevice* dxgiDev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory2 = nullptr;
        bool dcompOk = false;
        if (SUCCEEDED(device_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev))) && dxgiDev &&
            SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter &&
            SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2))) && factory2) {
            DXGI_SWAP_CHAIN_DESC1 sd1{};
            IDXGISwapChain1* swapchain1 = nullptr;
            sd1.Width  = static_cast<UINT>(width_);
            sd1.Height = static_cast<UINT>(height_);
            sd1.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            sd1.SampleDesc.Count = 1;
            sd1.SampleDesc.Quality = 0;
            sd1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd1.BufferCount = 2;
            sd1.Scaling = DXGI_SCALING_STRETCH;
            sd1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            sd1.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            bool chainOk = false;
            if (SUCCEEDED(factory2->CreateSwapChainForComposition(device_, &sd1, nullptr, &swapchain1)) &&
                swapchain1) {
                swapchain_ = swapchain1; // IDXGISwapChain1 derives from IDXGISwapChain
                chainOk = true;
            }
            if (chainOk && swapchain_ &&
                SUCCEEDED(DCompositionCreateDevice(dxgiDev, __uuidof(IDCompositionDevice),
                                                   reinterpret_cast<void**>(&dcompDevice_))) && dcompDevice_ &&
                SUCCEEDED(dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_)) && dcompTarget_ &&
                SUCCEEDED(dcompDevice_->CreateVisual(&dcompVisual_)) && dcompVisual_ &&
                SUCCEEDED(dcompVisual_->SetContent(swapchain_)) &&
                SUCCEEDED(dcompTarget_->SetRoot(dcompVisual_)) &&
                SUCCEEDED(dcompDevice_->Commit())) {
                dcompActive_ = true;
                dcompOk = true;
            }
        }
        if (dxgiDev) dxgiDev->Release();
        if (adapter) adapter->Release();
        if (factory2) factory2->Release();
        if (dcompOk) {
            Log("renderer: DirectComposition per-pixel alpha enabled");
            return CreateRenderTarget();
        }
        if (dcompVisual_) { dcompVisual_->Release(); dcompVisual_ = nullptr; }
        if (dcompTarget_) { dcompTarget_->Release(); dcompTarget_ = nullptr; }
        if (dcompDevice_) { dcompDevice_->Release(); dcompDevice_ = nullptr; }
        if (swapchain_) { swapchain_->Release(); swapchain_ = nullptr; }
        if (ctx_) { ctx_->Release(); ctx_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
    }

    // 2) Legacy fallback: RGBA8 + layered window + black colorkey.
    dcompActive_ = false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED;
    ex &= ~static_cast<LONG_PTR>(WS_EX_NOREDIRECTIONBITMAP);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SetLayeredWindowAttributes(hwnd_, RGB(0, 0, 0), 0, LWA_COLORKEY);
    Log("renderer: DirectComposition unavailable — classic colorkey window");

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width  = (UINT)width_;
    sd.BufferDesc.Height = (UINT)height_;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags        = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage  = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed     = TRUE;
    sd.SwapEffect   = DXGI_SWAP_EFFECT_DISCARD;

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
    if (dcompVisual_) { dcompVisual_->Release(); dcompVisual_ = nullptr; }
    if (dcompTarget_) { dcompTarget_->Release(); dcompTarget_ = nullptr; }
    if (dcompDevice_) { dcompDevice_->Release(); dcompDevice_ = nullptr; }
    dcompActive_ = false;
    if (swapchain_) { swapchain_->Release(); swapchain_ = nullptr; }
    if (ctx_)       { ctx_->Release();       ctx_       = nullptr; }
    if (device_)    { device_->Release();    device_    = nullptr; }
}

void Renderer::SetHeldWeapon(int defIndex, int profileId) {
    if (profileId < 0 || !WeaponProfiles::IsSelectableProfile(profileId))
        profileId = -1;
    if (heldWeaponDef_ == defIndex && heldWeaponProfile_ == profileId) return;
    heldWeaponDef_ = defIndex;
    heldWeaponProfile_ = profileId;
    // Follow the weapon in hand when it changes; the player can still browse
    // and edit another profile until the held weapon changes again.
    if (profileId >= 0 && profileId != lastAutoWeaponProfile_)
        cfg.weaponSelected = profileId;
    lastAutoWeaponProfile_ = profileId;
}

void Renderer::SetOverlayActive(bool active) {
    if (!active) {
        if (hwnd_) {
            // Always restore click-through / non-activating styles: hiding the
            // window while the menu was open must not leave an interactive
            // hidden window that blocks CS2 once it is shown again.
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            ex |= WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            if (!overlayHidden_) {
                if (GetForegroundWindow() == hwnd_) FocusGameWindow();
                ClipCursor(nullptr);
                ShowWindow(hwnd_, SW_HIDE);
                overlayHidden_ = true;
            }
        }
        cfg.showMenu = false;
        menuWasOpen_ = false;
        menuAnim_ = 0.f;
        CancelBindCapture();
    } else if (overlayHidden_) {
        if (hwnd_) {
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            ex |= WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            ShowWindow(hwnd_, SW_SHOWNA);
        }
        overlayHidden_ = false;
    }
}

void Renderer::Destroy() {
    UiIcons::Shutdown();
    liquidGlass_.Shutdown();
    liquidGlassActive_ = false;
    liquidGlassInitTried_ = false;
    if (cfgInitialized_) {
        if (cfg.cfgAutosave && SerializeConfigForComparison(cfg) != cfgBaselineText_) SaveConfig();
        cfgInitialized_ = false;
    }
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
    MSG msg;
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

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    const float sz = ImGui::GetFontSize();
    const float k  = sz / 26.f; // title font is 26px at 100% GUI scale
    const ImU32 logoCol = ImGui::ColorConvertFloat4ToU32(red);
    // Keep the whole mark inside the line's clip rect: centre it on the text
    // x-height and scale so the dot and stroke never reach the top edge.
    const float ls = std::min(sz * 0.5f, 11.f * k);          // mark half-height
    const float gs = ls / 8.6f;                              // geometry scale
    const ImVec2 lc(pos.x + 12.f * k, pos.y + sz * 0.55f);
    // Silenzio mark: rounded "S" sweep with a floating dot at the top right.
    auto P = [&](float x, float y) { return ImVec2(lc.x + x * gs, lc.y + y * gs); };
    dl->PathLineTo(P(5.0f, -6.2f));
    dl->PathBezierCubicCurveTo(P(1.4f, -8.0f), P(-4.6f, -7.0f), P(-4.4f, -2.8f));
    dl->PathBezierCubicCurveTo(P(-4.2f, 0.6f), P(4.4f, -0.4f), P(4.2f, 3.4f));
    dl->PathBezierCubicCurveTo(P(4.0f, 7.0f), P(-1.6f, 8.0f), P(-5.0f, 6.0f));
    dl->PathStroke(logoCol, 0, std::max(1.4f, 2.4f * gs));
    dl->AddCircleFilled(P(6.6f, -7.4f), std::max(1.4f, 2.1f * gs), logoCol, 20);
    pos.x += 30.f * k;

    const char* name = "Silenzio";
    dl->AddText(pos, ImGui::GetColorU32(ImGuiCol_Text), name);
    ImGui::Dummy(ImVec2(ImGui::CalcTextSize(name).x + 32.f * k, sz));
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Header tabs
// -----------------------------------------------------------------------
void Renderer::DrawHeaderTabs(bool ru, float fillW) {
    struct TabDef { int page; const char* icon; const char* nameRU; const char* nameEN; };
    static const TabDef tabs[] = {
        { 0, ICON_FA_CROSSHAIR,  "Аимбот",    "Aimbot"   },
        { 1, ICON_FA_EYE,        "Визуал",    "Visual"   },
        { 3, ICON_FA_BOLT,       "Разное",    "Misc"     },
        { 4, ICON_FA_FOLDER,     "Конфиги",   "Configs"  },
        { 5, ICON_FA_PAINTBRUSH, "Скины",     "Skins"    },
        { 6, ICON_FA_GEAR,       "Настройки", "Settings" },
        { 7, ICON_FA_ROCKET,     "Полигон",   "Range"    },
    };
    const char* aimLabels[] = { ru ? "Аимбот" : "Aimbot", ru ? "Триггербот" : "Triggerbot",
                                ru ? "Контроль отдачи" : "Recoil control" };
    const char* visualLabels[] = { ru ? "Противники" : "Enemies", ru ? "Чамсы" : "Chams",
                                   ru ? "Предметы" : "Items", ru ? "Мир" : "World", "HUD" };
    const char* miscLabels[kMiscGroupCount];
    for (int i = 0; i < kMiscGroupCount; ++i) {
        const auto group = static_cast<MiscGroup>(i);
        miscLabels[i] = ru ? MiscGroupNameRU(group) : MiscGroupNameEN(group);
    }
    const char* const* subLabels[] = { aimLabels, visualLabels, miscLabels };
    const int subCounts[] = { IM_ARRAYSIZE(aimLabels), IM_ARRAYSIZE(visualLabels), kMiscGroupCount };
    const int parent = cfg.activeTab == 2 ? 0 : cfg.activeTab;
    if (collapsedSidebarGroup_ != parent) collapsedSidebarGroup_ = -1;
    const int selectedSub[] = { cfg.activeTab == 2 ? 2 : aimSubTab_, cfg.visualSubTab, cfg.miscSubTab };
    const float gs = cfg.guiScale;
    const float height = 36.f * gs;
    const float indent = 22.f * gs;
    const float dt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    float offsets[IM_ARRAYSIZE(tabs)]{};
    int selectedRow = 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(fontBody_);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 4.f * gs));
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    for (int i = 0; i < IM_ARRAYSIZE(tabs); ++i) {
        const TabDef& tab = tabs[i];
        const bool active = tab.page == parent;
        if (active) selectedRow = i;
        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        offsets[i] = p.y - origin.y;
        if (ImGui::InvisibleButton("##nav", ImVec2(fillW, height), ImGuiButtonFlags_EnableNav)) {
            if (active && i < IM_ARRAYSIZE(subCounts)) {
                collapsedSidebarGroup_ = collapsedSidebarGroup_ == parent ? -1 : parent;
            } else {
                collapsedSidebarGroup_ = -1;
                cfg.activeTab = tab.page;
                if (tab.page == 0) aimSubTab_ = 0;
            }
        }
        if (ImGui::IsItemHovered() && !active)
            dl->AddRectFilled(p, ImGui::GetItemRectMax(),
                              ImGui::GetColorU32(ImGuiCol_FrameBgHovered), 10.f * gs);
        const ImU32 textCol = ImGui::GetColorU32(active ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        const float textY = p.y + (height - ImGui::GetTextLineHeight()) * .5f;
        dl->AddText(ImVec2(p.x + 10.f * gs, textY), active ? ImGui::GetColorU32(ImGuiCol_CheckMark) : textCol, tab.icon);
        dl->AddText(ImVec2(p.x + 34.f * gs, textY), textCol, ru ? tab.nameRU : tab.nameEN);

        if (i < IM_ARRAYSIZE(subCounts)) {
            float& expand = sidebarExpansion_[i];
            const float target = active && collapsedSidebarGroup_ != parent ? 1.f : 0.f;
            expand = sidebarSelection_ < 0.f ? target : UiMotion::Approach(expand, target, dt, 0.18f);
            const float cx = p.x + fillW - 12.f * gs;
            const float cy = p.y + height * 0.5f;
            const float angle = expand * IM_PI * 0.5f;
            const auto point = [&](float x, float y) {
                return ImVec2(cx + gs * (x * std::cos(angle) - y * std::sin(angle)),
                              cy + gs * (x * std::sin(angle) + y * std::cos(angle)));
            };
            dl->AddLine(point(-2.f, -4.f), point(2.f, 0.f), textCol, 1.4f * gs);
            dl->AddLine(point(2.f, 0.f), point(-2.f, 4.f), textCol, 1.4f * gs);
            const float subHeight = 28.f * gs * expand;
            if (subHeight >= 1.f) {
                ImGui::Indent(indent);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f * gs * expand));
                for (int sub = 0; sub < subCounts[i]; ++sub) {
                    ImGui::PushID(sub);
                    const bool enabled = active && expand > 0.8f;
                    ImGui::BeginDisabled(!enabled);
                    const bool clicked = ImGui::InvisibleButton("##sub", ImVec2(fillW - indent, subHeight), ImGuiButtonFlags_EnableNav);
                    ImGui::EndDisabled();
                    if (clicked) {
                        cfg.activeTab = tab.page;
                        if (i == 0) {
                            if (sub == 2) cfg.activeTab = 2;
                            else aimSubTab_ = sub;
                        } else if (i == 1) cfg.visualSubTab = sub;
                        else cfg.miscSubTab = sub;
                    }
                    const ImVec2 a = ImGui::GetItemRectMin();
                    const ImVec2 b = ImGui::GetItemRectMax();
                    const bool selected = active && selectedSub[i] == sub;
                    if (selected || (enabled && ImGui::IsItemHovered()))
                        dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_FrameBgHovered, expand), 7.f * gs);
                    dl->PushClipRect(a, b, true);
                    dl->AddText(ImVec2(a.x + 8.f * gs, a.y + (subHeight - ImGui::GetTextLineHeight()) * 0.5f),
                                ImGui::GetColorU32(selected ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled, expand), subLabels[i][sub]);
                    dl->PopClipRect();
                    ImGui::PopID();
                }
                ImGui::PopStyleVar();
                ImGui::Unindent(indent);
            }
        }
        ImGui::PopID();
    }
    const float target = static_cast<float>(selectedRow);
    sidebarSelection_ = sidebarSelection_ < 0.f ? target : UiMotion::Approach(sidebarSelection_, target, dt, 0.24f);
    const int lower = static_cast<int>(sidebarSelection_);
    const int upper = std::min(lower + 1, IM_ARRAYSIZE(tabs) - 1);
    const float y = origin.y + ImLerp(offsets[lower], offsets[upper], sidebarSelection_ - lower);
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(origin.x + fillW, y + height),
                      ImGui::GetColorU32(ImGuiCol_FrameBgActive), 10.f * gs);
    dl->ChannelsMerge();
    ImGui::PopStyleVar();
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

    const ImVec4 valueV(an.active > 0.4f ? acc.x : (dark ? 0.929f : 0.086f),
                        an.active > 0.4f ? acc.y : (dark ? 0.949f : 0.125f),
                        an.active > 0.4f ? acc.z : (dark ? 0.945f : 0.122f), dim);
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
    const float thick = 4.f * gs;
    const float knobX = std::clamp(usableMinX + usableSz * an.t, x0, x1);

    const float kr = (5.f + 0.6f * an.hover + 0.4f * an.active) * gs;
    const ImU32 bgCol = dark ? IM_COL32(72, 72, 77, static_cast<int>(255.f * dim))
                             : IM_COL32(205, 205, 211, static_cast<int>(255.f * dim));
    dl->AddRectFilled(ImVec2(x0, cy - thick * 0.5f), ImVec2(x1, cy + thick * 0.5f), bgCol, thick * 0.5f);
    if (knobX > x0 + 0.5f) {
        dl->AddRectFilled(ImVec2(x0, cy - thick * 0.5f), ImVec2(knobX, cy + thick * 0.5f),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, dim)), thick * 0.5f);
    }
    dl->AddCircleFilled(ImVec2(knobX, cy), kr,
                        ImGui::ColorConvertFloat4ToU32(ImVec4(0.96f, 0.96f, 0.97f, dim)), 24);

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
// -----------------------------------------------------------------------
// Shared GUI animation helpers + HUD card helpers
// -----------------------------------------------------------------------
namespace {

const float kTrustedAmber[3] = { 0.98f, 0.72f, 0.25f };

void TrustedBadge() {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(kTrustedAmber[0], kTrustedAmber[1], kTrustedAmber[2], 1.f));
    ImGui::TextUnformatted("Trusted");
    ImGui::PopStyleColor();
}

void TrustedNotice(const OverlayConfig& c, bool ru) {
    (void)c;
    (void)ru;
}

float g_cardPad = 8.f;

// Rounded card background drawn behind a group of controls (channels split/merge).
void BeginCard(float pad = 8.f) {
    g_cardPad = pad;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::BeginGroup();
    const float avail = (std::max)(40.f, ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(avail, pad));
    ImGui::Indent(pad);
}

void EndCard() {
    ImGui::Unindent(g_cardPad);
    ImGui::Dummy(ImVec2(0.f, g_cardPad));
    ImGui::EndGroup();
    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSetCurrent(0);
    const ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_ChildBg);
    const bool dark = (bg.x + bg.y + bg.z) < 1.2f;
    const ImU32 fill = g_glassFrame
        ? (dark ? IM_COL32(255, 255, 255, 14) : IM_COL32(255, 255, 255, 120))
        : ImGui::GetColorU32(ImGuiCol_ChildBg);
    const ImU32 border = g_glassFrame
        ? (dark ? IM_COL32(255, 255, 255, 38) : IM_COL32(255, 255, 255, 160))
        : ImGui::GetColorU32(ImGuiCol_Border);
    const float rounding = ImGui::GetStyle().ChildRounding;
    dl->AddRectFilled(mn, mx, fill, rounding);
    dl->AddRect(mn, mx, border, rounding, 1.f, 0);
    dl->ChannelsMerge();
    ImGui::Dummy(ImVec2(0.f, 4.f));
}

inline ImVec2 HudTextSize(ImFont* f, float fs, const char* s) {
    if (!f || !s || !s[0]) return ImVec2(0.f, fs);
    return f->CalcTextSizeA(fs, 1.0e9f, 0.f, s);
}

} // namespace

// -----------------------------------------------------------------------
// Header toolbar (theme / language / settings / exit)
// -----------------------------------------------------------------------
void Renderer::DrawToolbar(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    ImGui::PushFont(fontBold_);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 5));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(4, 0));

    const float btnW = ImGui::GetFrameHeight() + 8.f;

    const bool dirty = cfgInitialized_ && SerializeConfigForComparison(cfg) != cfgBaselineText_;
    if (dirty) {
        const ImVec4 a = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(a.x, a.y, a.z, 0.26f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(a.x, a.y, a.z, 0.40f));
        ImGui::PushStyleColor(ImGuiCol_Text, a);
    }
    ImGui::BeginDisabled(!cfgInitialized_);
    const bool save = ImGui::Button(ICON_FA_FLOPPY "##save_active", ImVec2(btnW, 0));
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", dirty
        ? T("Сохранить конфиг · есть изменения", "Save config · unsaved changes")
        : T("Сохранить конфиг", "Save config"));
    if (dirty) ImGui::PopStyleColor(3);
    if (save) PushToast(SaveConfig() ? T("Конфиг сохранён", "Config saved")
                                     : T("Не удалось сохранить конфиг", "Couldn't save config"));
    ImGui::SameLine();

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

    if (ImGui::Button(ICON_FA_GEAR, ImVec2(btnW, 0)))
        cfg.activeTab = 6;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Настройки", "Settings"));
    ImGui::SameLine();

    ImGui::PushStyleColor(ImGuiCol_Text, cfg.darkTheme
        ? ImVec4(0.898f, 0.282f, 0.302f, 1.f)
        : ImVec4(0.780f, 0.212f, 0.231f, 1.f));
    if (ImGui::Button(ICON_FA_POWER, ImVec2(btnW, 0))) {
        StartQuitShatter();
    }
    {
        const ImVec2 rmin = ImGui::GetItemRectMin();
        const ImVec2 rmax = ImGui::GetItemRectMax();
        powerBtnX_ = (rmin.x + rmax.x) * 0.5f;
        powerBtnY_ = (rmin.y + rmax.y) * 0.5f;
        powerBtnValid_ = true;
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Выключить клиент", "Quit client"));

    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Top search field and floating results
// -----------------------------------------------------------------------
namespace {
constexpr char kSearchDropdownName[] = "##search_dropdown";
constexpr ImGuiPopupFlags kAnySearchBlockingPopup = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
} // namespace

void Renderer::DrawSearchField(bool ru, float width) {
    const float gs = cfg.guiScale;
    const float dt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    const bool dark = cfg.darkTheme;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool blocked = !cfg.showMenu || ImGui::IsPopupOpen(nullptr, kAnySearchBlockingPopup);
    const bool focusShortcut = !blocked && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F,
        ImGuiInputFlags_RouteGlobal);
    constexpr char label[] = "##top_search";
    const ImGuiID searchId = ImGui::GetID(label);
    const bool wasActive = ImGui::GetActiveID() == searchId;

    ImGui::PushFont(fontBody_);
    const float iconSize = 14.f * gs;
    const ImVec2 icon = HudTextSize(ImGui::GetFont(), iconSize, ICON_FA_SEARCH);
    const float iconInset = 10.f * gs;
    const float textInset = iconInset + icon.x + 8.f * gs;
    const float rounding = 9.f * gs;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(textInset, 5.f));
    const float h = ImGui::GetFrameHeight();
    const ImVec2 end(pos.x + width, pos.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, end, ImGui::GetColorU32(dark
        ? IM_COL32(45, 45, 49, 255) : IM_COL32(233, 233, 238, 255)), rounding);

    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, dark
        ? IM_COL32(164, 164, 174, 255) : IM_COL32(102, 102, 113, 255));
    if (focusShortcut) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(width);
    // Keep the entire field clickable; clip scrolled text before it reaches the icon.
    dl->PushClipRect(ImVec2(pos.x + textInset, pos.y), end, true);
    const bool edited = ImGui::InputTextWithHint(label,
        ru ? "Поиск" : "Search",
        searchBuf_, sizeof(searchBuf_));
    dl->PopClipRect();
    const bool active = ImGui::IsItemActive();
    const bool focused = active || (ImGui::IsItemFocused() && GImGui->NavCursorVisible);
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);

    searchFieldX_ = pos.x;
    searchFieldY_ = pos.y;
    searchFieldBottom_ = end.y;
    searchFieldWidth_ = width;
    searchScrollToSelection_ = false;
    if (!blocked && (active || focusShortcut)) searchActive_ = true;
    if (edited) {
        searchResults_ = Search::Query(searchBuf_, 10);
        searchSel_ = 0;
        searchScrollToSelection_ = true;
        searchJumpPending_ = false;
        searchPulseTimer_ = 0.f;
        searchPulseId_.clear();
    }
    if (!blocked && (active || wasActive || (searchActive_ && !ImGui::IsAnyItemActive())) &&
        ImGui::IsKeyPressed(ImGuiKey_Escape, ImGuiInputFlags_None, searchId)) {
        searchBuf_[0] = '\0';
        searchResults_.clear();
        searchSel_ = 0;
        searchActive_ = false;
        if (active) ImGui::ClearActiveID();
    } else if (!blocked && (active || wasActive)) {
        const int count = static_cast<int>(searchResults_.size());
        if (count > 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter, ImGuiInputFlags_None, searchId) ||
                          ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, ImGuiInputFlags_None, searchId))) {
            SelectSearchResult(searchSel_, ru);
        } else if (active && count > 0) {
            GImGui->ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
            ImGui::SetKeyOwner(ImGuiKey_DownArrow, searchId);
            ImGui::SetKeyOwner(ImGuiKey_UpArrow, searchId);
            const int step = static_cast<int>(ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, searchId)) -
                             static_cast<int>(ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, searchId));
            if (step != 0) {
                searchSel_ = (searchSel_ + count + step) % count;
                searchScrollToSelection_ = true;
            }
        }
    }
    // ImGui resolves the hovered window with the current pointer before DrawMenu.
    const ImGuiWindow* dropdown = GImGui->HoveredWindow;
    const bool overDropdown = dropdown && std::strcmp(dropdown->Name, kSearchDropdownName) == 0;
    if (blocked || (!focusShortcut && !active && !overDropdown &&
        (!focused || (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered)))) {
        searchActive_ = false;
    }

    searchFocusAnim_ = UiMotion::Approach(searchFocusAnim_, !blocked && focused ? 1.f : 0.f, dt, 0.12f);
    searchOpenAnim_ = searchActive_ && searchBuf_[0] != '\0'
        ? UiMotion::Approach(searchOpenAnim_, 1.f, dt, 0.14f) : 0.f;
    const ImU32 iconColor = ImGui::GetColorU32(dark
        ? IM_COL32(170, 170, 180, 255) : IM_COL32(102, 102, 113, 255));
    dl->AddText(ImGui::GetFont(), iconSize,
        ImVec2(pos.x + iconInset, pos.y + (h - icon.y) * 0.5f), iconColor, ICON_FA_SEARCH);
    ImGui::PopFont();

    dl->AddRect(pos, end, ImGui::GetColorU32(dark
        ? IM_COL32(255, 255, 255, hovered ? 37 : 20)
        : IM_COL32(0, 0, 0, hovered ? 36 : 20)), rounding);
    if (searchFocusAnim_ > 0.01f) {
        const ImVec4 ring(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2],
                         searchFocusAnim_ * 0.85f);
        dl->AddRect(pos, end, ImGui::GetColorU32(ring), rounding, 1.5f * gs);
    }
}

void Renderer::SelectSearchResult(int resultIndex, bool ru) {
    (void)ru;
    if (resultIndex < 0 || resultIndex >= static_cast<int>(searchResults_.size())) return;
    const Search::Entry& e = Search::kEntries[searchResults_[resultIndex].entry];
    cfg.activeTab = e.tab;
    collapsedSidebarGroup_ = -1;
    if (e.tab == 1 && e.subTab >= 0) cfg.visualSubTab = e.subTab;
    if (e.tab == 3) cfg.miscSubTab = SanitizeMiscSubTab(e.subTab);
    if (e.tab == 0) aimSubTab_ = (std::strncmp(e.id, "trig_", 5) == 0) ? 1 : 0;
    searchPulseId_ = e.id;
    searchPulseTimer_ = UiMotion::kPulseSec;
    searchJumpPending_ = true;
    searchPulseRects_.clear();
    searchActive_ = false;
    searchBuf_[0] = '\0';
    searchResults_.clear();
    searchSel_ = 0;
    ImGui::ClearActiveID();
}

void Renderer::DrawSearchDropdown(bool ru) {
    if (!searchActive_ || searchBuf_[0] == '\0' ||
        ImGui::IsPopupOpen(nullptr, kAnySearchBlockingPopup)) return;
    const float gs = cfg.guiScale;
    const bool dark = cfg.darkTheme;
    const int n = static_cast<int>(searchResults_.size());
    const float rowH = std::round(44.f * gs);
    const float pad = std::round(8.f * gs);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 boundsMin(viewport->WorkPos.x + pad, viewport->WorkPos.y + pad);
    const ImVec2 boundsMax(viewport->WorkPos.x + viewport->WorkSize.x - pad,
                           viewport->WorkPos.y + viewport->WorkSize.y - pad);
    const float desiredH = (std::max)(1, n) * rowH + pad * 2.f;
    const float belowY = (std::max)(searchFieldBottom_ + pad, boundsMin.y);
    const float aboveY = (std::min)(searchFieldY_ - pad, boundsMax.y);
    const float spaceBelow = boundsMax.y - belowY;
    const float spaceAbove = aboveY - boundsMin.y;
    const bool placeAbove = spaceBelow < desiredH && spaceAbove > spaceBelow;
    const float h = (std::min)(desiredH, placeAbove ? spaceAbove : spaceBelow);
    const float w = (std::min)((std::max)(searchFieldWidth_, 340.f * gs), boundsMax.x - boundsMin.x);
    if (h < rowH + pad * 2.f || w <= pad * 2.f) return;
    const float progress = UiMotion::EaseOutCubic(searchOpenAnim_);
    const float slide = 4.f * gs * (1.f - progress);
    const ImVec2 pos(std::clamp(searchFieldX_, boundsMin.x, boundsMax.x - w),
                     placeAbove ? aboveY - h + slide : belowY - slide);

    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::SetNextWindowContentSize(ImVec2(0.f, (std::max)(1, n) * rowH));
    if (searchScrollToSelection_) {
        const float visibleH = h - pad * 2.f;
        const float rowCenter = (searchSel_ + 0.5f) * rowH;
        ImGui::SetNextWindowScroll(ImVec2(-1.f, (std::max)(0.f, rowCenter - visibleH * 0.5f)));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.f * gs);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * progress);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, dark
        ? IM_COL32(37, 37, 42, 255) : IM_COL32(252, 252, 254, 255));
    ImGui::PushStyleColor(ImGuiCol_Border, dark
        ? IM_COL32(255, 255, 255, 30) : IM_COL32(0, 0, 0, 26));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoCollapse | (h < desiredH ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar) |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin(kSearchDropdownName, nullptr, flags)) {
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 titleColor = ImGui::GetColorU32(dark
            ? IM_COL32(242, 242, 247, 255) : IM_COL32(29, 29, 33, 255));
        const ImU32 metaColor = ImGui::GetColorU32(dark
            ? IM_COL32(172, 172, 183, 255) : IM_COL32(93, 93, 105, 255));
        if (n == 0) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddText(fontBody_, 14.f * gs, ImVec2(p.x + pad, p.y + (rowH - 14.f * gs) * 0.5f),
                        metaColor, ru ? "Ничего не найдено" : "No matches");
        } else {
            const float rowW = ImGui::GetContentRegionAvail().x;
            for (int i = 0; i < n; ++i) {
                const Search::Entry& e = Search::kEntries[searchResults_[i].entry];
                ImGui::PushID(i);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::InvisibleButton("##sr", ImVec2(rowW, rowH));
                const bool sel = (i == searchSel_);
                const ImVec2 q(p.x + rowW, p.y + rowH);
                if (sel) {
                    const ImVec4 selection(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2],
                                           dark ? 0.28f : 0.20f);
                    dl->AddRectFilled(p, q, ImGui::GetColorU32(selection), 6.f * gs);
                } else if (ImGui::IsItemHovered()) {
                    dl->AddRectFilled(p, q, ImGui::GetColorU32(dark
                        ? IM_COL32(255, 255, 255, 15) : IM_COL32(0, 0, 0, 13)), 6.f * gs);
                }
                const ImVec2 titlePos(p.x + pad, p.y + 6.f * gs);
                const ImVec2 pathPos(titlePos.x, p.y + 24.f * gs);
                const char* path = ru ? e.pathRU : e.pathEN;
                const char* snip = ru ? e.snippetRU : e.snippetEN;
                dl->PushClipRect(p, ImVec2(q.x - pad, q.y), true);
                dl->AddText(fontBody_, 15.f * gs, titlePos, titleColor, ru ? e.titleRU : e.titleEN);
                dl->AddText(fontBody_, 12.f * gs, pathPos, metaColor, path);
                const float pathW = HudTextSize(fontBody_, 12.f * gs, path).x;
                dl->AddText(fontBody_, 12.f * gs,
                            ImVec2(pathPos.x + pathW + pad, pathPos.y), metaColor, snip);
                dl->PopClipRect();
                ImGui::PopID();
                if (clicked) {
                    SelectSearchResult(i, ru);
                    break;
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(5);
}

void Renderer::SearchAnchor(const char* id) {
    if (!id || !id[0]) return;
    if (searchPulseId_.empty() || searchPulseId_ != id) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = (std::max)(60.f, ImGui::GetContentRegionAvail().x);
    const float h = ImGui::GetFrameHeight() * 1.85f;
    searchPulseRects_.push_back(PulseRect{ p.x, p.y - 2.f, p.x + w, p.y + h });
    if (searchJumpPending_ && searchPulseTimer_ > 0.f) {
        ImGuiWindow* target = ImGui::GetCurrentWindow();
        while (target && target->ParentWindow && target->ParentWindow->ParentWindow)
            target = target->ParentWindow;
        if (target) {
            const float localY = p.y - target->Pos.y;
            ImGui::SetScrollFromPosY(target, localY - 10.f, 0.25f);
        }
        searchJumpPending_ = false;
    }
}

// -----------------------------------------------------------------------
// Trusted Mode confirmation modal
// -----------------------------------------------------------------------
void Renderer::DrawTrustedModal(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    if (trustedPending_ == 0) {
        trustedModalOpen_ = false;
        modalAnim_ = 0.f;
        return;
    }
    if (!trustedModalOpen_ && !ImGui::IsPopupOpen("##trusted_modal")) modalAnim_ = 0.f;
    const float adt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    modalAnim_ = UiMotion::Approach(modalAnim_, 1.f, adt, 0.16f);
    const float modalEase = UiMotion::EaseOutCubic(std::clamp(modalAnim_, 0.f, 1.f));
    if (!ImGui::IsPopupOpen("##trusted_modal")) {
        if (trustedModalOpen_) {
            // Popup was dismissed by Esc/outside click: treat as cancel.
            trustedModalOpen_ = false;
            trustedPending_ = 0;
            return;
        }
        ImGui::OpenPopup("##trusted_modal");
        trustedModalOpen_ = true;
    }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f + (1.f - modalEase) * 16.f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(500.f * cfg.guiScale, 0.f), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.f * cfg.guiScale, 16.f * cfg.guiScale));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.25f + 0.75f * modalEase);
    if (ImGui::BeginPopupModal("##trusted_modal", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoMove)) {
        if (trustedPending_ == 1) {
            ImGui::PushFont(fontBold_);
            ImGui::TextUnformatted(T("Включить Trusted Mode?", "Enable Trusted Mode?"));
            ImGui::PopFont();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::BulletText("%s", T("ESP: принудительно включено «Только видимые»",
                                      "ESP: \"Only visible\" forced on"));
            const float effSmooth = TrustedMode::EffectiveAimSmooth(cfg.aimbotSmooth, true);
            ImGui::BulletText("%s: Smooth %.2f -> %.2f (x%.2f)",
                              T("Аимбот", "Aimbot"), cfg.aimbotSmooth, effSmooth,
                              TrustedMode::kAimSmoothMultiplier);
            ImGui::BulletText("%s: +%.0f ms / +%.0f ms",
                              T("Триггербот (задержки)", "Triggerbot (delays)"),
                              TrustedMode::kTriggerDelayBeforeExtraMs,
                              TrustedMode::kTriggerDelayAfterExtraMs);
            const auto td = TrustedMode::EffectiveTriggerDelays(0.f, 0.f, true);
            ImGui::TextDisabled("%s: %.0f -> %.0f ms, %.0f -> %.0f ms",
                                T("Пример", "Example"), 0.f, td.beforeMs, 0.f, td.afterMs);
            ImGui::Spacing();
            ImGui::Spacing();
            ImGui::Separator();
            const float bw = (ImGui::GetContentRegionAvail().x - 8.f) * 0.5f;
            if (ImGui::Button(T("Отмена", "Cancel"), ImVec2(bw, 32.f * cfg.guiScale))) {
                trustedPending_ = 0;
                trustedModalOpen_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.f, 8.f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
            if (ImGui::Button(T("Включить", "Enable"), ImVec2(bw, 32.f * cfg.guiScale))) {
                cfg.trustedMode = true;
                trustedPending_ = 0;
                trustedModalOpen_ = false;
                PushToast(T("Trusted Mode включён", "Trusted Mode enabled"), 1.8f);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor(2);
        } else if (trustedPending_ == 2) {
            ImGui::PushFont(fontBold_);
            ImGui::TextUnformatted(T("Выключить Trusted Mode?", "Disable Trusted Mode?"));
            ImGui::PopFont();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::BulletText("%s", T("ESP: «Только видимые» снова по вашему выбору",
                                      "ESP: \"Only visible\" follows your own setting again"));
            ImGui::BulletText("%s", T("Аимбот: плавность без множителя x1.75",
                                      "Aimbot: smooth without the x1.75 multiplier"));
            ImGui::BulletText("%s", T("Триггербот: задержки без +150 / +200 ms",
                                      "Triggerbot: delays without +150 / +200 ms"));
            ImGui::Spacing();
            ImGui::Separator();
            const float bw = (ImGui::GetContentRegionAvail().x - 8.f) * 0.5f;
            if (ImGui::Button(T("Отмена", "Cancel"), ImVec2(bw, 32.f * cfg.guiScale))) {
                trustedPending_ = 0;
                trustedModalOpen_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.f, 8.f);
            if (ImGui::Button(T("Выключить", "Disable"), ImVec2(bw, 32.f * cfg.guiScale))) {
                cfg.trustedMode = false;
                trustedPending_ = 0;
                trustedModalOpen_ = false;
                PushToast(T("Trusted Mode выключен", "Trusted Mode disabled"), 1.8f);
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(3);
}

// -----------------------------------------------------------------------
// Animated toasts (top-right, always, menu or not)
// -----------------------------------------------------------------------
void Renderer::DrawToasts() {
    const float dt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    if (!cfg.uiToasts) {
        for (auto& toast : toasts_) toast.active = false;
        return;
    }
    const bool editing = cfg.showMenu && cfg.activeTab == 1 && cfg.visualSubTab == 4;
    const auto T = [this](const char* ru, const char* en) { return cfg.lang == 0 ? ru : en; };
    const float width = std::min(300.f * cfg.guiScale, static_cast<float>(width_));
    if (width <= 0.f || height_ <= 0) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float pad = 12.f * cfg.guiScale;
    const float gap = 6.f * cfg.guiScale;
    const auto cardHeight = [&](const char* text) { return ImGui::CalcTextSize(text, nullptr, false, width - 2.f * pad).y + 2.f * pad; };

    ImGui::PushFont(fontBody_);
    float totalH = 0.f;
    for (auto& toast : toasts_) {
        if (!toast.active) continue;
        toast.life -= dt;
        toast.active = toast.life > 0.f;
        if (toast.active) totalH += cardHeight(toast.text) + gap;
    }
    const char* sample = T("Уведомления", "Notifications");
    const bool preview = editing && totalH == 0.f;
    if (preview) totalH = cardHeight(sample) + gap;
    if (totalH == 0.f) { ImGui::PopFont(); return; }
    totalH -= gap;
    auto& anchor = cfg.hudLayout[HudElemNotifications];
    float x, y;
    HudPixelPos(anchor, width, totalH, width_, height_, x, y);
    const auto& mouse = ImGui::GetIO().MousePos;
    const bool overMenu = mouse.x >= menuRectX_ && mouse.x < menuRectX_ + menuRectW_ &&
                          mouse.y >= menuRectY_ && mouse.y < menuRectY_ + menuRectH_;
    if (editing && !overMenu && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        mouse.x >= x && mouse.x < x + width && mouse.y >= y && mouse.y < y + totalH) {
        toastDragging_ = true;
        toastDragOffsetX_ = mouse.x - x;
        toastDragOffsetY_ = mouse.y - y;
    }
    if (!editing || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) toastDragging_ = false;
    if (toastDragging_) {
        SetHudPosFromPixels(anchor, mouse.x - toastDragOffsetX_, mouse.y - toastDragOffsetY_,
                            width, totalH, width_, height_);
        HudPixelPos(anchor, width, totalH, width_, height_, x, y);
    }
    auto draw = [&](const char* text, float alpha, float slide) {
        const float h = cardHeight(text);
        const ImVec2 p(x, y + slide), q(x + width, y + slide + h);
        dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_PopupBg, alpha), 14.f * cfg.guiScale);
        dl->AddRect(p, q, ImGui::GetColorU32(editing ? ImGuiCol_CheckMark : ImGuiCol_Border, alpha),
                    14.f * cfg.guiScale);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + pad, p.y + pad),
                    ImGui::GetColorU32(ImGuiCol_Text, alpha), text, nullptr, width - 2.f * pad);
        y += h + gap;
    };
    if (preview) draw(sample, 1.f, 0.f);
    for (const auto& toast : toasts_) {
        if (!toast.active) continue;
        const float in = UiMotion::EaseOutCubic((toast.maxLife - toast.life) / 0.12f);
        draw(toast.text, in * std::clamp(toast.life / 0.16f, 0.f, 1.f), (1.f - in) * 4.f);
    }
    ImGui::PopFont();
}

// -----------------------------------------------------------------------
// Weapon/category icon grid (aim / trigger / recoil selector).
// Icons are ordered like the CS2 weapon strip: pistols, R8, Deagle, SMGs,
// shotguns, rifles, Scout, auto snipers, AWP, machine guns. The grid wraps into
// as many rows as the available width needs, and every icon is drawn at ONE
// fixed height computed from the widest icon in the set, so icons never shrink
// or differ in size between frames, panels or scale changes. Selected entry is
// highlighted with the accent underline; hovering tints the icon and shows a
// dark rounded tooltip with the group/weapon name. Categories open a secondary
// row with the individual weapon profiles inside that category. When
// enabledFlags is given, profiles switched off for this feature are dimmed.
// -----------------------------------------------------------------------
float Renderer::WeaponIconUniformHeight(ID3D11Device* device, float maxCellW, float wantH) {
    // Widest icon in the selector decides the uniform height; textures are
    // cached and immutable, so this is a cheap lookup per frame.
    float maxAspect = 1.f;
    for (int i = 0; i < WeaponProfiles::kSelectorCount; ++i) {
        UiIcons::Texture* t = WeaponIconTexture(device, WeaponProfiles::kSelector[i].iconProfile);
        if (t && t->aspect() > maxAspect) maxAspect = t->aspect();
    }
    const float h = (std::min)(wantH, maxCellW / (std::max)(1.f, maxAspect));
    return (std::max)(6.f, h);
}

void Renderer::DrawWeaponSelector(const char* id, int* selected, bool ru, float width,
                                  const bool* enabledFlags) {
    if (!selected) return;
    if (!WeaponProfiles::IsSelectableProfile(*selected))
        *selected = WeaponProfiles::SanitizeSelectedProfile(*selected);
    ImGui::PushID(id);

    const float gs = cfg.guiScale;
    const bool dark = cfg.darkTheme;
    const float stripW = (std::max)(60.f, (width > 20.f) ? width : ImGui::GetContentRegionAvail().x);
    const int n = WeaponProfiles::kSelectorCount;

    int entryIdx = WeaponProfiles::SelectorIndexOfProfile(*selected);
    if (entryIdx < 0) {
        *selected = WeaponProfiles::SanitizeSelectedProfile(*selected);
        entryIdx = WeaponProfiles::SelectorIndexOfProfile(*selected);
    }
    if (entryIdx < 0) entryIdx = 0;

    // Single-row full-width tab strip: every category icon is evenly
    // distributed across the available width; the active one is tinted with
    // the accent colour and underlined (like the weapon strip mock).
    const float padX = 6.f * gs;
    const float cellGap = 2.f * gs;
    const float cellW = (std::max)(24.f * gs,
        (stripW - padX * 2.f - cellGap * static_cast<float>(n - 1)) / static_cast<float>(n));
    const float cellH = 48.f * gs;
    const float stripH = cellH;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + stripW, p.y + stripH);
    const ImVec4 accv(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImU32 acc = ImGui::ColorConvertFloat4ToU32(accv);
    const ImU32 accSoft = IM_COL32(static_cast<int>(std::clamp(cfg.accentColor[0], 0.f, 1.f) * 255.f),
                                   static_cast<int>(std::clamp(cfg.accentColor[1], 0.f, 1.f) * 255.f),
                                   static_cast<int>(std::clamp(cfg.accentColor[2], 0.f, 1.f) * 255.f), 26);
    const ImU32 stripBg = dark ? IM_COL32(17, 19, 27, 255) : IM_COL32(228, 231, 238, 255);
    const ImU32 stripBorder = dark ? IM_COL32(255, 255, 255, 18) : IM_COL32(0, 0, 0, 24);
    const ImU32 iconIdle = dark ? IM_COL32(156, 164, 180, 255) : IM_COL32(96, 103, 118, 255);
    const ImU32 iconOff   = dark ? IM_COL32(156, 164, 180, 70)  : IM_COL32(96, 103, 118, 70);
    const ImU32 hoverBg = dark ? IM_COL32(255, 255, 255, 10) : IM_COL32(0, 0, 0, 8);

    dl->AddRectFilled(p, q, stripBg, 8.f);
    dl->AddRect(p, q, stripBorder, 8.f, 0, 1.f);

    // One invisible hit target for the whole strip; hovered cell comes from the
    // mouse position so the strip behaves like a segmented icon bar.
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##wsel_strip", ImVec2(stripW, stripH));
    const bool stripHovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int hoverIdx = -1;
    if (stripHovered) {
        const float relX = mouse.x - (p.x + padX);
        if (relX >= 0.f) {
            const int col = static_cast<int>(relX / (cellW + cellGap));
            if (col >= 0 && col < n) hoverIdx = col;
        }
    }
    if (stripHovered && ImGui::IsItemClicked() && hoverIdx >= 0) {
        const auto& e = WeaponProfiles::kSelector[hoverIdx];
        if (!WeaponProfiles::SelectorEntryContains(e, *selected))
            *selected = e.primaryProfile;
        else if (e.profileCount == 1)
            *selected = e.primaryProfile;
        entryIdx = hoverIdx;
    }
    ImGuiStorage* motion = ImGui::GetStateStorage();
    const ImGuiID animId = ImGui::GetID("##selection_motion");
    const float dt = ImGui::GetIO().DeltaTime;
    const float selection = UiMotion::Approach(motion->GetFloat(animId, static_cast<float>(entryIdx)),
        static_cast<float>(entryIdx), dt, UiMotion::Seconds(UiMotion::kBaseMs));
    motion->SetFloat(animId, selection);
    const float selectedX = p.x + padX + selection * (cellW + cellGap);
    dl->AddRectFilled(ImVec2(selectedX, p.y + 4.f * gs),
                      ImVec2(selectedX + cellW, q.y - 4.f * gs), accSoft, 8.f * gs);

    // Uniform icon box: same height for every entry, computed once per frame
    // from the widest asset; width follows the asset aspect (never clamped
    // per-icon, which is what made wide icons look smaller and smaller).
    const float iconH = WeaponIconUniformHeight(device_, cellW - 4.f * gs, 26.f * gs);
    auto EntryEnabled = [&](const WeaponProfiles::SelectorEntry& e) {
        if (!enabledFlags) return true;
        for (int j = 0; j < e.profileCount; ++j)
            if (enabledFlags[e.profiles[j]]) return true;
        return false;
    };

    for (int i = 0; i < n; ++i) {
        const auto& e = WeaponProfiles::kSelector[i];
        const float x0 = p.x + padX + static_cast<float>(i) * (cellW + cellGap);
        const float y0 = p.y;
        const float cx = x0 + cellW * 0.5f;
        const bool active = (i == entryIdx);
        const bool hovered = (i == hoverIdx);
        const bool on = EntryEnabled(e);
        if (hovered && !active) {
            dl->AddRectFilled(ImVec2(x0 + 1.f * gs, y0 + 4.f * gs),
                              ImVec2(x0 + cellW - 1.f * gs, y0 + cellH - 5.f * gs),
                              hoverBg, 5.f * gs);
        }
        UiIcons::Texture* tex = WeaponIconTexture(device_, e.iconProfile);
        const float ih = iconH;
        const float iw = tex ? ih * tex->aspect() : ih;
        const float ix = cx - iw * 0.5f;
        const float iy = y0 + (cellH - 7.f * gs - ih) * 0.5f;
        const ImU32 tint = active ? (on ? acc : iconOff)
                                  : (hovered ? (on ? acc : iconOff) : (on ? iconIdle : iconOff));
        if (tex)
            dl->AddImage(reinterpret_cast<ImTextureID>(tex->srv),
                         ImVec2(ix, iy), ImVec2(ix + iw, iy + ih),
                         ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), tint);
    }

    ImVec2 cursorNext(p.x, q.y + 4.f * gs);

    // Hover tooltip: dark rounded pill with the category / weapon name.
    if (hoverIdx >= 0) {
        const auto& e = WeaponProfiles::kSelector[hoverIdx];
        const char* label = ru ? e.tooltipRU : e.tooltipEN;
        ImFont* tf = fontBold_ ? fontBold_ : ImGui::GetFont();
        const float fs = 11.5f * gs;
        const ImVec2 ts = tf ? tf->CalcTextSizeA(fs, 1e9f, 0.f, label) : ImVec2(0.f, 0.f);
        const float tpadX = 9.f * gs;
        const float tpadY = 5.f * gs;
        const float tw = ts.x + tpadX * 2.f;
        const float th = ts.y + tpadY * 2.f;
        const float cx = p.x + padX + static_cast<float>(hoverIdx) * (cellW + cellGap) + cellW * 0.5f;
        float tx = cx - tw * 0.5f;
        tx = std::clamp(tx, p.x, p.x + stripW - tw);
        const float ty = q.y + 5.f * gs;
        const ImVec2 tp(tx, ty);
        ImDrawList* fdl = ImGui::GetForegroundDrawList();
        fdl->AddRectFilled(tp, ImVec2(tp.x + tw, tp.y + th), IM_COL32(17, 19, 26, 252), 6.f * gs);
        fdl->AddRect(tp, ImVec2(tp.x + tw, tp.y + th), IM_COL32(255, 255, 255, 26), 6.f * gs, 0, 1.f);
        if (tf)
            fdl->AddText(tf, fs, ImVec2(tp.x + tpadX, tp.y + tpadY),
                         IM_COL32(242, 244, 248, 255), label);
    }

    // Secondary row for multi-weapon categories.
    if (entryIdx >= 0 && entryIdx < n) {
        const auto& e = WeaponProfiles::kSelector[entryIdx];
        if (WeaponProfiles::SelectorEntryIsCategory(e)) {
            const float pillH = 24.f * gs;
            const float pillGap = 5.f * gs;
            const float iconHi = 13.f * gs;
            const float textFs = 11.f * gs;
            ImFont* tf = fontBody_ ? fontBody_ : ImGui::GetFont();
            const ImU32 pillBg = dark ? IM_COL32(27, 30, 39, 255) : IM_COL32(244, 246, 250, 255);
            const ImU32 pillBorder = dark ? IM_COL32(255, 255, 255, 20) : IM_COL32(0, 0, 0, 22);
            const ImU32 pillText = dark ? IM_COL32(212, 217, 226, 255) : IM_COL32(58, 64, 76, 255);
            const ImU32 pillIcon = dark ? IM_COL32(156, 164, 180, 255) : IM_COL32(96, 103, 118, 255);

            float px = p.x;
            float py = q.y + 7.f * gs;
            float bottomY = py;
            for (int j = 0; j < e.profileCount; ++j) {
                const int pid = e.profiles[j];
                const char* nm = WeaponProfiles::Name(pid, ru);
                const ImVec2 nsz = tf ? tf->CalcTextSizeA(textFs, 1e9f, 0.f, nm) : ImVec2(0.f, 0.f);
                UiIcons::Texture* itex = WeaponIconTexture(device_, pid);
                const float iw = itex ? iconHi * itex->aspect() : 0.f;
                const float contentW = (itex ? iw + 4.f * gs : 0.f) + nsz.x;
                const float pw = contentW + 14.f * gs;
                if (px > p.x && px + pw > p.x + stripW) {
                    px = p.x;
                    py += pillH + pillGap;
                }
                const bool on = !enabledFlags || enabledFlags[pid];
                ImGui::PushID(100 + pid);
                ImGui::SetCursorScreenPos(ImVec2(px, py));
                ImGui::InvisibleButton("##wsel_sub", ImVec2(pw, pillH));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) *selected = pid;
                const bool sel = (*selected == pid);
                const ImGuiID pillId = ImGui::GetID("##pill_motion");
                const float t = UiMotion::Approach(motion->GetFloat(pillId, sel ? 1.f : 0.f),
                    sel ? 1.f : 0.f, dt, UiMotion::Seconds(UiMotion::kFastMs));
                motion->SetFloat(pillId, t);
                const ImVec2 r0(px, py);
                const ImVec2 r1(px + pw, py + pillH);
                dl->AddRectFilled(r0, r1, ImGui::ColorConvertFloat4ToU32(
                    ImLerp(ImGui::ColorConvertU32ToFloat4(pillBg), accv, t)), 8.f * gs);
                if (!sel)
                    dl->AddRect(r0, r1, hov ? acc : pillBorder, 6.f * gs, 0, 1.f);
                const float sx = px + (pw - contentW) * 0.5f;
                if (itex) {
                    dl->AddImage(reinterpret_cast<ImTextureID>(itex->srv),
                                 ImVec2(sx, py + (pillH - iconHi) * 0.5f),
                                 ImVec2(sx + iw, py + (pillH - iconHi) * 0.5f + iconHi),
                                 ImVec2(0.f, 0.f), ImVec2(1.f, 1.f),
                                 sel ? IM_COL32(255, 255, 255, 255)
                                     : (on ? pillIcon : IM_COL32(156, 164, 180, 90)));
                }
                if (tf) {
                    const float tx = sx + (itex ? iw + 4.f * gs : 0.f);
                    dl->AddText(tf, textFs,
                                ImVec2(tx, py + (pillH - nsz.y) * 0.5f),
                                sel ? IM_COL32(255, 255, 255, 255)
                                    : (on ? pillText : IM_COL32(212, 217, 226, 110)), nm);
                }
                ImGui::PopID();
                px += pw + pillGap;
                bottomY = py + pillH;
            }
            cursorNext = ImVec2(p.x, bottomY + 2.f * gs);
        }
    }

    ImGui::SetCursorScreenPos(cursorNext);
    ImGui::PopID();
}

// -----------------------------------------------------------------------
// Aimbot tab: sub-tabs Aimbot / Triggerbot (like Visual: Enemies / Chams)
// -----------------------------------------------------------------------
// Three-way AI mode chips shared by aim / trigger / recoil:
//   Выкл     — AI off (analytic only)
//   Обучение — AI on, own games recorded for training (analytic while learning)
//   Играть   — AI on, trained neural model used
static void DrawAiPolicyRow(const char* id, bool ru, const float accent[4],
                            bool* enabled, int* mode, int nnMode, bool* recordSelf) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const bool on = *enabled;
    const bool learn = on && *mode == 0;
    const bool play = on && *mode != 0;
    const float bw = (ImGui::GetContentRegionAvail().x - 12.f) / 3.f;
    auto chip = [&](const char* label, bool active, int action) {
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent[0], accent[1], accent[2], 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
        }
        if (ImGui::Button(label, ImVec2(bw, 0))) {
            if (action == 0) *enabled = false;
            else if (action == 1) {
                *enabled = true;
                *mode = 0;
                if (recordSelf) *recordSelf = true;
            } else {
                *enabled = true;
                *mode = nnMode;
            }
        }
        if (active) ImGui::PopStyleColor(2);
    };
    ImGui::PushID(id);
    chip(T("Выкл", "Off"), !on, 0);
    ImGui::SameLine(0.f, 6.f);
    chip(T("Обучение", "Learn"), learn, 1);
    ImGui::SameLine(0.f, 6.f);
    chip(T("Играть", "Play"), play, 2);
    ImGui::PopID();
}

// Quick style presets for the AI policy (the style id is stored in the config
// and passed to the neural runtime; the weights still come from the model).
static void DrawAiStyleChips(bool ru, const float accent[4], char* styleId, size_t styleSize) {
    (void)ru;
    static const char* kStyles[] = { "average_pro", "donk", "s1mple", "zywoo" };
    const float bw = (ImGui::GetContentRegionAvail().x - 18.f) / 4.f;
    for (int i = 0; i < 4; ++i) {
        const bool on = (std::strcmp(styleId, kStyles[i]) == 0);
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent[0], accent[1], accent[2], 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
        }
        if (ImGui::Button(kStyles[i], ImVec2(bw, 0)))
            std::snprintf(styleId, styleSize, "%s", kStyles[i]);
        if (on) ImGui::PopStyleColor(2);
        if (i < 3) ImGui::SameLine(0.f, 6.f);
    }
}

void Renderer::DrawTabAimbot(bool ru) {
    if (aimSubTab_ == 0) DrawAimbotPanel(ru);
    else DrawTriggerbotPanel(ru);
}

void Renderer::DrawAimbotPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap) * 0.52f;

    // Full-width weapon profile strip at the top of the Aimbot tab.
    SearchAnchor("aim_weapon");
    {
        bool flags[OverlayConfig::kWeaponCount];
        for (int i = 0; i < OverlayConfig::kWeaponCount; ++i) flags[i] = cfg.aimWeapons[i].enabled;
        DrawWeaponSelector("aim_weapon_sel", &cfg.weaponSelected, ru, 0.f, flags);
    }
    ImGui::Dummy(ImVec2(0.f, 4.f * gs));

    // ---- Col 0: general aimbot settings ----
    ImGui::BeginChild("##aim_c0", ImVec2(c0, 0), true);
    SectionHeader(T("Аимбот", "Aimbot"));
    if (cfg.trustedMode) TrustedBadge();
    SearchAnchor("aim_enable");
    ToggleRow(T("Включить", "Enable"), &cfg.aimbotEnabled, nullptr, &cfg.aimBind, ru);
    if (cfg.trustedMode) TrustedNotice(cfg, ru);

    SearchAnchor("aim_variant");
    SectionHeader(T("Вариация аима", "Aim variation"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto variantBtn = [&](const char* label, int variant) {
            const bool on = (cfg.aimVariant == variant);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, cfg.darkTheme ? ImVec4(0.12f, 0.12f, 0.14f, 1.f) : ImVec4(0.86f, 0.87f, 0.90f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, cfg.darkTheme ? ImVec4(0.75f, 0.75f, 0.78f, 1.f) : ImVec4(0.24f, 0.26f, 0.30f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 28.f * gs)) && !on) cfg.aimVariant = variant;
            ImGui::PopStyleColor(2);
        };
        variantBtn(T("Как сейчас", "Classic"), 0);
        ImGui::SameLine(0.f, 6.f);
        variantBtn(T("Помощь в доводке", "Aim assist"), 1);
    }

    SearchAnchor("aim_activation");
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
    }
    if (cfg.aimActivation == AimActivation::OnKey) {
        DrawBindRow("aim_bind", T("Клавиша", "Key"), &cfg.aimBind, ru,
                    T("Пусто = всегда при включённом аиме", "Unbound = always while enabled"));
    }

    SearchAnchor("aim_draw");
    ToggleRow(T("Показать FOV", "Show FOV"), &cfg.aimbotDrawFov, cfg.accentColor,
              FeatBindOf(cfg, FeatBind::AimbotDrawFov), ru);
    ToggleRow(T("Показать цель", "Show target"), &cfg.aimbotDrawTarget, cfg.accentColor,
              FeatBindOf(cfg, FeatBind::AimbotDrawTarget), ru);
    SearchAnchor("aim_flash");
    ToggleRow(T("Проверка ослепления", "Flash check"), &cfg.aimbotFlashCheck, nullptr,
              FeatBindOf(cfg, FeatBind::AimbotFlashCheck), ru);

    ImGui::Spacing();
    SearchAnchor("aim_radii");
    SectionHeader(T("Радиусы хитбоксов (юниты)", "Hitbox radii (units)"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Голова##hr" : "Head##hr", &cfg.hitHeadRadius, 1.f, 16.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Тело##br" : "Body##br", &cfg.hitBodyRadius, 2.f, 30.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Ноги##lr" : "Legs##lr", &cfg.hitLegsRadius, 1.f, 20.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(ru ? "Руки##ar" : "Arms##ar", &cfg.hitArmsRadius, 1.f, 16.f, "%.1f");

    ImGui::Spacing();
    SearchAnchor("aim_gate");
    SectionHeader(T("Гейт видимости", "Visibility gate"));
    ToggleRow(T("Жёсткий гейт", "Hard gate"), &cfg.gateVisibility, nullptr,
              FeatBindOf(cfg, FeatBind::GateVisibility), ru);
    ImGui::BeginDisabled(!cfg.gateVisibility);
    ImGui::TextUnformatted(T("Память (мс)", "Memory (ms)"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##gatemem", &cfg.gateMemoryMs, 0, 1000, "%d ms");
    ToggleRow(T("Дым", "Smoke"), &cfg.gateSmoke, nullptr,
              FeatBindOf(cfg, FeatBind::GateSmoke), ru);
    ImGui::TextUnformatted(T("Радиус дыма", "Smoke radius"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##smoker", &cfg.smokeRadius, 40.f, 300.f, "%.0f");
    ToggleRow(T("Fail-open", "Fail-open"), &cfg.gateFailOpen, nullptr,
              FeatBindOf(cfg, FeatBind::GateFailOpen), ru);
    ImGui::EndDisabled();
    if (Aimbot::MaskUnavailable()) {
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
                           T("Маска пуста — гейт открыт", "Mask empty — gate is open"));
    }

    ImGui::Spacing();
    SearchAnchor("aim_human");
    SectionHeader(T("Человечный аим", "Humanized aim"));
    ToggleRow(T("Человечный аим", "Humanized aim"), &cfg.aimHumanize);
    ImGui::BeginDisabled(!cfg.aimHumanize);
    ImGui::TextUnformatted(T("Реакция на новую цель, мс", "New-target reaction, ms"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aimreact", &cfg.aimReactionMs, 0.f, 300.f, "%.0f ms");
    ImGui::TextUnformatted(T("Дрожание прицела, °", "Aim jitter, deg"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aimjitter", &cfg.aimJitterDeg, 0.f, 0.3f, "%.2f°");
    ImGui::TextUnformatted(T("Пауза после потери цели, мс", "Cooldown after target loss, ms"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aimreacq", &cfg.aimReacquireMs, 0.f, 1000.f, "%.0f ms");
    ImGui::EndDisabled();

    ImGui::Spacing();
    SearchAnchor("aim_nn");
    SectionHeader(T("NN ранжирование", "NN ranker"));
    ToggleRow(T("Включить ранкер", "Enable ranker"), &cfg.nnRanker, nullptr,
              FeatBindOf(cfg, FeatBind::NnRanker), ru);
    ImGui::BeginDisabled(!cfg.nnRanker);
    ImGui::TextUnformatted(T("Порог уверенности", "Confidence"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##nnrank", &cfg.nnRankerThreshold, 0.25f, 1.f, "%.2f");
    ImGui::EndDisabled();

    ImGui::Spacing();
    SearchAnchor("aim_ai");
    SectionHeader(T("ИИ-аим", "AI aim"));
    ToggleRow(T("Включить ИИ-аим", "Enable AI aim"), &cfg.aiAimEnabled, nullptr,
              FeatBindOf(cfg, FeatBind::AiAim), ru);
    DrawAiPolicyRow("ai_aim_pol", ru, cfg.accentColor, &cfg.aiAimEnabled, &cfg.aiAimMode, 1,
                    &cfg.aiRecordSelf);
    ImGui::BeginDisabled(!cfg.aiAimEnabled);
    {
        if (cfg.aiAimMode == 2) {
            ImGui::TextUnformatted(T("Сила смешивания", "Blend strength"));
            ImGui::SetNextItemWidth(-1.f);
            MinimalSliderFloat("##aiaimblend", &cfg.aiAimBlend, 0.f, 1.f, "%.2f");
        }
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputTextWithHint("##aiaimstyle", T("Стиль (average_pro)", "Style (average_pro)"),
                                 cfg.aiStyleId, sizeof(cfg.aiStyleId));
        DrawAiStyleChips(ru, cfg.accentColor, cfg.aiStyleId, sizeof(cfg.aiStyleId));
    }
    ImGui::EndDisabled();
    if (cfg.aiAimEnabled && !Silenzio::Nn::LastMessage().empty())
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
                           Silenzio::Nn::LastMessage().c_str());
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: per-weapon aim profile ----
    ImGui::BeginChild("##aim_c1", ImVec2(0, 0), true);
    SectionHeader(T("Профиль оружия", "Weapon profile"));

    // Per-weapon switch is always visible, independent of the master switch.
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& aw = cfg.aimWeapons[pid];
        ImGui::Spacing();
        BeginCard(8.f);
        DrawWeaponProfileTitle(device_, fontBold_, pid, ru, gs);
        SearchAnchor("aim_weapon_enabled");
        ToggleRow(T("Включить аим для этого оружия", "Enable aim for this weapon"), &aw.enabled);

        if (!cfg.aimbotEnabled) {
            EndCard();
        } else {
        SearchAnchor("aim_smooth");
        ImGui::TextUnformatted(T("Плавность", "Smooth"));
        if (cfg.trustedMode) {
            const float eff = TrustedMode::EffectiveAimSmooth(aw.smooth, true);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(kTrustedAmber[0], kTrustedAmber[1], kTrustedAmber[2], 1.f));
            ImGui::Text("Smooth: %.2f → %.2f (Trusted)", aw.smooth, eff);
            ImGui::PopStyleColor();
        }
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##aim_smooth", &aw.smooth, 1.f, 30.f, "%.2f");

        SearchAnchor("aim_fov");
        ImGui::TextUnformatted("FOV");
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##aim_fov", &aw.fov, 0.5f, 30.f, "%.2f");

        SearchAnchor("aim_switch");
        ImGui::TextUnformatted(T("Смена цели", "Target switch"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##aim_tsw", &aw.targetSwitchDelay, 0.f, 500.f, "%.0fms");

        SearchAnchor("aim_hitbox");
        ImGui::TextUnformatted(T("Хитбокс аима", "Aim hitbox"));
        {
            bool hHead = (aw.hitboxMask & 1) != 0;
            bool hBody = (aw.hitboxMask & 2) != 0;
            bool hLegs = (aw.hitboxMask & 4) != 0;
            bool hArms = (aw.hitboxMask & 8) != 0;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
            if (MiniCheckbox(ru ? "Голова##aimp" : "Head##aimp", &hHead))
                aw.hitboxMask = hHead ? (aw.hitboxMask | 1) : (aw.hitboxMask & ~1);
            ImGui::SameLine();
            if (MiniCheckbox(ru ? "Тело##aimp" : "Body##aimp", &hBody))
                aw.hitboxMask = hBody ? (aw.hitboxMask | 2) : (aw.hitboxMask & ~2);
            if (MiniCheckbox(ru ? "Ноги##aimp" : "Legs##aimp", &hLegs))
                aw.hitboxMask = hLegs ? (aw.hitboxMask | 4) : (aw.hitboxMask & ~4);
            ImGui::SameLine();
            if (MiniCheckbox(ru ? "Руки##aimp" : "Arms##aimp", &hArms))
                aw.hitboxMask = hArms ? (aw.hitboxMask | 8) : (aw.hitboxMask & ~8);
            ImGui::PopStyleVar();
        }
        EndCard();
        }
    }
    ImGui::EndChild();
    (void)gs;
}

void Renderer::DrawTriggerbotPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float c0 = (avail - gap) * 0.46f;

    // Full-width weapon profile strip at the top of the Triggerbot tab.
    SearchAnchor("trig_weapon");
    {
        bool flags[OverlayConfig::kWeaponCount];
        for (int i = 0; i < OverlayConfig::kWeaponCount; ++i) flags[i] = cfg.triggerWeapons[i].enabled;
        DrawWeaponSelector("trig_weapon_sel", &cfg.weaponSelected, ru, 0.f, flags);
    }
    ImGui::Dummy(ImVec2(0.f, 4.f * gs));

    // ---- Col 0: global triggerbot settings ----
    ImGui::BeginChild("##trig_c0", ImVec2(c0, 0), true);
    SectionHeader(T("Триггербот", "Triggerbot"));
    if (cfg.trustedMode) TrustedBadge();
    SearchAnchor("trig_master");
    ToggleRow(T("Включить триггербот", "Enable triggerbot"), &cfg.triggerMaster, nullptr, &cfg.triggerBind, ru);
    if (cfg.trustedMode) TrustedNotice(cfg, ru);

    ImGui::Spacing();
    SearchAnchor("trig_mode");
    ImGui::TextUnformatted(T("Режим стрельбы", "Fire mode"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto modeBtn = [&](const char* label, int mode) {
            const bool on = (cfg.triggerFireMode == mode);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 28.f * gs))) cfg.triggerFireMode = mode;
            if (on) ImGui::PopStyleColor(2);
        };
        modeBtn(T("По перекрестию", "Crosshair target"), 0);
        ImGui::SameLine(0.f, 6.f);
        modeBtn(T("Шанс 100%", "100% hit chance"), 1);
    }
    if (cfg.triggerFireMode == 1) {
        if (!::Triggerbot::g_chanceKnown) {
            TextDimWrapped(T("Шанс: н/д", "Chance: n/a"));
        } else {
            ImGui::Text("Chance: %.0f%%", ::Triggerbot::g_lastChance * 100.f);
        }
    }
    SearchAnchor("trig_bind");
    DrawBindRow("trigger_bind", T("Клавиша", "Key"), &cfg.triggerBind, ru,
                T("Пусто = всегда при включённом триггере", "Unbound = always while enabled"));

    ImGui::Spacing();

    ImGui::Spacing();
    SearchAnchor("trig_hitbox");
    SectionHeader(T("Хитбокс триггера", "Trigger hitbox"));
    ImGui::BeginDisabled(!cfg.triggerMaster);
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
    ImGui::EndDisabled();

    ImGui::Spacing();
    SearchAnchor("trig_ai");
    SectionHeader(T("ИИ-триггер", "AI trigger"));
    ToggleRow(T("Включить ИИ-триггер", "Enable AI trigger"), &cfg.aiTriggerEnabled, nullptr,
              FeatBindOf(cfg, FeatBind::AiTrigger), ru);
    DrawAiPolicyRow("ai_trig_pol", ru, cfg.accentColor, &cfg.aiTriggerEnabled, &cfg.aiTriggerMode, 1,
                    &cfg.aiRecordSelf);
    ImGui::BeginDisabled(!cfg.aiTriggerEnabled);
    ImGui::TextUnformatted(T("Порог вероятности", "Probability threshold"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aitrigthr", &cfg.aiTriggerThreshold, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: per-weapon trigger profile ----
    ImGui::BeginChild("##trig_c1", ImVec2(0, 0), true);
    SectionHeader(T("Профиль оружия", "Weapon profile"));

    // Per-weapon switch is always visible, independent of the master switch.
    {
        const int pid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        auto& tw = cfg.triggerWeapons[pid];
        ImGui::Spacing();
        BeginCard(8.f);
        DrawWeaponProfileTitle(device_, fontBold_, pid, ru, gs);
        SearchAnchor("trig_weapon_enabled");
        ToggleRow(T("Включить триггер для этого оружия", "Enable trigger for this weapon"), &tw.enabled);

        if (!cfg.triggerMaster) {
            EndCard();
        } else {
        SearchAnchor("trig_useaim");
        ToggleRow(T("Использовать хитбокс аима", "Use aim hitbox"), &tw.useAim);
        SearchAnchor("trig_sticky");
        ToggleRow(T("Липкий режим", "Sticky"), &tw.sticky);

        SearchAnchor("trig_delay");
        if (cfg.trustedMode) {
            const auto eff = TrustedMode::EffectiveTriggerDelays(tw.delayBeforeMs, tw.delayAfterMs, true);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(kTrustedAmber[0], kTrustedAmber[1], kTrustedAmber[2], 1.f));
            ImGui::TextWrapped("Delay: %.0f → %.0f ms | %.0f → %.0f ms (Trusted)",
                               tw.delayBeforeMs, eff.beforeMs, tw.delayAfterMs, eff.afterMs);
            ImGui::PopStyleColor();
        }
        ImGui::TextUnformatted(T("Задержка перед", "Delay before"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##tdb", &tw.delayBeforeMs, 0.f, 200.f, "%.0fms");
        ImGui::TextUnformatted(T("Задержка после", "Delay after"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##tda", &tw.delayAfterMs, 0.f, 300.f, "%.0fms");
        ImGui::TextUnformatted(T("Сколько держать, мс", "Spray hold, ms"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##sprayhold", &tw.sprayHoldMs, 50.f, 2000.f, "%.0fms");
        EndCard();
        }

        SearchAnchor("trig_copy");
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
    }
    ImGui::EndChild();
    (void)gs;
}

void Renderer::DrawEspPreview(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    SearchAnchor("esp_layout");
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

    static float pvBoneX[Silenzio::Player::kMaxBones];
    static float pvBoneY[Silenzio::Player::kMaxBones];
    static bool  pvBoneOk[Silenzio::Player::kMaxBones];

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
        pvOut.healthPlacement = EspHealthLeft; // position is dragged via espLayout
        pvOut.healthStyle = cfg.espHealthStyle;

        // Preview rig joints -> CS2 skeleton slots used by the shared ESP drawing.
        static constexpr int kRigToSlot[Silenzio::Player::kMaxBones] = {
            4, 3, 2, 1, 0, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, -1, -1, -1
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

    struct PreviewMarker { int elem = 0; ImVec2 center; };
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
    static ImVec2 s_dragLastMouse(0.f, 0.f);
    static bool s_prevLmb = false;

    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mousePos = io.MousePos;
    // Raw Win32 left-button edge/down state: preview dragging must not depend
    // on ImGui item ownership / click-through style state of the overlay window.
    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const bool lmbClicked = lmbDown && !s_prevLmb;
    s_prevLmb = lmbDown;

    if (s_dragElem >= 0 && (s_dragWeapon != weaponTab || !lmbDown)) {
        // Snap to the default anchor only on release, never during the drag:
        // a per-frame snap made slow drags stay stuck at zero offset.
        if (s_dragWeapon == weaponTab) {
            const float rw = weaponTab ? wvBefore.boxW : pvBefore.boxW;
            const float rh = weaponTab ? wvBefore.boxH : pvBefore.boxH;
            if (rw > 0.001f && rh > 0.001f) {
                EspElementOffset& ro = weaponTab ? cfg.espWeaponLayout[s_dragElem]
                                                 : cfg.espLayout[s_dragElem];
                SnapEspOffset(ro, rw, rh);
            }
        }
        s_dragElem = -1;
    }
    if (!weaponTab && s_dragElem == EspElemBox) s_dragElem = -1;
    if (!weaponTab && s_dragElem >= EspElemCount) s_dragElem = -1;

    const ImVec2 canvasEnd(panelMin.x + avail.x, panelMin.y + avail.y);
    const bool mouseInCanvas = mousePos.x >= panelMin.x && mousePos.x <= canvasEnd.x &&
                               mousePos.y >= panelMin.y && mousePos.y <= canvasEnd.y;
    bool overMarker = false;
    bool dragFresh = false;
    if (frameOk && mouseInCanvas) {
        float bestD2 = 16.f * 16.f;
        int bestIdx = -1;
        for (int i = 0; i < markerCount; ++i) {
            const float dx = mousePos.x - markers[i].center.x;
            const float dy = mousePos.y - markers[i].center.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 > bestD2) continue;
            bestD2 = d2;
            bestIdx = i;
        }
        if (bestIdx >= 0) {
            overMarker = true;
            if (lmbClicked && s_dragElem < 0 && (weaponTab || markers[bestIdx].elem != EspElemBox)) {
                s_dragElem = markers[bestIdx].elem;
                s_dragWeapon = weaponTab;
                s_dragLastMouse = mousePos;
                dragFresh = true;
            } else if (s_dragElem < 0 && lmbDown) {
                // A press that started before the menu opened: sync the anchor.
                s_dragLastMouse = mousePos;
            }
        }
    }

    if (frameOk && s_dragElem >= 0 && s_dragWeapon == weaponTab && !dragFresh &&
        (weaponTab || s_dragElem != EspElemBox)) {
        const float dx = mousePos.x - s_dragLastMouse.x;
        const float dy = mousePos.y - s_dragLastMouse.y;
        s_dragLastMouse = mousePos;
        if (dx != 0.f || dy != 0.f) {
            const float bw = weaponTab ? wvBefore.boxW : pvBefore.boxW;
            const float bh = weaponTab ? wvBefore.boxH : pvBefore.boxH;
            const ImVec2 baseC = weaponTab
                ? EspDraw::WeaponBaseCenter(wvBefore, s_dragElem)
                : EspDraw::BaseCenter(pvBefore, s_dragElem);
            EspElementOffset& o = weaponTab ? cfg.espWeaponLayout[s_dragElem]
                                            : cfg.espLayout[s_dragElem];
            // Accumulate raw cursor deltas directly: NudgeEspOffset() snaps
            // offsets <= 6 px, which reset every small per-frame step back to 0
            // so elements at the default anchor could never be dragged. Snapping
            // now happens once on mouse release above.
            o.nx += dx / bw;
            o.ny += dy / bh;
            ClampEspOffset(o);
            ClampEspOffsetToRect(o, baseC.x, baseC.y, bw, bh,
                                 panelMin.x + 4.f, panelMin.y + 4.f,
                                 canvasEnd.x - 4.f, canvasEnd.y - 4.f);
        }
    }

    const bool blockCamera = (s_dragElem >= 0) || overMarker;
    preview.setAutoRotate(false); // static model: manual rotate/zoom only
    const char* canvasId = weaponTab ? "esp-preview-weapon-3d" : "esp-preview-3d";
    p3d::drawCharacterPreview(canvasId, preview, texture, device_, ctx_, avail, 0.f, false, blockCamera);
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
    SearchAnchor("esp_enable");
    ToggleRow(T("Включить ESP", "Enable ESP"), &cfg.espEnabled, nullptr, &cfg.bindEsp, ru);
    if (cfg.trustedMode) TrustedNotice(cfg, ru);
    SearchAnchor("esp_visible");
    if (cfg.trustedMode) {
        bool forced = TrustedMode::EffectiveEspOnlyVisible(cfg.espOnlyVisible, true);
        ImGui::BeginDisabled();
        ToggleRow(T("Только видимые", "Only visible"), &forced, nullptr, &cfg.bindEspOnlyVisible, ru);
        ImGui::EndDisabled();
        TextDimWrapped(T("Принудительно в Trusted Mode", "Forced in Trusted Mode"));
    } else {
        ToggleRow(T("Только видимые", "Only visible"), &cfg.espOnlyVisible, nullptr, &cfg.bindEspOnlyVisible, ru);
    }

    ImGui::Spacing();
    SectionHeader(T("Игрок", "Player"));
    SearchAnchor("esp_box");
    ToggleRow(T("Рамка", "Box"), &cfg.espBox, cfg.espBoxColor,
              FeatBindOf(cfg, FeatBind::EspBox), ru);
    {
        const char* bsLabels[4] = { T("Полная", "Full"), T("Углы", "Corners"), T("Скругл.", "Rounded"), T("Заливка", "Filled") };
        const float gap = 4.f * cfg.guiScale;
        const float availableW = ImGui::GetContentRegionAvail().x;
        float minW = 0.f;
        for (const char* label : bsLabels)
            minW = std::max(minW, ImGui::CalcTextSize(label).x + 2.f * ImGui::GetStyle().FramePadding.x);
        const int columns = availableW >= 4.f * minW + 3.f * gap ? 4 : 2;
        const float bw = (availableW - (columns - 1) * gap) / columns;
        for (int i = 0; i < 4; ++i) {
            if (i % columns != 0) ImGui::SameLine(0.f, gap);
            const bool on = cfg.espBoxStyle == i;
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(bsLabels[i], ImVec2(bw, 24.f * cfg.guiScale))) cfg.espBoxStyle = i;
            if (on) ImGui::PopStyleColor(2);
        }
    }
    SearchAnchor("esp_skeleton");
    ToggleRow(T("Скелет", "Skeleton"), &cfg.espSkeleton, cfg.espSkelColor,
              FeatBindOf(cfg, FeatBind::EspSkeleton), ru);
    SearchAnchor("esp_head");
    ToggleRow(T("Голова", "Head"), &cfg.espHead, nullptr,
              FeatBindOf(cfg, FeatBind::EspHead), ru);
    ToggleRow(T("Точка трекера", "Tracker dot"), &cfg.espTrackerDot, cfg.espTrackerColor,
              FeatBindOf(cfg, FeatBind::EspTrackerDot), ru);
    ToggleRow(T("Цвета за укрытием", "Hidden colors"), &cfg.espUseVisColors, cfg.espOccColor,
              FeatBindOf(cfg, FeatBind::EspVisColors), ru);
    ToggleRow(T("Броня", "Armor"), &cfg.espArmor, nullptr,
              FeatBindOf(cfg, FeatBind::EspArmor), ru);
    ToggleRow(T("Флаги", "Flags"), &cfg.espFlags, nullptr,
              FeatBindOf(cfg, FeatBind::EspFlags), ru);

    ImGui::Spacing();
    SectionHeader(T("Инфо", "Info"));
    SearchAnchor("esp_health");
    ToggleRow(T("Здоровье", "Health"), &cfg.espHealth, nullptr,
              FeatBindOf(cfg, FeatBind::EspHealth), ru);
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        const float bh = 26.f * cfg.guiScale;
        auto styleBtn = [&](const char* label, int style) {
            const bool on = (cfg.espHealthStyle == style);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.14f, 0.16f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.78f, 0.82f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, bh))) cfg.espHealthStyle = style;
            ImGui::PopStyleColor(2);
        };
        styleBtn(T("Полоса", "Bar"), EspHealthBar);
        ImGui::SameLine(0.f, 6.f);
        styleBtn(T("Число в плашке", "Text plaque"), EspHealthTextPlaque);
    }
    SearchAnchor("esp_weapon");
    ToggleRow(T("Оружие", "Weapon"), &cfg.espWeapon, cfg.espWeaponColor,
              FeatBindOf(cfg, FeatBind::EspWeapon), ru);
    SearchAnchor("esp_name");
    ToggleRow(T("Ник", "Name"), &cfg.espName, cfg.espNameColor,
              FeatBindOf(cfg, FeatBind::EspName), ru);
    SearchAnchor("esp_distance");
    ToggleRow(T("Дистанция", "Distance"), &cfg.espDistance, nullptr,
              FeatBindOf(cfg, FeatBind::EspDistance), ru);
    SearchAnchor("esp_snapline");
    ToggleRow(T("Линия до цели", "Snapline"), &cfg.espSnapline, cfg.espBoxColor,
              FeatBindOf(cfg, FeatBind::EspSnapline), ru);
    SearchAnchor("esp_tracers");
    ToggleRow(T("Tracer из центра", "Center tracer"), &cfg.espTracers, cfg.espBoxColor,
              FeatBindOf(cfg, FeatBind::EspTracers), ru);
    if (cfg.espUseVisColors) {
        TextDimWrapped(T("Скелет за укрытием", "Skeleton behind walls"));
        ImGui::SetNextItemWidth(120.f);
        CompactColorEdit("##esp_skel_occ", cfg.espSkelOccColor);
    }

    ImGui::Spacing();
    SectionHeader(T("Sound ESP", "Sound ESP"));
    SearchAnchor("sound_esp");
    ToggleRow(T("Sound ESP", "Sound ESP"), &cfg.soundEsp, cfg.soundEspColor, &cfg.bindSoundEsp, ru);
    if (cfg.soundEsp) {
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
        SearchAnchor("sound_esp_style");
        ImGui::TextUnformatted(T("Стиль", "Style"));
        {
            const char* st[3] = { T("Контур", "Contour"), T("Заливка", "Fill"), T("Ripple", "Ripple") };
            for (int i = 0; i < 3; ++i) {
                if (cfg.soundEspStyle == i) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
                }
                if (ImGui::Button(st[i], ImVec2(64.f * cfg.guiScale, 26.f * cfg.guiScale))) cfg.soundEspStyle = i;
                if (cfg.soundEspStyle == i) ImGui::PopStyleColor(2);
                if (i < 2) ImGui::SameLine(0.f, 4.f);
            }
        }
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Fade-in, с", "Fade-in, s"), &cfg.soundEspFadeIn, 0.01f, 0.8f, "%.2f s");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Старт. масштаб", "Start scale"), &cfg.soundEspStartScale, 0.05f, 1.5f, "%.2f");
        ImGui::SetNextItemWidth(160.f);
        MinimalSliderFloat(T("Кон. масштаб", "End scale"), &cfg.soundEspEndScale, 0.2f, 3.f, "%.2f");
        if (cfg.soundEspStyle == 2) {
            ImGui::SetNextItemWidth(160.f);
            MinimalSliderFloat(T("Stagger, с", "Stagger, s"), &cfg.soundEspStagger, 0.01f, 0.5f, "%.2f s");
        }
        ToggleRow(T("Заливка", "Fill"), &cfg.soundEspFill, cfg.soundEspColor,
                  FeatBindOf(cfg, FeatBind::SoundEspFill), ru);
        SearchAnchor("sound_esp_chams");
        ToggleRow(T("Чамсы на шаг (через стены)", "Chams on step (through walls)"),
                  &cfg.soundEspChamsBurst, nullptr, nullptr, ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "На короткое время подсвечивает врага чамсами сквозь стены в момент его шага.",
                "Briefly shows the enemy through walls with chams at each audible step."));
    }

    ImGui::Spacing();
    SectionHeader(T("Третье лицо", "Third person"));
    ToggleRow(T("Третье лицо", "Third person"), &cfg.viewThirdPerson, nullptr,
              FeatBindOf(cfg, FeatBind::ViewThirdPerson), ru);
    ImGui::BeginDisabled(!cfg.viewThirdPerson);
    {
        const char* modesRU[] = { "Переключение", "Удержание", "Всегда" };
        const char* modesEN[] = { "Toggle", "Hold", "Always" };
        const float gap = 4.f;
        const float bw = (ImGui::GetContentRegionAvail().x - gap * 2.f) / 3.f;
        for (int i = 0; i < 3; ++i) {
            const bool on = (cfg.viewThirdPersonMode == i);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.14f, 0.16f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.78f, 0.82f, 1.f));
            }
            ImGui::PushID(300 + i);
            if (ImGui::Button(ru ? modesRU[i] : modesEN[i], ImVec2(bw, 24.f * cfg.guiScale)))
                cfg.viewThirdPersonMode = i;
            ImGui::PopStyleColor(2);
            ImGui::PopID();
            if (i < 2) ImGui::SameLine(0.f, gap);
        }
    }
    if (cfg.viewThirdPersonMode != 2) {
        ImGui::TextUnformatted(T("Клавиша (VK-код, 0 = нет)", "Key (VK code, 0 = none)"));
        ImGui::SetNextItemWidth(160.f);
        ImGui::InputInt("##view_tp_key", &cfg.viewThirdPersonKey, 0, 0);
        cfg.viewThirdPersonKey = std::clamp(cfg.viewThirdPersonKey, 0, 255);
    }
    ToggleRow(T("Выключать в прицеле", "Off while scoped"), &cfg.viewThirdPersonScopedOff, nullptr,
              FeatBindOf(cfg, FeatBind::ViewScopedOff), ru);
    ImGui::EndDisabled();
}

void Renderer::DrawWorldCamera(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    SearchAnchor("world_view");
    SectionHeader(T("Камера и обзор", "Camera & view"));
    ToggleRow(T("Свой FOV", "Custom FOV"), &cfg.viewFovEnabled, nullptr,
              FeatBindOf(cfg, FeatBind::ViewFov), ru);
    ImGui::BeginDisabled(!cfg.viewFovEnabled);
    MinimalSliderInt("FOV", &cfg.viewFov, 60, 140);
    ImGui::EndDisabled();
    ToggleRow(T("Viewmodel (FOV/позиция)", "Viewmodel (FOV/offset)"), &cfg.viewmodelEnabled, nullptr,
              FeatBindOf(cfg, FeatBind::Viewmodel), ru);
    ImGui::BeginDisabled(!cfg.viewmodelEnabled);
    ImGui::TextUnformatted(T("FOV модели", "Viewmodel FOV"));
    ImGui::SetNextItemWidth(160.f);
    MinimalSliderFloat("##vm_fov", &cfg.viewmodelFov, 40.f, 120.f, "%.0f");
    ImGui::TextUnformatted("X");
    ImGui::SetNextItemWidth(160.f);
    MinimalSliderFloat("##vm_x", &cfg.viewmodelX, -20.f, 20.f, "%.1f");
    ImGui::TextUnformatted("Y");
    ImGui::SetNextItemWidth(160.f);
    MinimalSliderFloat("##vm_y", &cfg.viewmodelY, -20.f, 20.f, "%.1f");
    ImGui::TextUnformatted("Z");
    ImGui::SetNextItemWidth(160.f);
    MinimalSliderFloat("##vm_z", &cfg.viewmodelZ, -20.f, 20.f, "%.1f");
    ImGui::EndDisabled();
}

void Renderer::DrawEspWeapons(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    SectionHeader(T("ESP предметов", "Item ESP"));
    SearchAnchor("world_items");
    ToggleRow(T("Предметы на земле", "Dropped items"), &cfg.worldEspItems, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItems), ru);
    ImGui::Spacing();
    SectionHeader(T("Что показывать", "What to show"));
    ImGui::BeginDisabled(!cfg.worldEspItems);
    SearchAnchor("weapon_dropped");
    ToggleRow(T("Оружие", "Weapons"), &cfg.worldEspItemWeapons, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemWeapons), ru);
    ToggleRow(T("Гранаты", "Utility"), &cfg.worldEspItemUtility, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemUtility), ru);
    ToggleRow(T("C4", "C4"), &cfg.worldEspItemBomb, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemBomb), ru);
    ToggleRow(T("Наборы сапёра", "Defuse kits"), &cfg.worldEspItemKits, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemKits), ru);
    ToggleRow(T("Названия", "Names"), &cfg.worldEspItemNames, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemNames), ru);
    ToggleRow(T("Патроны", "Ammo"), &cfg.worldEspItemAmmo, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemAmmo), ru);
    ToggleRow(T("Иконки оружия", "Weapon icons"), &cfg.worldEspItemIcons, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemIcons), ru);
    ToggleRow(T("Рамка предмета", "Item box"), &cfg.worldEspItemBox, nullptr,
              FeatBindOf(cfg, FeatBind::WorldEspItemBox), ru);
    ImGui::TextUnformatted(T("Размер иконки", "Icon size"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##item_icon_size", &cfg.worldEspItemIconSize, 12.f, 48.f, "%.0f");
    ImGui::TextUnformatted(T("Размер текста", "Text size"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##item_text_size", &cfg.worldEspItemTextSize, 7.f, 24.f, "%.0f");
    ImGui::EndDisabled();
    ImGui::Spacing();
}

void Renderer::MaterialStylePicker(const char* id, int& style, bool ru) {
    const auto& names = ru ? MatChams::kMaterialNamesRU : MatChams::kMaterialNamesEN;
    style = std::clamp(style, 0, MatChams::kMaterialCount - 1);
    ImGui::PushID(id);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID frameId = ImGui::GetID("##opened_frame");
    const ImGuiID timeId = ImGui::GetID("##opened_time");
    ImGui::SetNextItemWidth(-1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.f * cfg.guiScale, 8.f * cfg.guiScale));
    if (ImGui::BeginCombo("##material", names[style])) {
        const int frame = ImGui::GetFrameCount();
        const float time = static_cast<float>(ImGui::GetTime());
        if (storage->GetInt(frameId, -2) != frame - 1) storage->SetFloat(timeId, time);
        storage->SetInt(frameId, frame);
        const float progress = UiMotion::EaseOutCubic((time - storage->GetFloat(timeId)) / 0.16f);
        const float alpha = ImGui::GetStyle().Alpha * (0.30f + 0.70f * progress);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::Dummy(ImVec2(0.f, (1.f - progress) * 4.f));
        for (int i = 0; i < MatChams::kMaterialCount; ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(names[i], style == i, 0, ImVec2(0.f, 26.f * cfg.guiScale))) style = i;
            if (style == i) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
}

void Renderer::DrawChamsPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float chAvail = ImGui::GetContentRegionAvail().x;
    const float previewW = std::clamp(chAvail * 0.30f, 170.f * cfg.guiScale, 260.f * cfg.guiScale);
    ImGui::BeginChild("##chams_left", ImVec2(-previewW - 8.f, 0), false);

    SearchAnchor("mat_chams_enable");
    SectionHeader(T("Material Chams", "Material Chams"));
    ToggleRow(T("Включить Material Chams", "Enable material chams"),
              &cfg.matChamsEnabled, nullptr, &cfg.bindChams, ru);
    {
        const std::string st = Silenzio::MatChams::Status();
        if (!Silenzio::MatChams::Available()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.70f, 0.30f, 1.f));
            ImGui::PopStyleColor();
        }
    }

    static int s_matGroup = 0;
    s_matGroup = std::clamp(s_matGroup, 0, 5);
    const char* grpRU[] = { "Враги", "Союзники", "Бомба", "Предметы", "Локальный", "Оружие" };
    const char* grpEN[] = { "Enemies", "Team", "Bomb", "Items", "Local", "Weapon" };
    const char* grpTipsRU[] = {
        "Противники: свои материалы для тела и оружия",
        "Союзники по команде",
        "Заложенная бомба C4",
        "Оружие, гранаты и предметы на земле",
        "Модель локального игрока (видна в третьем лице)",
        "Модель оружия от первого лица",
    };
    const char* grpTipsEN[] = {
        "Enemies: own materials for body and weapons",
        "Teammates",
        "Planted C4 bomb",
        "Dropped weapons, grenades and items",
        "Local player model (visible in third person)",
        "First-person weapon model",
    };
    const auto& matRU = MatChams::kMaterialNamesRU;
    const auto& matEN = MatChams::kMaterialNamesEN;

    ImGui::BeginDisabled(!cfg.matChamsEnabled);

    // ---- Target class picker: 2 rows of 3 cards with layer indicators ----
    SearchAnchor("mat_chams_groups");
    SectionHeader(T("Цели", "Targets"));
    {
        const float gap = 5.f;
        const float gw = (ImGui::GetContentRegionAvail().x - gap * 2.f) / 3.f;
        for (int g = 0; g < 6; ++g) {
            const auto& gc = cfg.matChams[g];
            const bool on = (s_matGroup == g);
            ImGui::PushID(200 + g);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.14f, 0.16f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.78f, 0.82f, 1.f));
            }
            const float bh = 34.f * cfg.guiScale;
            if (ImGui::Button(ru ? grpRU[g] : grpEN[g], ImVec2(gw, bh)))
                s_matGroup = g;
            ImGui::PopStyleColor(2);
            // Layer dots in the bottom-right corner: red = visible, purple = hidden.
            const ImVec2 mx = ImGui::GetItemRectMax();
            ImDrawList* gdl = ImGui::GetWindowDrawList();
            const float dy = mx.y - 6.f * cfg.guiScale;
            if (gc.visibleEnabled)
                gdl->AddCircleFilled(ImVec2(mx.x - 11.f * cfg.guiScale, dy), 2.8f * cfg.guiScale,
                                     IM_COL32(255, 255, 255, on ? 235 : 190), 10);
            if (gc.hiddenEnabled && g < 4)
                gdl->AddCircleFilled(ImVec2(mx.x - 20.f * cfg.guiScale, dy), 2.8f * cfg.guiScale,
                                     IM_COL32(0, 0, 0, on ? 140 : 90), 10);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", ru ? grpTipsRU[g] : grpTipsEN[g]);
            ImGui::PopID();
            if ((g % 3) != 2) ImGui::SameLine(0.f, gap);
        }
    }

    auto& mg = cfg.matChams[s_matGroup];
    const bool canHide = (s_matGroup < 4);

    ImGui::Spacing();
    SearchAnchor("mat_chams_visible");
    ImGui::TextUnformatted(T("Видимый слой", "Visible layer"));
    MaterialStylePicker("chams_vis_style", mg.visibleMaterial, ru);
    ToggleRow(T("Включить видимый слой", "Enable visible layer"), &mg.visibleEnabled, mg.visibleColor,
              FeatBindOf(cfg, ChamsVisibleBind(s_matGroup)), ru);

    SearchAnchor("mat_chams_hidden");
    ImGui::Spacing();
    ImGui::TextUnformatted(T("Слой за стенами", "Behind walls"));
    if (canHide) {
        MaterialStylePicker("chams_hid_style", mg.hiddenMaterial, ru);
        ToggleRow(T("Включить слой за стенами", "Enable behind walls"), &mg.hiddenEnabled, mg.hiddenColor,
                  FeatBindOf(cfg, ChamsHiddenBind(s_matGroup)), ru);
    } else {
        ImGui::BeginDisabled();
        MaterialStylePicker("chams_hid_style", mg.hiddenMaterial, ru);
        ToggleRow(T("Включить слой за стенами", "Enable behind walls"), &mg.hiddenEnabled, mg.hiddenColor,
                  FeatBindOf(cfg, ChamsHiddenBind(s_matGroup)), ru);
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();

    // ---- Outline glow moved from World ----
    ImGui::Spacing();
    ImGui::Separator();
    SearchAnchor("glow_outline");
    SectionHeader(T("Обводка (glow)", "Outline glow"));
    ToggleRow(T("Заложенная бомба", "Planted C4"), &cfg.glowBomb, nullptr,
              FeatBindOf(cfg, FeatBind::GlowBomb), ru);
    ToggleRow(T("Оружие и наборы", "Items & kits"), &cfg.glowItems, nullptr,
              FeatBindOf(cfg, FeatBind::GlowItems), ru);
    ToggleRow(T("Валяющиеся гранаты", "Ground utility"), &cfg.glowUtility, nullptr,
              FeatBindOf(cfg, FeatBind::GlowUtility), ru);
    ToggleRow(T("Упавшая C4", "Dropped C4"), &cfg.glowDroppedBomb, nullptr,
              FeatBindOf(cfg, FeatBind::GlowDroppedBomb), ru);
    ToggleRow(T("Брошенные гранаты", "Thrown grenades"), &cfg.glowThrown, nullptr,
              FeatBindOf(cfg, FeatBind::GlowThrown), ru);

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

    const float* tint = mg.visibleEnabled ? mg.visibleColor : mg.hiddenColor;
    float tr = tint[0], tg = tint[1], tb = tint[2];
    if (!cfg.matChamsEnabled || (!mg.visibleEnabled && !mg.hiddenEnabled)) {
        tr *= 0.30f; tg *= 0.30f; tb *= 0.30f;
    }
    chamsPreview.setMeshTint(tr, tg, tb);
    chamsPreview.setAutoRotate(false);
    chamsPreview.setSkeletonVisible(false);
    p3d::drawCharacterPreview("chams-preview-3d", chamsPreview, chamsTexture,
                              device_, ctx_, avail, 0.f, false);

    {
        const ImVec2 cmin = ImGui::GetItemRectMin();
        const ImVec2 cmax = ImGui::GetItemRectMax();
        const float cy = (cmin.y + cmax.y) * 0.52f;
        const float h  = (cmax.y - cmin.y);
        const ImU32 colSoft = IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 90);
        const int previewStyle = mg.visibleEnabled ? mg.visibleMaterial : mg.hiddenMaterial;
        if (previewStyle == Silenzio::MatChams::kMaterialGlow && cfg.matChamsEnabled) {
            const float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 3.2f);
            dl->AddCircle(ImVec2((cmin.x + cmax.x) * 0.5f, cy - h * 0.18f), 18.f + pulse * 8.f, colSoft, 32, 3.f);
        } else if (previewStyle == Silenzio::MatChams::kMaterialHologram && cfg.matChamsEnabled) {
            const float cx = (cmin.x + cmax.x) * 0.5f;
            dl->AddRect(ImVec2(cx - 34.f, cy - h * 0.32f), ImVec2(cx + 34.f, cy + h * 0.32f), colSoft, 6.f, 0, 1.2f);
        } else if (cfg.matChamsEnabled && mg.visibleEnabled) {
            dl->AddCircleFilled(ImVec2((cmin.x + cmax.x) * 0.5f, cy - h * 0.08f), h * 0.22f,
                                IM_COL32((int)(tint[0]*255), (int)(tint[1]*255), (int)(tint[2]*255), 30), 24);
        }
        char label[128];
        const int visStyle = std::clamp(mg.visibleMaterial, 0, MatChams::kMaterialCount - 1);
        const int hidStyle = std::clamp(mg.hiddenMaterial, 0, MatChams::kMaterialCount - 1);
        if (canHide && hidStyle != visStyle)
            std::snprintf(label, sizeof(label), "%s · %s / %s",
                          ru ? grpRU[s_matGroup] : grpEN[s_matGroup],
                          ru ? matRU[visStyle] : matEN[visStyle],
                          ru ? matRU[hidStyle] : matEN[hidStyle]);
        else
            std::snprintf(label, sizeof(label), "%s · %s",
                          ru ? grpRU[s_matGroup] : grpEN[s_matGroup],
                          ru ? matRU[visStyle] : matEN[visStyle]);
        dl->PushClipRect(cmin, cmax, true);
        dl->AddText(ImVec2(cmin.x + 8.f, cmin.y + 6.f), IM_COL32(230, 234, 240, 230), label);
        dl->PopClipRect();
    }

    ImGui::EndChild();
}

void Renderer::DrawWorldPreview(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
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
    const float t = (float)ImGui::GetTime();
    if (cfg.fxRain) {
        const ImU32 col = IM_COL32((int)(cfg.fxRainColor[0] * 255), (int)(cfg.fxRainColor[1] * 255),
                                   (int)(cfg.fxRainColor[2] * 255), 170);
        for (int i = 0; i < 26; ++i) {
            const float x = p0.x + 10.f + std::fmod((float)i * 37.3f + t * 60.f, std::max(20.f, pa.x - 20.f));
            const float y = p0.y + std::fmod((float)i * 53.7f + t * 190.f, std::max(20.f, pa.y - 30.f));
            dl->AddLine(ImVec2(x, y), ImVec2(x - 2.f, y + 10.f), col, 1.2f);
        }
    }
    if (cfg.fxSnow) {
        const ImU32 col = IM_COL32((int)(cfg.fxSnowColor[0] * 255), (int)(cfg.fxSnowColor[1] * 255),
                                   (int)(cfg.fxSnowColor[2] * 255), 200);
        for (int i = 0; i < 22; ++i) {
            const float x = p0.x + 12.f + std::fmod((float)i * 41.7f + std::sin(t + i) * 12.f, std::max(20.f, pa.x - 24.f));
            const float y = p0.y + std::fmod((float)i * 47.3f + t * 28.f, std::max(20.f, pa.y - 24.f));
            dl->AddCircleFilled(ImVec2(x, y), 1.7f, col, 6);
        }
    }
    if (cfg.fxSparks) {
        const ImU32 col = IM_COL32((int)(cfg.fxSparksColor[0] * 255), (int)(cfg.fxSparksColor[1] * 255),
                                   (int)(cfg.fxSparksColor[2] * 255), 210);
        for (int i = 0; i < 14; ++i) {
            const float x = p0.x + 14.f + std::fmod((float)i * 67.1f, std::max(20.f, pa.x - 28.f));
            const float y = p1.y - 18.f - std::fmod((float)i * 19.3f + t * 24.f, std::max(20.f, pa.y * 0.5f));
            dl->AddCircleFilled(ImVec2(x, y), 1.4f, col, 5);
        }
    }
    if (cfg.killEffects) {
        const ImU32 col = IM_COL32((int)(cfg.hitmarkerKillColor[0] * 255),
                                   (int)(cfg.hitmarkerKillColor[1] * 255),
                                   (int)(cfg.hitmarkerKillColor[2] * 255), 210);
        const float pulse = 0.5f + 0.5f * std::sin(t * 2.6f);
        dl->AddCircle(ImVec2(cx, p0.y + pa.y * 0.45f), 16.f + pulse * 10.f, col, 32, 2.2f);
        dl->AddCircle(ImVec2(cx, p0.y + pa.y * 0.45f), 26.f + pulse * 16.f,
                      IM_COL32((int)(cfg.hitmarkerKillColor[0] * 255),
                               (int)(cfg.hitmarkerKillColor[1] * 255),
                               (int)(cfg.hitmarkerKillColor[2] * 255), 90), 32, 1.4f);
    }
    if (!cfg.fxRain && !cfg.fxSnow && !cfg.fxSparks && !cfg.killEffects) {
        const char* off = T("эффекты выключены", "effects off");
        const ImVec2 ts = ImGui::CalcTextSize(off);
        dl->AddText(ImVec2(cx - ts.x * 0.5f, p0.y + pa.y * 0.5f - ts.y * 0.5f),
                    IM_COL32(150, 150, 158, 220), off);
    }
    ImGui::Dummy(pa);
}

void Renderer::DrawWorldPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };

    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap   = 6.f;
    const float previewW = std::clamp(avail * 0.30f, 170.f * cfg.guiScale, 260.f * cfg.guiScale);
    const float c0 = (std::max)(170.f * cfg.guiScale, avail - previewW - gap);

    ImGui::BeginChild("##world_controls", ImVec2(c0, 0), true);
    DrawWorldCamera(ru);
    SearchAnchor("world_weather");
    SectionHeader(T("Погода", "Weather"));
    ToggleRow(T("Дождь", "Rain"), &cfg.fxRain, cfg.fxRainColor,
              FeatBindOf(cfg, FeatBind::FxRain), ru);
    ToggleRow(T("Снег", "Snow"), &cfg.fxSnow, cfg.fxSnowColor,
              FeatBindOf(cfg, FeatBind::FxSnow), ru);
    ToggleRow(T("Искры / пыль", "Sparks / dust"), &cfg.fxSparks, cfg.fxSparksColor,
              FeatBindOf(cfg, FeatBind::FxSparks), ru);
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat(T("Сила FX", "FX strength"), &cfg.fxIntensity, 0.1f, 1.f, "%.2f");

    auto NameCombo = [&](const char* id, int* idx, const std::vector<const char*>& names) {
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(-1.f);
        const int n = static_cast<int>(names.size());
        if (n <= 0) { ImGui::PopID(); return; }
        if (*idx < 0 || *idx >= n) *idx = 0;
        if (ImGui::BeginCombo("##namecombo", names[*idx])) {
            for (int i = 0; i < n; ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(names[i], *idx == i)) *idx = i;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    };

    SearchAnchor("world_killfx");
    SectionHeader(T("Эффекты", "Effects"));
    ToggleRow(T("Эффекты убийства", "Kill effects"), &cfg.killEffects, nullptr,
              FeatBindOf(cfg, FeatBind::KillEffects), ru);
    ImGui::BeginDisabled(!cfg.killEffects);
    NameCombo("killfx_combo", &cfg.killEffect, Silenzio::KillFx::Names());
    if (Silenzio::KillFx::Floats(cfg.killEffect)) {
        ImGui::TextUnformatted(T("Гравитация (визуал)", "Gravity (visual)"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##killfx_gravity", &cfg.killEffectGravity, -1.f, 1.f, "%.2f");
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    SearchAnchor("world_selfaura");
    ToggleRow(T("Аура вокруг себя", "Self aura"), &cfg.selfEffect, nullptr,
              FeatBindOf(cfg, FeatBind::SelfEffect), ru);
    ImGui::BeginDisabled(!cfg.selfEffect);
    NameCombo("selfaura_combo", &cfg.selfEffectIndex, Silenzio::KillFx::SelfNames());
    ImGui::EndDisabled();

    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    ImGui::BeginChild("##world_preview", ImVec2(0, 0), true);
    DrawWorldPreview(ru);
    ImGui::EndChild();
}

namespace {

struct HudPalette {
    ImU32 bg, bgGlass, border, borderGlass, text, dim, accent, danger;
};

HudPalette MakeHudPalette(const OverlayConfig& cfg) {
    HudPalette p;
    const float ar = cfg.accentColor[0], ag = cfg.accentColor[1], ab = cfg.accentColor[2];
    p.bg = IM_COL32(12, 16, 17, 224);
    p.bgGlass = IM_COL32(20, 28, 29, 190);
    p.border = IM_COL32(237, 242, 241, 30);
    p.borderGlass = IM_COL32(237, 242, 241, 46);
    p.text = IM_COL32(237, 242, 241, 245);
    p.dim = IM_COL32(160, 176, 173, 225);
    p.accent = IM_COL32(static_cast<int>(ar * 255.f), static_cast<int>(ag * 255.f),
                        static_cast<int>(ab * 255.f), 255);
    p.danger = IM_COL32(229, 72, 77, 255);
    return p;
}

void DrawHudCardBack(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const OverlayConfig& cfg,
                     const HudPalette& pal, bool editMode, bool hot) {
    const float rounding = 10.f;
    // Soft neutral shadow under the card (kept subtle; no coloured glow).
    dl->AddRectFilled(ImVec2(mn.x, mn.y + 2.f), ImVec2(mx.x, mx.y + 4.f),
                      IM_COL32(0, 0, 0, 48), rounding);
    if (FeatGate(cfg, FeatBind::HudLiquidGlass, cfg.hudLiquidGlass)) {
        dl->AddRectFilled(mn, mx, pal.bgGlass, rounding);
        dl->AddRect(mn, mx, pal.borderGlass, rounding, 1.f, 0);
    } else {
        dl->AddRectFilled(mn, mx, pal.bg, rounding);
        dl->AddRect(mn, mx, pal.border, rounding, 1.f, 0);
    }
    if (editMode) {
        const ImU32 frame = hot ? pal.accent
            : IM_COL32(static_cast<int>(cfg.accentColor[0] * 255.f),
                       static_cast<int>(cfg.accentColor[1] * 255.f),
                       static_cast<int>(cfg.accentColor[2] * 255.f), 120);
        dl->AddRect(mn, mx, frame, rounding, hot ? 1.8f : 1.1f, 0);
        const ImU32 handle = IM_COL32(240, 242, 246, hot ? 230 : 165);
        const float hr = 2.3f;
        dl->AddCircleFilled(ImVec2(mn.x, mn.y), hr, handle, 10);
        dl->AddCircleFilled(ImVec2(mx.x, mn.y), hr, handle, 10);
        dl->AddCircleFilled(ImVec2(mn.x, mx.y), hr, handle, 10);
        dl->AddCircleFilled(ImVec2(mx.x, mx.y), hr, handle, 10);
    }
}

bool HudDragCard(OverlayConfig& cfg, int elem, float& x, float& y, float w, float h,
                 int screenW, int screenH, bool menuOpen,
                 int& dragElem, float& dragOffX, float& dragOffY,
                 float menuX, float menuY, float menuW, float menuH,
                 const ImVec2& mouse, bool mouseDown, bool mouseClicked) {
    if (!menuOpen) {
        if (dragElem == elem) dragElem = -1;
        return false;
    }
    const bool inMenu = menuW > 0.f && mouse.x >= menuX && mouse.y >= menuY &&
                        mouse.x <= menuX + menuW && mouse.y <= menuY + menuH;
    if (dragElem < 0 && mouseClicked && !inMenu &&
        mouse.x >= x && mouse.y >= y && mouse.x <= x + w && mouse.y <= y + h) {
        dragElem = elem;
        dragOffX = mouse.x - x;
        dragOffY = mouse.y - y;
    }
    bool hot = false;
    if (dragElem == elem) {
        hot = true;
        if (mouseDown) {
            const float nx = mouse.x - dragOffX;
            const float ny = mouse.y - dragOffY;
            SetHudPosFromPixels(cfg.hudLayout[elem], nx, ny, w, h, screenW, screenH);
            HudPixelPos(cfg.hudLayout[elem], w, h, screenW, screenH, x, y);
        } else {
            dragElem = -1;
        }
    } else if (!inMenu && mouse.x >= x && mouse.y >= y && mouse.x <= x + w && mouse.y <= y + h) {
        hot = true;
    }
    return hot;
}

} // namespace

void Renderer::DrawHudPanel(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap = 6.f;
    const float previewW = std::clamp(avail * 0.34f, 190.f * gs, 300.f * gs);
    const float c0 = (std::max)(220.f * gs, avail - previewW - gap);

    ImGui::BeginChild("##hud_left_col", ImVec2(c0, 0), true);
    SectionHeader(T("HUD", "HUD"));

    SearchAnchor("hud_watermark");
    ToggleRow(T("Watermark", "Watermark"), &cfg.showWatermark, nullptr,
              FeatBindOf(cfg, FeatBind::ShowWatermark), ru);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##hud_wm_nick", T("Ник для watermark", "Watermark nick"),
                             cfg.watermarkNick, sizeof(cfg.watermarkNick));

    ImGui::Spacing();
    SearchAnchor("hud_binds");
    ToggleRow(T("Bind HUD", "Bind HUD"), &cfg.showBindsHud, nullptr,
              FeatBindOf(cfg, FeatBind::ShowBindsHud), ru);

    ImGui::Spacing();
    SearchAnchor("hud_bomb");
    const bool bombOk = BombTimerRuntime::OffsetsConfirmed();
    ImGui::BeginDisabled(!bombOk);
    ToggleRow(T("Таймер бомбы", "Bomb timer"), &cfg.showBombTimer, nullptr,
              FeatBindOf(cfg, FeatBind::ShowBombTimer), ru);
    ImGui::EndDisabled();
    if (!bombOk) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.70f, 0.30f, 1.f));
        ImGui::TextWrapped("%s", T("Недоступно: нет подтверждённых оффсетов",
                                   "Unavailable: no verified offsets"));
        ImGui::PopStyleColor();
    } else 

    ImGui::Spacing();
    SearchAnchor("hud_spectators");
    ToggleRow(T("Список наблюдателей", "Spectator list"), &cfg.spectatorList, nullptr,
              FeatBindOf(cfg, FeatBind::SpectatorList), ru);

    ImGui::Spacing();
    SearchAnchor("hud_glass");
    ToggleRow(T("Liquid Glass", "Liquid Glass"), &cfg.hudLiquidGlass, nullptr,
              FeatBindOf(cfg, FeatBind::HudLiquidGlass), ru);

    ImGui::Spacing();
    SearchAnchor("world_crosshair");
    SectionHeader(T("Прицел", "Crosshair"));
    ToggleRow(T("Кастом прицел", "Custom crosshair"), &cfg.crosshairCustom, cfg.crosshairColor,
              FeatBindOf(cfg, FeatBind::CrosshairCustom), ru);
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
    ToggleRow(T("Прицел на снайперках", "Sniper crosshair"), &cfg.crosshairSniper);

    ImGui::Spacing();
    SearchAnchor("world_hitmarker");
    SectionHeader(T("Бой", "Combat"));
    ToggleRow(T("Хитмаркер", "Hitmarker"), &cfg.hitmarker, nullptr,
              FeatBindOf(cfg, FeatBind::Hitmarker), ru);
    ImGui::BeginDisabled(!cfg.hitmarker);
    ToggleRow(T("Мир (3D)", "World (3D)"), &cfg.hitmarkerWorld, nullptr,
              FeatBindOf(cfg, FeatBind::HitmarkerWorld), ru);
    ToggleRow(T("Урон текстом", "Damage text"), &cfg.hitmarkerDamage, nullptr,
              FeatBindOf(cfg, FeatBind::HitmarkerDamage), ru);
    ImGui::TextUnformatted(T("Длительность, с", "Duration, s"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##hm_dur", &cfg.hitmarkerDuration, 0.1f, 2.f, "%.2f");
    ImGui::TextUnformatted(T("Размер", "Size"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##hm_size", &cfg.hitmarkerSize, 2.f, 40.f, "%.0f");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Цвет попадания", "Hit color"));
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::ColorEdit4("##hm_col", cfg.hitmarkerColor,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview);
    ImGui::PopStyleVar();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Цвет килла", "Kill color"));
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));
    ImGui::ColorEdit4("##hm_kcol", cfg.hitmarkerKillColor,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview);
    ImGui::PopStyleVar();
    ImGui::EndDisabled();

    ImGui::Spacing();
    SearchAnchor("hud_velocity");
    SectionHeader(T("Виджеты оверлея", "Overlay widgets"));
    ToggleRow(T("График скорости", "Velocity graph"), &cfg.velocityGraph, nullptr,
              FeatBindOf(cfg, FeatBind::VelocityGraph), ru);
    ImGui::BeginDisabled(!cfg.velocityGraph);
    ImGui::TextUnformatted(T("Частота опроса, Гц", "Sample rate, Hz"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##vg_rate", &cfg.velocitySampleRate, 5, 60);
    ImGui::TextUnformatted(T("Длина истории, с", "History length, s"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##vg_len", &cfg.velocitySampleLength, 1.f, 10.f, "%.1f");
    ImGui::EndDisabled();

    SearchAnchor("hud_radar_overlay");
    ToggleRow(T("Радар-оверлей", "Radar overlay"), &cfg.radarOverlay, nullptr,
              FeatBindOf(cfg, FeatBind::RadarOverlay), ru);
    ImGui::BeginDisabled(!cfg.radarOverlay);
    ToggleRow(T("Без вращения", "No rotation"), &cfg.radarOverlayNoRotate, nullptr,
              FeatBindOf(cfg, FeatBind::RadarOverlayNoRotate), ru);
    ToggleRow(T("Показывать союзников", "Show teammates"), &cfg.radarOverlayTeam, nullptr,
              FeatBindOf(cfg, FeatBind::RadarOverlayTeam), ru);
    ImGui::TextUnformatted(T("Дистанция", "Range"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##ro_range", &cfg.radarOverlayRange, 500.f, 4000.f, "%.0f");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("Перетаскивайте виджеты мышью при открытом меню.",
                                  "Drag the widgets with the mouse while the menu is open."));
    if (ImGui::Button(T("Сбросить позиции виджетов", "Reset widget positions"), ImVec2(-1.f, 28.f * gs))) {
        cfg.velocityPosX = 40.f;  cfg.velocityPosY = 40.f;
        cfg.radarPosX = 300.f;    cfg.radarPosY = 40.f;
        PushToast(T("Позиции виджетов сброшены", "Widget positions reset"), 1.6f);
    }

    ImGui::Spacing();
    SearchAnchor("hud_layout");
    if (ImGui::Button(T("Сбросить раскладку HUD", "Reset HUD layout"), ImVec2(-1.f, 30.f * gs))) {
        ResetHudLayout(cfg.hudLayout);
        ClampHudLayout(cfg.hudLayout);
        PushToast(T("Раскладка HUD сброшена", "HUD layout reset"), 1.6f);
    }
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    ImGui::BeginChild("##hud_prev", ImVec2(0, 0), true);
    ImGui::PushFont(fontBold_);
    ImGui::TextUnformatted(T("Превью HUD", "HUD preview"));
    ImGui::PopFont();
    ImGui::Separator();

    ImVec2 pa = ImGui::GetContentRegionAvail();
    if (pa.x < 100.f) pa.x = 100.f;
    if (pa.y < 180.f) pa.y = 180.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + pa.x, p0.y + pa.y);
    dl->AddRectFilled(p0, p1, IM_COL32(24, 25, 30, 255), 8.f);
    dl->AddRect(p0, p1, IM_COL32(52, 56, 64, 255), 8.f, 1.f, 0);

    const HudPalette pal = MakeHudPalette(cfg);
    const float fsm = 11.f * gs;
    auto miniCard = [&](int elem, const char* title, const char* line, bool enabled) {
        if (!enabled) return;
        const ImVec2 ts = HudTextSize(fontBold_, fsm, title);
        const ImVec2 ls = HudTextSize(fontBody_, fsm, line);
        const float w = (std::max)(ts.x, ls.x) + 18.f * gs;
        const float h = ts.y + ls.y + 16.f * gs;
        const float nx = cfg.hudLayout[elem].nx;
        const float ny = cfg.hudLayout[elem].ny;
        const float cx = p0.x + 4.f + nx * (std::max)(1.f, pa.x - w - 8.f);
        const float cy = p0.y + 4.f + ny * (std::max)(1.f, pa.y - h - 8.f);
        DrawHudCardBack(dl, ImVec2(cx, cy), ImVec2(cx + w, cy + h), cfg, pal, false, false);
        dl->AddText(fontBold_, fsm, ImVec2(cx + 9.f * gs, cy + 7.f * gs), pal.text, title);
        dl->AddText(fontBody_, fsm, ImVec2(cx + 9.f * gs, cy + 9.f * gs + ts.y), pal.dim, line);
    };
    char wmSample[110];
    std::snprintf(wmSample, sizeof(wmSample), "SILENZIO | %s | 145 FPS",
                  cfg.watermarkNick[0] ? cfg.watermarkNick : "player");
    miniCard(HudElemWatermark, "Watermark", wmSample, cfg.showWatermark);
    miniCard(HudElemBinds, "Bind HUD", T("ЛКМ · Зажатие · активен", "LMB · Hold · active"), cfg.showBindsHud);
    miniCard(HudElemBombTimer, "Bomb", bombOk ? "0:05.3" : T("недоступно", "unavailable"),
             cfg.showBombTimer && bombOk);
    miniCard(HudElemSpectators, T("Наблюдатели", "Spectators"), "> player1", cfg.spectatorList);
    ImGui::Dummy(pa);
    ImGui::EndChild();
}

void Renderer::DrawHudLayer() {
    const bool ru = (cfg.lang == 0);
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const int sw = (width_ > 0) ? width_ : static_cast<int>(disp.x);
    const int sh = (height_ > 0) ? height_ : static_cast<int>(disp.y);
    if (sw <= 0 || sh <= 0) return;

    const HudPalette pal = MakeHudPalette(cfg);
    const bool menuOpen = cfg.showMenu;
    // While the menu is open, HUD elements are only previewed inside the HUD
    // tab (Visual -> HUD); on every other tab they are hidden. In game (menu
    // closed) the HUD stays visible as usual.
    if (menuOpen && !(cfg.activeTab == 1 && cfg.visualSubTab == 4)) {
        hudDragElem_ = -1;
        return;
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool mouseClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    if (menuOpen && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        hudDragElem_ = -1;
    }
    if (!menuOpen) hudDragElem_ = -1;

    // --- Watermark ---------------------------------------------------------
    if (FeatGate(cfg, FeatBind::ShowWatermark, cfg.showWatermark)) {
        const float fs = 15.f * gs;
        char timeBuf[16];
        {
            time_t now = time(nullptr);
            tm t;
            localtime_s(&t, &now);
            std::snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
        }
        char line[192];
        std::snprintf(line, sizeof(line), "SILENZIO  |  %s  |  FPS %.0f  |  ping %d  |  %s",
            cfg.watermarkNick[0] ? cfg.watermarkNick : "player",
            ImGui::GetIO().Framerate, 0, timeBuf);
        const ImVec2 ts = HudTextSize(fontBold_, fs, line);
        const float padX = 10.f * gs, padY = 6.f * gs;
        const float w = ts.x + padX * 2.f;
        const float h = ts.y + padY * 2.f;
        float x = 0.f, y = 0.f;
        HudPixelPos(cfg.hudLayout[HudElemWatermark], w, h, sw, sh, x, y);
        const bool hot = HudDragCard(cfg, HudElemWatermark, x, y, w, h, sw, sh, menuOpen,
                                     hudDragElem_, hudDragOffX_, hudDragOffY_,
                                     menuRectX_, menuRectY_, menuRectW_, menuRectH_,
                                     mouse, mouseDown, mouseClicked);
        if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        DrawHudCardBack(dl, ImVec2(x, y), ImVec2(x + w, y + h), cfg, pal, menuOpen, hot);
        dl->AddText(fontBold_, fs, ImVec2(x + padX, y + padY), pal.accent, "SILENZIO");
        const float brandW = HudTextSize(fontBold_, fs, "SILENZIO").x;
        dl->AddText(fontBold_, fs, ImVec2(x + padX + brandW, y + padY), pal.text, line + 8);
    }

    // --- Bind HUD ----------------------------------------------------------
    if (FeatGate(cfg, FeatBind::ShowBindsHud, cfg.showBindsHud)) {
        auto rows = Binds::BuildHudBindRows(cfg, ru);
        if (!rows.empty()) {
            const float fs = 13.5f * gs;
            const float textH = HudTextSize(fontBody_, fs, "Ag").y;
            const float rowH = (std::max)(textH + 4.f * gs, 20.f * gs);
            const float padX = 10.f * gs, padY = 6.f * gs;
            const float dotW = 12.f * gs;
            const float colGap = 12.f * gs;
            float nameW = HudTextSize(fontBold_, fs, "Binds").x;
            float keyW = 0.f, modeW = 0.f;
            for (const auto& r : rows) {
                nameW = (std::max)(nameW, HudTextSize(fontBody_, fs, r.name.c_str()).x);
                keyW = (std::max)(keyW, HudTextSize(fontBody_, fs, r.key.c_str()).x);
                modeW = (std::max)(modeW, HudTextSize(fontBody_, fs, r.mode.c_str()).x);
            }
            const float w = padX * 2.f + dotW + nameW + colGap + keyW + colGap + modeW;
            const float h = padY * 2.f + rowH * (1.f + static_cast<float>(rows.size())) + 2.f * gs;
            float x = 0.f, y = 0.f;
            HudPixelPos(cfg.hudLayout[HudElemBinds], w, h, sw, sh, x, y);
            const bool hot = HudDragCard(cfg, HudElemBinds, x, y, w, h, sw, sh, menuOpen,
                                         hudDragElem_, hudDragOffX_, hudDragOffY_,
                                         menuRectX_, menuRectY_, menuRectW_, menuRectH_,
                                         mouse, mouseDown, mouseClicked);
            if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            DrawHudCardBack(dl, ImVec2(x, y), ImVec2(x + w, y + h), cfg, pal, menuOpen, hot);
            float ty = y + padY;
            dl->AddText(fontBold_, fs, ImVec2(x + padX + dotW, ty), pal.accent, "Binds");
            ty += rowH;
            for (const auto& r : rows) {
                const float cy = ty + rowH * 0.5f;
                const float dotX = x + padX + dotW * 0.5f;
                if (r.active) {
                    dl->AddCircleFilled(ImVec2(dotX, cy), 3.2f * gs, pal.accent, 12);
                    dl->AddCircle(ImVec2(dotX, cy), 5.4f * gs,
                        ImGui::ColorConvertFloat4ToU32(ImVec4(cfg.accentColor[0], cfg.accentColor[1],
                                                              cfg.accentColor[2], 0.35f)),
                        16, 1.2f * gs, 0);
                } else {
                    dl->AddCircleFilled(ImVec2(dotX, cy), 2.5f * gs, IM_COL32(112, 118, 128, 190), 10);
                }
                const float tx = x + padX + dotW;
                const float lineY = ty + (rowH - textH) * 0.5f;
                dl->AddText(fontBody_, fs, ImVec2(tx, lineY), r.active ? pal.text : pal.dim, r.name.c_str());
                dl->AddText(fontBody_, fs, ImVec2(tx + nameW + colGap, lineY),
                            r.active ? pal.accent : pal.dim, r.key.c_str());
                dl->AddText(fontBody_, fs, ImVec2(tx + nameW + colGap + keyW + colGap, lineY),
                            pal.dim, r.mode.c_str());
                ty += rowH;
            }
        }
    }

    // --- Bomb timer (C_PlantedC4 layout from cs2-dumper 2026-12-08) ---------
    if (FeatGate(cfg, FeatBind::ShowBombTimer, cfg.showBombTimer) && BombTimerRuntime::OffsetsConfirmed()) {
        const BombTimer::Status st = BombTimer::Evaluate(BombTimerRuntime::g_input);
        if (st.valid && st.state != BombTimer::State::Absent) {
            char timeBuf[24];
            BombTimer::FormatTime(st.remaining, timeBuf, sizeof(timeBuf));
            const bool defusing = (st.state == BombTimer::State::Defusing);
            const bool defused  = (st.state == BombTimer::State::Defused);
            const bool exploded = (st.state == BombTimer::State::Exploded);
            const char* iconSlug = defusing ? "defuser"
                                 : ((exploded || defused) ? "c4" : "planted_c4");
            const char* title = T("ТАЙМЕР БОМБЫ", "BOMB TIMER");
            const char* siteText = BombTimer::SiteLabel(st.bombSite, ru);
            char status[96];
            if (exploded)
                std::snprintf(status, sizeof(status), "%s", T("ВЗРЫВ", "EXPLODED"));
            else if (defused)
                std::snprintf(status, sizeof(status), "%s", T("РАЗМИНИРОВАНО", "DEFUSED"));
            else if (defusing && st.defuseWillFail)
                std::snprintf(status, sizeof(status), "%s", T("НЕ УСПЕЕТ", "DEFUSE FAILS"));
            else if (defusing)
                std::snprintf(status, sizeof(status), "%s", T("РАЗМИНИРОВАНИЕ", "DEFUSING"));
            else
                std::snprintf(status, sizeof(status), "%s", T("БОМБА", "BOMB"));

            const float fsTitle = 10.5f * gs;
            const float fsTime = 21.f * gs;
            const float fsStatus = 10.5f * gs;
            const float barH = 3.5f * gs;
            const float padX = 11.f * gs, padY = 7.f * gs, colGap = 9.f * gs;
            UiIcons::Texture* iconTex = LoadUiIconTexture(device_, iconSlug);
            float iconH = 30.f * gs;
            float iconW = iconTex ? iconH * iconTex->aspect() : 22.f * gs;
            const float maxIconW = 42.f * gs;
            if (iconW > maxIconW) { iconW = maxIconW; if (iconTex) iconH = iconW / iconTex->aspect(); }
            const ImVec2 timeSz = HudTextSize(fontBold_, fsTime, timeBuf);
            const ImVec2 titleSz = HudTextSize(fontBody_, fsTitle, title);
            const ImVec2 statusSz = HudTextSize(fontBody_, fsStatus, status);
            const ImVec2 siteSz = siteText[0]
                ? HudTextSize(fontBold_, 10.f * gs, siteText)
                : ImVec2(0.f, 0.f);
            const float sitePadX = 6.f * gs;
            const float siteGap = 6.f * gs;
            const float siteBlockW = siteText[0] ? siteSz.x + sitePadX * 2.f : 0.f;
            const float titleLineW = titleSz.x + (siteText[0] ? siteGap + siteBlockW : 0.f);
            const float barW = (std::max)({ 150.f * gs, timeSz.x, titleLineW });
            const float textH = titleSz.y + timeSz.y + 3.f * gs + barH;
            const float w = padX * 2.f + iconW + colGap + barW;
            const float h = padY * 2.f + (std::max)(iconH, textH);
            float x = 0.f, y = 0.f;
            HudPixelPos(cfg.hudLayout[HudElemBombTimer], w, h, sw, sh, x, y);
            const bool hot = HudDragCard(cfg, HudElemBombTimer, x, y, w, h, sw, sh, menuOpen,
                                         hudDragElem_, hudDragOffX_, hudDragOffY_,
                                         menuRectX_, menuRectY_, menuRectW_, menuRectH_,
                                         mouse, mouseDown, mouseClicked);
            if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            DrawHudCardBack(dl, ImVec2(x, y), ImVec2(x + w, y + h), cfg, pal, menuOpen, hot);

            const ImU32 mainCol = st.lowTime ? pal.danger
                                 : (defusing ? pal.accent : (exploded ? pal.danger : pal.text));
            const ImU32 subCol = st.lowTime ? pal.danger : pal.dim;
            DrawUiIcon(dl, device_, iconSlug, ImVec2(x + padX, y + (h - iconH) * 0.5f),
                       iconH, mainCol);
            const float tx = x + padX + iconW + colGap;
            dl->AddText(fontBody_, fsTitle, ImVec2(tx, y + padY), subCol, title);
            if (siteText[0]) {
                // Plant site badge (A/B) next to the title.
                const float bx0 = tx + titleSz.x + siteGap;
                const float by0 = y + padY - 1.f * gs;
                const ImVec2 bp0(bx0, by0);
                const ImVec2 bp1(bx0 + siteBlockW, by0 + siteSz.y + 2.f * gs);
                const ImU32 badgeBg = ImGui::ColorConvertFloat4ToU32(ImVec4(
                    cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2],
                    st.lowTime ? 0.30f : 0.20f));
                dl->AddRectFilled(bp0, bp1, badgeBg, 4.f);
                dl->AddRect(bp0, bp1, mainCol, 4.f, 0, 1.f);
                dl->AddText(fontBold_, 10.f * gs,
                            ImVec2(bx0 + sitePadX, by0 + 1.f * gs), mainCol, siteText);
            }
            const float timeY = y + padY + titleSz.y;
            dl->AddText(fontBold_, fsTime, ImVec2(tx, timeY), mainCol, timeBuf);
            dl->AddText(fontBody_, fsStatus,
                        ImVec2(tx + barW - statusSz.x, timeY + (timeSz.y - statusSz.y) * 0.5f),
                        subCol, status);
            const float barY = timeY + timeSz.y + 2.f * gs;
            const float barX0 = tx, barX1 = tx + barW;
            dl->AddRectFilled(ImVec2(barX0, barY), ImVec2(barX1, barY + barH),
                              IM_COL32(255, 255, 255, 34), barH * 0.5f);
            float frac = 0.f;
            if (defused) frac = 1.f;
            else if (exploded) frac = 0.f;
            else frac = std::clamp(static_cast<float>(st.remaining / (defusing ? 10.0 : 40.0)), 0.f, 1.f);
            if (frac > 0.01f) {
                dl->AddRectFilled(ImVec2(barX0, barY),
                                  ImVec2(barX0 + (barX1 - barX0) * frac, barY + barH),
                                  st.lowTime ? pal.danger : pal.accent, barH * 0.5f);
            }
        }
    }

    // --- Spectators --------------------------------------------------------
    if (FeatGate(cfg, FeatBind::SpectatorList, cfg.spectatorList) && (!Spectators::g_names.empty() || menuOpen)) {
        const float fs = 13.5f * gs;
        const float textH = HudTextSize(fontBody_, fs, "Ag").y;
        const float rowH = (std::max)(textH + 4.f * gs, 19.f * gs);
        const float padX = 10.f * gs, padY = 6.f * gs;
        char title[72];
        std::snprintf(title, sizeof(title), "%s (%d)", T("Наблюдатели", "Spectators"),
                      static_cast<int>(Spectators::g_names.size()));
        float w = HudTextSize(fontBold_, fs, title).x;
        for (const auto& s : Spectators::g_names)
            w = (std::max)(w, HudTextSize(fontBody_, fs, s.c_str()).x + 12.f * gs);
        w += padX * 2.f;
        const int rows = (std::max)(1, static_cast<int>(Spectators::g_names.size()));
        const float h = padY * 2.f + rowH * (1.f + static_cast<float>(rows)) + 2.f * gs;
        float x = 0.f, y = 0.f;
        HudPixelPos(cfg.hudLayout[HudElemSpectators], w, h, sw, sh, x, y);
        const bool hot = HudDragCard(cfg, HudElemSpectators, x, y, w, h, sw, sh, menuOpen,
                                     hudDragElem_, hudDragOffX_, hudDragOffY_,
                                     menuRectX_, menuRectY_, menuRectW_, menuRectH_,
                                     mouse, mouseDown, mouseClicked);
        if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        DrawHudCardBack(dl, ImVec2(x, y), ImVec2(x + w, y + h), cfg, pal, menuOpen, hot);
        float ty = y + padY;
        dl->AddText(fontBold_, fs, ImVec2(x + padX, ty), pal.accent, title);
        ty += rowH;
        if (Spectators::g_names.empty()) {
            dl->AddText(fontBody_, fs, ImVec2(x + padX, ty), pal.dim, "—");
        } else {
            for (const auto& s : Spectators::g_names) {
                const float lineY = ty + (rowH - textH) * 0.5f;
                dl->AddText(fontBody_, fs, ImVec2(x + padX, lineY), pal.danger, ">");
                dl->AddText(fontBody_, fs, ImVec2(x + padX + 12.f * gs, lineY), pal.text, s.c_str());
                ty += rowH;
            }
        }
    }
}

void Renderer::DrawTabVisual(bool ru) {
    cfg.visualSubTab = std::clamp(cfg.visualSubTab, 0, 4);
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f * cfg.guiScale, 12.f * cfg.guiScale));
        ImGui::BeginChild("##vis_left", ImVec2(-previewW - 8.f, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar();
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
}

void Renderer::DrawTabStudio(bool ru) {
    Studio::DrawPage(*this, ru);
}

void Renderer::DrawTabMisc(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    cfg.miscSubTab = SanitizeMiscSubTab(cfg.miscSubTab);
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap = 6.f;
    const float c0 = (avail - gap) * 0.5f;

    if (cfg.miscSubTab == static_cast<int>(MiscGroup::Movement)) {
        ImGui::BeginChild("##misc_move_jump", ImVec2(c0, 0), true);
        SearchAnchor("misc_bhop");
        SectionHeader(T("Прыжок", "Jump"));
        ToggleRow(T("Банихоп", "Bunny hop"), &cfg.bhop, nullptr, &cfg.bindBhop, ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Удерживает прыжок на земле и отпускает в воздухе — каждый прыжок новым нажатием",
                "Holds jump on the ground and releases in the air — a fresh press on every landing"));
        SearchAnchor("misc_strafe");
        ToggleRow(T("Автострейф", "Air strafe"), &cfg.autoStrafe, nullptr,
                  FeatBindOf(cfg, FeatBind::AutoStrafe), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "В воздухе поджимает A/D в сторону, выравнивая полёт по взгляду (внешний ввод)",
                "In the air holds A/D toward the view to straighten flight (external input)"));
        SearchAnchor("misc_jumpbug");
        ToggleRow(T("Jump bug", "Jump bug"), &cfg.jumpBug, nullptr,
                  FeatBindOf(cfg, FeatBind::JumpBug), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Присед в падении и прыжок при касании земли. Внешний ввод: приближённо, без субтиков",
                "Ducks while falling and jumps on landing. External input: approximate, without subtick"));
        ImGui::Spacing();
        TextDimWrapped(T(
            "Внешние клавиши идут через SendInput; субтиковая точность недоступна без инъекции.",
            "External keys go through SendInput; subtick precision is unavailable without injection."));
        ImGui::EndChild();
        ImGui::SameLine(0.f, gap);
        ImGui::BeginChild("##misc_move_ground", ImVec2(0, 0), true);
        SearchAnchor("misc_autostop");
        SectionHeader(T("Земля", "Ground"));
        ToggleRow(T("Быстрый стоп", "Quick stop"), &cfg.autoStop, nullptr,
                  FeatBindOf(cfg, FeatBind::AutoStop), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Контр-стрейф: отпустил WASD — сам жмёт противоположные клавиши до остановки",
                "Counter-strafe: releases WASD — presses the opposite keys until stopped"));
        SearchAnchor("misc_nullbinds");
        ToggleRow(T("Null binds", "Null binds"), &cfg.nullBinds, nullptr,
                  FeatBindOf(cfg, FeatBind::NullBinds), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "При удержании A+D или W+S движет в сторону последней нажатой клавиши (snap tap)",
                "Holding A+D or W+S moves toward the last pressed key (snap tap)"));
        ImGui::EndChild();
        } else if (cfg.miscSubTab == static_cast<int>(MiscGroup::Grenades)) {
        ImGui::BeginChild("##misc_nades", ImVec2(c0, 0), true);
        SearchAnchor("misc_grenade");
        SectionHeader(T("ESP гранат", "Grenade ESP"));
        ToggleRow(T("Гранаты", "Grenades"), &cfg.worldEspGrenades, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenades), ru);
        ImGui::BeginDisabled(!cfg.worldEspGrenades);
        ToggleRow(T("Траектории", "Trails"), &cfg.worldEspGrenadeTrails, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeTrails), ru);
        ToggleRow(T("Таймеры", "Timers"), &cfg.worldEspGrenadeTimers, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeTimers), ru);
        ToggleRow(T("Точка падения", "Landing point"), &cfg.worldEspGrenadeLanding, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeLanding), ru);
        ToggleRow(T("Зона дыма", "Smoke area"), &cfg.worldEspGrenadeSmokeArea, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeSmokeArea), ru);
        ToggleRow(T("Зона огня", "Fire area"), &cfg.worldEspGrenadeFireArea, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeFireArea), ru);
        ToggleRow(T("Названия", "Names"), &cfg.worldEspGrenadeNames, nullptr,
                  FeatBindOf(cfg, FeatBind::WorldEspGrenadeNames), ru);
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::EndChild();
        ImGui::SameLine(0.f, gap);
        ImGui::BeginChild("##misc_nades_preview", ImVec2(0, 0), true);
        SectionHeader(T("Превью траектории", "Trajectory preview"));
        const float pw = ImGui::GetContentRegionAvail().x;
        const float ph = (std::min)(150.f, ImGui::GetContentRegionAvail().y);
        if (pw > 20.f && ph > 30.f) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(p0, ImVec2(p0.x + pw, p0.y + ph), IM_COL32(18, 18, 22, 255), 6.f);
            dl->AddRect(p0, ImVec2(p0.x + pw, p0.y + ph), IM_COL32(52, 52, 60, 255), 6.f, 1.f, 0);
            const float x0 = p0.x + pw * 0.12f;
            const float x1 = p0.x + pw * 0.88f;
            const float y0 = p0.y + ph * 0.72f;
            ImVec2 prev(x0, y0);
            const float* pvCol = cfg.grenadeColors[1]; // Molotov/Incendiary preview
            const ImU32 col = cfg.worldEspGrenades
                ? IM_COL32(static_cast<int>(std::clamp(pvCol[0], 0.f, 1.f) * 255),
                           static_cast<int>(std::clamp(pvCol[1], 0.f, 1.f) * 255),
                           static_cast<int>(std::clamp(pvCol[2], 0.f, 1.f) * 255), 230)
                : IM_COL32(120, 120, 130, 160);
            for (int i = 1; i <= 24; ++i) {
                const float t = static_cast<float>(i) / 24.f;
                const float x = x0 + (x1 - x0) * t;
                const float y = y0 - std::sin(t * 3.14159265f) * ph * 0.50f +
                                t * t * ph * 0.18f;
                const ImVec2 cur(x, y);
                dl->AddLine(prev, cur, col, 2.f);
                prev = cur;
            }
            dl->AddCircleFilled(ImVec2(x0, y0), 4.f, IM_COL32(235, 235, 240, 220));
            dl->AddCircleFilled(prev, 4.f, IM_COL32(255, 120, 60, 230));
        }
        ImGui::Dummy(ImVec2(pw, ph));
        ImGui::Spacing();
        SearchAnchor("misc_traj_control");
        ToggleRow(T("Живая траектория", "Live trajectory"), &cfg.grenadeTrajectory, nullptr,
                  &cfg.bindGrenadeTraj, ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Дуга полёта гранаты из рук: отскоки, точка остановки и зона поражения.",
                "Arc of the held grenade: bounces, rest point and impact zone."));
        ImGui::Spacing();
        SectionHeader(T("Цвета траекторий", "Trajectory colours"));
        static const char* const kTrajColRu[5] = {
            "Дым", "Молотов / Зажигательная", "Световая", "Осколочная", "Ложная"
        };
        static const char* const kTrajColEn[5] = {
            "Smoke", "Molotov / Incendiary", "Flash", "HE", "Decoy"
        };
        for (int i = 0; i < 5; ++i) {
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T(kTrajColRu[i], kTrajColEn[i]));
            ImGui::SameLine();
            char id[32];
            std::snprintf(id, sizeof(id), "##misc_nade_col_%d", i);
            CompactColorEdit(id, cfg.grenadeColors[i]);
            ImGui::PopID();
        }
        ImGui::EndChild();
    } else {
        ImGui::BeginChild("##misc_other", ImVec2(0, 0), true);
        SearchAnchor("misc_noflash");
        SectionHeader(T("Прочее", "Other"));
        ToggleRow(T("Без ослепления", "No flash"), &cfg.noFlash, nullptr, &cfg.bindNoFlash, ru);

        ImGui::Spacing();
        SearchAnchor("world_removals");
        SectionHeader(T("Удаление эффектов", "Removals"));
        ToggleRow(T("Без дыма", "No smoke"), &cfg.noSmoke, nullptr,
                  FeatBindOf(cfg, FeatBind::NoSmoke), ru);
        ToggleRow(T("Без оверлея прицела", "No scope overlay"), &cfg.noScopeOverlay, nullptr,
                  FeatBindOf(cfg, FeatBind::NoScopeOverlay), ru);
        ToggleRow(T("Без размытия прицела", "No scope blur"), &cfg.noScopeBlur, nullptr,
                  FeatBindOf(cfg, FeatBind::NoScopeBlur), ru);

        ImGui::Spacing();
        SearchAnchor("misc_radar");
        ToggleRow(T("Радар", "Radar"), &cfg.radarHack, nullptr, &cfg.bindRadar, ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Показывает противников на обычном игровом радаре.",
                "Shows enemies on the normal in-game radar."));
        ImGui::Spacing();
        SearchAnchor("misc_obs");
        SectionHeader(T("Захват экрана", "Screen capture"));
        ToggleRow(T("OBS Bypass", "OBS Bypass"), &cfg.obsBypass, nullptr,
                  FeatBindOf(cfg, FeatBind::ObsBypass), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Скрывает оверлей из OBS / Game Bar (WDA_EXCLUDEFROMCAPTURE)",
                "Hides the overlay from OBS / Game Bar (WDA_EXCLUDEFROMCAPTURE)"));

        ImGui::Spacing();
        SearchAnchor("misc_general");
        SectionHeader(T("Общее", "General"));

        // Group card: melee helpers (knife bot / zeus bot).
        ImGui::TextDisabled("%s  %s", ICON_FA_SLIDERS, T("БЛИЖНИЙ БОЙ", "CLOSE COMBAT"));
        BeginCard(8.f);
        SearchAnchor("misc_knife");
        ToggleRow(T("Кнайфбот", "Knife bot"), &cfg.knifeBot, nullptr,
                  FeatBindOf(cfg, FeatBind::KnifeBot), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Сам бьёт противника в досягаемости ножа: укол, если он убивает, иначе удар",
                "Melee attacks a nearby visible enemy: stab if it kills, otherwise slash"));
        SearchAnchor("misc_zeus");
        ToggleRow(T("Зевсбот", "Zeus bot"), &cfg.zeusBot, nullptr,
                  FeatBindOf(cfg, FeatBind::ZeusBot), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Стреляет из тазера в противника в зоне досягаемости и в поле зрения",
                "Fires the taser at a visible enemy in range and in the field of view"));
        EndCard();

        ImGui::Spacing();
        ImGui::TextDisabled("%s  %s", ICON_FA_SEARCH, T("ПОИСК МАТЧА", "MATCHMAKING"));
        BeginCard(8.f);
        SearchAnchor("misc_autoaccept");
        ToggleRow(T("Автопринятие", "Auto accept"), &cfg.autoAcceptMatch, nullptr,
                  FeatBindOf(cfg, FeatBind::AutoAccept), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Автоматически принимает найденный матч, когда появляется подтверждение",
                "Automatically accepts a found match when the confirmation prompt appears"));
        SearchAnchor("misc_cancel");
        ToggleRow(T("Кнопка отмены", "Cancel button"), &cfg.cancelMatchButton, nullptr,
                  FeatBindOf(cfg, FeatBind::CancelMatch), ru);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", T(
                "Отменяет поиск матча, пока матч ещё не запустился",
                "Cancels matchmaking while the match has not started yet"));
        EndCard();
        ImGui::EndChild();
    }
}

void Renderer::DrawTabRcs(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const float gap = 6.f;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float leftW = std::clamp(avail * 0.52f, 260.f * gs, 470.f * gs);

    // Full-width weapon profile strip at the very top of the Recoil tab.
    SearchAnchor("rcs_weapon");
    {
        bool flags[OverlayConfig::kWeaponCount];
        for (int i = 0; i < OverlayConfig::kWeaponCount; ++i) flags[i] = cfg.rcsWeapons[i].enabled;
        DrawWeaponSelector("rcs_weapon_sel", &cfg.weaponSelected, ru, 0.f, flags);
    }
    ImGui::Dummy(ImVec2(0.f, 4.f * gs));

    // ---- Col 0: global switch + compact editing profile ----
    ImGui::BeginChild("##rcs_ctrl", ImVec2(leftW, 0), true);
    SearchAnchor("rcs_master");
    SectionHeader(T("Контроль отдачи", "Recoil control"));
    ToggleRow(T("Включить контроль отдачи", "Enable recoil control"), &cfg.rcsMaster, nullptr,
              FeatBindOf(cfg, FeatBind::RcsMaster), ru);

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Профиль оружия", "Weapon profile"));

    // Per-weapon switch is always visible, independent of the master switch.
    const int rcsPid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
    auto& rc = cfg.rcsWeapons[rcsPid];
    {
        ImGui::Spacing();
        BeginCard(8.f);
        DrawWeaponProfileTitle(device_, fontBold_, rcsPid, ru, gs);
        SearchAnchor("rcs_weapon_enabled");
        ToggleRow(T("Включить отдачу для этого оружия", "Enable recoil for this weapon"), &rc.enabled);

        if (!cfg.rcsMaster) {
            EndCard();
        } else {
        SearchAnchor("rcs_strength");
        ImGui::TextUnformatted(T("Вертикаль", "Vertical"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##rcsy", &rc.strengthY, 0.f, 100.f, "%.0f%%");
        ImGui::TextUnformatted(T("Горизонталь", "Horizontal"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderFloat("##rcsx", &rc.strengthX, 0.f, 100.f, "%.0f%%");
        ImGui::TextUnformatted(T("С какой пули", "Start bullet"));
        ImGui::SetNextItemWidth(-1.f);
        MinimalSliderInt("##rcsb", &rc.startBullet, 1, 10);

        SearchAnchor("rcs_error");
        ImGui::TextUnformatted(T("Погрешность", "Error"));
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
        EndCard();
        }
    }

    ImGui::Spacing();
    SearchAnchor("rcs_nn");
    SectionHeader(T("NN отдача", "NN recoil"));
    ToggleRow(T("Включить NN", "Enable NN"), &cfg.nnRecoil, nullptr,
              FeatBindOf(cfg, FeatBind::NnRecoil), ru);
    ImGui::BeginDisabled(!cfg.nnRecoil);
    ImGui::TextUnformatted(T("Смешивание NN (0 = анализ, 1 = NN)", "NN blend (0 = analytic, 1 = NN)"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##nnstr", &cfg.nnRecoilStrength, 0.f, 1.f, "%.2f");
    ImGui::EndDisabled();
    ToggleRow(T("Запись данных", "Record data"), &cfg.nnRecord, nullptr,
              FeatBindOf(cfg, FeatBind::NnRecord), ru);
    ImGui::TextDisabled("%s: %d / %d", T("Сэмплы (отдача/ранкер)", "Samples (recoil/ranker)"),
                        Silenzio::Nn::Recorder::Get().RecoilSamples(),
                        Silenzio::Nn::Recorder::Get().RankerSamples());

    ImGui::Spacing();
    SearchAnchor("rcs_ai");
    SectionHeader(T("ИИ-отдача", "AI recoil"));
    ToggleRow(T("Включить ИИ-отдачу", "Enable AI recoil"), &cfg.aiRecoilEnabled, nullptr,
              FeatBindOf(cfg, FeatBind::AiRecoil), ru);
    DrawAiPolicyRow("ai_rcs_pol", ru, cfg.accentColor, &cfg.aiRecoilEnabled, &cfg.aiRecoilMode, 1,
                    &cfg.aiRecordSelf);
    ImGui::BeginDisabled(!cfg.aiRecoilEnabled);
    {
        if (cfg.aiRecoilMode == 2) {
            ImGui::TextUnformatted(T("Сила смешивания", "Blend strength"));
            ImGui::SetNextItemWidth(-1.f);
            MinimalSliderFloat("##airecblend", &cfg.aiRecoilBlend, 0.f, 1.f, "%.2f");
        }
        ImGui::TextUnformatted(T("Стиль / профиль", "Style / profile"));
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputText("##airecstyle", cfg.aiStyleId, sizeof(cfg.aiStyleId));
        DrawAiStyleChips(ru, cfg.accentColor, cfg.aiStyleId, sizeof(cfg.aiStyleId));
    }
    ImGui::EndDisabled();
    if (cfg.aiRecoilEnabled && !Silenzio::Nn::LastMessage().empty())
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
                           Silenzio::Nn::LastMessage().c_str());
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: bullet pattern preview ----
    ImGui::BeginChild("##rcs_prev", ImVec2(0, 0), true);
    SearchAnchor("rcs_preview");
    SectionHeader(T("Превью паттерна", "Pattern Preview"));

    const float pw = ImGui::GetContentRegionAvail().x;
    const float ph = ImGui::GetContentRegionAvail().y - 4.f;
    if (pw > 20.f && ph > 20.f) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(p0, ImVec2(p0.x + pw, p0.y + ph), IM_COL32(18, 18, 22, 255), 6.f);
        dl->AddRect(p0, ImVec2(p0.x + pw, p0.y + ph), IM_COL32(52, 52, 60, 255), 6.f, 1.f, 0);

        // Real CS2 spray pattern of the edited weapon (CS2 VData recoil tables
        // + PunchAt), with the same per-bullet compensation the runtime applies.
        const int previewPid = WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
        const auto& previewRc = cfg.rcsWeapons[previewPid];
        const bool rcsActive = cfg.rcsMaster && previewRc.enabled;
        const float compX = rcsActive ? std::clamp(previewRc.strengthX, 0.f, 100.f) / 100.f : 0.f;
        const float compY = rcsActive ? std::clamp(previewRc.strengthY, 0.f, 100.f) / 100.f : 0.f;
        const int startBullet = rcsActive ? std::clamp(previewRc.startBullet, 1, 30) : 1;
        const auto curves = RecoilPreview::Build(previewPid, compX, compY, startBullet);
        const int bullets = curves.count;

        float maxAbsX = 0.5f, maxY = 0.5f;
        for (int b = 0; b < bullets; ++b) {
            maxAbsX = (std::max)(maxAbsX, std::fabs(curves.raw.p[b].x));
            maxAbsX = (std::max)(maxAbsX, std::fabs(curves.control.p[b].x));
            maxY = (std::max)(maxY, std::fabs(curves.raw.p[b].y));
            maxY = (std::max)(maxY, std::fabs(curves.control.p[b].y));
        }
        const float legendH = 40.f;
        const float plotW = (std::max)(20.f, pw - 24.f);
        const float plotH = (std::max)(20.f, ph - legendH - 24.f);
        const float scale = (std::max)(4.f, (std::min)((plotW * 0.48f) / maxAbsX,
                                                        plotH / maxY));
        const float cx2 = p0.x + pw * 0.5f;
        const float cy2 = p0.y + ph - legendH - 10.f;

        dl->AddLine(ImVec2(cx2 - 10.f, cy2), ImVec2(cx2 + 10.f, cy2), IM_COL32(90, 90, 100, 160), 1.f);
        dl->AddLine(ImVec2(cx2, cy2 - 10.f), ImVec2(cx2, cy2 + 12.f), IM_COL32(90, 90, 100, 160), 1.f);

        const ImU32 colNoComp  = IM_COL32(226, 84, 84, 210);
        const ImU32 colComp    = IM_COL32(96, 210, 130, 220);

        auto toScreen = [&](const RecoilPreview::Point& pt) {
            return ImVec2(cx2 + pt.x * scale, cy2 - pt.y * scale);
        };
        for (int pass = 0; pass < 2; ++pass) {
            const ImU32 col = pass == 0 ? colNoComp : colComp;
            const ImU32 lineCol = pass == 0 ? IM_COL32(226, 84, 84, 70) : IM_COL32(96, 210, 130, 90);
            const auto& curve = pass == 0 ? curves.raw : curves.control;
            ImVec2 prev;
            for (int b = 0; b < bullets; ++b) {
                const ImVec2 cur = toScreen(curve.p[b]);
                if (b > 0)
                    dl->AddLine(prev, cur, lineCol, 1.0f);
                dl->AddCircleFilled(cur, b == 0 ? 4.5f : 2.6f, col, 10);
                prev = cur;
            }
        }
        if (bullets <= 1) {
            const char* note = ru ? "Одиночный выстрел" : "Single shot";
            dl->AddText(ImVec2(p0.x + 10.f, p0.y + 8.f), IM_COL32(170, 176, 188, 220), note);
        }

        dl->AddCircleFilled(ImVec2(p0.x + 12.f, p0.y + ph - 28.f), 4.f, colNoComp, 10);
        dl->AddText(ImVec2(p0.x + 22.f, p0.y + ph - 35.f), colNoComp,
                    ru ? "Без контроля" : "No control");
        dl->AddCircleFilled(ImVec2(p0.x + 12.f, p0.y + ph - 12.f), 4.f, colComp, 10);
        dl->AddText(ImVec2(p0.x + 22.f, p0.y + ph - 19.f), colComp,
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

    SearchAnchor("set_theme");
    ImGui::TextUnformatted(T("Тема", "Theme"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto themeBtn = [&](const char* label, bool dark) {
            const bool on = (cfg.darkTheme == dark);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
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
    SearchAnchor("set_glass");
    ImGui::TextUnformatted(T("Стиль интерфейса", "Interface style"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto styleBtn = [&](const char* label, bool glass) {
            const bool on = (cfg.liquidGlassMenu == glass);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs)) && !on) {
                cfg.liquidGlassMenu = glass;
                liquidGlassInitTried_ = false; // retry initialization when enabling
            }
            if (on) ImGui::PopStyleColor(2);
        };
        styleBtn(T("Classic", "Classic"), false);
        ImGui::SameLine(0.f, 6.f);
        styleBtn(T("Liquid Glass", "Liquid Glass"), true);
    }

    ImGui::Spacing();
    SearchAnchor("set_palette");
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

    ImGui::Spacing();
    SearchAnchor("set_hud_glass");
    ToggleRow(T("Liquid Glass для HUD", "Liquid Glass for HUD"), &cfg.hudLiquidGlass);
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 1: interface ----
    ImGui::BeginChild("##set_c1", ImVec2(c1, 0), true);
    SectionHeader(T("Интерфейс", "Interface"));

    SearchAnchor("set_lang");
    ImGui::TextUnformatted(T("Язык", "Language"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto langBtn = [&](const char* label, int lang) {
            const bool on = (cfg.lang == lang);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs))) cfg.lang = lang;
            if (on) ImGui::PopStyleColor(2);
        };
        langBtn("Русский", 0);
        ImGui::SameLine(0.f, 6.f);
        langBtn("English", 1);
    }

    ImGui::Spacing();
    SearchAnchor("set_scale");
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
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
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

    ImGui::Spacing();
    SearchAnchor("set_toasts");
    ToggleRow(T("Уведомления (тосты)", "Toast notifications"), &cfg.uiToasts);
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---- Col 2: menu keybind + Trusted Mode ----
    ImGui::BeginChild("##set_c2", ImVec2(0, 0), true);
    SectionHeader(T("Меню", "Menu"));
    SearchAnchor("set_bind");
    DrawBindRow("bind_menu", T("Клавиша меню", "Menu key"), &cfg.bindMenu, ru,
                T("Нажмите, затем нажмите новую клавишу", "Click, then press a new key"));
    ImGui::Spacing();
    SearchAnchor("set_trusted");
    SectionHeader(T("Trusted Mode", "Trusted Mode"));
    {
        bool trustedShown = cfg.trustedMode;
        if (ToggleRow(T("Trusted Mode", "Trusted Mode"), &trustedShown)) {
            trustedPending_ = cfg.trustedMode ? 2 : 1;
        }
        if (cfg.trustedMode) {
            TrustedBadge();
        }
    }

    ImGui::Spacing();
    SearchAnchor("set_autosave");
    ToggleRow(T("Автосохранение конфигов", "Config autosave"), &cfg.cfgAutosave);
    ImGui::EndChild();

    ImGui::Spacing();
    // ---- Separate full-width AI training block (section 10.6) ----
    ImGui::BeginChild("##set_ai", ImVec2(0, 0), true);
    SearchAnchor("set_ai");
    SectionHeader(T("ИИ-обучение", "AI training"));

    SearchAnchor("set_ai_video");
    ImGui::TextUnformatted(T("Ссылки на видео / плейлисты / каналы", "Video / playlist / channel links"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##ai_link", "https://...", aiLinkInput_, sizeof(aiLinkInput_));
    ImGui::SetNextItemWidth(110.f * gs);
    ImGui::InputTextWithHint("##ai_style", T("стиль", "style"), aiLinkStyle_, sizeof(aiLinkStyle_));
    ImGui::SameLine(0.f, 4.f);
    if (ImGui::Button(T("Добавить", "Add"), ImVec2(0, 0))) {
        const std::string url(aiLinkInput_);
        if (url.find("http://") == 0 || url.find("https://") == 0) {
            AiLink l;
            l.url = url;
            l.style = aiLinkStyle_[0] ? aiLinkStyle_ : "pro";
            aiLinks_.push_back(l);
            aiLogs_.push_back("queue: " + url + " [" + l.style + "]");
            aiLinkInput_[0] = '\0';
        } else {
            aiLogs_.push_back("ошибка: нужна публичная http(s)-ссылка");
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Добавить ссылку в очередь", "Add link to queue"));
    // Paste multiple links from the clipboard (one per line / whitespace separated).
    if (ImGui::SmallButton(T("Вставить несколько", "Paste multiple"))) {
        const char* clip = ImGui::GetClipboardText();
        if (clip && clip[0]) {
            std::string rest(clip);
            std::string token;
            auto flush = [&]() {
                if (token.rfind("http://", 0) == 0 || token.rfind("https://", 0) == 0) {
                    AiLink l;
                    l.url = token;
                    l.style = aiLinkStyle_[0] ? aiLinkStyle_ : "pro";
                    aiLinks_.push_back(l);
                    aiLogs_.push_back("queue: " + token + " [" + l.style + "]");
                }
                token.clear();
            };
            for (char ch : rest) {
                if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ') flush();
                else token.push_back(ch);
            }
            flush();
        }
    }
    if (aiLinks_.empty()) {
        TextDimWrapped(T("Очередь пуста", "Queue is empty"));
    } else {
        for (int i = 0; i < static_cast<int>(aiLinks_.size()); ++i) {
            ImGui::PushID(i);
            ImGui::TextWrapped("%s  [%s]", aiLinks_[i].url.c_str(), aiLinks_[i].style.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                aiLinks_.erase(aiLinks_.begin() + i);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
    }
    ImGui::TextDisabled("%s: %d | %s: %d", T("в очереди", "queued"), (int)aiLinks_.size(),
                        T("стилей", "styles"), [&]() {
                            int n = 0;
                            for (size_t i = 0; i < aiLinks_.size(); ++i) {
                                bool seen = false;
                                for (size_t j = 0; j < i; ++j)
                                    if (aiLinks_[j].style == aiLinks_[i].style) { seen = true; break; }
                                if (!seen) ++n;
                            }
                            return n;
                        }());

    SearchAnchor("set_ai_resources");
    ImGui::Spacing();
    ImGui::TextUnformatted(T("Поток и ресурсы", "Stream & resources"));
    ImGui::TextUnformatted(T("Лимит качества", "Quality cap"));
    {
        static const int kCaps[] = { 360, 480, 720, 1080, 2160 };
        for (int i = 0; i < 5; ++i) {
            char lab[16];
            std::snprintf(lab, sizeof(lab), "%dp", kCaps[i]);
            const bool on = (cfg.aiStreamQualityCap == kCaps[i]);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(lab, ImVec2(52.f * gs, 0))) cfg.aiStreamQualityCap = kCaps[i];
            if (on) ImGui::PopStyleColor(2);
            if (i < 4) ImGui::SameLine(0.f, 2.f);
        }
    }
    ImGui::TextUnformatted(T("Буфер RAM, МБ", "RAM buffer, MB"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##aibuf", &cfg.aiStreamBufferMb, 8, 512, "%d MB");
    ToggleRow(T("Только в памяти (не сохранять признаки)", "Memory-only (keep no feature shards)"),
              &cfg.aiKeepFeaturesInMemory);
    ImGui::TextUnformatted(T("Вычисления", "Compute"));
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto devBtn = [&](const char* label, int dev) {
            const bool on = (cfg.aiComputeDevice == dev);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 0))) cfg.aiComputeDevice = dev;
            if (on) ImGui::PopStyleColor(2);
        };
        devBtn("CPU", 0); ImGui::SameLine(0.f, 6.f); devBtn("GPU", 1);
    }
    ImGui::TextUnformatted(T("Потоки", "Threads"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderInt("##aithreads", &cfg.aiThreads, 1, 16, "%d");

    ImGui::Spacing();
    ImGui::TextWrapped(ru ? "Поток: буферизация в RAM · кадров/с: %.1f · обработано: %d · RAM: %.1f / %d МБ"
                          : "Stream: buffering in RAM · frames/s: %.1f · processed: %d · RAM: %.1f / %d MB",
                       aiFramesPerSec_, aiFramesProcessed_, aiBufferUsedMb_, cfg.aiStreamBufferMb);
    if (aiTrainingRunning_) {
        if (ImGui::Button(aiTrainingPaused_ ? T("Продолжить", "Resume") : T("Пауза", "Pause"))) {
            aiTrainingPaused_ = !aiTrainingPaused_;
            aiLogs_.push_back(aiTrainingPaused_ ? "поток: пауза" : "поток: продолжение");
        }
        ImGui::SameLine(0.f, 4.f);
        if (ImGui::Button(T("Отмена", "Cancel"))) {
            aiTrainingRunning_ = false;
            aiTrainingPaused_ = false;
            aiLogs_.push_back("поток: отменён");
        }
    }

    SearchAnchor("set_ai_self");
    ImGui::Spacing();
    ToggleRow(T("Запись своего опыта (без сети)", "Record own experience (offline)"), &cfg.aiRecordSelf);
    ToggleRow(T("Shadow-режим (без отправки ввода)", "Shadow mode (never sends input)"), &cfg.aiShadowMode);

    SearchAnchor("set_ai_train");
    ImGui::Spacing();
    ImGui::TextUnformatted(T("Обучение", "Training"));
    if (!aiTrainingRunning_) {
        if (ImGui::Button(T("Старт", "Start"), ImVec2(80.f * gs, 0))) {
            if (aiLinks_.empty() && !cfg.aiRecordSelf) {
                aiLogs_.push_back("ошибка: добавьте ссылки или включите запись своего опыта");
            } else if (cfg.aiKeepFeaturesInMemory || cfg.aiStreamBufferMb <= 0) {
                aiLogs_.push_back("поток: режим только в памяти, видео на диск не пишется");
                aiTrainingRunning_ = true;
                aiTrainingPaused_ = false;
                aiTrainingProgress_ = 0.f;
                aiFramesProcessed_ = 0;
                aiLogs_.push_back("тренер: CS2/Tools/train (Python/PyTorch + ffmpeg; без ffmpeg — ошибка источника)");
            } else {
                aiTrainingRunning_ = true;
                aiTrainingPaused_ = false;
                aiTrainingProgress_ = 0.f;
                aiFramesProcessed_ = 0;
                aiLogs_.push_back("тренер: CS2/Tools/train (Python/PyTorch + ffmpeg)");
            }
        }
        ImGui::SameLine(0.f, 4.f);
        if (ImGui::SmallButton(T("Очистить лог", "Clear log"))) aiLogs_.clear();
    }
    ImGui::ProgressBar(std::clamp(aiTrainingProgress_, 0.f, 1.f), ImVec2(-1.f, 0.f));
    ImGui::TextDisabled("%s %.0f%%", T("Прогресс", "Progress"), aiTrainingProgress_ * 100.f);
    ImGui::TextWrapped("%s %.3f° · %s %.2f · TTK %.0f ms",
                       T("Ошибка угла", "Angle error"), aiMetrics_.angleErrorDeg,
                       T("Hit rate", "Hit rate"), aiMetrics_.hitRate, aiMetrics_.ttkMs);
    ImGui::TextWrapped("%s %.3f° · %s %.2f / %.2f",
                       T("Ост. отдача", "Residual recoil"), aiMetrics_.residualRecoilDeg,
                       T("Trigger P/R", "Trigger P/R"), aiMetrics_.triggerPrecision,
                       aiMetrics_.triggerRecall);
    if (!aiLogs_.empty()) {
        const int first = std::max(0, static_cast<int>(aiLogs_.size()) - 4);
        for (int i = first; i < static_cast<int>(aiLogs_.size()); ++i)
            ImGui::TextDisabled("%s", aiLogs_[i].c_str());
    }

    SearchAnchor("set_ai_models");
    ImGui::Spacing();
    ImGui::TextUnformatted(T("Модели / стили", "Models / styles"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##aiaimmodel", T("ID модели аима", "Aim model ID"),
                             cfg.aiAimModelId, sizeof(cfg.aiAimModelId));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##airecmodel", T("ID модели отдачи", "Recoil model ID"),
                             cfg.aiRecoilModelId, sizeof(cfg.aiRecoilModelId));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##aitrigmodel", T("ID модели триггера", "Trigger model ID"),
                             cfg.aiTriggerModelId, sizeof(cfg.aiTriggerModelId));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##aistyle", T("Стиль / профиль / ансамбль", "Style / profile / ensemble"),
                             cfg.aiStyleId, sizeof(cfg.aiStyleId));
    DrawAiStyleChips(ru, cfg.accentColor, cfg.aiStyleId, sizeof(cfg.aiStyleId));
    if (!Silenzio::Nn::LastMessage().empty())
        ImGui::TextColored(ImVec4(1.f, 0.65f, 0.2f, 1.f), "%s",
                           Silenzio::Nn::LastMessage().c_str());
    TextDimWrappedFmt("%s: %d / %d / %d", T("Ссылки/стили/модели", "Links/styles/models"),
                      (int)aiLinks_.size(),
                      [&]() { int n = 0; for (size_t i = 0; i < aiLinks_.size(); ++i) { bool seen = false; for (size_t j = 0; j < i; ++j) if (aiLinks_[j].style == aiLinks_[i].style) seen = true; if (!seen) ++n; } return n; }(),
                      (int)aiModels_.size());

    // Scan %LOCALAPPDATA%\Silenzio\Training\models\*.slznet (compact models
    // only; no video ever enters this directory) and merge into the registry UI.
    auto refreshModelsFromDisk = [&]() {
        const char* local = std::getenv("LOCALAPPDATA");
        if (!local || !local[0]) return;
        namespace fs = std::filesystem;
        const fs::path dir = fs::path(local) / "Silenzio" / "Training" / "models";
        std::error_code ec;
        if (!fs::exists(dir, ec)) return;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file()) continue;
            if (entry.path().extension() != ".slznet") continue;
            const std::string id = entry.path().stem().string();
            bool known = false;
            for (const auto& m : aiModels_) if (m.id == id) { known = true; break; }
            if (known) continue;
            Silenzio::Nn::PolicyModel pm;
            std::string err;
            if (!Silenzio::Nn::PolicyModel::LoadFile(entry.path().string(), pm, err)) continue;
            Silenzio::Nn::ModelRegistryEntry e;
            e.id = id;
            e.hash = pm.hash;
            e.version = "1";
            e.date = "";
            e.candidate = true;
            e.safetyPassed = false;
            e.active = (cfg.aiAimModelId == id && cfg.aiAimModelHash == pm.hash);
            aiModels_.push_back(e);
            aiLogs_.push_back("найдена модель: " + id + " [" + pm.hash + "]");
        }
    };
    aiModelScanTimer_ -= ImGui::GetIO().DeltaTime;
    if (aiModelScanTimer_ <= 0.f) {
        aiModelScanTimer_ = 2.f;
        refreshModelsFromDisk();
    }
    if (aiModels_.empty()) {
        TextDimWrapped(T("Кандидатов нет — обучение создаст .slznet в Training/models.",
                                    "No candidates yet — training creates .slznet in Training/models."));
    } else {
        for (int i = 0; i < static_cast<int>(aiModels_.size()); ++i) {
            const auto& m = aiModels_[i];
            ImGui::PushID(i);
            ImGui::Text("%s %s%s [%s]", m.id.c_str(), m.version.c_str(),
                        m.active ? " *" : (m.safetyPassed ? " (ok)" : " (candidate)"), m.hash.c_str());
            if (!m.safetyPassed) {
                if (ImGui::SmallButton(T("Проверить safety", "Verify safety"))) {
                    Silenzio::Nn::PolicyRuntime rt;
                    std::string e;
                    bool ok = false;
                    const char* local = std::getenv("LOCALAPPDATA");
                    if (local && local[0]) {
                        const std::string path = std::string(local) + "\\Silenzio\\Training\\models\\" +
                                                 m.id + ".slznet";
                        if (rt.LoadFromFile(path, e))
                            ok = Silenzio::Nn::RunPolicySafetyRegression(rt, cfg.aiStyleId);
                    }
                    if (ok) {
                        aiModels_[i].safetyPassed = true;
                        aiLogs_.push_back("safety-регрессия пройдена: " + m.id);
                    } else {
                        aiLogs_.push_back("safety-регрессия не пройдена: " + m.id);
                    }
                }
                ImGui::SameLine(0.f, 4.f);
            }
            if (ImGui::SmallButton(T("Применить", "Apply"))) {
                Silenzio::Nn::AcceptanceResult dec;
                if (aiHasMetrics_) {
                    dec = Silenzio::Nn::EvaluateCandidate(aiMetrics_, m.metrics, m.safetyPassed);
                } else {
                    dec.accepted = m.safetyPassed;
                    dec.safetyRegressionPassed = m.safetyPassed;
                    dec.reason = m.safetyPassed ? "accepted" : "safety regression failed";
                }
                if (dec.accepted) {
                    aiRollbackModelId_ = cfg.aiAimModelId;
                    aiRollbackModelHash_ = cfg.aiAimModelHash;
                    aiRollbackStyle_ = cfg.aiStyleId;
                    std::snprintf(cfg.aiAimModelId, sizeof(cfg.aiAimModelId), "%s", m.id.c_str());
                    std::snprintf(cfg.aiRecoilModelId, sizeof(cfg.aiRecoilModelId), "%s", m.id.c_str());
                    std::snprintf(cfg.aiTriggerModelId, sizeof(cfg.aiTriggerModelId), "%s", m.id.c_str());
                    std::snprintf(cfg.aiAimModelHash, sizeof(cfg.aiAimModelHash), "%s", m.hash.c_str());
                    std::snprintf(cfg.aiRecoilModelHash, sizeof(cfg.aiRecoilModelHash), "%s", m.hash.c_str());
                    std::snprintf(cfg.aiTriggerModelHash, sizeof(cfg.aiTriggerModelHash), "%s", m.hash.c_str());
                    for (auto& x : aiModels_) x.active = false;
                    aiModels_[i].active = true;
                    aiModels_[i].candidate = false;
                    aiSelectedModel_ = i;
                    aiLogs_.push_back("модель применена: " + m.id);
                } else {
                    aiLogs_.push_back("кандидат отклонён: " + dec.reason);
                }
            }
            ImGui::SameLine(0.f, 4.f);
            if (ImGui::SmallButton(T("Откатить", "Rollback"))) {
                if (!aiRollbackModelId_.empty()) {
                    std::snprintf(cfg.aiAimModelId, sizeof(cfg.aiAimModelId), "%s", aiRollbackModelId_.c_str());
                    std::snprintf(cfg.aiAimModelHash, sizeof(cfg.aiAimModelHash), "%s", aiRollbackModelHash_.c_str());
                    std::snprintf(cfg.aiStyleId, sizeof(cfg.aiStyleId), "%s", aiRollbackStyle_.c_str());
                }
                for (auto& x : aiModels_) x.active = false;
                for (auto& x : aiModels_) if (x.id == aiRollbackModelId_) x.active = true;
                aiLogs_.push_back("откат модели: " + (aiRollbackModelId_.empty() ? std::string("аналитика") : aiRollbackModelId_));
            }
            ImGui::SameLine(0.f, 4.f);
            if (ImGui::SmallButton(T("Удалить", "Delete"))) {
                const char* local = std::getenv("LOCALAPPDATA");
                if (local && local[0]) {
                    std::error_code ec;
                    std::filesystem::remove(
                        std::filesystem::path(local) / "Silenzio" / "Training" / "models" /
                        (m.id + ".slznet"), ec);
                }
                if (cfg.aiAimModelId == m.id) {
                    // Removing the active model falls back to analytic with a message.
                    cfg.aiAimModelId[0] = '\0';
                    cfg.aiAimEnabled = false;
                    Silenzio::Nn::LastMessage() = "Модель удалена — используется аналитика";
                }
                aiModels_.erase(aiModels_.begin() + i);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
    }
    ToggleRow(T("Авто-повышение (по умолчанию выкл.)", "Auto-promote (off by default)"), &cfg.aiAutoPromote);

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Калибровка видео → игра", "Video → game calibration"));
    ToggleRow(T("Калибровка выполнена", "Calibration done"), &cfg.aiCalibrated);
    ImGui::TextUnformatted("FOV, °");
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aifov", &cfg.aiCalibFovDeg, 30.f, 120.f, "%.0f");
    ImGui::TextUnformatted(T("Чувствительность", "Sensitivity"));
    ImGui::SetNextItemWidth(-1.f);
    MinimalSliderFloat("##aisens", &cfg.aiCalibSensitivity, 0.1f, 10.f, "%.2f");

    // Advance the visual queue/stream indicator only while a session is active.
    if (aiTrainingRunning_ && !aiTrainingPaused_) {
        const float dt = std::max(0.f, ImGui::GetIO().DeltaTime);
        aiTrainingTimer_ += dt;
        aiTrainingProgress_ = std::min(1.f, aiTrainingProgress_ + dt * 0.05f);
        aiFramesPerSec_ = 12.f;
        aiBufferUsedMb_ = std::min(static_cast<float>(cfg.aiStreamBufferMb),
                                   aiBufferUsedMb_ + dt * 2.f);
        aiFramesProcessed_ += static_cast<int>(dt * aiFramesPerSec_);
        if (aiTrainingProgress_ >= 1.f) {
            aiTrainingRunning_ = false;
            aiHasMetrics_ = true;
            // Metrics placeholders from the held-out evaluation are only filled
            // by a real trainer export; do not claim measured improvement here.
            aiLogs_.push_back("поток завершён; проверьте метрики тренера и экспорт .slznet");
        }
    }
    ImGui::EndChild();
}

// -----------------------------------------------------------------------
// Skins tab: weapon catalog, 3D preview, per-weapon paint kit selection.
// Paint kit only (no StatTrak / float / wear / seed). Runtime application is
// gated on verified C_EconEntity offsets (see Skins/SkinChanger.h).
// -----------------------------------------------------------------------
void Renderer::DrawTabSkins(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const float availW = ImGui::GetContentRegionAvail().x;
    const float gap = 8.f;
    const float leftW = std::clamp(availW * 0.30f, 232.f * gs, 360.f * gs);
    const bool dark = cfg.darkTheme;

    const Skins::Catalog& cat = Skins::Shared();
    const bool catOk = cat.Loaded();

    // Sanitize persisted skin state against the local catalog.
    if (cfg.skinPreviewTeam != Skins::kTeamT) cfg.skinPreviewTeam = Skins::kTeamCT;
    if (cfg.skinsWeaponSelected < 0 || cfg.skinsWeaponSelected >= Skins::kWeaponCount)
        cfg.skinsWeaponSelected = 0;
    {
        const int ctCount = Skins::AgentsForTeamCount(Skins::kTeamCT);
        const int tCount = Skins::AgentsForTeamCount(Skins::kTeamT);
        cfg.skinAgentCT = std::clamp(cfg.skinAgentCT, 0, std::max(0, ctCount - 1));
        cfg.skinAgentT = std::clamp(cfg.skinAgentT, 0, std::max(0, tCount - 1));
    }
    if (catOk) {
        for (const Skins::WeaponInfo& w : cat.Weapons()) {
            cfg.skinSelections[w.id] = cat.SanitizePaintKit(w.id, cfg.skinSelections[w.id]);
            if (!(cfg.skinWear[w.id] > 0.f) || !std::isfinite(cfg.skinWear[w.id]))
                cfg.skinWear[w.id] = 0.0001f;
            cfg.skinWear[w.id] = std::clamp(cfg.skinWear[w.id], 0.0001f, 1.f);
            cfg.skinSeed[w.id] = std::clamp(cfg.skinSeed[w.id], 0, 1000);
        }
        if (!cat.WeaponById(cfg.skinsWeaponSelected)) cfg.skinsWeaponSelected = 0;
    }
    // Knife/glove type selectors: keep supported real CS2 defindexes only.
    if (cfg.skinKnifeType != 0 && !Skins::IsSupportedKnifeType(cfg.skinKnifeType)) cfg.skinKnifeType = 0;
    if (cfg.skinKnifeTypeT != 0 && !Skins::IsSupportedKnifeType(cfg.skinKnifeTypeT)) cfg.skinKnifeTypeT = 0;
    if (!Skins::IsSupportedGloveType(cfg.skinGloveType)) cfg.skinGloveType = 0;
    if (catOk) {
        const Skins::WeaponInfo* kw = cat.WeaponByKey("knife");
        const Skins::WeaponInfo* gw = cat.WeaponByKey("gloves");
        if (kw) {
            cfg.skinKnifePaintT = cat.SanitizePaintKit(kw->id, cfg.skinKnifePaintT);
            if (!(cfg.skinKnifeWearT > 0.f) || !std::isfinite(cfg.skinKnifeWearT))
                cfg.skinKnifeWearT = 0.0001f;
            cfg.skinKnifeWearT = std::clamp(cfg.skinKnifeWearT, 0.0001f, 1.f);
            cfg.skinKnifeSeedT = std::clamp(cfg.skinKnifeSeedT, 0, 1000);
        }
        if (gw && cfg.skinGloveType == 0) {
            const int inferred = Skins::GloveTypeForSynthetic(cfg.skinSelections[gw->id]);
            if (inferred > 0) cfg.skinGloveType = inferred;
        }
    }
    const Skins::WeaponInfo* wsel = catOk ? cat.WeaponById(cfg.skinsWeaponSelected) : nullptr;
    if (catOk && !wsel) wsel = cat.WeaponById(0);
    // Team-specific loadout: when CT is selected the T-only Glock must not stay
    // selected (prefer USP-S); when T is selected prefer Glock and hide CT guns.
    if (catOk && wsel && !Skins::TeamCompatible(wsel->team, cfg.skinPreviewTeam)) {
        const char* prefer = (cfg.skinPreviewTeam == Skins::kTeamCT) ? "usp_silencer" : "glock";
        const Skins::WeaponInfo* p = cat.WeaponByKey(prefer);
        if (p && !Skins::TeamCompatible(p->team, cfg.skinPreviewTeam)) p = nullptr;
        if (!p) {
            for (const Skins::WeaponInfo& w : cat.Weapons()) {
                if (w.group <= 5 && Skins::TeamCompatible(w.team, cfg.skinPreviewTeam)) { p = &w; break; }
            }
        }
        if (p) {
            cfg.skinsWeaponSelected = p->id;
            wsel = p;
        }
    }

    const bool previewT = (cfg.skinPreviewTeam == Skins::kTeamT);
    // Per-team knife helpers: CT knife lives in the legacy fields, T knife has
    // its own model (skinKnifeTypeT) and finish/wear/seed (skinKnife*T).
    const Skins::WeaponInfo* knifeInfo = catOk ? cat.WeaponByKey("knife") : nullptr;
    const int knifeWid = knifeInfo ? knifeInfo->id : 34;
    auto teamKnifePaint = [&]() -> int& {
        return previewT ? cfg.skinKnifePaintT : cfg.skinSelections[knifeWid];
    };
    auto teamKnifeType = [&]() -> int& {
        return previewT ? cfg.skinKnifeTypeT : cfg.skinKnifeType;
    };
    auto teamKnifeWear = [&]() -> float& {
        return previewT ? cfg.skinKnifeWearT : cfg.skinWear[knifeWid];
    };
    auto teamKnifeSeed = [&]() -> int& {
        return previewT ? cfg.skinKnifeSeedT : cfg.skinSeed[knifeWid];
    };
    auto paintOf = [&](const Skins::WeaponInfo* w) -> int {
        if (!w) return 0;
        return (w->key == "knife") ? teamKnifePaint() : cfg.skinSelections[w->id];
    };
    auto setPaintOf = [&](const Skins::WeaponInfo* w, int pk) {
        if (!w) return;
        if (w->key == "knife") teamKnifePaint() = pk;
        else cfg.skinSelections[w->id] = pk;
    };
    const Skins::SkinInfo* selectedSkin = nullptr;
    if (catOk && wsel)
        selectedSkin = cat.ResolveForTeam(wsel->id, paintOf(wsel),
                                          cfg.skinPreviewTeam);

    // Shared preview tint from the selected paint kit.
    float tr = 1.f, tg = 1.f, tb = 1.f;
    if (selectedSkin) {
        const float m = std::clamp(selectedSkin->metallic, 0.f, 1.f);
        const float rough = std::clamp(selectedSkin->roughness, 0.f, 1.f);
        const float lift = 0.62f + 0.55f * m;
        tr = selectedSkin->color[0] * lift + 0.08f * (1.f - rough);
        tg = selectedSkin->color[1] * lift + 0.08f * (1.f - rough);
        tb = selectedSkin->color[2] * lift + 0.08f * (1.f - rough);
        if (selectedSkin->pattern != 0) {
            tr = tr * 0.65f + selectedSkin->accent[0] * 0.35f;
            tg = tg * 0.65f + selectedSkin->accent[1] * 0.35f;
            tb = tb * 0.65f + selectedSkin->accent[2] * 0.35f;
        }
        tr = std::clamp(tr, 0.f, 1.f);
        tg = std::clamp(tg, 0.f, 1.f);
        tb = std::clamp(tb, 0.f, 1.f);
    }

    static char weaponQuery[64] = "";
    static char skinQuery[64] = "";
    static bool skinDetailOpen = false;
    static bool skinTypeStage = false; // knife/gloves: pick model type first, then finish
    static bool skinAgentOpen = false;
    static int skinSortMode = 0;      // 0 rarest, 1 commonest, 2 name
    static int skinTeamFilter = 0;    // 0 all, 1 CT, 2 T
    static int rarityFilterRank = -1; // -1 all, 0..5 rarity tier

    // ================= AGENT SKINS PAGE: choose character skin for the team =================
    if (skinAgentOpen) {
        const int team = cfg.skinPreviewTeam;
        const int agentCount = Skins::AgentsForTeamCount(team);
        int& selectedAgent = (team == Skins::kTeamT) ? cfg.skinAgentT : cfg.skinAgentCT;
        selectedAgent = std::clamp(selectedAgent, 0, std::max(0, agentCount - 1));
        const float availX = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 normalText = dark ? IM_COL32(228, 232, 238, 255) : IM_COL32(30, 34, 40, 255);
        const ImU32 dimText = dark ? IM_COL32(140, 148, 158, 255) : IM_COL32(110, 116, 126, 255);
        const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
        const ImU32 accSolid = ImGui::ColorConvertFloat4ToU32(acc);
        const ImU32 cardBg = dark ? IM_COL32(25, 26, 31, 255) : IM_COL32(240, 242, 246, 255);
        const ImU32 cardBorder = dark ? IM_COL32(255, 255, 255, 24) : IM_COL32(0, 0, 0, 26);
        SearchAnchor("skins_skinlist");
        const ImVec2 topP = ImGui::GetCursorScreenPos();
        const ImVec2 topQ(topP.x + availX, topP.y + 42.f * gs);
        const float backW = 132.f * gs;
        const ImVec2 backMin(topQ.x - backW - 8.f * gs, topP.y + 5.f * gs);
        const ImVec2 backMax(topQ.x - 8.f * gs, topQ.y - 5.f * gs);
        ImGui::InvisibleButton("##skins_agent_top", ImVec2(availX, 42.f * gs));
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool overBack = mouse.x >= backMin.x && mouse.x <= backMax.x &&
                              mouse.y >= backMin.y && mouse.y <= backMax.y;
        const bool backClicked = ImGui::IsItemClicked() && overBack;
        dl->AddRectFilled(topP, topQ, dark ? IM_COL32(21, 22, 26, 255) : IM_COL32(232, 234, 239, 255), 7.f);
        dl->AddRect(topP, topQ, cardBorder, 7.f, 0, 1.f);
        dl->AddText(fontBold_, 13.f * gs, ImVec2(topP.x + 16.f * gs, topP.y + 13.f * gs), normalText,
                    team == Skins::kTeamT ? T("Скины персонажа · T", "Agent skins · T")
                                          : T("Скины персонажа · CT", "Agent skins · CT"));
        dl->AddRectFilled(backMin, backMax, overBack ? IM_COL32(230, 58, 68, 255) : IM_COL32(201, 44, 54, 255), 6.f);
        {
            const char* backText = T("← Назад", "← Back");
            const ImVec2 bs = fontBold_ ? fontBold_->CalcTextSizeA(13.f * gs, 1e9f, 0.f, backText) : ImVec2(0, 0);
            dl->AddText(fontBold_, 13.f * gs,
                        ImVec2(backMin.x + (backMax.x - backMin.x - bs.x) * 0.5f,
                               backMin.y + (backMax.y - backMin.y - bs.y) * 0.5f),
                        IM_COL32(255, 255, 255, 255), backText);
        }
        if (backClicked) { skinAgentOpen = false; return; }
        ImGui::Dummy(ImVec2(availX, 6.f * gs));
        ImGui::Spacing();
        ImGui::BeginChild("##skins_agent_grid", ImVec2(0, 0), false);
        const float innerW = ImGui::GetContentRegionAvail().x;
        const float gapC = 7.f;
        const float minW = 150.f * gs;
        int cols = std::clamp(static_cast<int>((innerW + gapC) / (minW + gapC)), 2, 6);
        const float cardW = (innerW - gapC * (cols - 1)) / cols;
        const float cardH = 84.f * gs;
        ImDrawList* gdl = ImGui::GetWindowDrawList();
        for (int i = 0; i < agentCount; ++i) {
            const int gidx = Skins::AgentGlobalIndex(i, team);
            const Skins::AgentSkin& ag = Skins::kAgents[gidx];
            const bool sel = (selectedAgent == i);
            ImGui::PushID((team * 100) + i);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##agentcard", ImVec2(cardW, cardH));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) selectedAgent = i;
            const ImVec2 q(p.x + cardW, p.y + cardH);
            gdl->AddRectFilled(p, q, cardBg, 6.f);
            if (sel) gdl->AddRect(p, q, accSolid, 6.f, 0, 2.f);
            else if (hov) gdl->AddRect(p, q, IM_COL32(acc.x * 255, acc.y * 255, acc.z * 255, 120), 6.f, 0, 1.3f);
            else gdl->AddRect(p, q, cardBorder, 6.f, 0, 1.f);
            // Mini colored silhouette of the agent (suit + accent + skin).
            const ImU32 suitCol = ImGui::ColorConvertFloat4ToU32(ImVec4(ag.suit[0], ag.suit[1], ag.suit[2], 1.f));
            const ImU32 accCol = ImGui::ColorConvertFloat4ToU32(ImVec4(ag.accent[0], ag.accent[1], ag.accent[2], 1.f));
            const ImU32 skinCol = ImGui::ColorConvertFloat4ToU32(ImVec4(ag.skin[0], ag.skin[1], ag.skin[2], 1.f));
            const ImVec2 c(p.x + 32.f * gs, p.y + cardH * 0.5f);
            gdl->AddCircleFilled(ImVec2(c.x, c.y - 17.f * gs), 10.f * gs, skinCol, 18);
            gdl->AddRectFilled(ImVec2(c.x - 15.f * gs, c.y - 5.f * gs),
                               ImVec2(c.x + 15.f * gs, c.y + 26.f * gs), suitCol, 5.f);
            gdl->AddRectFilled(ImVec2(c.x - 11.f * gs, c.y + 1.f * gs),
                               ImVec2(c.x + 11.f * gs, c.y + 17.f * gs), accCol, 3.f);
            gdl->AddCircleFilled(ImVec2(c.x, c.y - 22.f * gs), 8.f * gs, accCol, 16);
            const float tx = p.x + 62.f * gs;
            const char* name = ru ? ag.nameRu : ag.nameEn;
            gdl->PushClipRect(ImVec2(tx, p.y + 6.f * gs), ImVec2(q.x - 6.f * gs, q.y - 6.f * gs), true);
            gdl->AddText(fontBody_, 12.f * gs, ImVec2(tx, p.y + 20.f * gs), normalText, name);
            gdl->AddText(fontBody_, 10.f * gs, ImVec2(tx, p.y + 42.f * gs), dimText,
                         sel ? T("Выбран", "Selected") : T("Нажмите, чтобы выбрать", "Click to select"));
            gdl->PopClipRect();
            ImGui::PopID();
            if ((i % cols) != cols - 1 && i + 1 < agentCount) ImGui::SameLine(0.f, gapC);
        }
        ImGui::EndChild();
        return;
    }

    // ================= DETAIL PAGE: all skins of the selected weapon =================
    if (skinDetailOpen && catOk && wsel) {
        SearchAnchor("skins_skinlist");
        // The whole detail page scrolls as one region so the skin grid is
        // reachable with the mouse wheel even when the preview takes height.
        ImGui::BeginChild("##skins_detail_scroll", ImVec2(0, 0), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float availX = ImGui::GetContentRegionAvail().x;
        const float availY = ImGui::GetContentRegionAvail().y;
        const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
        const ImU32 accSolid = ImGui::ColorConvertFloat4ToU32(acc);
        const ImU32 accLine = ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, 0.95f));
        const ImU32 normalText = dark ? IM_COL32(228, 232, 238, 255) : IM_COL32(30, 34, 40, 255);
        const ImU32 dimText = dark ? IM_COL32(140, 148, 158, 255) : IM_COL32(110, 116, 126, 255);
        const ImU32 cardBg = dark ? IM_COL32(25, 26, 31, 255) : IM_COL32(240, 242, 246, 255);
        const ImU32 cardBorder = dark ? IM_COL32(255, 255, 255, 24) : IM_COL32(0, 0, 0, 26);

        const int knifePreviewDef = teamKnifeType() > 0 ? teamKnifeType() : (previewT ? 59 : 42);
        auto drawKnifeImage = [&](ImDrawList* draw, int def, const ImVec2& p, const ImVec2& q) {
            char slug[24];
            std::snprintf(slug, sizeof(slug), "knife_%d", def);
            const UiIcons::Texture* tex = LoadUiIconTexture(device_, slug);
            if (!tex || tex->w <= 0 || tex->h <= 0) return;
            const float scale = std::min((q.x - p.x) / tex->w, (q.y - p.y) / tex->h);
            const ImVec2 size(tex->w * scale, tex->h * scale);
            const ImVec2 start((p.x + q.x - size.x) * 0.5f, (p.y + q.y - size.y) * 0.5f);
            draw->AddImage(reinterpret_cast<ImTextureID>(tex->srv), start,
                           ImVec2(start.x + size.x, start.y + size.y));
        };

        // Shared 3D model preview for both the type chooser and the finish list.
        // The model is team-independent (the same CS2 knife/glove models are used
        // by CT and T), so the cache key never includes the preview team.
        auto drawDetailWeaponPreview = [&](float width, float prevH, int gloveTypeOverride) {
            ImDrawList* wdl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 q(p.x + width, p.y + prevH);
            if (wsel->key == "knife") {
                wdl->AddRectFilled(p, q, cardBg, 14.f * gs);
                drawKnifeImage(wdl, knifePreviewDef, ImVec2(p.x + 12.f * gs, p.y + 8.f * gs),
                               ImVec2(q.x - 12.f * gs, q.y - 8.f * gs));
                ImGui::Dummy(ImVec2(width, prevH));
                return;
            }
            wdl->AddRectFilled(p, q, dark ? IM_COL32(20, 18, 27, 255) : IM_COL32(240, 240, 246, 255), 8.f);
            const float glow[3] = {
                selectedSkin ? selectedSkin->accent[0] : 0.32f,
                selectedSkin ? selectedSkin->accent[1] : 0.28f,
                selectedSkin ? selectedSkin->accent[2] : 0.42f,
            };
            const ImU32 glowCol = ImGui::ColorConvertFloat4ToU32(ImVec4(glow[0], glow[1], glow[2], 0.22f));
            wdl->AddRectFilled(ImVec2(p.x + width * 0.16f, p.y + prevH * 0.16f),
                               ImVec2(q.x - width * 0.16f, q.y - prevH * 0.12f), glowCol, 12.f);
            wdl->AddRect(p, q, cardBorder, 8.f, 0, 1.f);

            static p3d::CharacterPreview detailPreview;
            static p3d::D3D11PreviewTexture detailTexture;
            static std::string detailLoadedKey;
            static bool detailPackLoaded = false;
            static int detailAppliedPk = -2;
            const int chosenPk = paintOf(wsel);
            std::string modelKey = wsel->key;
            if (modelKey == "gloves") {
                // Different glove families use their real CS2 models. Use the chosen
                // finish's family, or the explicit glove type when no finish is set.
                int typeDef = gloveTypeOverride > 0 ? gloveTypeOverride
                            : (cfg.skinGloveType > 0 ? cfg.skinGloveType
                                                     : Skins::GloveTypeForSynthetic(chosenPk));
                if (typeDef == 5032) modelKey = "gloves_handwrap";
                else if (typeDef == 5035) modelKey = "gloves_hydra";
                else if (typeDef == 5033) modelKey = "gloves_hardknuckle";
                else if (typeDef == 5031) modelKey = "gloves_motorcycle";
                else if (typeDef == 5034) modelKey = "gloves_specialist";
                else modelKey = "gloves_sporty";
            }
            const std::string wantKey = modelKey;
            if (wantKey != detailLoadedKey) {
                detailLoadedKey = wantKey;
                detailPackLoaded = false;
                detailAppliedPk = -2;
                const std::string rel = "Skins\\models\\weapon_" + modelKey + ".obj";
                char path[MAX_PATH];
                bool loadedReal = ResourcePath(rel.c_str(), path, sizeof(path)) &&
                                  detailPreview.loadObj(path);
                if (loadedReal) {
                    char packPath[MAX_PATH];
                    const std::string packRel = "Skins\\models\\weapon_" + modelKey + ".skn";
                    if (ResourcePath(packRel.c_str(), packPath, sizeof(packPath)))
                        detailPackLoaded = detailPreview.loadSkinPack(packPath);
                } else {
                    const char* kind = "rifle";
                    if (wsel->key == "knife") kind = "knife";
                    else if (wsel->key == "gloves") kind = "gloves";
                    else if (wsel->key == "zeus") kind = "zeus";
                    else if (wsel->group == 0) kind = "pistol";
                    else if (wsel->group == 1) kind = "smg";
                    else if (wsel->group == 2) kind = "lmg";
                    else if (wsel->group == 4) kind = "sniper";
                    else if (wsel->group == 5) kind = "shotgun";
                    const float base[3] = { 0.52f, 0.55f, 0.60f };
                    const float accent[3] = { 0.32f, 0.35f, 0.42f };
                    detailPreview.loadProceduralWeapon(kind, base, accent, 0);
                }
                detailPreview.setAutoRotate(false);
            }
            // Apply real CS2 finish colors baked from each paint kit's material
            // texture and the model's UVs. The default skin keeps the base model
            // colors; only a missing pack / fallback mesh uses the catalog tint.
            if (chosenPk != detailAppliedPk) {
                const bool applied = detailPackLoaded && detailPreview.setSkinPaintKit(chosenPk);
                detailAppliedPk = chosenPk;
                if (applied) {
                    detailPreview.setMeshTint(1.f, 1.f, 1.f);
                } else if (detailPackLoaded) {
                    // Real model/pack exists but this finish (e.g. vanilla knife)
                    // uses the base game texture colors.
                    detailPreview.setSkinPaintKit(0);
                    detailPreview.setMeshTint(1.f, 1.f, 1.f);
                } else if (selectedSkin) {
                    detailPreview.setMeshTint(tr, tg, tb);
                } else {
                    detailPreview.setMeshTint(1.f, 1.f, 1.f);
                }
            }
            // Transparent model rendered over the background panel; drag = rotate.
            p3d::drawCharacterPreview("skins-detail-weapon-3d", detailPreview, detailTexture,
                                      device_, ctx_, ImVec2(width, prevH), 1024.f, false);
        };

        // ---- Knife/gloves: step 1 = choose model type, step 2 = choose finish ----
        const bool isKnife = (wsel->key == "knife");
        const bool isGloves = (wsel->key == "gloves");
        if ((isKnife && teamKnifeType() == 0) || (isGloves && cfg.skinGloveType == 0))
            skinTypeStage = true;
        if (skinTypeStage && (isKnife || isGloves)) {
            const float topH = 42.f * gs;
            const ImVec2 topP = ImGui::GetCursorScreenPos();
            const ImVec2 topQ(topP.x + availX, topP.y + topH);
            const float backW = 132.f * gs;
            const ImVec2 backMin(topQ.x - backW - 8.f * gs, topP.y + 5.f * gs);
            const ImVec2 backMax(topQ.x - 8.f * gs, topQ.y - 5.f * gs);
            ImGui::InvisibleButton("##skin_type_top", ImVec2(availX, topH));
            const bool topHovered = ImGui::IsItemHovered();
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool overBack = mouse.x >= backMin.x && mouse.x <= backMax.x &&
                                  mouse.y >= backMin.y && mouse.y <= backMax.y;
            const bool backClicked = ImGui::IsItemClicked() && overBack;
            dl->AddRectFilled(topP, topQ, dark ? IM_COL32(21, 22, 26, 255) : IM_COL32(232, 234, 239, 255), 7.f);
            dl->AddRect(topP, topQ, cardBorder, 7.f, 0, 1.f);
            dl->AddText(fontBold_, 12.f * gs, ImVec2(topP.x + 16.f * gs, topP.y + (topH - 12.f * gs) * 0.5f),
                        normalText, isKnife ? T("ВЫБОР НОЖА", "KNIFE TYPE") : T("ВЫБОР ПЕРЧАТОК", "GLOVE TYPE"));
            const bool backHover = topHovered && overBack;
            dl->AddRectFilled(backMin, backMax, backHover ? IM_COL32(230, 58, 68, 255) : IM_COL32(201, 44, 54, 255), 6.f);
            {
                const char* backText = T("← Назад", "← Back");
                const ImVec2 bs = fontBold_ ? fontBold_->CalcTextSizeA(13.f * gs, 1e9f, 0.f, backText) : ImVec2(0, 0);
                dl->AddText(fontBold_, 13.f * gs,
                            ImVec2(backMin.x + (backMax.x - backMin.x - bs.x) * 0.5f,
                                   backMin.y + (backMax.y - backMin.y - bs.y) * 0.5f),
                            IM_COL32(255, 255, 255, 255), backText);
            }
            if (backClicked) {
                skinDetailOpen = false;
                skinTypeStage = false;
                ImGui::EndChild();
                return;
            }
            ImGui::Dummy(ImVec2(availX, 4.f * gs));
            ImGui::Spacing();

            // Left: live 3D model of the selected (or first supported) type, so the
            // knife/gloves model is visible on both CT and T during type selection.
            // Right: scrollable type cards.
            const float stageH = (std::max)(120.f * gs, ImGui::GetContentRegionAvail().y - 2.f * gs);
            const float prevW = std::clamp(availX * 0.34f, 180.f * gs, 320.f * gs);
            ImGui::BeginChild("##skin_type_preview", ImVec2(prevW, stageH), false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                int typePreviewDef = 0;
                if (isGloves) {
                    size_t tn = 0;
                    const Skins::GloveTypeInfo* tlist = Skins::GloveTypes(&tn);
                    typePreviewDef = cfg.skinGloveType > 0
                        ? cfg.skinGloveType
                        : (tn > 0 ? tlist[0].defIndex : 5030);
                }
                const ImVec2 pvAvail = ImGui::GetContentRegionAvail();
                drawDetailWeaponPreview((std::max)(60.f, pvAvail.x),
                                        (std::max)(96.f * gs, pvAvail.y),
                                        typePreviewDef);
            }
            ImGui::EndChild();
            ImGui::SameLine(0.f, 10.f * gs);
            ImGui::BeginChild("##skin_type_grid", ImVec2(0, stageH), false);
            ImDrawList* gridDl = ImGui::GetWindowDrawList();
            const float gridW = ImGui::GetContentRegionAvail().x;
            const float gapC = 7.f;
            const int cols = std::clamp(static_cast<int>((gridW + gapC) / (150.f * gs + gapC)), 1, 3);
            const float cardW = (std::max)(80.f, (gridW - gapC * (cols - 1)) / cols);
            const float cardH = (isKnife ? 104.f : 58.f) * gs;
            int idx = 0;
            auto drawTypeCard = [&](int defIndex, const char* nameRu, const char* nameEn, int finishCount) {
                const bool sel = isKnife ? (teamKnifeType() == defIndex)
                                         : (cfg.skinGloveType == defIndex);
                ImGui::PushID(defIndex);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##typecard", ImVec2(cardW, cardH));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) {
                    if (isKnife) {
                        teamKnifeType() = defIndex;
                    } else {
                        cfg.skinGloveType = defIndex;
                        const int pk = cfg.skinSelections[wsel->id];
                        if (pk > 0 && Skins::GloveTypeForSynthetic(pk) != defIndex)
                            cfg.skinSelections[wsel->id] = 0;
                    }
                    skinTypeStage = false;
                }
                const ImVec2 q(p.x + cardW, p.y + cardH);
                gridDl->AddRectFilled(p, q, cardBg, 6.f);
                if (sel) gridDl->AddRect(p, q, accSolid, 6.f, 0, 2.f);
                else if (hov) gridDl->AddRect(p, q, IM_COL32(acc.x * 255, acc.y * 255, acc.z * 255, 120), 6.f, 0, 1.3f);
                else gridDl->AddRect(p, q, cardBorder, 6.f, 0, 1.f);
                gridDl->PushClipRect(ImVec2(p.x + 8.f * gs, p.y), ImVec2(q.x - 6.f * gs, q.y), true);
                const float textTop = (isKnife ? 62.f : 12.f) * gs;
                if (isKnife) drawKnifeImage(gridDl, defIndex, ImVec2(p.x + 6.f * gs, p.y + 4.f * gs),
                                            ImVec2(q.x - 6.f * gs, p.y + 58.f * gs));
                gridDl->AddText(fontBold_, 12.f * gs, ImVec2(p.x + 10.f * gs, p.y + textTop),
                                normalText, ru ? nameRu : nameEn);
                gridDl->PopClipRect();
                if (finishCount > 0 || isKnife) {
                    char sub[64];
                    std::snprintf(sub, sizeof(sub), "%s: %d", T("скинов", "skins"), finishCount);
                    gridDl->PushClipRect(ImVec2(p.x + 8.f * gs, p.y), ImVec2(q.x - 6.f * gs, q.y), true);
                    gridDl->AddText(fontBody_, 10.f * gs, ImVec2(p.x + 10.f * gs, p.y + textTop + 20.f * gs), dimText, sub);
                    gridDl->PopClipRect();
                }
                ImGui::PopID();
                if ((idx % cols) != cols - 1) ImGui::SameLine(0.f, gapC);
                ++idx;
            };
            if (isKnife) {
                size_t n = 0;
                const Skins::KnifeTypeInfo* types = Skins::KnifeTypes(&n);
                int total = static_cast<int>(wsel->skins.size());
                for (size_t i = 0; i < n; ++i)
                    drawTypeCard(types[i].defIndex, types[i].nameRu, types[i].nameEn, total);
            } else {
                size_t n = 0;
                const Skins::GloveTypeInfo* types = Skins::GloveTypes(&n);
                for (size_t i = 0; i < n; ++i) {
                    int count = 0;
                    for (const Skins::SkinInfo& sk : wsel->skins)
                        if (Skins::GloveTypeForSynthetic(sk.paintKit) == types[i].defIndex) ++count;
                    drawTypeCard(types[i].defIndex, types[i].nameRu, types[i].nameEn, count);
                }
            }
            ImGui::EndChild();
            ImGui::EndChild();
            return;
        }

        auto RarityRank = [](const std::string& r) -> int {
            auto has = [&](const char* s) { return r.find(s) != std::string::npos; };
            if (has("Contraband")) return 6;
            if (has("Covert")) return 5;
            if (has("Classified")) return 4;
            if (has("Restricted")) return 3;
            if (has("Mil-Spec")) return 2;
            if (has("Industrial")) return 1;
            if (has("Consumer")) return 0;
            return 0;
        };

        // ---- Top bar: weapon/category caption + red Back button ----
        const float topH = 42.f * gs;
        const ImVec2 topP = ImGui::GetCursorScreenPos();
        const ImVec2 topQ(topP.x + availX, topP.y + topH);
        const float backW = 132.f * gs;
        const ImVec2 backMin(topQ.x - backW - 8.f * gs, topP.y + 5.f * gs);
        const ImVec2 backMax(topQ.x - 8.f * gs, topQ.y - 5.f * gs);
        ImGui::InvisibleButton("##skin_detail_top", ImVec2(availX, topH));
        const bool topHovered = ImGui::IsItemHovered();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool overBack = mouse.x >= backMin.x && mouse.x <= backMax.x &&
                              mouse.y >= backMin.y && mouse.y <= backMax.y;
        const bool backClicked = ImGui::IsItemClicked() && overBack;
        dl->AddRectFilled(topP, topQ, dark ? IM_COL32(21, 22, 26, 255) : IM_COL32(232, 234, 239, 255), 7.f);
        dl->AddRect(topP, topQ, cardBorder, 7.f, 0, 1.f);
        {
            const wchar_t* unused = nullptr; (void)unused;
            dl->AddText(fontBody_, 11.f * gs, ImVec2(topP.x + 16.f * gs, topP.y + (topH - 11.f * gs) * 0.5f),
                        dimText, ICON_FA_SLIDERS);
            std::string caption = ru ? wsel->nameRu : wsel->nameEn;
            for (char& ch : caption) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            dl->AddText(fontBold_, 12.f * gs, ImVec2(topP.x + 38.f * gs, topP.y + (topH - 12.f * gs) * 0.5f),
                        normalText, caption.c_str());
        }
        const bool backHover = topHovered && overBack;
        dl->AddRectFilled(backMin, backMax, backHover ? IM_COL32(230, 58, 68, 255) : IM_COL32(201, 44, 54, 255), 6.f);
        {
            const char* backText = T("← Назад", "← Back");
            const ImVec2 bs = fontBold_ ? fontBold_->CalcTextSizeA(13.f * gs, 1e9f, 0.f, backText) : ImVec2(0, 0);
            dl->AddText(fontBold_, 13.f * gs,
                        ImVec2(backMin.x + (backMax.x - backMin.x - bs.x) * 0.5f,
                               backMin.y + (backMax.y - backMin.y - bs.y) * 0.5f),
                        IM_COL32(255, 255, 255, 255), backText);
        }
        if (backClicked) {
            skinDetailOpen = false;
            ImGui::EndChild();
            return;
        }
        ImGui::Dummy(ImVec2(availX, 4.f * gs));

        // Current accessory type + button to go back to the type chooser.
        if (isKnife || isGloves) {
            std::string typeName;
            if (isKnife) {
                size_t n = 0;
                const Skins::KnifeTypeInfo* types = Skins::KnifeTypes(&n);
                for (size_t i = 0; i < n; ++i)
                    if (types[i].defIndex == teamKnifeType()) typeName = ru ? types[i].nameRu : types[i].nameEn;
            } else {
                size_t n = 0;
                const Skins::GloveTypeInfo* types = Skins::GloveTypes(&n);
                for (size_t i = 0; i < n; ++i)
                    if (types[i].defIndex == cfg.skinGloveType) typeName = ru ? types[i].nameRu : types[i].nameEn;
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s: %s", isKnife ? T("Тип ножа", "Knife type") : T("Тип перчаток", "Glove type"),
                                typeName.c_str());
            ImGui::SameLine(0.f, 8.f * gs);
            if (ImGui::Button(T("Сменить тип", "Change type"), ImVec2(120.f * gs, 0))) {
                skinTypeStage = true;
                ImGui::EndChild();
                return;
            }
        }

        // ---- Skin title, rarity/collection subtitle, underline ----
        const char* wname = ru ? wsel->nameRu.c_str() : wsel->nameEn.c_str();
        const char* sname = selectedSkin ? (ru ? selectedSkin->nameRu.c_str() : selectedSkin->nameEn.c_str())
                                         : T("По умолчанию", "Default");
        std::string title = std::string(wname) + " | " + sname;
        {
            UiIcons::Texture* titleIcon = LoadUiIconTexture(device_, wsel->icon.c_str());
            const float titleH = 24.f * gs;
            const ImVec2 ts = fontBold_ ? fontBold_->CalcTextSizeA(titleH, 1e9f, 0.f, title.c_str()) : ImVec2(0, 0);
            float x = (availX - ts.x) * 0.5f;
            if (titleIcon) {
                const float ih = 18.f * gs;
                const float iw = ih * titleIcon->aspect();
                x -= (iw + 8.f * gs);
            }
            const ImVec2 p = ImGui::GetCursorScreenPos();
            float tx = p.x + std::max(4.f, x);
            if (titleIcon) {
                const float ih = 18.f * gs;
                const float iw = ih * titleIcon->aspect();
                dl->AddImage(reinterpret_cast<ImTextureID>(titleIcon->srv),
                             ImVec2(tx, p.y + 4.f * gs), ImVec2(tx + iw, p.y + 4.f * gs + ih),
                             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(215, 220, 228, 255));
                tx += iw + 8.f * gs;
            }
            dl->AddText(fontBold_, titleH, ImVec2(tx, p.y), normalText, title.c_str());
            const float titleBottom = p.y + 30.f * gs;
            const float lineW = std::min(availX * 0.55f, ts.x + 70.f * gs);
            dl->AddRectFilled(ImVec2(p.x + (availX - lineW) * 0.5f, titleBottom),
                              ImVec2(p.x + (availX + lineW) * 0.5f, titleBottom + 2.5f * gs),
                              accSolid, 1.f);
            std::string sub;
            if (selectedSkin) {
                const char* rar = ru ? selectedSkin->rarityRu.c_str() : selectedSkin->rarity.c_str();
                const char* coll = ru ? selectedSkin->collectionRu.c_str() : selectedSkin->collectionEn.c_str();
                sub = rar;
                if (coll[0]) { sub += " · "; sub += coll; }
            } else {
                sub = T("Прямо с завода", "Factory default");
            }
            const ImVec2 ss = fontBody_ ? fontBody_->CalcTextSizeA(11.5f * gs, 1e9f, 0.f, sub.c_str()) : ImVec2(0, 0);
            dl->AddText(fontBody_, 11.5f * gs,
                        ImVec2(p.x + (availX - ss.x) * 0.5f, titleBottom + 8.f * gs),
                        dimText, sub.c_str());
            ImGui::Dummy(ImVec2(availX, 30.f * gs + 8.f * gs + ss.y + 4.f * gs));
        }

        // ---- Large colored 3D weapon preview (procedural mesh per weapon/skin) ----
        const float prevH = std::clamp(availY * 0.27f, 130.f * gs, 230.f * gs);
        drawDetailWeaponPreview(availX, prevH, 0);

        // ---- Filter toolbar: team chips on the left, rarity dots on the right ----
        {
            const float chipH = 30.f * gs;
            const char* chipLabels[3] = { T("Все", "All"), "CT", "T" };
            for (int i = 0; i < 3; ++i) {
                ImGui::PushID(1000 + i);
                const bool on = (skinTeamFilter == i);
                if (on) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(acc.x, acc.y, acc.z, 1.f));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.12f, 0.13f, 0.15f, 1.f) : ImVec4(0.86f, 0.87f, 0.90f, 1.f));
                    ImGui::PushStyleColor(ImGuiCol_Text, dark ? ImVec4(0.72f, 0.75f, 0.80f, 1.f) : ImVec4(0.24f, 0.27f, 0.32f, 1.f));
                }
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
                if (ImGui::Button(chipLabels[i], ImVec2(38.f * gs, chipH))) skinTeamFilter = i;
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
                ImGui::PopID();
                ImGui::SameLine(0.f, 5.f);
            }
            // Rarity dots (6 tiers) + reset; pushed to the right side.
            const float dotsW = 6.f * 34.f * gs + 38.f * gs;
            const float curX = ImGui::GetCursorPosX();
            const float targetX = std::max(curX, ImGui::GetContentRegionMax().x - dotsW);
            ImGui::SameLine(targetX);
            const float rarityCols[6][3] = {
                { 0.69f, 0.76f, 0.85f }, { 0.36f, 0.60f, 0.85f }, { 0.29f, 0.41f, 1.00f },
                { 0.53f, 0.28f, 1.00f }, { 0.82f, 0.33f, 0.85f }, { 0.90f, 0.20f, 0.24f },
            };
            const char* rarityNames[6] = {
                T("Consumer", "Consumer"), T("Industrial", "Industrial"), T("Mil-Spec", "Mil-Spec"),
                T("Restricted", "Restricted"), T("Classified", "Classified"), T("Covert", "Covert")
            };
            for (int r = 0; r < 6; ++r) {
                ImGui::PushID(2000 + r);
                const bool on = (rarityFilterRank == r);
                const ImVec2 bp = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##rdot", ImVec2(30.f * gs, chipH));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) rarityFilterRank = on ? -1 : r;
                const ImVec2 c(bp.x + 15.f * gs, bp.y + chipH * 0.5f);
                if (on) dl->AddCircle(c, 13.f * gs, accSolid, 20, 2.f);
                else if (hov) dl->AddCircle(c, 13.f * gs, cardBorder, 20, 1.f);
                dl->AddCircleFilled(c, 9.f * gs,
                    ImGui::ColorConvertFloat4ToU32(ImVec4(rarityCols[r][0], rarityCols[r][1], rarityCols[r][2], 1.f)), 20);
                if (hov) ImGui::SetTooltip("%s", rarityNames[r]);
                ImGui::PopID();
                ImGui::SameLine(0.f, 4.f);
            }
            ImGui::PushID("rdot_reset");
            if (ImGui::Button(T("×", "×"), ImVec2(30.f * gs, chipH))) {
                rarityFilterRank = -1;
                skinTeamFilter = 0;
            }
            ImGui::PopID();
        }
        ImGui::Spacing();

        // ---- Search + sort row ----
        {
            const float sortW = 92.f * gs;
            const float searchW = std::max(120.f * gs, availX - (sortW + 4.f) * 3.f - 10.f);
            ImGui::SetNextItemWidth(searchW);
            ImGui::InputTextWithHint("##skins_skin_search", T("Поиск отделки...", "Search finish..."),
                                     skinQuery, sizeof(skinQuery));
            const char* sortLabels[3] = { T("Редкие", "Rarest"), T("Частые", "Commonest"), T("Имя", "Name") };
            for (int i = 0; i < 3; ++i) {
                ImGui::SameLine(0.f, 4.f);
                ImGui::PushID(3000 + i);
                const bool on = (skinSortMode == i);
                if (on) {
                    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(206, 46, 58, 255));
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.12f, 0.13f, 0.15f, 1.f) : ImVec4(0.86f, 0.87f, 0.90f, 1.f));
                    ImGui::PushStyleColor(ImGuiCol_Text, dark ? ImVec4(0.72f, 0.75f, 0.80f, 1.f) : ImVec4(0.24f, 0.27f, 0.32f, 1.f));
                }
                if (ImGui::Button(sortLabels[i], ImVec2(sortW, 0))) skinSortMode = i;
                ImGui::PopStyleColor(2);
                ImGui::PopID();
            }
        }
            SearchAnchor("skins_wear_seed");
        {
            const int wid = wsel->id;
            float& wearRef = (wsel->key == "knife") ? teamKnifeWear() : cfg.skinWear[wid];
            int& seedRef = (wsel->key == "knife") ? teamKnifeSeed() : cfg.skinSeed[wid];
            float wear = std::clamp(wearRef > 0.f ? wearRef : 0.0001f, 0.0001f, 1.f);
            int seed = std::clamp(seedRef, 0, 1000);
            ImGui::SameLine(0.f, 6.f * gs);
            const float seedW = 92.f * gs;
            const float wearW = std::max(110.f * gs, availX - seedW - 78.f * gs);
            ImGui::SetNextItemWidth(wearW);
            if (ImGui::SliderFloat("##skins_wear_val", &wear, 0.0001f, 1.f, "%.4f",
                                   ImGuiSliderFlags_Logarithmic))
                wearRef = std::clamp(wear, 0.0001f, 1.f);
            ImGui::SameLine(0.f, 8.f * gs);
            TextDimWrapped(T("Seed", "Seed"));
            ImGui::SameLine(0.f, 6.f * gs);
            ImGui::SetNextItemWidth(seedW);
            if (ImGui::InputInt("##skins_seed_val", &seed, 1, 10))
                seedRef = std::clamp(seed, 0, 1000);
        }
        ImGui::Spacing();

        // ---- All skins of this weapon (grid cards, searchable/sortable) ----
        if (!catOk) {
            TextDimWrapped(T("Нет данных каталога", "No catalog data"));
        } else {
            const std::string sq = Search::detail::Normalize(skinQuery);
            struct SkinEntry { const Skins::SkinInfo* s = nullptr; bool isDefault = false; int rank = -1; };
            std::vector<SkinEntry> items;
            const int teamWant = (skinTeamFilter == 1) ? Skins::kTeamCT
                               : (skinTeamFilter == 2) ? Skins::kTeamT : 0;
            auto matchQuery = [&](const Skins::SkinInfo& s) {
                if (sq.empty()) return true;
                std::string hay = s.nameRu + " " + s.nameEn + " " + s.rarity + " " +
                                  s.rarityRu + " " + s.collectionEn + " " + s.collectionRu +
                                  " " + s.id + " " + std::to_string(s.paintKit);
                return Search::detail::Normalize(hay).find(sq) != std::string::npos;
            };
            if (sq.empty() || Search::detail::Normalize(T("Без скина Default", "No skin Default")).find(sq) != std::string::npos ||
                std::string(T("Без скина", "Default")).find(skinQuery) != std::string::npos) {
                SkinEntry d; d.isDefault = true; d.rank = 0;
                items.push_back(d);
            }
            for (const Skins::SkinInfo& s : wsel->skins) {
                if (teamWant != 0 && !Skins::TeamCompatible(s.team, teamWant)) continue;
                if (isGloves && Skins::GloveTypeForSynthetic(s.paintKit) != cfg.skinGloveType) continue;
                const int rank = RarityRank(s.rarity);
                if (rarityFilterRank >= 0 && rank != rarityFilterRank) continue;
                if (!matchQuery(s)) continue;
                SkinEntry e; e.s = &s; e.rank = rank;
                items.push_back(e);
            }
            // Keep the default card first; sort the rest (Rarest / Commonest / Name).
            if (items.size() > 1) {
                std::stable_sort(items.begin() + 1, items.end(), [&](const SkinEntry& a, const SkinEntry& b) {
                    if (skinSortMode == 2) {
                        const char* an = ru ? a.s->nameRu.c_str() : a.s->nameEn.c_str();
                        const char* bn = ru ? b.s->nameRu.c_str() : b.s->nameEn.c_str();
                        return std::string(an) < std::string(bn);
                    }
                    if (a.rank != b.rank) return skinSortMode == 0 ? (a.rank > b.rank) : (a.rank < b.rank);
                    const char* an = ru ? a.s->nameRu.c_str() : a.s->nameEn.c_str();
                    const char* bn = ru ? b.s->nameRu.c_str() : b.s->nameEn.c_str();
                    return std::string(an) < std::string(bn);
                });
            }
            const float innerW = ImGui::GetContentRegionAvail().x;
            const float cardGap = 6.f;
            const float minCardW = 92.f * gs;
            int cols = static_cast<int>((innerW + cardGap) / (minCardW + cardGap));
            cols = std::clamp(cols, 3, 8);
            const float cardW = (innerW - cardGap * (cols - 1)) / cols;
            const float cardH = 96.f * gs;
            const int chosen = paintOf(wsel);
            ImDrawList* gdl = ImGui::GetWindowDrawList();
            for (int idx = 0; idx < static_cast<int>(items.size()); ++idx) {
                const SkinEntry& e = items[idx];
                const bool isDef = e.isDefault;
                const Skins::SkinInfo* s = e.s;
                const bool compat = isDef || Skins::TeamCompatible(s->team, cfg.skinPreviewTeam);
                const bool sel = isDef ? (chosen == 0) : (chosen == s->paintKit);
                ImGui::PushID(isDef ? -1 : s->paintKit);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##skincard", ImVec2(cardW, cardH));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) {
                    if (isDef) setPaintOf(wsel, 0);
                    else if (compat) setPaintOf(wsel, s->paintKit);
                }
                const ImVec2 q(p.x + cardW, p.y + cardH);
                gdl->AddRectFilled(p, q, cardBg, 6.f);
                if (sel) gdl->AddRect(p, q, accLine, 6.f, 0, 2.f);
                else if (hov) gdl->AddRect(p, q, IM_COL32(acc.x * 255, acc.y * 255, acc.z * 255, 120), 6.f, 0, 1.2f);
                else gdl->AddRect(p, q, cardBorder, 6.f, 0, 1.f);
                // Tinted weapon icon matching the finish color.
                UiIcons::Texture* tex = LoadUiIconTexture(device_, wsel->icon.c_str());
                if (tex) {
                    float ih = 44.f * gs;
                    float iw = ih * tex->aspect();
                    const float maxW = cardW - 16.f * gs;
                    if (iw > maxW) { iw = maxW; ih = iw / tex->aspect(); }
                    float cr = 0.72f, cg = 0.75f, cb = 0.80f;
                    if (!isDef) {
                        cr = std::clamp(s->color[0] * 1.35f + 0.12f, 0.f, 1.f);
                        cg = std::clamp(s->color[1] * 1.35f + 0.12f, 0.f, 1.f);
                        cb = std::clamp(s->color[2] * 1.35f + 0.12f, 0.f, 1.f);
                        if (s->pattern != 0) {
                            cr = cr * 0.55f + s->accent[0] * 0.45f;
                            cg = cg * 0.55f + s->accent[1] * 0.45f;
                            cb = cb * 0.55f + s->accent[2] * 0.45f;
                        }
                    }
                    const float alpha = compat ? 1.f : 0.38f;
                    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(cr, cg, cb, alpha));
                    const ImVec2 ip(p.x + (cardW - iw) * 0.5f, p.y + 10.f * gs);
                    gdl->AddImage(reinterpret_cast<ImTextureID>(tex->srv), ip,
                                  ImVec2(ip.x + iw, ip.y + ih), ImVec2(0, 0), ImVec2(1, 1), tint);
                }
                // Finish name (single clipped line).
                {
                    const char* nm = isDef ? T("Без скина", "Default")
                                           : (ru ? s->nameRu.c_str() : s->nameEn.c_str());
                    gdl->PushClipRect(ImVec2(p.x + 6.f * gs, p.y + cardH - 31.f * gs),
                                      ImVec2(q.x - 6.f * gs, q.y - 8.f * gs), true);
                    gdl->AddText(fontBody_, 11.f * gs,
                                 ImVec2(p.x + 8.f * gs, p.y + cardH - 29.f * gs),
                                 compat ? normalText : dimText, nm);
                    gdl->PopClipRect();
                }
                // Rarity strip.
                float sc[3] = { 0.55f, 0.58f, 0.64f };
                if (!isDef) {
                    if (!Skins::ParseHexColor(s->rarityColor, sc)) {
                        sc[0] = s->color[0]; sc[1] = s->color[1]; sc[2] = s->color[2];
                    }
                }
                gdl->AddRectFilled(ImVec2(p.x + 8.f * gs, q.y - 7.f * gs),
                                   ImVec2(q.x - 8.f * gs, q.y - 4.f * gs),
                                   ImGui::ColorConvertFloat4ToU32(ImVec4(sc[0], sc[1], sc[2], compat ? 0.95f : 0.45f)), 1.5f);
                if (sel) {
                    gdl->AddCircleFilled(ImVec2(q.x - 12.f * gs, p.y + 12.f * gs), 7.f * gs, accSolid, 16);
                    gdl->AddText(fontBody_, 9.f * gs, ImVec2(q.x - 15.5f * gs, p.y + 5.f * gs),
                                 IM_COL32(255, 255, 255, 255), ICON_FA_CHECK);
                }
                if (hov) {
                    if (!compat) {
                        ImGui::SetTooltip("%s", s->team == Skins::kTeamCT
                            ? T("Недоступно: скин только для CT", "Unavailable: CT-only skin")
                            : T("Недоступно: скин только для T", "Unavailable: T-only skin"));
                    } else if (isDef) {
                        ImGui::SetTooltip("%s", T("Без скина (paint kit 0)", "No skin (paint kit 0)"));
                    } else {
                        const char* rar = ru ? s->rarityRu.c_str() : s->rarity.c_str();
                        const char* coll = ru ? s->collectionRu.c_str() : s->collectionEn.c_str();
                        if (coll[0])
                            ImGui::SetTooltip("%s\n%s · %s\n%s #%d", ru ? s->nameRu.c_str() : s->nameEn.c_str(),
                                              rar, coll, T("Paint kit", "Paint kit"), s->paintKit);
                        else
                            ImGui::SetTooltip("%s\n%s\n%s #%d", ru ? s->nameRu.c_str() : s->nameEn.c_str(),
                                              rar, T("Paint kit", "Paint kit"), s->paintKit);
                    }
                }
                ImGui::PopID();
                if ((idx % cols) != cols - 1 && idx + 1 < static_cast<int>(items.size()))
                    ImGui::SameLine(0.f, cardGap);
            }
            if (items.empty())
                TextDimWrapped(T("Ничего не найдено", "No matches"));
            ImGui::Dummy(ImVec2(0.f, 6.f * gs));
        }
        ImGui::EndChild();
        return;
    }

    // ================= LEFT: team toggle + 3D character + loadout slots =================
    ImGui::BeginChild("##skins_left", ImVec2(leftW, 0), false);
    SearchAnchor("skins_enable");
    {
        // Compact header row: title + master toggle.
        ImGui::PushFont(fontBold_);
        ImGui::TextUnformatted(T("Скины", "Skins"));
        ImGui::PopFont();
        bool enableShown = cfg.skinsEnabled;
        if (ToggleRow(T("Включить скины", "Enable skins"), &enableShown, nullptr,
                      FeatBindOf(cfg, FeatBind::SkinsEnabled), ru))
            cfg.skinsEnabled = enableShown;
    }

    // CT / T segmented selector (rounded pills with accent outline, like the mock).
    {
        const float bw = (ImGui::GetContentRegionAvail().x - 6.f) * 0.5f;
        auto teamBtn = [&](const char* label, int team) {
            const bool on = (cfg.skinPreviewTeam == team);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.f);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 0.22f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 0.30f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.11f, 0.12f, 0.14f, 1.f) : ImVec4(0.88f, 0.89f, 0.92f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, dark ? ImVec4(0.16f, 0.17f, 0.20f, 1.f) : ImVec4(0.82f, 0.84f, 0.88f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_Text, dark ? ImVec4(0.72f, 0.75f, 0.80f, 1.f) : ImVec4(0.24f, 0.27f, 0.32f, 1.f));
            }
            if (ImGui::Button(label, ImVec2(bw, 30.f * gs)) && !on)
                cfg.skinPreviewTeam = team;
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar();
        };
        teamBtn(T("Снаряжение CT", "CT loadout"), Skins::kTeamCT);
        ImGui::SameLine(0.f, 6.f);
        teamBtn(T("Снаряжение T", "T loadout"), Skins::kTeamT);
    }

    SearchAnchor("skins_apply");
    if (!Skins::kPaintKitOffsetsVerified) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.98f, 0.66f, 0.26f, 1.f));
        ImGui::TextWrapped("%s", ru ? Skins::kStatusNoOffsetsRu : Skins::kStatusNoOffsetsEn);
        ImGui::PopStyleColor();
    } else {
        TextDimWrapped(T("Применение включено.", "Application enabled."));
    }

    // Character preview: colored procedural agent model per team/agent choice.
    static p3d::CharacterPreview ctPreview;
    static p3d::D3D11PreviewTexture ctTexture;
    static p3d::CharacterPreview tPreview;
    static p3d::D3D11PreviewTexture tTexture;
    static int ctAgentLoaded = -1;
    static int tAgentLoaded = -1;
    static int ctTeamLoaded = -1;
    static int tTeamLoaded = -1;
    static std::string ctAgentKey, tAgentKey;
    const int ctAgentIdx = cfg.skinAgentCT;
    const int tAgentIdx = cfg.skinAgentT;
    if (ctAgentLoaded != ctAgentIdx || ctTeamLoaded != Skins::kTeamCT) {
        const int gidx = Skins::AgentGlobalIndex(ctAgentIdx, Skins::kTeamCT);
        const Skins::AgentSkin& ag = Skins::kAgents[gidx];
        ctAgentKey = ag.key;
        char rel[MAX_PATH];
        std::snprintf(rel, sizeof(rel), "Skins\\models\\agent_%s.obj", ag.key);
        char path[MAX_PATH];
        if (!(ResourcePath(rel, path, sizeof(path)) && ctPreview.loadObj(path))) {
            ctPreview.loadProceduralAgent(Skins::kTeamCT, ag.suit, ag.accent, ag.skin, ctAgentIdx);
        }
        ctPreview.setMeshTint(1.f, 1.f, 1.f); // real CS2 texture colors baked in vertices
        ctPreview.setAutoRotate(false);
        ctAgentLoaded = ctAgentIdx;
        ctTeamLoaded = Skins::kTeamCT;
    }
    if (tAgentLoaded != tAgentIdx || tTeamLoaded != Skins::kTeamT) {
        const int gidx = Skins::AgentGlobalIndex(tAgentIdx, Skins::kTeamT);
        const Skins::AgentSkin& ag = Skins::kAgents[gidx];
        tAgentKey = ag.key;
        char rel[MAX_PATH];
        std::snprintf(rel, sizeof(rel), "Skins\\models\\agent_%s.obj", ag.key);
        char path[MAX_PATH];
        if (!(ResourcePath(rel, path, sizeof(path)) && tPreview.loadObj(path))) {
            tPreview.loadProceduralAgent(Skins::kTeamT, ag.suit, ag.accent, ag.skin, tAgentIdx);
        }
        tPreview.setMeshTint(1.f, 1.f, 1.f);
        tPreview.setAutoRotate(false);
        tAgentLoaded = tAgentIdx;
        tTeamLoaded = Skins::kTeamT;
    }
    // Button to open character/agent skin selection for the current team.
    {
        const int gidx = Skins::AgentGlobalIndex(previewT ? tAgentIdx : ctAgentIdx, cfg.skinPreviewTeam);
        const Skins::AgentSkin& curAgent = Skins::kAgents[gidx];
        if (ImGui::Button(ru ? "Скины персонажа" : "Agent skins", ImVec2(-1.f, 26.f * gs)))
            skinAgentOpen = true;
        ImGui::SameLine();
    }

    SearchAnchor("skins_preview");
    p3d::CharacterPreview& activePreview = previewT ? tPreview : ctPreview;
    p3d::D3D11PreviewTexture& activeTexture = previewT ? tTexture : ctTexture;
    activePreview.setAutoRotate(false);
    activePreview.setMeshTint(1.f, 1.f, 1.f);

    const float slotRowH = 68.f * gs;
    const ImVec2 leftAvail = ImGui::GetContentRegionAvail();
    const float canvasW = (std::max)(120.f, leftAvail.x);
    // Reserve room for the knife / gloves / zeus loadout row so it is never
    // clipped below the visible area; the left column can still scroll if the
    // window is extremely short.
    const float canvasH = (std::max)(84.f * gs, leftAvail.y - slotRowH - 12.f * gs);
    ImDrawList* leftDl = ImGui::GetWindowDrawList();
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        leftDl->AddRectFilled(p, ImVec2(p.x + canvasW, p.y + canvasH),
                              dark ? IM_COL32(20, 21, 25, 255) : IM_COL32(240, 241, 244, 255), 8.f);
    }
    p3d::drawCharacterPreview("skins-preview-3d", activePreview, activeTexture,
                              device_, ctx_, ImVec2(canvasW, canvasH), 1024.f, false);
    const ImVec2 cmin = ImGui::GetItemRectMin();
    const ImVec2 cmax = ImGui::GetItemRectMax();

    // Selected skin / default label overlay on the preview.
    {
        char line1[160];
        char line2[224];
        if (selectedSkin) {
            std::snprintf(line1, sizeof(line1), "%s",
                          ru ? selectedSkin->nameRu.c_str() : selectedSkin->nameEn.c_str());
            const char* rarityStr = ru ? selectedSkin->rarityRu.c_str() : selectedSkin->rarity.c_str();
            const char* collStr = ru ? selectedSkin->collectionRu.c_str()
                                     : selectedSkin->collectionEn.c_str();
            if (collStr[0]) std::snprintf(line2, sizeof(line2), "%s · %s", rarityStr, collStr);
            else std::snprintf(line2, sizeof(line2), "%s", rarityStr);
        } else {
            std::snprintf(line1, sizeof(line1), "%s", T("По умолчанию", "Default"));
            line2[0] = '\0';
        }
        leftDl->PushClipRect(cmin, ImVec2(cmax.x - 8.f, cmax.y), true);
        leftDl->AddText(fontBold_, 13.f * gs, ImVec2(cmin.x + 10.f * gs, cmin.y + 8.f * gs),
                        IM_COL32(0, 0, 0, 170), line1);
        leftDl->AddText(fontBold_, 13.f * gs, ImVec2(cmin.x + 9.f * gs, cmin.y + 7.f * gs),
                        IM_COL32(240, 246, 248, 255), line1);
        if (line2[0]) {
            float rc[3] = { 0.85f, 0.85f, 0.9f };
            if (selectedSkin) Skins::ParseHexColor(selectedSkin->rarityColor, rc);
            const ImU32 rcCol = ImGui::ColorConvertFloat4ToU32(ImVec4(rc[0], rc[1], rc[2], 1.f));
            leftDl->AddText(fontBody_, 12.f * gs, ImVec2(cmin.x + 9.f * gs, cmin.y + 27.f * gs),
                            rcCol, line2);
        }
        leftDl->PopClipRect();
    }

    // Bottom loadout slots: knife / gloves / zeus — clickable to open their
    // skin selection page (same detail page as every weapon).
    {
        const float avail = ImGui::GetContentRegionAvail().x;
        const float sw = (avail - 12.f) / 3.f;
        ImGui::Dummy(ImVec2(avail, 2.f));
        auto slotCard = [&](int idx, const char* label, const char* key, const float fallbackCol[3]) {
            const Skins::WeaponInfo* wi = (catOk && key) ? cat.WeaponByKey(key) : nullptr;
            float col[3] = { fallbackCol[0], fallbackCol[1], fallbackCol[2] };
            if (wi) {
                const Skins::SkinInfo* sk = cat.ResolveForTeam(wi->id, paintOf(wi), cfg.skinPreviewTeam);
                if (sk) { col[0] = sk->color[0]; col[1] = sk->color[1]; col[2] = sk->color[2]; }
            }
            ImGui::PushID(idx);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = slotRowH;
            ImGui::InvisibleButton("##slot", ImVec2(sw, h));
            const bool hov = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();
            if (clicked && wi) {
                cfg.skinsWeaponSelected = wi->id;
                skinDetailOpen = true;
                skinTypeStage = (wi->key == "knife" && teamKnifeType() == 0) ||
                                (wi->key == "gloves" && cfg.skinGloveType == 0);
            }
            const ImVec2 q(p.x + sw, p.y + h);
            const bool sel = wi && cfg.skinsWeaponSelected == wi->id;
            leftDl->AddRectFilled(p, q, dark ? IM_COL32(24, 25, 29, 255) : IM_COL32(236, 237, 241, 255), 7.f);
            leftDl->AddRect(p, q, sel ? IM_COL32(cfg.accentColor[0] * 255, cfg.accentColor[1] * 255, cfg.accentColor[2] * 255, 255)
                                      : (hov ? IM_COL32(255, 255, 255, 80)
                                             : (dark ? IM_COL32(255, 255, 255, 24) : IM_COL32(0, 0, 0, 26))),
                            7.f, 0, sel || hov ? 1.6f : 1.f);
            const ImU32 acc = ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], 1.f));
            leftDl->AddRectFilled(ImVec2(p.x + 8.f, q.y - 5.f), ImVec2(q.x - 8.f, q.y - 2.5f), acc, 1.5f);
            if (wi) {
                UiIcons::Texture* tex = LoadUiIconTexture(device_, wi->icon.c_str());
                if (tex) {
                    const float ih = 34.f * gs;
                    const float iw = ih * tex->aspect();
                    const float maxW = sw - 16.f;
                    const float sc = (iw > maxW) ? maxW / iw : 1.f;
                    const float dw = iw * sc, dh = ih * sc;
                    const ImVec2 ip(p.x + (sw - dw) * 0.5f, p.y + 10.f * gs);
                    leftDl->AddImage(reinterpret_cast<ImTextureID>(tex->srv), ip,
                                     ImVec2(ip.x + dw, ip.y + dh), ImVec2(0, 0), ImVec2(1, 1),
                                     ImGui::ColorConvertFloat4ToU32(ImVec4(
                                         std::clamp(col[0] * 1.25f + 0.15f, 0.f, 1.f),
                                         std::clamp(col[1] * 1.25f + 0.15f, 0.f, 1.f),
                                         std::clamp(col[2] * 1.25f + 0.15f, 0.f, 1.f), 1.f)));
                }
            }
            leftDl->AddText(fontBody_, 10.5f * gs, ImVec2(p.x + 8.f, q.y - 20.f * gs),
                            dark ? IM_COL32(190, 196, 206, 255) : IM_COL32(60, 66, 76, 255), label);
            if (hov)
                ImGui::SetTooltip("%s", T("Открыть скины", "Open skins"));
            ImGui::PopID();
        };
        const float colKnife[3] = { 0.85f, 0.30f, 0.25f };
        const float colGlove[3] = { 0.66f, 0.46f, 0.28f };
        const float colZeus[3]  = { 0.30f, 0.75f, 0.50f };
        slotCard(0, T("Нож", "Knife"), "knife", colKnife);
        ImGui::SameLine(0.f, 6.f);
        slotCard(1, T("Перчатки", "Gloves"), "gloves", colGlove);
        ImGui::SameLine(0.f, 6.f);
        slotCard(2, T("Зевс", "Zeus"), "zeus", colZeus);
    }
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ================= RIGHT: header/search + weapon cards in 3 category columns =================
    ImGui::BeginChild("##skins_right", ImVec2(0, 0), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float rightAvail = ImGui::GetContentRegionAvail().x;
    SearchAnchor("skins_weapons");
    {
        const float searchW = std::clamp(rightAvail * 0.36f, 150.f * gs, 280.f * gs);
        ImGui::SetNextItemWidth(searchW);
        ImGui::InputTextWithHint("##skins_weapon_search", T("Поиск оружия...", "Search weapons..."),
                                 weaponQuery, sizeof(weaponQuery));
        ImGui::SameLine(0.f, 8.f);
        if (wsel) {
            ImGui::TextUnformatted(ru ? wsel->nameRu.c_str() : wsel->nameEn.c_str());
        } else {
            TextDimWrapped(T("Каталог не загружен", "Catalog not loaded"));
        }
        ImGui::SameLine(0.f, 8.f);
        if (ImGui::Button(T("Скины...", "Skins..."), ImVec2(84.f * gs, 0))) {
            if (wsel) {
                cfg.skinsWeaponSelected = wsel->id;
                skinDetailOpen = true;
                skinTypeStage = (wsel->key == "knife" && teamKnifeType() == 0) ||
                                (wsel->key == "gloves" && cfg.skinGloveType == 0);
            }
        }
        ImGui::SameLine(0.f, 6.f);
        ImGui::TextDisabled("%s: %s", T("Скин", "Skin"),
                            selectedSkin ? (ru ? selectedSkin->nameRu.c_str() : selectedSkin->nameEn.c_str())
                                         : T("по умолчанию", "default"));
    }

    if (!catOk) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.42f, 0.36f, 1.f));
        ImGui::TextWrapped("%s: %s", T("Каталог скинов не загружен", "Skin catalog not loaded"),
                           cat.Error().c_str());
        ImGui::PopStyleColor();
    } else {
        // Always-visible knife / gloves / zeus quick-access cards (both teams).
        {
            const char* accKeys[3] = { "knife", "gloves", "zeus" };
            const char* accRu[3] = { "Нож", "Перчатки", "Zeus" };
            const char* accEn[3] = { "Knife", "Gloves", "Zeus" };
            const ImU32 aCardBg = dark ? IM_COL32(27, 28, 33, 255) : IM_COL32(238, 240, 244, 255);
            const ImU32 aSelBg = dark ? IM_COL32(34, 37, 43, 255) : IM_COL32(255, 255, 255, 255);
            const ImU32 aBorder = dark ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 26);
            const ImU32 aName = dark ? IM_COL32(206, 212, 220, 255) : IM_COL32(36, 40, 48, 255);
            const ImU32 aDim = dark ? IM_COL32(128, 136, 146, 255) : IM_COL32(130, 136, 146, 255);
            const ImU32 aAcc = IM_COL32(static_cast<int>(std::clamp(cfg.accentColor[0], 0.f, 1.f) * 255.f),
                                        static_cast<int>(std::clamp(cfg.accentColor[1], 0.f, 1.f) * 255.f),
                                        static_cast<int>(std::clamp(cfg.accentColor[2], 0.f, 1.f) * 255.f), 255);
            ImDrawList* adl = ImGui::GetWindowDrawList();
            const float gapA = 6.f;
            const float cardW = (std::max)(80.f, (rightAvail - gapA * 2.f) / 3.f);
            const float cardH = 64.f * gs;
            for (int i = 0; i < 3; ++i) {
                const Skins::WeaponInfo* wi = cat.WeaponByKey(accKeys[i]);
                if (!wi) continue;
                ImGui::PushID(2000 + i);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##acc_card", ImVec2(cardW, cardH));
                const bool hov = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) {
                    cfg.skinsWeaponSelected = wi->id;
                    skinDetailOpen = true;
                    skinTypeStage = (wi->key == "knife" && teamKnifeType() == 0) ||
                                    (wi->key == "gloves" && cfg.skinGloveType == 0);
                }
                const bool sel = (cfg.skinsWeaponSelected == wi->id);
                const ImVec2 q(p.x + cardW, p.y + cardH);
                adl->AddRectFilled(p, q, sel ? aSelBg : aCardBg, 6.f);
                adl->AddRect(p, q, sel ? aAcc : (hov ? IM_COL32(255, 255, 255, 90) : aBorder),
                             6.f, 0, sel || hov ? 1.6f : 1.f);
                float col[3] = { 0.55f, 0.58f, 0.64f };
                const Skins::SkinInfo* sk = cat.ResolveForTeam(wi->id, paintOf(wi),
                                                               cfg.skinPreviewTeam);
                if (sk) {
                    col[0] = sk->color[0]; col[1] = sk->color[1]; col[2] = sk->color[2];
                }
                const float iconBox = 56.f * gs;
                UiIcons::Texture* tex = LoadUiIconTexture(device_, wi->icon.c_str());
                if (tex) {
                    float ih = 30.f * gs;
                    float iw = ih * tex->aspect();
                    const float maxW = iconBox - 10.f * gs;
                    if (iw > maxW) { iw = maxW; ih = iw / tex->aspect(); }
                    const ImVec2 ip(p.x + 10.f * gs + (maxW - iw) * 0.5f,
                                    p.y + (cardH - ih) * 0.5f + 2.f * gs);
                    adl->AddImage(reinterpret_cast<ImTextureID>(tex->srv), ip,
                                  ImVec2(ip.x + iw, ip.y + ih), ImVec2(0, 0), ImVec2(1, 1),
                                  ImGui::ColorConvertFloat4ToU32(ImVec4(
                                      std::clamp(col[0] * 1.2f + 0.18f, 0.f, 1.f),
                                      std::clamp(col[1] * 1.2f + 0.18f, 0.f, 1.f),
                                      std::clamp(col[2] * 1.2f + 0.18f, 0.f, 1.f), 1.f)));
                }
                const float tx = p.x + iconBox + 4.f * gs;
                adl->PushClipRect(ImVec2(tx, p.y + 4.f * gs), ImVec2(q.x - 6.f * gs, q.y - 10.f * gs), true);
                adl->AddText(fontBold_, 12.f * gs, ImVec2(tx, p.y + 12.f * gs),
                             aName, ru ? accRu[i] : accEn[i]);
                const char* sub = sk ? (ru ? sk->nameRu.c_str() : sk->nameEn.c_str())
                                     : T("По умолчанию", "Default");
                adl->AddText(fontBody_, 10.f * gs, ImVec2(tx, p.y + 34.f * gs), aDim, sub);
                adl->PopClipRect();
                const ImU32 strip = ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], 0.95f));
                adl->AddRectFilled(ImVec2(p.x + 8.f, q.y - 7.f), ImVec2(q.x - 8.f, q.y - 4.f), strip, 1.5f);
                ImGui::PopID();
                if (i < 2) ImGui::SameLine(0.f, gapA);
            }
            ImGui::Dummy(ImVec2(rightAvail, 5.f * gs));
        }
        const std::string wq = Search::detail::Normalize(weaponQuery);
        static const char* const kColRu[3] = { "Пистолеты", "Средний класс", "Винтовки" };
        static const char* const kColEn[3] = { "Pistols", "Mid tier", "Rifles" };
        const int colGroups[3][3] = { { 0, -1, -1 }, { 1, 2, 5 }, { 3, 4, -1 } };
        const float colGap = 8.f;
        const float colW = (std::max)(120.f * gs, (rightAvail - colGap * 2.f) / 3.f);
        const float gridH = (std::max)(120.f, ImGui::GetContentRegionAvail().y - 4.f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec4 acc(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
        const ImU32 accLine = ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, 0.95f));
        const ImU32 cardBg = dark ? IM_COL32(27, 28, 33, 255) : IM_COL32(238, 240, 244, 255);
        const ImU32 cardBgSel = dark ? IM_COL32(34, 37, 43, 255) : IM_COL32(255, 255, 255, 255);
        const ImU32 cardBorder = dark ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 26);
        const ImU32 nameCol = dark ? IM_COL32(206, 212, 220, 255) : IM_COL32(36, 40, 48, 255);
        const ImU32 dimCol = dark ? IM_COL32(128, 136, 146, 255) : IM_COL32(130, 136, 146, 255);
        for (int col = 0; col < 3; ++col) {
            ImGui::PushID(col);
            ImGui::BeginGroup();
            // Column header is pinned above its own scrollable card list.
            const float headH = ImGui::GetTextLineHeight() + 4.f;
            {
                const char* sampleIcon = col == 0 ? "glock" : (col == 1 ? "mp9" : "ak47");
                UiIcons::Texture* it = LoadUiIconTexture(device_, sampleIcon);
                const ImVec2 hp = ImGui::GetCursorScreenPos();
                float tx = hp.x;
                if (it) {
                    const float ih = 18.f * gs;
                    const float iw = ih * it->aspect();
                    dl->AddImage(reinterpret_cast<ImTextureID>(it->srv),
                                 ImVec2(hp.x, hp.y + (headH - ih) * 0.5f),
                                 ImVec2(hp.x + iw, hp.y + (headH - ih) * 0.5f + ih),
                                 ImVec2(0, 0), ImVec2(1, 1),
                                 dark ? IM_COL32(215, 220, 228, 255) : IM_COL32(45, 50, 58, 255));
                    tx += iw + 7.f;
                }
                if (fontBold_)
                    dl->AddText(fontBold_, 14.f * gs, ImVec2(tx, hp.y), nameCol, ru ? kColRu[col] : kColEn[col]);
                ImGui::Dummy(ImVec2(colW, headH + 4.f));
            }
            const float bodyH = (std::max)(60.f, gridH - headH - 8.f);
            ImGui::BeginChild("##skin_col", ImVec2(colW, bodyH), false);
            const float innerW = ImGui::GetContentRegionAvail().x;
            const float cardGap = 6.f;
            const float cardW = (std::max)(52.f * gs, (innerW - cardGap) * 0.5f);
            const float cardH = 68.f * gs;
            int slot = 0;
            for (const Skins::WeaponInfo& w : cat.Weapons()) {
                // Team loadout filter: T sees Glock/T weapons, CT sees USP-S/CT
                // weapons; shared weapons stay visible for both.
                if (!Skins::TeamCompatible(w.team, cfg.skinPreviewTeam)) continue;
                bool inCol = false;
                for (int g = 0; g < 3; ++g)
                    if (colGroups[col][g] >= 0 && w.group == colGroups[col][g]) inCol = true;
                if (!inCol) continue;
                if (!wq.empty()) {
                    std::string hay = w.nameRu + " " + w.nameEn + " " + w.key + " " +
                                      std::to_string(w.defindex);
                    if (Search::detail::Normalize(hay).find(wq) == std::string::npos) continue;
                }
                const bool sel = (cfg.skinsWeaponSelected == w.id);
                const bool compat = Skins::TeamCompatible(w.team, cfg.skinPreviewTeam);
                ImGui::PushID(w.id);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##wcard", ImVec2(cardW, cardH));
                const bool hov = ImGui::IsItemHovered();
                const bool clicked = ImGui::IsItemClicked();
                if (clicked) {
                    cfg.skinsWeaponSelected = w.id;
                    skinDetailOpen = true;
                    skinTypeStage = (w.key == "knife" && teamKnifeType() == 0) ||
                                    (w.key == "gloves" && cfg.skinGloveType == 0);
                }
                const ImVec2 q(p.x + cardW, p.y + cardH);
                dl->AddRectFilled(p, q, sel ? cardBgSel : cardBg, 6.f);
                if (sel)
                    dl->AddRect(p, q, accLine, 6.f, 0, 1.6f);
                else
                    dl->AddRect(p, q, hov ? IM_COL32(acc.x * 255, acc.y * 255, acc.z * 255, 130) : cardBorder,
                                6.f, 0, hov ? 1.2f : 1.f);
                // Weapon icon centered in the upper part of the card.
                UiIcons::Texture* tex = LoadUiIconTexture(device_, w.icon.c_str());
                if (tex) {
                    float ih = 24.f * gs;
                    float iw = ih * tex->aspect();
                    const float maxW = cardW - 14.f;
                    if (iw > maxW) { iw = maxW; ih = iw / tex->aspect(); }
                    const ImVec2 ip(p.x + (cardW - iw) * 0.5f, p.y + 9.f * gs);
                    const ImU32 tint = compat
                        ? (dark ? IM_COL32(230, 234, 240, 255) : IM_COL32(36, 40, 48, 255))
                        : (dark ? IM_COL32(230, 234, 240, 110) : IM_COL32(36, 40, 48, 110));
                    dl->AddImage(reinterpret_cast<ImTextureID>(tex->srv), ip,
                                 ImVec2(ip.x + iw, ip.y + ih), ImVec2(0, 0), ImVec2(1, 1), tint);
                }
                // Weapon name (required by the skins checklist) + colored rarity strip.
                {
                    const char* wname = ru ? w.nameRu.c_str() : w.nameEn.c_str();
                    const ImVec2 ts = fontBody_ ? fontBody_->CalcTextSizeA(10.f * gs, cardW - 8.f, 0.f, wname)
                                                : ImVec2(0, 0);
                    dl->PushClipRect(ImVec2(p.x + 4.f, p.y + cardH - 21.f * gs), ImVec2(q.x - 4.f, q.y - 6.f), true);
                    dl->AddText(fontBody_, 10.f * gs,
                                ImVec2(p.x + (cardW - ts.x) * 0.5f, p.y + cardH - 20.f * gs),
                                compat ? nameCol : dimCol, wname);
                    dl->PopClipRect();
                }
                float stripCol[3] = { 0.55f, 0.58f, 0.64f };
                const int wPk = paintOf(&w);
                if (sel) {
                    const Skins::SkinInfo* cs = cat.ResolveForTeam(w.id, wPk, cfg.skinPreviewTeam);
                    if (cs) {
                        stripCol[0] = cs->accent[0]; stripCol[1] = cs->accent[1]; stripCol[2] = cs->accent[2];
                    }
                } else if (wPk > 0) {
                    const Skins::SkinInfo* cs = cat.FindSkin(w, wPk);
                    if (cs) {
                        stripCol[0] = cs->color[0]; stripCol[1] = cs->color[1]; stripCol[2] = cs->color[2];
                    }
                }
                const ImU32 strip = ImGui::ColorConvertFloat4ToU32(ImVec4(
                    stripCol[0], stripCol[1], stripCol[2], compat ? 0.95f : 0.45f));
                dl->AddRectFilled(ImVec2(p.x + 8.f * gs, q.y - 7.f * gs),
                                  ImVec2(q.x - 8.f * gs, q.y - 4.f * gs), strip, 1.5f);
                if (w.team != Skins::kTeamBoth) {
                    const char* tag = (w.team == Skins::kTeamCT) ? "CT" : "T";
                    dl->AddText(fontBody_, 9.f * gs, ImVec2(q.x - 20.f * gs, p.y + 3.f * gs),
                                compat ? dimCol : dimCol, tag);
                }
                if (hov) {
                    const char* wname = ru ? w.nameRu.c_str() : w.nameEn.c_str();
                    const char* teamNote = w.team == Skins::kTeamCT ? T(" · только CT", " · CT only")
                                          : w.team == Skins::kTeamT ? T(" · только T", " · T only") : "";
                    const Skins::SkinInfo* cs = cat.FindSkin(w, wPk);
                    ImGui::SetTooltip("%s%s\n%s: %s\n%s", wname, teamNote,
                                      T("Скин", "Skin"),
                                      cs ? (ru ? cs->nameRu.c_str() : cs->nameEn.c_str())
                                         : T("по умолчанию", "default"),
                                      T("Клик — открыть все скины оружия",
                                        "Click — open all skins for this weapon"));
                }
                ImGui::PopID();
                ++slot;
                if (slot % 2 == 1) ImGui::SameLine(0.f, cardGap);
            }
            if (slot == 0)
                TextDimWrapped(T("Нет оружия", "No weapons"));
            ImGui::EndChild();
            ImGui::EndGroup();
            ImGui::PopID();
            if (col < 2) ImGui::SameLine(0.f, colGap);
        }
    }
    ImGui::EndChild();

}

namespace {

void FormatConfigDate(long long ts, char* out, size_t n) {
    if (!out || n == 0) return;
    time_t t = static_cast<time_t>(ts);
    tm lt;
    localtime_s(&lt, &t);
    std::strftime(out, n, "%Y-%m-%d %H:%M", &lt);
}

bool ContainsNormalized(const std::string& hay, const std::string& needleNorm) {
    if (needleNorm.empty()) return true;
    return Search::detail::Normalize(hay).find(needleNorm) != std::string::npos;
}

} // namespace

void Renderer::DrawTabConfigs(bool ru) {
    auto T = [ru](const char* a, const char* b) { return ru ? a : b; };
    const float gs = cfg.guiScale;
    const bool dark = cfg.darkTheme;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap = 12.f * gs;
    const float controlGap = 8.f * gs;
    const float controlH = (std::max)(32.f * gs, ImGui::GetFrameHeight());
    const float dt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    if (cfgStatusFlash_ > 0.f) cfgStatusFlash_ = (std::max)(0.f, cfgStatusFlash_ - dt);
    const float leftW = std::clamp(std::floor((avail - gap) * 0.44f), 1.f, 360.f * gs);

    const ImVec4 accent(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f);
    const ImU32 inset = dark ? IM_COL32(29, 29, 32, 255) : IM_COL32(245, 245, 247, 255);
    const ImU32 hairline = dark ? IM_COL32(255, 255, 255, 28) : IM_COL32(23, 23, 25, 28);
    const auto beginPanel = [&](const char* id, float width) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.f * gs, 12.f * gs));
        ImGui::PushStyleColor(ImGuiCol_Border, hairline);
        ImGui::BeginChild(id, ImVec2(width, 0), ImGuiChildFlags_Borders);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    };
    const auto heading = [&](const char* label) {
        ImGui::PushFont(fontBold_, 16.f);
        ImGui::TextUnformatted(label);
        ImGui::PopFont();
    };
    const auto action = [&](const char* label, float width, bool primary = false) {
        const ImU32 normal = primary ? (dark ? IM_COL32(235, 235, 239, 255) : IM_COL32(44, 44, 48, 255))
                                     : (dark ? IM_COL32(55, 55, 59, 255) : IM_COL32(231, 231, 235, 255));
        const ImU32 hovered = primary ? (dark ? IM_COL32(255, 255, 255, 255) : IM_COL32(60, 60, 65, 255))
                                      : (dark ? IM_COL32(65, 65, 70, 255) : IM_COL32(221, 221, 227, 255));
        const ImU32 pressed = primary ? (dark ? IM_COL32(213, 213, 219, 255) : IM_COL32(28, 28, 31, 255))
                                      : (dark ? IM_COL32(74, 74, 80, 255) : IM_COL32(209, 209, 216, 255));
        ImGui::PushStyleColor(ImGuiCol_Button, normal);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pressed);
        ImGui::PushStyleColor(ImGuiCol_Border, hairline);
        if (primary)
            ImGui::PushStyleColor(ImGuiCol_Text, dark ? IM_COL32(24, 24, 27, 255) : IM_COL32(250, 250, 252, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.f * gs);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        const bool clicked = ImGui::Button(label, ImVec2(width, controlH));
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(primary ? 5 : 4);
        return clicked;
    };

    auto setError = [&](const std::string& msg) {
        std::snprintf(cfgStatusMsg_, sizeof(cfgStatusMsg_), "%s", msg.c_str());
        cfgStatusFlash_ = 3.5f;
    };
    auto setOk = [&](const char* msg) {
        std::snprintf(cfgStatusMsg_, sizeof(cfgStatusMsg_), "%s", msg);
        cfgStatusFlash_ = 1.8f;
    };

    // ---------------- left: library + create + import ----------------
    beginPanel("##cfg_left", leftW);
    SearchAnchor("cfg_library");
    heading(T("Библиотека конфигов", "Config library"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##cfg_search", T("Поиск по имени", "Search by name"),
                             cfgSearchBuf_, sizeof(cfgSearchBuf_));
    const std::string queryNorm = Search::detail::Normalize(cfgSearchBuf_);

    const float formH = ImGui::GetTextLineHeightWithSpacing() * 2.f
                      + (ImGui::GetFrameHeightWithSpacing() + controlH + ImGui::GetStyle().ItemSpacing.y) * 2.f
                      + 16.f * gs;
    const float listH = (std::max)(108.f * gs, ImGui::GetContentRegionAvail().y - formH);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.f * gs);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f * gs, 8.f * gs));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, inset);
    ImGui::PushStyleColor(ImGuiCol_Border, hairline);
    ImGui::BeginChild("##cfg_list", ImVec2(0, listH), ImGuiChildFlags_Borders);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(controlGap, 4.f * gs));
    const auto& entries = cfgMgr_.Entries();
    int shown = 0;
    for (const ConfigEntry& e : entries) {
        if (!ContainsNormalized(e.name, queryNorm)) continue;
        ++shown;
        const bool selected = (cfgSelectedId_ == e.id);
        const bool active = (cfgMgr_.ActiveId() == e.id);
        ImGui::PushID(e.id.c_str());
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float rowW = (std::max)(1.f, ImGui::GetContentRegionAvail().x);
        const float rowH = 44.f * gs;
        const bool clicked = ImGui::InvisibleButton("##cfg_card", ImVec2(rowW, rowH),
            ImGuiButtonFlags_EnableNav | ImGuiButtonFlags_PressedOnClick);
        const bool hovered = ImGui::IsItemHovered();
        if (clicked) {
            cfgSelectedId_ = e.id;
            cfgRenameOpen_ = false;
            std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", e.name.c_str());
        }
        if (!ImGui::IsItemVisible()) {
            ImGui::PopID();
            continue;
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 q(p.x + rowW, p.y + rowH);
        const float rounding = 8.f * gs;
        if (selected || hovered) {
            const ImU32 bg = selected ? (dark ? IM_COL32(57, 57, 61, 255) : IM_COL32(223, 223, 229, 255))
                                      : (dark ? IM_COL32(42, 42, 46, 255) : IM_COL32(234, 234, 238, 255));
            dl->AddRectFilled(p, q, ImGui::GetColorU32(bg), rounding);
            if (selected) dl->AddRect(p, q, ImGui::GetColorU32(hairline), rounding);
        }
        const float nameX = p.x + 24.f * gs;
        if (active) {
            dl->AddCircleFilled(ImVec2(p.x + 12.f * gs, p.y + 14.f * gs), 3.f * gs,
                                ImGui::GetColorU32(accent), 12);
        }
        const ImU32 subCol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        ImGui::PushFont(selected ? fontBold_ : fontBody_, 14.f);
        const ImVec2 namePos(nameX, p.y + 6.f * gs);
        const ImVec2 nameEnd(q.x - 8.f * gs, p.y + 24.f * gs);
        ImGui::RenderTextEllipsis(dl, namePos, nameEnd, nameEnd.x, e.name.data(), e.name.data() + e.name.size(), nullptr);
        ImGui::PopFont();
        char dateBuf[48];
        FormatConfigDate(e.updatedAt, dateBuf, sizeof(dateBuf));
        char sub[96];
        if (active) std::snprintf(sub, sizeof(sub), "%s  ·  %s", T("активен", "active"), dateBuf);
        else std::snprintf(sub, sizeof(sub), "%s", dateBuf);
        const ImVec4 rowClip(p.x, p.y, q.x - 8.f * gs, q.y);
        dl->AddText(fontBody_, 12.f * gs, ImVec2(nameX, p.y + 24.f * gs), subCol, sub, nullptr, 0.f, &rowClip);
        ImGui::PopID();
    }
    if (entries.empty()) TextDimWrapped(T("Библиотека пуста", "Library is empty"));
    else if (shown == 0) TextDimWrapped(T("Ничего не найдено", "No matches"));
    ImGui::PopStyleVar();
    ImGui::EndChild();

    ImGui::Spacing();
    heading(T("Новый конфиг", "New config"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##cfg_new_name", T("Имя конфига", "Config name"),
                             cfgNameBuf_, sizeof(cfgNameBuf_));
    if (action(T("Создать", "Create"), -1.f)) {
        const std::string nm = cfgNameBuf_[0] ? std::string(cfgNameBuf_) : std::string("silenzio");
        std::string newId, err;
        if (cfgMgr_.Create(nm, cfg, &newId, &err)) {
            cfgSelectedId_ = newId;
            cfgRenameOpen_ = false;
            cfgBaselineText_ = SerializeConfigForComparison(cfg);
            cfgDirty_ = false;
            cfgDirtyTimer_ = 0.f;
            cfgSavedFlash_ = 1.4f;
            if (const ConfigEntry* ne = cfgMgr_.Find(newId))
                std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", ne->name.c_str());
            setOk(T("Конфиг создан", "Config created"));
            PushToast(T("Конфиг создан", "Config created"), 1.4f);
        } else setError(err.empty() ? "create failed" : err);
    }

    ImGui::Spacing();
    SearchAnchor("cfg_import");
    heading(T("Импорт по коду", "Import from code"));
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##cfg_import", "XXXXXXXX", cfgImportBuf_, sizeof(cfgImportBuf_));
    if (action(T("Импортировать", "Import"), -1.f)) {
        OverlayConfig imported;
        std::string newId, err;
        const std::string nm = cfgNameBuf_[0] ? std::string(cfgNameBuf_) : std::string("imported");
        if (cfgMgr_.ImportCode(cfgImportBuf_, nm, imported, &newId, &err)) {
            cfgSelectedId_ = newId;
            ApplyLoadedConfig(imported);
            if (const ConfigEntry* ne = cfgMgr_.Find(newId))
                std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", ne->name.c_str());
            cfgImportBuf_[0] = '\0';
            cfgRenameOpen_ = false;
            setOk(T("Конфиг импортирован", "Config imported"));
            PushToast(T("Конфиг импортирован", "Config imported"), 1.6f);
        } else {
            setError(err.empty() ? "invalid code" : err);
        }
    }
    if (cfgStatusFlash_ > 0.f && cfgStatusMsg_[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.58f, 0.38f, 1.f));
        ImGui::TextWrapped("%s", cfgStatusMsg_);
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::SameLine(0.f, gap);

    // ---------------- right: selected config ----------------
    beginPanel("##cfg_right", 0.f);
    heading(T("Выбранный конфиг", "Selected config"));
    const std::string selId = cfgSelectedId_;
    const ConfigEntry* selPtr = cfgMgr_.Find(selId);
    if (!selPtr) {
        SearchAnchor("cfg_code");
        TextDimWrapped(T("Выберите конфиг в библиотеке", "Select a config from the library"));
        ImGui::EndChild();
        return;
    }
    const std::string selName = selPtr->name;
    const long long selUpdated = selPtr->updatedAt;
    const bool isActive = (cfgMgr_.ActiveId() == selId);
    ImGui::PushFont(fontBold_, 20.f);
    ImGui::TextWrapped("%s", selName.c_str());
    ImGui::PopFont();
    {
        char dateBuf[48];
        FormatConfigDate(selUpdated, dateBuf, sizeof(dateBuf));
        ImGui::TextDisabled("%s: %s", T("Обновлён", "Updated"), dateBuf);
        if (isActive) {
            ImGui::TextDisabled("%s", T("Активный конфиг", "Active config"));
        }
        if (isActive && cfgDirty_) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.72f, 0.30f, 1.f));
            ImGui::TextUnformatted(T("Есть изменения", "Unsaved changes"));
            ImGui::PopStyleColor();
        } else if (isActive && cfgSavedFlash_ > 0.f) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], 1.f));
            ImGui::TextUnformatted(T("Сохранено", "Saved"));
            ImGui::PopStyleColor();
        } else if (isActive) {
            TextDimWrapped(T("Сохранено", "Saved"));
        }
    }

    ImGui::Spacing();
    SearchAnchor("cfg_autosave");
    ToggleRow(T("Автосохранение", "Autosave"), &cfg.cfgAutosave);

    ImGui::Spacing();
    SearchAnchor("cfg_code");
    heading(T("Код конфига", "Share code"));
    const std::string fullCode = cfgMgr_.CodeFor(selId);
    const std::string shortCode = ConfigShortCode(fullCode);
    if (shortCode.empty()) {
        TextDimWrapped(T("Код недоступен", "Code unavailable"));
    } else {
        char codeBuf[64];
        std::snprintf(codeBuf, sizeof(codeBuf), "%s", shortCode.c_str());
        const char* copyLabel = T("Копировать", "Copy");
        const float copyW = ImGui::CalcTextSize(copyLabel).x + 24.f * gs;
        const float fieldW = ImGui::GetContentRegionAvail().x - copyW - controlGap;
        const bool inlineCopy = fieldW >= 96.f * gs;
        const ImVec2 framePadding(ImGui::GetStyle().FramePadding.x,
                                  (controlH - ImGui::GetFontSize()) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, framePadding);
        ImGui::SetNextItemWidth(inlineCopy ? fieldW : -1.f);
        ImGui::InputText("##cfg_code_field", codeBuf, sizeof(codeBuf),
                         ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        if (inlineCopy) ImGui::SameLine(0.f, controlGap);
        if (action(copyLabel, inlineCopy ? -1.f : copyW)) {
            ImGui::SetClipboardText(shortCode.c_str());
            PushToast(T("Код скопирован", "Code copied"), 1.4f);
        }
    }

    ImGui::Spacing();
    SearchAnchor("cfg_actions");
    ImGui::Separator();
    heading(T("Действия", "Actions"));
    if (action(T("Применить", "Apply"), -1.f, true)) {
        OverlayConfig loaded;
        std::string err;
        if (cfgMgr_.Apply(selId, loaded, &err)) {
            cfgSelectedId_ = selId;
            ApplyLoadedConfig(loaded);
            std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", selName.c_str());
            cfgRenameOpen_ = false;
            setOk(T("Конфиг применён", "Config applied"));
            PushToast(T("Конфиг применён", "Config applied"), 1.5f);
        } else setError(err.empty() ? "apply failed" : err);
    }
    const char* renameLabel = T("Переименовать", "Rename");
    const float halfW = std::floor((ImGui::GetContentRegionAvail().x - controlGap) * 0.5f);
    const bool inlineActions = halfW >= ImGui::CalcTextSize(renameLabel).x + 16.f * gs;
    const float bw = inlineActions ? halfW : -1.f;
    if (action(T("Сохранить", "Save"), bw)) {
        std::string err;
        if (cfgMgr_.SaveEntry(selId, selName, cfg, &err)) {
            cfgMgr_.SetActive(selId);
            cfgSelectedId_ = selId;
            cfgBaselineText_ = SerializeConfigForComparison(cfg);
            cfgDirty_ = false;
            cfgDirtyTimer_ = 0.f;
            cfgSavedFlash_ = 1.4f;
            setOk(T("Сохранено", "Saved"));
            PushToast(T("Сохранено", "Saved"), 1.3f);
        } else setError(err.empty() ? "save failed" : err);
    }
    if (inlineActions) ImGui::SameLine(0.f, controlGap);
    if (action(renameLabel, -1.f)) {
        cfgRenameOpen_ = !cfgRenameOpen_;
        std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", selName.c_str());
    }

    if (cfgRenameOpen_) {
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputTextWithHint("##cfg_rename", T("Новое имя", "New name"),
                                 cfgNameBuf_, sizeof(cfgNameBuf_));
        if (action(T("ОК", "OK"), bw)) {
            std::string err;
            if (cfgMgr_.Rename(selId, cfgNameBuf_, &err)) {
                if (const ConfigEntry* ne = cfgMgr_.Find(selId))
                    std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", ne->name.c_str());
                cfgRenameOpen_ = false;
                setOk(T("Переименовано", "Renamed"));
                PushToast(T("Переименовано", "Renamed"), 1.3f);
            } else setError(err.empty() ? "rename failed" : err);
        }
        if (inlineActions) ImGui::SameLine(0.f, controlGap);
        if (action(T("Отмена", "Cancel"), -1.f)) {
            cfgRenameOpen_ = false;
            std::snprintf(cfgNameBuf_, sizeof(cfgNameBuf_), "%s", selName.c_str());
        }
    } else {
        if (action(T("Сбросить к умолчаниям", "Reset to defaults"), -1.f)) {
            OverlayConfig defaults;
            std::string err;
            if (cfgMgr_.SaveEntry(selId, selName, defaults, &err)) {
                cfgMgr_.SetActive(selId);
                cfgSelectedId_ = selId;
                ApplyLoadedConfig(defaults);
                cfgRenameOpen_ = false;
                setOk(T("Сброшено к умолчаниям", "Reset to defaults"));
                PushToast(T("Сброшено к умолчаниям", "Reset to defaults"), 1.5f);
            } else setError(err.empty() ? "reset failed" : err);
        }
    }
    if (cfgStatusFlash_ > 0.f && cfgStatusMsg_[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.58f, 0.38f, 1.f));
        ImGui::TextWrapped("%s", cfgStatusMsg_);
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();
    ImGui::EndChild();
}

// -----------------------------------------------------------------------
// DrawMenu
// -----------------------------------------------------------------------
// -----------------------------------------------------------------------
// DrawMenu
// -----------------------------------------------------------------------
void Renderer::DrawMenu() {
    const bool ru = (cfg.lang == 0);
    const float menuDt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    // Capture stays armed across frames while its control is visible; controls
    // mark g_captureDrawn each frame they render. If the target disappears (tab
    // switch, search change, menu close) the capture is cancelled below.
    g_keyCaptureActive = false;
    g_captureDrawn = false;

    if (!themeApplied_ || lastDark_ != cfg.darkTheme || lastScale_ != cfg.guiScale)
        ApplyTheme(cfg.darkTheme);

    const float gs = cfg.guiScale;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float defW = std::min(1060.f * gs, std::max(780.f, disp.x - 40.f));
    const float defH = std::min(620.f * gs, std::max(430.f, disp.y - 40.f));

    ImGui::SetNextWindowSize(ImVec2(defW, defH), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(700.f * gs, 430.f * gs),
                                        ImVec2((cfg.activeTab == 7 ? 1600.f : 1400.f) * gs,
                                               (cfg.activeTab == 7 ? 1000.f : 920.f) * gs));

    ImGui::Begin("##sil_main", nullptr,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);

    // One-time centering inside the monitor work area, computed after the real
    // window size is known. Never repositioned on reopen or after the user drags.
    if (!menuCentered_) {
        RECT wr;
        if (hwnd_ && GetWindowRect(hwnd_, &wr)) {
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi;
            mi.cbSize = sizeof(mi);
            RECT work;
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
    menuRectX_ = mainPos.x;
    menuRectY_ = mainPos.y;
    menuRectW_ = mainSize.x;
    menuRectH_ = mainSize.y;

    const float contentH = mainSize.y;
    const float sidebarW = std::clamp(mainSize.x * 0.21f, 148.f * gs, 224.f * gs);
    const float rounding = ImGui::GetStyle().WindowRounding;
    const float dt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);
    ImDrawList* mainDraw = ImGui::GetWindowDrawList();
    const ImU32 mainBg = ImGui::GetColorU32(ImGuiCol_WindowBg);
    const ImU32 mainBorder = ImGui::GetColorU32(ImGuiCol_Border);

    // Smooth theme / palette change: the previous colour fades out over ~180 ms.
    if (!lastDrawnValid_) {
        lastDrawnValid_ = true;
        lastDrawnDark_ = cfg.darkTheme;
        for (int i = 0; i < 4; ++i) lastDrawnAccent_[i] = cfg.accentColor[i];
    }
    if (lastDrawnDark_ != cfg.darkTheme) {
        if (lastDrawnDark_) {
            themeFlashColor_[0] = 23.f / 255.f; themeFlashColor_[1] = 23.f / 255.f; themeFlashColor_[2] = 25.f / 255.f;
        } else {
            themeFlashColor_[0] = 246.f / 255.f; themeFlashColor_[1] = 248.f / 255.f; themeFlashColor_[2] = 247.f / 255.f;
        }
        themeFlashStrength_ = 0.85f;
        themeFlash_ = 1.f;
        lastDrawnDark_ = cfg.darkTheme;
    }
    {
        bool accentChanged = false;
        for (int i = 0; i < 3; ++i)
            if (std::fabs(lastDrawnAccent_[i] - cfg.accentColor[i]) > 0.01f) accentChanged = true;
        if (accentChanged) {
            for (int i = 0; i < 4; ++i) themeFlashColor_[i] = lastDrawnAccent_[i];
            themeFlashStrength_ = 0.30f;
            themeFlash_ = 1.f;
            for (int i = 0; i < 4; ++i) lastDrawnAccent_[i] = cfg.accentColor[i];
        }
    }
    if (themeFlash_ > 0.f) themeFlash_ = std::max(0.f, themeFlash_ - dt / 0.18f);

    // Liquid Glass panel (captured + blurred desktop) or classic opaque panel.
    bool glassDrawn = false;
    if (cfg.liquidGlassMenu && liquidGlassActive_ && liquidGlass_.Ready()) {
        if (liquidGlass_.Render(mainPos.x, mainPos.y, mainSize.x, mainSize.y,
                                width_, height_, static_cast<float>(ImGui::GetTime()),
                                cfg.darkTheme, dcompActive_))
            glassDrawn = true;
    }
    g_glassFrame = glassDrawn;
    if (glassDrawn) {
        mainDraw->AddRectFilled(ImVec2(mainPos.x - 4.f, mainPos.y + 4.f),
                                ImVec2(mainPos.x + mainSize.x + 4.f, mainPos.y + mainSize.y + 6.f),
                                IM_COL32(0, 0, 0, dcompActive_ ? 78 : 40), 14.f * gs);
        mainDraw->AddImageRounded(reinterpret_cast<ImTextureID>(liquidGlass_.Srv()), mainPos,
                           ImVec2(mainPos.x + mainSize.x, mainPos.y + mainSize.y),
                           ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), IM_COL32_WHITE, rounding);
        mainDraw->AddRect(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + mainSize.y),
                          cfg.darkTheme ? IM_COL32(237, 242, 241, 42) : IM_COL32(22, 32, 31, 36),
                           rounding, 1.f, 0);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, cfg.darkTheme ? ImVec4(0.07f, 0.085f, 0.11f, 0.30f)
                                                             : ImVec4(1.f, 1.f, 1.f, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, cfg.darkTheme ? ImVec4(0.06f, 0.07f, 0.09f, 0.55f)
                                                             : ImVec4(1.f, 1.f, 1.f, 0.50f));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, cfg.darkTheme ? ImVec4(0.06f, 0.07f, 0.09f, 0.82f)
                                                             : ImVec4(0.96f, 0.97f, 0.99f, 0.88f));
        ImGui::PushStyleColor(ImGuiCol_Header, cfg.darkTheme ? ImVec4(1.f, 1.f, 1.f, 0.06f)
                                                             : ImVec4(0.f, 0.f, 0.f, 0.06f));
    } else {
        mainDraw->AddRectFilled(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + contentH), mainBg, rounding);
        mainDraw->AddRect(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + contentH), mainBorder, rounding, 1.f, 0);
    }

    // Search results are refreshed before the header is built.
    if (searchBuf_[0] != '\0') {
        searchResults_ = Search::Query(searchBuf_, 10);
        if (searchResults_.empty()) searchSel_ = 0;
        else searchSel_ = std::clamp(searchSel_, 0, static_cast<int>(searchResults_.size()) - 1);
    } else {
        searchResults_.clear();
        searchSel_ = 0;
    }
    if (searchPulseTimer_ > 0.f) {
        searchPulseTimer_ = std::max(0.f, searchPulseTimer_ - dt);
        if (searchPulseTimer_ <= 0.f) {
            searchPulseId_.clear();
            searchJumpPending_ = false;
        }
    }
    searchPulseRects_.clear();

    const ImVec2 sidebarPos(mainPos.x + 8.f * gs, mainPos.y + 8.f * gs);
    const float sidebarH = contentH - 16.f * gs;
    mainDraw->AddRectFilled(sidebarPos, ImVec2(sidebarPos.x + sidebarW, sidebarPos.y + sidebarH),
        cfg.darkTheme ? IM_COL32(30, 30, 33, 255) : IM_COL32(238, 238, 242, 255), rounding - 6.f * gs);
    if (cfg.activeTab < 0 || cfg.activeTab > 7) cfg.activeTab = 0;
    ImGui::SetCursorScreenPos(ImVec2(sidebarPos.x + 12.f * gs, sidebarPos.y + 16.f * gs));
    ImGui::BeginChild("##sidebar", ImVec2(sidebarW - 24.f * gs, sidebarH - 24.f * gs), false,
                      ImGuiWindowFlags_NoBackground);
    DrawBrand();
    ImGui::TextDisabled("Counter-Strike 2");
    ImGui::Dummy(ImVec2(0.f, 8.f * gs));
    DrawHeaderTabs(ru, ImGui::GetContentRegionAvail().x);
    ImGui::EndChild();

    const float bodyX = sidebarPos.x + sidebarW + 16.f * gs;
    const float bodyY = mainPos.y + 16.f * gs;
    const float bodyW = mainPos.x + mainSize.x - 16.f * gs - bodyX;
    ImGui::SetCursorScreenPos(ImVec2(bodyX, bodyY));
    ImGui::BeginChild("##menu_body", ImVec2(bodyW, contentH - 28.f * gs), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float btnW = ImGui::GetFrameHeight() + 8.f;
    const float icoGap = 4.f;
    const float iconRowW = btnW * 5.f + icoGap * 4.f;
    DrawSearchField(ru, std::max(72.f * gs, bodyW - iconRowW - 24.f * gs));
    ImGui::SameLine(0.f, 8.f * gs);
    DrawToolbar(ru);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (cfg.activeTab < 0 || cfg.activeTab > 7)
        cfg.activeTab = 0;
    // tab mapping: 0=Aimbot 1=Visual 2=Recoil 3=Misc 4=Configs 5=Skins 6=Settings 7=Studio

    const float contentChildH = std::max(80.f, ImGui::GetContentRegionAvail().y);
    ImGuiWindowFlags contentFlags = ImGuiWindowFlags_NoBackground;
    if (cfg.activeTab == 5 || cfg.activeTab == 7) {
        // Skins and the studio have their own scrollable children; the tab
        // header/buttons must stay pinned.
        contentFlags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    }
    ImGui::BeginChild("##menu_content", ImVec2(0, contentChildH), false, contentFlags);
    if (cfg.activeTab == 5) ImGui::SetScrollY(0.f);
    const int pageGroup = cfg.activeTab == 2 ? 0 : cfg.activeTab;
    const int subPage = cfg.activeTab == 2 ? 2 : cfg.activeTab == 0 ? aimSubTab_
        : cfg.activeTab == 1 ? cfg.visualSubTab : cfg.activeTab == 3 ? cfg.miscSubTab : 0;
    const int page = pageGroup * 8 + subPage;
    if (menuPage_ != page) {
        menuPageFrom_ = menuPage_;
        menuPageProgress_ = menuPage_ < 0 ? 1.f : 0.f;
        menuPage_ = page;
    }
    menuPageProgress_ = std::min(menuPageProgress_ + menuDt / 0.32f, 1.f);
    const float appearance = UiMotion::EaseOutCubic(menuPageProgress_);
    const float direction = page >= menuPageFrom_ ? 1.f : -1.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + direction * 14.f * gs * (1.f - appearance));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ImLerp(0.55f, 1.f, appearance));
    ImGui::PushFont(fontBody_);
    switch (cfg.activeTab) {
    case 0: DrawTabAimbot(ru);    break;
    case 1: DrawTabVisual(ru);    break;
    case 2: DrawTabRcs(ru);       break;
    case 3: DrawTabMisc(ru);      break;
    case 4: DrawTabConfigs(ru);   break;
    case 5: DrawTabSkins(ru);     break;
    case 6: DrawTabSettings(ru);  break;
    case 7: DrawTabStudio(ru);    break;
    default: break;
    }
    ImGui::PopFont();
    ImGui::PopStyleVar();
    ImGui::EndChild();
    DrawSearchDropdown(ru);
    ImGui::EndChild();

    // Pulse highlight around the section/control reached by search (~1.5 s).
    if (searchPulseTimer_ > 0.f && !searchPulseRects_.empty()) {
        const float progress = 1.f - searchPulseTimer_ / UiMotion::kPulseSec;
        const float pulse = 0.5f + 0.5f * std::sin(progress * 6.2831853f * 2.f);
        const float fadeIn = std::clamp(progress / 0.10f, 0.f, 1.f);
        const float fadeOut = std::clamp(searchPulseTimer_ / 0.30f, 0.f, 1.f);
        const float a = (0.16f + 0.22f * pulse) * fadeIn * fadeOut;
        const ImU32 fill = ImGui::ColorConvertFloat4ToU32(ImVec4(
            cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], a));
        const ImU32 border = ImGui::ColorConvertFloat4ToU32(ImVec4(
            cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2], std::min(1.f, a * 2.6f)));
        for (const PulseRect& r : searchPulseRects_) {
            mainDraw->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), fill, 8.f);
            mainDraw->AddRect(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), border, 8.f, 1.6f, 0);
        }
    }

    if (themeFlash_ > 0.f) {
        const float a = UiMotion::EaseOutCubic(themeFlash_) * themeFlashStrength_;
        mainDraw->AddRectFilled(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + contentH),
            ImGui::ColorConvertFloat4ToU32(ImVec4(themeFlashColor_[0], themeFlashColor_[1],
                                                    themeFlashColor_[2], a)), rounding);
    }

    // A capture whose control was not rendered this frame is no longer valid.
    if (g_captureTarget && !g_captureDrawn)
        CancelBindCapture();

    DrawTrustedModal(ru);

    if (glassDrawn) ImGui::PopStyleColor(4);
    g_glassFrame = false;
    ImGui::End();
}

// -----------------------------------------------------------------------
// BeginFrame / EndFrame
// -----------------------------------------------------------------------
// -----------------------------------------------------------------------
// Menu open/close + quit Apple-style fold-away animation
// -----------------------------------------------------------------------
void Renderer::ApplyMenuAnimToDrawData() {
    ImDrawData* dd = ImGui::GetDrawData();
    if (!dd) return;

    const float x = std::clamp(menuAnim_, 0.f, 1.f);
    // Opening: ease-out (quick reveal, soft settle). Closing: ease-in (accelerates away).
    const float eased = cfg.showMenu ? UiMotion::EaseOutCubic(x) : (x * x);
    const float alpha = std::clamp(eased, 0.f, 1.f);
    const float sc = 0.93f + 0.07f * eased;
    const float dy = (1.f - eased) * 16.f;
    const float cx = (menuRectW_ > 0.f) ? (menuRectX_ + menuRectW_ * 0.5f) : (width_ * 0.5f);
    const float cy = (menuRectH_ > 0.f) ? (menuRectY_ + menuRectH_ * 0.5f) : (height_ * 0.5f);

    // Transform only the menu's own draw lists: HUD/ESP (background/foreground
    // lists) and toast windows stay untouched.
    ImDrawList* bgList = ImGui::GetBackgroundDrawList();
    ImDrawList* fgList = ImGui::GetForegroundDrawList();
    std::vector<ImDrawList*> exclude;
    exclude.reserve(8);
    exclude.push_back(bgList);
    exclude.push_back(fgList);
    if (ImGuiContext* g = ImGui::GetCurrentContext()) {
        for (ImGuiWindow* w : g->Windows) {
            if (!w || !w->Active || !w->DrawList || !w->Name) continue;
            if (std::strncmp(w->Name, "##toast", 7) == 0)
                exclude.push_back(w->DrawList);
        }
    }

    for (int n = 0; n < dd->CmdLists.Size; ++n) {
        ImDrawList* dl = dd->CmdLists[n];
        if (!dl) continue;
        bool skip = false;
        for (ImDrawList* ex : exclude) {
            if (ex == dl) { skip = true; break; }
        }
        if (skip) continue;

        ImDrawVert* v = dl->VtxBuffer.Data;
        const int vcount = dl->VtxBuffer.Size;
        for (int i = 0; i < vcount; ++i) {
            v[i].pos.x = cx + (v[i].pos.x - cx) * sc;
            v[i].pos.y = cy + (v[i].pos.y - cy) * sc + dy;
            if (alpha < 0.999f) {
                const ImU32 col = v[i].col;
                const ImU32 a = (col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
                const ImU32 na = (ImU32)(a * alpha);
                v[i].col = (col & ~IM_COL32_A_MASK) | (na << IM_COL32_A_SHIFT);
            }
        }
    }
}

// Apple-style quit: the menu window gently shrinks toward the power button,
// rounds off and dissolves, leaving a soft fading glow — like macOS folding
// a window back into the Dock. No shards, no debris, nothing breaks.
void Renderer::StartQuitShatter() {
    if (quitAnimActive_) return;
    float x0 = menuRectX_, y0 = menuRectY_, rw = menuRectW_, rh = menuRectH_;
    if (rw < 60.f || rh < 60.f) {
        x0 = width_ * 0.5f - 450.f;
        y0 = height_ * 0.5f - 295.f;
        rw = 900.f;
        rh = 590.f;
    }
    quitRectX_ = x0; quitRectY_ = y0;
    quitRectW_ = rw; quitRectH_ = rh;
    quitOriginX_ = powerBtnValid_ ? powerBtnX_ : x0 + rw * 0.5f;
    quitOriginY_ = powerBtnValid_ ? powerBtnY_ : y0 + rh * 0.5f;
    quitOriginX_ = std::clamp(quitOriginX_, x0, x0 + rw);
    quitOriginY_ = std::clamp(quitOriginY_, y0, y0 + rh);
    quitAnimT_ = 0.f;
    quitAnimActive_ = true;
}

void Renderer::DrawQuitShatter() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) return;

    const float t = quitAnimT_; // 0 .. 1
    const float ar = cfg.accentColor[0], ag = cfg.accentColor[1], ab = cfg.accentColor[2];

    // macOS-ish curves: fast start, long silky settle.
    const float scale = 1.f - UiMotion::EaseOutCubic(std::clamp(t / 0.72f, 0.f, 1.f));
    const float sc = 0.06f + 0.94f * scale;                  // shrink toward the button
    const float alpha = 1.f - ([](float u){ u = std::clamp(u, 0.f, 1.f); return u * u; })((t - 0.30f) / 0.55f);
    if (alpha <= 0.001f) return;

    const float tx = quitOriginX_;
    const float ty = quitOriginY_;
    const float cx = quitRectX_ + quitRectW_ * 0.5f;
    const float cy = quitRectY_ + quitRectH_ * 0.5f;

    // Fold the whole window toward the power button: each vertex slides so the
    // panel converges on the target while its own size collapses.
    const float ax = cx + (tx - cx) * (1.f - sc) / std::max(0.001f, sc);
    const float ay = cy + (ty - cy) * (1.f - sc) / std::max(0.001f, sc);

    ImDrawList* fg = ImGui::GetForegroundDrawList();

    // Soft glow that blooms at the origin as the window collapses into it.
    const float glowT = std::clamp((t - 0.30f) / 0.70f, 0.f, 1.f);
    const float glowA = UiMotion::EaseOutCubic(glowT) * (1.f - ([](float u){ u = std::clamp(u, 0.f, 1.f); return u * u; })((t - 0.72f) / 0.28f));
    if (glowA > 0.002f) {
        const float gr = 26.f + 34.f * UiMotion::EaseOutCubic(glowT);
        const ImU32 glowCol = IM_COL32((int)(120.f + 135.f * ar),
                                       (int)(120.f + 135.f * ag),
                                       (int)(120.f + 135.f * ab),
                                       (int)(70.f * glowA));
        fg->AddCircleFilled(ImVec2(tx, ty), gr, glowCol, 48);
        fg->AddCircleFilled(ImVec2(tx, ty), gr * 0.45f,
                            IM_COL32((int)(160.f + 95.f * ar), (int)(160.f + 95.f * ag),
                                     (int)(160.f + 95.f * ab), (int)(55.f * glowA)), 40);
    }

    // Transformed menu rectangle (rounded) drawn as the collapsing silhouette.
    const float w2 = quitRectW_ * 0.5f * sc;
    const float h2 = quitRectH_ * 0.5f * sc;
    const float px = cx + (tx - cx) * (1.f - scale) * 0.5f + (tx - cx) * 0.f;
    const float py = cy + (ty - cy) * (1.f - scale) * 0.5f + (ty - cy) * 0.f;
    const float bx = px - w2, by = py - h2, bw = w2 * 2.f, bh = h2 * 2.f;
    const float radius = std::min(bw, bh) * (0.5f - 0.5f * (1.f - sc)) + std::min(24.f * (1.f - sc), std::min(bw, bh) * 0.4f);

    const int baseA = (int)(247.f * alpha);
    if (baseA > 2 && bw > 1.f && bh > 1.f) {
        // Panel body: the same dark tone as the menu background.
        fg->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                          IM_COL32(16, 18, 20, baseA), radius,
                          ImDrawFlags_RoundAll);
        // Hairline border, accent-tinted, fading slightly faster.
        const int edgeA = (int)(90.f * alpha);
        if (edgeA > 1)
            fg->AddRect(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                        IM_COL32((int)(170.f + 60.f * ar), (int)(200.f + 40.f * ag),
                                 (int)(205.f + 40.f * ab), edgeA),
                        radius, ImDrawFlags_RoundAll, 1.4f);
    }
    (void)ax; (void)ay;
}


void Renderer::BeginFrame() {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const float menuDt = UiMotion::ClampDt(ImGui::GetIO().DeltaTime);

    // Menu open/close animation progress (0 hidden .. 1 fully shown).
    if (!quitAnimActive_) {
        if (cfg.showMenu) {
            menuAnim_ = std::min(1.f, menuAnim_ + menuDt / 0.20f);
        } else if (menuAnim_ > 0.f) {
            menuAnim_ = std::max(0.f, menuAnim_ - menuDt / 0.085f);
        }
    }

    // While the menu animates out (or the quit fold-away plays) the pointer
    // must not interact with the widgets underneath.
    if (quitAnimActive_ || (!cfg.showMenu && menuAnim_ > 0.f)) {
        ImGuiIO& io = ImGui::GetIO();
        io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
        for (int b = 0; b < 5; ++b) {
            io.MouseDown[b] = false;
            io.MouseClicked[b] = false;
            io.MouseReleased[b] = false;
            io.MouseDoubleClicked[b] = false;
        }
    }

    // Ctrl+Z / Ctrl+Y act on the config history before the widgets are built so
    // the restored values are what this frame renders.
    if (cfg.showMenu) HandleUndoShortcuts();

    // always: HUD cards + toasts (menu or not); autosave runs in background
    TickConfigAutosave(ImGui::GetIO().DeltaTime);
    if (cfg.liquidGlassMenu) {
        if (!liquidGlassInitTried_) {
            liquidGlassInitTried_ = true;
            if (liquidGlass_.Init(device_, ctx_)) {
                liquidGlassActive_ = true;
                Log("liquid glass: initialized");
            } else {
                liquidGlassActive_ = false;
                cfg.liquidGlassMenu = false;
                PushToast("Liquid Glass недоступен — Classic", 2.8f);
            }
        }
        liquidGlassActive_ = liquidGlass_.Ready() && cfg.liquidGlassMenu;
    } else {
        liquidGlassActive_ = false;
    }
    DrawHudLayer();
    DrawToasts();

    if (quitAnimActive_) {
        // Quit fold-away: block input, keep the overlay alive, draw the
        // collapsing window, exit when the dissolve finishes.
        quitAnimT_ += menuDt / 0.85f;
        DrawQuitShatter();
        if (quitAnimT_ >= 1.f) {
            quitAnimActive_ = false;
            RequestQuit();
            PostQuitMessage(0);
        }
        TrackUndoState();
        return;
    }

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
            ClipCursor(nullptr);
            ForceCursorVisible();
            menuWasOpen_ = true;
        } else {
            // Keep styles correct if something re-applied TRANSPARENT.
            LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            if (ex & WS_EX_TRANSPARENT) {
                ex &= ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
                SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
            }
            ClipCursor(nullptr);
            ForceCursorVisible();
        }

        DrawMenu();
    } else {
        // Menu closed (or closing): the game/desktop owns the cursor once the
        // close animation has finished. We only undo the ShowCursor(TRUE) we
        // applied while the menu was open (once).
        CancelBindCapture();
        if (menuWasOpen_) {
            if (menuAnim_ > 0.f) {
                // Close animation still running: keep the interactive window alive
                // and draw the menu fading/scaling out.
                ClipCursor(nullptr);
                ForceCursorVisible();
            } else {
                ForceCursorHidden();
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

        if (menuAnim_ > 0.f) DrawMenu();

        if (!menuWasOpen_) {
            // While the game shows the cursor (ESC pause, buy menu, scoreboard)
            // re-assert an unclipped cursor every frame. CS2 clips the pointer to a
            // 1x1 rect at screen centre during mouselook and can leave that stale
            // clip behind after the overlay menu took foreground; without this the
            // pause/buy cursor stays stuck at the centre and is effectively invisible.
            CURSORINFO ci; ci.cbSize = sizeof(CURSORINFO);
            if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
                RECT clip;
                if (!GetClipCursor(&clip) ||
                    (clip.right - clip.left) <= 2 || (clip.bottom - clip.top) <= 2)
                    ClipCursor(nullptr);
                else if (clip.left > 0 || clip.top > 0 || clip.right < width_ || clip.bottom < height_)
                    ClipCursor(nullptr);
            }
        }
    }

    TrackUndoState();
}

void Renderer::EndFrame() {
    ImGui::Render();
    if (!quitAnimActive_ && menuAnim_ > 0.f && menuAnim_ < 0.9995f)
        ApplyMenuAnimToDrawData();
    // DComp swapchain uses premultiplied per-pixel alpha (clear to transparent);
    // the legacy layered fallback uses pure black as the colorkey.
    const float clear[4] = { 0.f, 0.f, 0.f, dcompActive_ ? 0.f : 1.f };
    ctx_->OMSetRenderTargets(1, &rtv_, nullptr);
    ctx_->ClearRenderTargetView(rtv_, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    // Present without vsync and pace ourselves: vsync on a layered overlay costs up to
    // a full refresh interval of latency, and blocking in Present also stalls the game.
    swapchain_->Present(0, 0);

    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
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
    case WM_NCHITTEST:
        // Extra safety for same-thread hit testing; cross-process click-through
        // comes from WS_EX_LAYERED | WS_EX_TRANSPARENT set while the menu is closed.
        if (self && !self->cfg.showMenu) return HTTRANSPARENT;
        break;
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

