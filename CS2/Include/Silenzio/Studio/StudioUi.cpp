#include "Silenzio/Studio/StudioShared.h"

#include <windows.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace Silenzio {
namespace Studio {

namespace {

StudioUiState g_ui;
p3d::Stage g_stage;
p3d::D3D11PreviewTexture g_tex;
int  g_loadedFeature = -1;
bool g_actorLoaded = false;

// ---------------------------------------------------------------------------
// Actor / resource lookup
// ---------------------------------------------------------------------------

bool FileExistsA(const char* p) {
    if (!p || !p[0]) return false;
    FILE* f = std::fopen(p, "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

void BuildExeRelativeA(char* out, size_t outSz, const char* rel) {
    out[0] = 0;
    char mod[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return;
    char* slash = std::strrchr(mod, '\\');
    if (!slash) slash = std::strrchr(mod, '/');
    if (slash) *slash = 0;
    std::snprintf(out, outSz, "%s\\%s", mod, rel);
}

bool FindResource(const char* fileName, char* out, size_t outSz) {
    static const char* const kExeRels[] = {
        "Resources\\%s", "..\\Resources\\%s", "CS2\\Resources\\%s",
        "..\\CS2\\Resources\\%s", "%s"
    };
    for (const char* rel : kExeRels) {
        char relBuf[MAX_PATH];
        std::snprintf(relBuf, sizeof(relBuf), rel, fileName);
        BuildExeRelativeA(out, outSz, relBuf);
        if (FileExistsA(out)) return true;
    }
    // Working-directory relative fallbacks (dev runs from the repo root).
    static const char* const kCwdRels[] = {
        "%s", "Resources\\%s", "CS2\\Resources\\%s",
        "Resources/%s", "CS2/Resources/%s", ".\\Resources\\%s",
        "C:\\silenzio\\CS2\\Resources\\%s"
    };
    for (const char* rel : kCwdRels) {
        char buf[MAX_PATH];
        std::snprintf(buf, sizeof(buf), rel, fileName);
        if (FileExistsA(buf)) {
            std::snprintf(out, outSz, "%s", buf);
            return true;
        }
    }
    out[0] = 0;
    return false;
}

void LoadActorFor(const FeatureInfo& info) {
    g_actorLoaded = false;
    if (info.actor == ActorObj) {
        char path[MAX_PATH]{};
        if (FindResource("cs2_standard.obj", path, sizeof(path)))
            g_actorLoaded = g_stage.loadObj(path);
    } else {
        g_actorLoaded = g_stage.loadMannequin(info.actor == ActorMannequinT ? 2 : 1);
    }
}

void ApplyFeatureDefaults(const FeatureInfo& info) {
    g_ui.player.restart();
    g_ui.player.playing = true;
    g_ui.player.speed = 1.f;
    g_ui.player.duration = info.loopSeconds;
    g_ui.camYaw = info.camYaw;
    g_ui.camPitch = info.camPitch;
    g_ui.camDist = info.camDist;
    g_ui.camTargetY = info.camTargetY;
    g_ui.demoType = 0;
    g_ui.demoA = 0.f;
    g_ui.demoB = 0.f;
    g_ui.demoStrength = 1.f;
}

void EnsureFeatureLoaded() {
    // Test hook: SILENZIO_STUDIO_FEATURE=<id> preselects a page on startup.
    static bool s_envChecked = false;
    if (!s_envChecked) {
        s_envChecked = true;
        if (const char* e = std::getenv("SILENZIO_STUDIO_FEATURE")) {
            const int v = std::atoi(e);
            if (v >= 0 && v < FeatureCount()) g_ui.selected = v;
        }
    }
    if (g_ui.selected < 0 || g_ui.selected >= FeatureCount()) g_ui.selected = 0;
    if (g_loadedFeature == g_ui.selected) return;
    g_loadedFeature = g_ui.selected;
    const FeatureInfo& info = Feature(static_cast<FeatureId>(g_ui.selected));
    ApplyFeatureDefaults(info);
    LoadActorFor(info);
}

// Copy of cfg handed to the scene: every page previews its feature at full
// strength, so master switches are always on. Pages built from several
// independent elements (World / ESP / HUD) fall back to a small representative
// set when the user has everything turned off, so the canvas is never empty.
void ForceDemoPreview(OverlayConfig& c) {
    c.aimbotEnabled = true;
    c.triggerMaster = true;
    c.rcsMaster = true;
    c.espEnabled = true;
    c.chamsEnabled = true;
    c.soundEsp = true;
    c.grenadeTrajectory = true;
    c.radarHack = true;
    c.knifeBot = true;
    c.zeusBot = true;
    c.skinsEnabled = true;
    c.bhop = true;
    c.autoStrafe = true;
    c.autoStop = true;

    switch (g_ui.selected) {
    case FeatureEsp:
        if (!c.espBox && !c.espSkeleton && !c.espHead && !c.espHealth &&
            !c.espName && !c.espWeapon && !c.espDistance && !c.espSnapline) {
            c.espBox = true;
            c.espSkeleton = true;
            c.espHealth = true;
            c.espName = true;
        }
        break;
    case FeatureWorld:
        if (!c.crosshairCustom && !c.hitmarker && !c.fxRain && !c.fxSnow &&
            !c.fxSparks && !c.fxKillAnim) {
            c.crosshairCustom = true;
            c.hitmarker = true;
            c.fxRain = true;
        }
        break;
    case FeatureHud:
        if (!c.showWatermark && !c.showBindsHud && !c.showBombTimer && !c.spectatorList) {
            c.showWatermark = true;
            c.showBindsHud = true;
            c.showBombTimer = true;
        }
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Small UI helpers (session-local, used only by DrawPage)
// ---------------------------------------------------------------------------

// Fixed-size button styled like StudioButton/ChipRow. width <= 0 = auto,
// height <= 0 = default frame height (both in screen pixels).
bool FixedButton(const Host& h, const char* id, const char* label, bool accent,
                 float width, float height) {
    const float gs = std::max(0.5f, h.gs);
    const bool dark = h.Dark();
    const float ar = h.AccentR();
    const float ag = h.AccentG();
    const float ab = h.AccentB();
    ImGui::PushID(id ? id : "fixedbtn");
    if (accent) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(ar, ag, ab, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
            ImVec4(std::min(1.f, ar + 0.10f), std::min(1.f, ag + 0.10f),
                   std::min(1.f, ab + 0.10f), 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(ar, ag, ab, 0.82f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button,
            dark ? ImVec4(0.16f, 0.18f, 0.20f, 1.f) : ImVec4(0.86f, 0.88f, 0.88f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
            dark ? ImVec4(0.20f, 0.23f, 0.25f, 1.f) : ImVec4(0.80f, 0.84f, 0.84f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,
            dark ? ImVec4(0.25f, 0.28f, 0.30f, 1.f) : ImVec4(0.73f, 0.78f, 0.78f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_Text,
            dark ? ImVec4(0.78f, 0.82f, 0.81f, 1.f) : ImVec4(0.14f, 0.20f, 0.19f, 1.f));
    }
    const float bh = height > 0.f ? height : ImGui::GetFrameHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, std::min(8.f * gs, bh * 0.5f));
    const bool clicked = ImGui::Button(label ? label : "",
                                       ImVec2(width > 0.f ? width : 0.f, bh));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    ImGui::PopID();
    return clicked;
}

// Continues the current line and pushes the next item to its right edge when
// there is room; otherwise the item simply follows on the same line.
void SameLineRight(float itemW, float spacing) {
    ImGui::SameLine(0.f, spacing);
    const float availNow = ImGui::GetContentRegionAvail().x;
    if (availNow > itemW)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availNow - itemW));
}

// UTF-8 lowercase for ASCII and Cyrillic (А-Я, Ё) so the list filter matches
// both catalog languages regardless of case.
std::string LowerUtf8(const char* s) {
    std::string out;
    if (!s) return out;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p) {
        if (*p >= 'A' && *p <= 'Z') {
            out.push_back(static_cast<char>(*p + 32));
            ++p;
        } else if (p[0] == 0xD0 && p[1] >= 0x90 && p[1] <= 0x9F) {
            out.push_back(static_cast<char>(0xD0));
            out.push_back(static_cast<char>(p[1] + 0x20));
            p += 2;
        } else if (p[0] == 0xD0 && p[1] >= 0xA0 && p[1] <= 0xAF) {
            out.push_back(static_cast<char>(0xD1));
            out.push_back(static_cast<char>(p[1] - 0x20));
            p += 2;
        } else if (p[0] == 0xD0 && p[1] == 0x81) {
            out.push_back(static_cast<char>(0xD1));
            out.push_back(static_cast<char>(0x91));
            p += 2;
        } else {
            out.push_back(static_cast<char>(*p));
            ++p;
        }
    }
    return out;
}

std::string TrimLower(const char* s) {
    std::string out = LowerUtf8(s ? s : "");
    size_t a = 0;
    size_t b = out.size();
    while (a < b && (out[a] == ' ' || out[a] == '\t')) ++a;
    while (b > a && (out[b - 1] == ' ' || out[b - 1] == '\t')) --b;
    return out.substr(a, b - a);
}

bool FeatureMatches(const FeatureInfo& fi, const std::string& needle) {
    if (needle.empty()) return true;
    return LowerUtf8(fi.titleRU).find(needle) != std::string::npos ||
           LowerUtf8(fi.titleEN).find(needle) != std::string::npos;
}

ImU32 EnabledDotColor(const OverlayConfig& cfg, bool on) {
    if (on) return StudioCol(cfg.accentColor);
    return cfg.darkTheme ? IM_COL32(78, 92, 90, 255) : IM_COL32(156, 168, 166, 255);
}

// Left column: filter + grouped feature list.
void DrawFeatureList(const Host& h, bool ru, float gs) {
    OverlayConfig& cfg = *h.cfg;
    static char filter[64] = "";

    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##studio_filter",
                             ru ? "Поиск..." : "Search...", filter, sizeof(filter));
    ImGui::Spacing();

    const std::string needle = TrimLower(filter);
    const float textH = ImGui::GetTextLineHeight();
    const float rowH = std::max(28.f * gs, textH + 8.f * gs);
    bool anyShown = false;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int g = 0; g < GroupCount; ++g) {
        const FeatureGroup grp = static_cast<FeatureGroup>(g);
        bool any = false;
        for (int i = 0; i < FeatureCount(); ++i) {
            const FeatureInfo* fi = FeatureAt(i);
            if (fi && fi->group == grp && FeatureMatches(*fi, needle)) { any = true; break; }
        }
        if (!any) continue;

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextUnformatted(ru ? GroupNameRU(grp) : GroupNameEN(grp));
        ImGui::PopStyleColor();
        ImGui::Spacing();

        for (int i = 0; i < FeatureCount(); ++i) {
            const FeatureInfo* fi = FeatureAt(i);
            if (!fi || fi->group != grp || !FeatureMatches(*fi, needle)) continue;
            anyShown = true;

            const bool sel = (g_ui.selected == i);
            const bool hasDot = (fi->enabled != nullptr);
            const bool on = hasDot && (cfg.*(fi->enabled));

            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float rowW = std::max(1.f, ImGui::GetContentRegionAvail().x);

            ImGui::PushID(i);
            ImGui::InvisibleButton("##feat", ImVec2(rowW, rowH));
            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            dl = ImGui::GetWindowDrawList();
            if (sel || hovered) {
                const ImU32 bg = sel
                    ? StudioCol(cfg.accentColor, cfg.darkTheme ? 0.18f : 0.15f)
                    : (cfg.darkTheme ? IM_COL32(255, 255, 255, 12) : IM_COL32(0, 0, 0, 8));
                dl->AddRectFilled(p, ImVec2(p.x + rowW, p.y + rowH), bg, 6.f * gs);
            }
            if (sel) {
                dl->AddRectFilled(ImVec2(p.x + 1.f * gs, p.y + 6.f * gs),
                                  ImVec2(p.x + 3.5f * gs, p.y + rowH - 6.f * gs),
                                  StudioCol(cfg.accentColor), 1.2f * gs);
            }
            const ImU32 txt = sel
                ? (cfg.darkTheme ? IM_COL32(238, 244, 242, 255) : IM_COL32(16, 30, 28, 255))
                : (cfg.darkTheme ? IM_COL32(170, 184, 181, 255) : IM_COL32(68, 84, 81, 255));

            const float textX = p.x + 10.f * gs;
            const float textRight = p.x + rowW - (hasDot ? 22.f * gs : 8.f * gs);
            dl->PushClipRect(ImVec2(textX, p.y),
                             ImVec2(std::max(textX + 1.f, textRight), p.y + rowH), true);
            dl->AddText(ImVec2(textX, p.y + (rowH - textH) * 0.5f), txt,
                        ru ? fi->titleRU : fi->titleEN);
            dl->PopClipRect();

            if (hasDot) {
                const ImVec2 dot(p.x + rowW - 12.f * gs, p.y + rowH * 0.5f);
                dl->AddCircleFilled(dot, 3.2f * gs, EnabledDotColor(cfg, on), 12);
            }
            ImGui::PopID();

            if (clicked) SelectFeature(i);
        }
    }
    if (!anyShown) HintText(ru ? "Ничего не найдено" : "Nothing found");
}

// Compact layout (narrow window): combo selector used in place of the list.
void DrawFeatureCombo(const Host& h, bool ru, float gs) {
    OverlayConfig& cfg = *h.cfg;
    const int selIdx = std::clamp(g_ui.selected, 0, std::max(0, FeatureCount() - 1));
    const FeatureInfo& cur = Feature(static_cast<FeatureId>(selIdx));

    ImGui::PushID("studio_combo");
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(ru ? "Функция" : "Feature");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.f, 6.f * gs);
    ImGui::SetNextItemWidth(-FLT_MIN);

    const char* preview = ru ? cur.titleRU : cur.titleEN;
    if (ImGui::BeginCombo("##combo", preview, ImGuiComboFlags_HeightLarge)) {
        for (int g = 0; g < GroupCount; ++g) {
            const FeatureGroup grp = static_cast<FeatureGroup>(g);
            bool any = false;
            for (int i = 0; i < FeatureCount(); ++i) {
                const FeatureInfo* fi = FeatureAt(i);
                if (fi && fi->group == grp) { any = true; break; }
            }
            if (!any) continue;

            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(ru ? GroupNameRU(grp) : GroupNameEN(grp));
            ImGui::PopStyleColor();

            for (int i = 0; i < FeatureCount(); ++i) {
                const FeatureInfo* fi = FeatureAt(i);
                if (!fi || fi->group != grp) continue;
                const bool sel = (g_ui.selected == i);
                const bool hasDot = (fi->enabled != nullptr);
                const bool on = hasDot && (cfg.*(fi->enabled));
                ImGui::PushID(i);
                if (ImGui::Selectable(ru ? fi->titleRU : fi->titleEN, sel))
                    SelectFeature(i);
                if (hasDot) {
                    const ImVec2 mn = ImGui::GetItemRectMin();
                    const ImVec2 mx = ImGui::GetItemRectMax();
                    const ImVec2 dot(mx.x - 12.f * gs, (mn.y + mx.y) * 0.5f);
                    ImGui::GetWindowDrawList()->AddCircleFilled(
                        dot, 3.2f * gs, EnabledDotColor(cfg, on), 12);
                }
                ImGui::PopID();
            }
            if (g + 1 < GroupCount) ImGui::Separator();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

} // namespace

StudioUiState& UiState() { return g_ui; }

void SelectFeature(int featureId) {
    if (featureId < 0 || featureId >= FeatureCount()) return;
    g_ui.selected = featureId;
    // Applies defaults / reloads the actor immediately so the doc contract
    // ("Resets player/camera/actor") holds even outside DrawPage.
    EnsureFeatureLoaded();
}

void SubHeader(const char* label) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(label ? label : "");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Spacing();
}

void HintText(const char* text) {
    if (!text || !text[0]) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

bool ChipRow(const Host& h, const char* id, int* value, const char* const* labels,
             int count, float height) {
    if (!value || !labels || count <= 0) return false;
    bool changed = false;
    const float gs = std::max(0.75f, h.gs);
    const float gap = 4.f * gs;
    const float w = (ImGui::GetContentRegionAvail().x - gap * static_cast<float>(count - 1)) /
                    static_cast<float>(count);
    const bool dark = h.Dark();
    const float ar = h.AccentR();
    const float ag = h.AccentG();
    const float ab = h.AccentB();
    ImGui::PushID(id ? id : "chips");
    for (int i = 0; i < count; ++i) {
        const bool on = (*value == i);
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(ar, ag, ab, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                ImVec4(std::min(1.f, ar + 0.10f), std::min(1.f, ag + 0.10f),
                       std::min(1.f, ab + 0.10f), 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(ar, ag, ab, 0.82f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button,
                dark ? ImVec4(0.14f, 0.14f, 0.16f, 1.f) : ImVec4(0.86f, 0.88f, 0.88f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                dark ? ImVec4(0.19f, 0.19f, 0.22f, 1.f) : ImVec4(0.80f, 0.83f, 0.83f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                dark ? ImVec4(0.23f, 0.23f, 0.26f, 1.f) : ImVec4(0.74f, 0.78f, 0.78f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text,
                dark ? ImVec4(0.78f, 0.78f, 0.82f, 1.f) : ImVec4(0.14f, 0.18f, 0.18f, 1.f));
        }
        if (ImGui::Button(labels[i], ImVec2(std::max(20.f, w), height > 0.f ? height * gs : 0.f))) {
            if (*value != i) { *value = i; changed = true; }
        }
        ImGui::PopStyleColor(4);
        if (i + 1 < count) ImGui::SameLine(0.f, gap);
    }
    ImGui::PopID();
    return changed;
}

bool StudioButton(const Host& h, const char* label, bool accent, float height) {
    const float gs = std::max(0.75f, h.gs);
    if (accent) {
        const float ar = h.AccentR();
        const float ag = h.AccentG();
        const float ab = h.AccentB();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(ar, ag, ab, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
            ImVec4(std::min(1.f, ar + 0.10f), std::min(1.f, ag + 0.10f),
                   std::min(1.f, ab + 0.10f), 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(ar, ag, ab, 0.82f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
    }
    const bool clicked = ImGui::Button(label, ImVec2(0.f, height > 0.f ? height * gs : 0.f));
    if (accent) ImGui::PopStyleColor(4);
    return clicked;
}

bool RenderStage(SceneFrame& f) {
    const float w = std::max(64.f, f.vp.w);
    const float h = std::max(64.f, f.vp.h);
    const float longest = std::max(w, h);
    // Animated pages render at a lower cap: CPU rasterization every frame.
    const float cap = (f.player.playing || f.stage.anchorCount() > 0) ? 640.f : 900.f;
    const float scale = (longest > cap) ? cap / longest : 1.f;
    const int rw = static_cast<int>(std::max(64.f, std::round(w * scale)));
    const int rh = static_cast<int>(std::max(64.f, std::round(h * scale)));

    f.stage.resize(rw, rh);
    const bool refreshed = f.stage.render();
    if (refreshed) {
        if (f.tex.ensure(f.host.device(), rw, rh))
            f.tex.uploadStage(f.host.ctx(), f.stage, false);
    }
    if (!f.tex.srv() || f.tex.width() <= 0) return false;

    ImDrawList* dl = f.host.dl();
    dl->AddImage(reinterpret_cast<ImTextureID>(f.tex.srv()),
                 ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h),
                 ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), IM_COL32_WHITE);
    return true;
}

ImVec2 StageToScreen(const SceneFrame& f, float sx, float sy) {
    const float kx = f.vp.w / static_cast<float>(std::max(1, f.stage.width()));
    const float ky = f.vp.h / static_cast<float>(std::max(1, f.stage.height()));
    return ImVec2(f.vp.x + sx * kx, f.vp.y + sy * ky);
}

float StageScale(const SceneFrame& f) {
    return f.vp.h / static_cast<float>(std::max(1, f.stage.height()));
}

bool ProjectWorld(const SceneFrame& f, float wx, float wy, float wz, ImVec2& out, float* depth) {
    p3d::ProjectedPoint p;
    if (!f.stage.project(wx, wy, wz, p) || !p.visible) return false;
    out = StageToScreen(f, p.x, p.y);
    if (depth) *depth = p.depth;
    return true;
}

void DrawWorldPolyline(const SceneFrame& f, const float (*pts)[3], int count,
                       ImU32 col, float thickness, bool closed) {
    if (!pts || count < 2) return;
    ImDrawList* dl = f.host.dl();
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    ImVec2 prev{};
    bool havePrev = false;
    ImVec2 first{};
    for (int i = 0; i < count; ++i) {
        ImVec2 p;
        if (ProjectWorld(f, pts[i][0], pts[i][1], pts[i][2], p)) {
            if (havePrev) dl->AddLine(prev, p, col, thickness);
            else first = p;
            prev = p;
            havePrev = true;
        } else {
            havePrev = false;
        }
    }
    if (closed && havePrev) dl->AddLine(prev, first, col, thickness);
    dl->PopClipRect();
}

void DrawGroundCircle(const SceneFrame& f, float cx, float cy, float cz, float radius,
                      ImU32 col, float thickness, int segments) {
    if (segments < 3) segments = 3;
    const int n = segments;
    std::vector<float> pts(static_cast<size_t>(n) * 3u);
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        pts[static_cast<size_t>(i) * 3u + 0] = cx + std::cos(a) * radius;
        pts[static_cast<size_t>(i) * 3u + 1] = cy;
        pts[static_cast<size_t>(i) * 3u + 2] = cz + std::sin(a) * radius;
    }
    ImDrawList* dl = f.host.dl();
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    ImVec2 prev{};
    bool havePrev = false;
    for (int i = 0; i <= n; ++i) {
        const int k = (i % n) * 3;
        ImVec2 p;
        if (ProjectWorld(f, pts[static_cast<size_t>(k)], pts[static_cast<size_t>(k + 1)],
                         pts[static_cast<size_t>(k + 2)], p)) {
            if (havePrev) dl->AddLine(prev, p, col, thickness);
            prev = p;
            havePrev = true;
        } else {
            havePrev = false;
        }
    }
    dl->PopClipRect();
}

void DrawGroundDisc(const SceneFrame& f, float cx, float cy, float cz, float radius,
                    ImU32 col, int segments) {
    if (segments < 3) segments = 3;
    ImVec2 buf[96];
    const int n = std::min(segments, 96);
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        ImVec2 p;
        if (!ProjectWorld(f, cx + std::cos(a) * radius, cy, cz + std::sin(a) * radius, p))
            return;
        buf[i] = p;
    }
    ImDrawList* dl = f.host.dl();
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    for (int i = 1; i + 1 < n; ++i) dl->AddTriangleFilled(buf[0], buf[i], buf[i + 1], col);
    dl->PopClipRect();
}

void DrawPage(Renderer& r, bool ru) {
    OverlayConfig& cfg = r.cfg;
    const float rawGs = std::isfinite(cfg.guiScale) ? cfg.guiScale : 1.f;
    const float gs = std::clamp(rawGs, 0.5f, 2.5f);
    EnsureFeatureLoaded();

    Host h{ &r, &cfg, ru, gs };

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float availX = std::max(1.f, avail.x);
    const float gap = 8.f * gs;

    // ---------------- column geometry ----------------
    const bool compact = availX < 760.f * gs;
    float leftW = 0.f;
    float rightW = 0.f;
    if (compact) {
        rightW = std::clamp(availX * 0.30f, 230.f * gs, 330.f * gs);
        rightW = std::min(rightW, std::max(1.f, availX * 0.42f));
    } else {
        leftW = std::clamp(availX * 0.21f, 150.f * gs, 215.f * gs);
        rightW = std::clamp(availX * 0.30f, 230.f * gs, 330.f * gs);
    }
    rightW = std::max(1.f, rightW);
    const float colGaps = gap * (compact ? 1.f : 2.f);
    const float centerW = std::max(48.f, availX - leftW - rightW - colGaps);

    // ---------------- left: feature list ----------------
    if (!compact) {
        ImGui::BeginChild("##studio_left", ImVec2(leftW, 0), ImGuiChildFlags_None);
        DrawFeatureList(h, ru, gs);
        ImGui::EndChild();
        ImGui::SameLine(0.f, gap);
    }

    // ---------------- center: viewport + player ----------------
    ImGui::BeginChild("##studio_center", ImVec2(centerW, 0), ImGuiChildFlags_None);
    if (compact) {
        DrawFeatureCombo(h, ru, gs);
        ImGui::Spacing();
    }

    const FeatureInfo& info = Feature(static_cast<FeatureId>(g_ui.selected));
    const char* title = ru ? info.titleRU : info.titleEN;
    const char* desc = ru ? info.descRU : info.descEN;
    const bool hasToggle = info.enabled != nullptr;
    const bool enabledNow = hasToggle && (cfg.*(info.enabled));

    // ---- top bar: title + status + camera presets ----
    const float textH = ImGui::GetTextLineHeight();
    const float camH = std::max(textH + 6.f * gs, 24.f * gs);
    const char* camLabels[4] = {
        ru ? "Спереди" : "Front",
        ru ? "Сбоку" : "Side",
        ru ? "Сзади" : "Back",
        ru ? "Сброс" : "Reset"
    };
    const char* camIds[4] = {
        "studio_cam0", "studio_cam1", "studio_cam2", "studio_cam3"
    };
    auto nearF = [](float a, float b) { return std::fabs(a - b) < 0.02f; };
    const bool camActive[4] = {
        nearF(g_ui.camYaw, 0.f) && nearF(g_ui.camPitch, 0.10f),
        nearF(g_ui.camYaw, 1.35f) && nearF(g_ui.camPitch, 0.10f),
        nearF(g_ui.camYaw, 3.14f) && nearF(g_ui.camPitch, 0.10f),
        nearF(g_ui.camYaw, info.camYaw) && nearF(g_ui.camPitch, info.camPitch) &&
            nearF(g_ui.camDist, info.camDist) && nearF(g_ui.camTargetY, info.camTargetY)
    };
    const float camGap = 4.f * gs;
    float camW[4];
    float camTotal = 0.f;
    for (int i = 0; i < 4; ++i) {
        camW[i] = std::max(32.f * gs, ImGui::CalcTextSize(camLabels[i]).x + 14.f * gs);
        camTotal += camW[i] + (i > 0 ? camGap : 0.f);
    }

    const char* statusText = hasToggle
        ? (enabledNow ? (ru ? "включено" : "enabled")
                      : (ru ? "выключено" : "off"))
        : nullptr;
    const ImU32 titleCol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 statusCol = enabledNow
        ? StudioCol(cfg.accentColor)
        : (cfg.darkTheme ? IM_COL32(146, 158, 156, 255) : IM_COL32(100, 114, 112, 255));

    const ImVec2 barMin = ImGui::GetCursorScreenPos();
    const float rowAvail = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float rowRight = barMin.x + rowAvail;
    const float titleW = ImGui::CalcTextSize(title).x;
    const float statusW = statusText ? ImGui::CalcTextSize(statusText).x : 0.f;
    const float leftBlockW = titleW + (statusText ? 8.f * gs + statusW : 0.f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto drawTitle = [&](float y) {
        const float ty = y + (camH - textH) * 0.5f;
        dl->PushClipRect(ImVec2(barMin.x, y), ImVec2(rowRight, y + camH), true);
        dl->AddText(ImVec2(barMin.x, ty), titleCol, title);
        if (statusText)
            dl->AddText(ImVec2(barMin.x + titleW + 8.f * gs, ty), statusCol, statusText);
        dl->PopClipRect();
    };

    bool camClicked[4] = { false, false, false, false };
    float curY = barMin.y;
    if (leftBlockW + 10.f * gs + camTotal <= rowAvail) {
        drawTitle(curY);
        float x = rowRight - camTotal;
        for (int i = 0; i < 4; ++i) {
            ImGui::SetCursorScreenPos(ImVec2(x, curY));
            camClicked[i] = FixedButton(h, camIds[i], camLabels[i], camActive[i], camW[i], camH);
            x += camW[i] + camGap;
        }
        curY += camH;
    } else {
        drawTitle(curY);
        curY += camH + 4.f * gs;
        int i = 0;
        while (i < 4) {
            int j = i;
            float wsum = 0.f;
            int cnt = 0;
            while (j < 4) {
                const float need = camW[j] + (cnt > 0 ? camGap : 0.f);
                if (cnt > 0 && wsum + need > rowAvail) break;
                wsum += need;
                ++cnt;
                ++j;
            }
            float x = rowRight - std::min(wsum, rowAvail);
            for (int k = i; k < j; ++k) {
                const float w = (cnt == 1 && camW[k] > rowAvail) ? rowAvail : camW[k];
                ImGui::SetCursorScreenPos(ImVec2(x, curY));
                camClicked[k] = FixedButton(h, camIds[k], camLabels[k], camActive[k], w, camH);
                x += w + camGap;
            }
            curY += camH + 3.f * gs;
            i = j;
        }
        curY -= 3.f * gs;
    }
    if (camClicked[0]) { g_ui.camYaw = 0.f; g_ui.camPitch = 0.10f; }
    if (camClicked[1]) { g_ui.camYaw = 1.35f; g_ui.camPitch = 0.10f; }
    if (camClicked[2]) { g_ui.camYaw = 3.14f; g_ui.camPitch = 0.10f; }
    if (camClicked[3]) {
        g_ui.camYaw = info.camYaw;
        g_ui.camPitch = info.camPitch;
        g_ui.camDist = info.camDist;
        g_ui.camTargetY = info.camTargetY;
    }
    ImGui::SetCursorScreenPos(ImVec2(barMin.x, curY + 6.f * gs));

    // ---- layout metrics for canvas + playback + description ----
    const float contentW = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float lineH = ImGui::GetTextLineHeight();
    const float prH = std::max(std::max(26.f * gs, lineH + 6.f * gs), ImGui::GetFrameHeight());
    const char* playLblPause = ru ? "Пауза" : "Pause";
    const char* playLblPlay = ru ? "Играть" : "Play";
    const float playW = std::max(64.f * gs,
        std::max(ImGui::CalcTextSize(playLblPause).x, ImGui::CalcTextSize(playLblPlay).x) +
            20.f * gs);
    const float spdW = std::max(40.f * gs, ImGui::CalcTextSize("0.25x").x + 14.f * gs);
    const float gapS = 4.f * gs;
    char durBuf[32];
    std::snprintf(durBuf, sizeof(durBuf), "%.1fs", g_ui.player.duration);
    const float readoutW = ImGui::CalcTextSize(durBuf).x;
    const float singleNeeded = playW + 3.f * spdW + 5.f * gapS + 64.f * gs + readoutW;
    const bool twoLinePlayer = contentW < singleNeeded;
    const float playAreaH = twoLinePlayer ? (prH * 2.f + 4.f * gs) : prH;

    // Measure the description against a slightly conservative width so the
    // center child never oscillates around the scrollbar threshold.
    const float descMeasureW = std::max(1.f, centerW - 24.f * gs);
    const float descH = (desc && desc[0])
        ? ImGui::CalcTextSize(desc, nullptr, false, descMeasureW).y : 0.f;
    const float canvasGap = 6.f * gs;
    const float descGap = descH > 0.f ? 6.f * gs : 0.f;
    const float availY = ImGui::GetContentRegionAvail().y;
    const float freeH = availY - playAreaH - canvasGap - descGap - descH - 2.f * gs;
    const float minCanvasH = 140.f * gs;
    float canvasH = std::max(minCanvasH, freeH);
    // If the canvas had to fall back to its minimum the child will scroll;
    // reserve room for its scrollbar so the canvas does not cover it.
    float canvasW = contentW;
    if (freeH < minCanvasH) canvasW = std::max(1.f, contentW - 14.f * gs);

    const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
    const ImVec2 canvasMax(canvasPos.x + canvasW, canvasPos.y + canvasH);
    Viewport vp{ canvasPos.x, canvasPos.y, canvasW, canvasH };
    const float rounding = 8.f * gs;

    // ---- canvas card ----
    dl->AddRectFilled(canvasPos, canvasMax,
        cfg.darkTheme ? IM_COL32(18, 22, 25, 255) : IM_COL32(224, 229, 230, 255), rounding);

    ImGui::SetCursorScreenPos(canvasPos);
    ImGui::InvisibleButton("##studio_canvas", ImVec2(canvasW, canvasH));
    const bool canvasHovered = ImGui::IsItemHovered();
    const bool canvasActive = ImGui::IsItemActive();
    if (canvasHovered || canvasActive) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

    ImGuiIO& io = ImGui::GetIO();
    if (canvasActive && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        g_ui.camYaw -= io.MouseDelta.x * 0.01f;
        g_ui.camPitch = std::clamp(g_ui.camPitch + io.MouseDelta.y * 0.006f, -0.9f, 1.1f);
    }
    if (canvasHovered && io.MouseWheel != 0.f) {
        g_ui.camDist = std::clamp(g_ui.camDist * (io.MouseWheel > 0.f ? 0.92f : 1.08f),
                                  2.f, 12.f);
    }

    // Advance the clock, mirror the camera, then let the scene paint the frame.
    // The studio always previews a feature at full strength: master switches
    // are forced on in a throw-away copy so an off toggle never hides the demo
    // (the real cfg, its toggles and the status pills stay untouched).
    const float dt = std::clamp(io.DeltaTime, 0.f, 0.05f);
    g_ui.player.advance(dt);
    g_stage.setCamera(g_ui.camYaw, g_ui.camPitch, g_ui.camDist, 0.f, g_ui.camTargetY, 0.f);
    OverlayConfig sceneCfg = cfg;
    ForceDemoPreview(sceneCfg);
    SceneFrame frame{ h, sceneCfg, g_stage, g_tex, vp, g_ui.player, g_ui,
                      g_ui.player.time, dt, ru, gs };
    DrawScene(static_cast<FeatureId>(g_ui.selected), frame);

    // ---- canvas overlays (actor warning, camera hint, border) ----
    dl->PushClipRect(canvasPos, canvasMax, true);
    if (!g_actorLoaded) {
        const char* msg = ru ? "3D-модель не найдена" : "3D model not found";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        const float mx = canvasPos.x + (canvasW - ts.x) * 0.5f;
        const float my = canvasPos.y + canvasH - ts.y - 14.f * gs;
        dl->AddRectFilled(ImVec2(mx - 9.f * gs, my - 4.f * gs),
                          ImVec2(mx + ts.x + 9.f * gs, my + ts.y + 4.f * gs),
                          cfg.darkTheme ? IM_COL32(12, 15, 18, 200)
                                        : IM_COL32(250, 252, 252, 215), 6.f * gs);
        dl->AddText(ImVec2(mx, my),
                    cfg.darkTheme ? IM_COL32(226, 196, 132, 255)
                                  : IM_COL32(116, 80, 20, 255), msg);
    }
    {
        const char* hint = ru ? "ЛКМ — вращение, колесо — масштаб"
                              : "LMB — orbit, wheel — zoom";
        // Bottom-right so it never overlaps the scene's own top-left pills and
        // bottom-left readouts.
        const ImVec2 hs = ImGui::CalcTextSize(hint);
        if (canvasW > hs.x + 28.f * gs && canvasH > hs.y + 44.f * gs) {
            dl->AddText(ImVec2(canvasPos.x + canvasW - hs.x - 12.f * gs,
                               canvasPos.y + canvasH - hs.y - 9.f * gs),
                        cfg.darkTheme ? IM_COL32(168, 182, 180, 120)
                                      : IM_COL32(60, 74, 72, 120), hint);
        }
    }
    const ImU32 borderCol = (canvasHovered || canvasActive)
        ? StudioCol(cfg.accentColor, 0.65f)
        : (cfg.darkTheme ? IM_COL32(255, 255, 255, 26) : IM_COL32(0, 0, 0, 26));
    dl->AddRect(canvasPos, canvasMax, borderCol, rounding, 0, 1.f);
    dl->PopClipRect();

    // ---- playback row ----
    const float rowY = canvasPos.y + canvasH + canvasGap;
    ImGui::SetCursorScreenPos(ImVec2(canvasPos.x, rowY));
    const char* playLabel = g_ui.player.playing ? playLblPause : playLblPlay;
    if (FixedButton(h, "studio_play", playLabel, true, playW, prH))
        g_ui.player.playing = !g_ui.player.playing;
    ImGui::SameLine(0.f, gapS);

    const char* speedLabels[3] = { "0.25x", "0.5x", "1x" };
    const char* speedIds[3] = { "studio_spd0", "studio_spd1", "studio_spd2" };
    const float speedVals[3] = { 0.25f, 0.5f, 1.f };
    for (int i = 0; i < 3; ++i) {
        const bool on = std::fabs(g_ui.player.speed - speedVals[i]) < 0.01f;
        if (FixedButton(h, speedIds[i], speedLabels[i], on, spdW, prH))
            g_ui.player.speed = speedVals[i];
        if (i < 2) ImGui::SameLine(0.f, gapS);
    }

    const float maxDur = std::max(0.1f, g_ui.player.duration);
    g_ui.player.time = std::clamp(g_ui.player.time, 0.f, maxDur);
    if (!twoLinePlayer) {
        ImGui::SameLine(0.f, gapS);
        const float sliderW = std::max(40.f * gs,
            contentW - (playW + 3.f * spdW + 5.f * gapS + readoutW));
        ImGui::SetNextItemWidth(sliderW);
        ImGui::SliderFloat("##studio_time", &g_ui.player.time, 0.f, maxDur, "%.2f");
        ImGui::SameLine(0.f, gapS);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", durBuf);
    } else {
        ImGui::SetCursorScreenPos(ImVec2(canvasPos.x, rowY + prH + 4.f * gs));
        const float sliderW = std::max(40.f * gs, contentW - readoutW - gapS);
        ImGui::SetNextItemWidth(sliderW);
        ImGui::SliderFloat("##studio_time", &g_ui.player.time, 0.f, maxDur, "%.2f");
        ImGui::SameLine(0.f, gapS);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", durBuf);
    }

    // ---- description ----
    if (desc && desc[0]) {
        ImGui::SetCursorScreenPos(ImVec2(canvasPos.x, rowY + playAreaH + descGap));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", desc);
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.f, gap);

    // ---------------- right: inspector ----------------
    ImGui::BeginChild("##studio_right", ImVec2(rightW, 0), ImGuiChildFlags_None);
    {
        const bool hasBold = (r.fontBold_ != nullptr);
        if (hasBold) ImGui::PushFont(r.fontBold_);
        const ImVec2 titleSz = ImGui::CalcTextSize(title);
        if (hasBold) ImGui::PopFont();

        const char* resetLabel = ru ? "Сброс" : "Reset";
        const float resetW = std::max(48.f * gs,
                                      ImGui::CalcTextSize(resetLabel).x + 16.f * gs);
        const float headerAvail = std::max(1.f, ImGui::GetContentRegionAvail().x);
        const bool sameLine = titleSz.x + 8.f * gs + resetW <= headerAvail;

        if (hasBold) ImGui::PushFont(r.fontBold_);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        if (hasBold) ImGui::PopFont();

        if (sameLine) {
            SameLineRight(resetW, 6.f * gs);
        } else {
            const float availNow = ImGui::GetContentRegionAvail().x;
            if (availNow > resetW)
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availNow - resetW));
        }
        if (FixedButton(h, "studio_reset", resetLabel, false, resetW, 0.f)) {
            ResetFeature(static_cast<FeatureId>(g_ui.selected), cfg);
            g_ui.player.restart();
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        DrawInspector(static_cast<FeatureId>(g_ui.selected), h);
    }
    ImGui::EndChild();
}

} // namespace Studio
} // namespace Silenzio
