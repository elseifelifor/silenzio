// Silenzio - Studio/StudioInspectorsVisual.cpp
// Right-hand inspector controls of the visual feature pages (ESP, Chams,
// Sound ESP, Grenade trajectory) plus per-feature reset.
//
// Every widget writes directly into OverlayConfig (live + autosaved), using
// the same names/units/ranges as the normal menu panels. The grenade demo
// knobs live in the session-only StudioUiState.

#include "Silenzio/Studio/StudioShared.h"

#include "Silenzio/Misc/GrenadeTrajectory.h"

namespace Silenzio {
namespace Studio {
namespace {

void Copy4(float dst[4], const float src[4]) {
    for (int i = 0; i < 4; ++i) dst[i] = src[i];
}

// Text label + compact colour swatch on the same row.
bool ColorRow(const Host& h, const char* id, const char* label, float col[4]) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    const bool changed = h.ColorEdit(id, col);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "ЛКМ: палитра, ПКМ: сброс", "LMB opens the palette, RMB resets"));
    return changed;
}

// Pill row that keeps ChipRow's look but wraps long labels onto extra rows
// (five style names do not fit one row of a narrow inspector).
bool WrapChipRow(const Host& h, const char* id, int* value, const char* const* labels,
                 int count, float height = 26.f) {
    if (!value || !labels || count <= 0) return false;
    const float gs = std::max(0.75f, h.gs);
    const float gap = 4.f * gs;
    const float avail = std::max(40.f, ImGui::GetContentRegionAvail().x);
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    bool changed = false;
    float x = 0.f;
    bool rowOpen = false;
    ImGui::PushID(id ? id : "chips");
    for (int i = 0; i < count; ++i) {
        const float w = std::max(20.f, ImGui::CalcTextSize(labels[i]).x + pad.x * 2.f + 2.f);
        if (rowOpen && x + gap + w > avail) rowOpen = false;
        if (rowOpen) ImGui::SameLine(0.f, gap);
        const bool on = (*value == i);
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(h.AccentR(), h.AccentG(), h.AccentB(), 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.024f, 0.086f, 0.078f, 1.f));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.14f, 0.16f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.78f, 0.82f, 1.f));
        }
        if (ImGui::Button(labels[i], ImVec2(w, height * gs))) {
            if (*value != i) { *value = i; changed = true; }
        }
        ImGui::PopStyleColor(2);
        x = rowOpen ? (x + gap + w) : w;
        rowOpen = true;
    }
    ImGui::PopID();
    return changed;
}

// Grenade demo first-open default (same helper as StudioScenesVisual.cpp):
// StudioUi resets the demo fields when the page is entered; the first frame
// after that starts with pitch = -8 deg (slightly up, like a typical lob).
void InitGrenadeDemoDefaults(StudioUiState& ui) {
    static bool s_done = false;
    const FeatureInfo& fi = Feature(FeatureGrenade);
    const bool fresh = ui.player.time <= 0.0001f &&
                       ui.player.duration == fi.loopSeconds &&
                       ui.camYaw == fi.camYaw && ui.camPitch == fi.camPitch &&
                       ui.camDist == fi.camDist && ui.camTargetY == fi.camTargetY;
    if (!fresh) {
        s_done = false;
        return;
    }
    if (s_done) return;
    s_done = true;
    if (ui.demoType == 0 && ui.demoA == 0.f && ui.demoB == 0.f && ui.demoStrength == 1.f)
        ui.demoB = -8.f;
}

} // namespace

// ===========================================================================
// ESP
// ===========================================================================

void InspectEsp(Host& h) {
    OverlayConfig& cfg = *h.cfg;
    ImGui::PushID("studio_esp");

    SubHeader("ESP");
    h.Toggle(TR(h, "Включить ESP", "Enable ESP"), &cfg.espEnabled, nullptr, &cfg.bindEsp);
    h.Toggle(TR(h, "Только видимые", "Only visible"), &cfg.espOnlyVisible, nullptr, &cfg.bindEspOnlyVisible);
    if (cfg.trustedMode)
        HintText(TR(h, "В Trusted Mode «Только видимые» включается принудительно.",
                    "In Trusted Mode only-visible is forced on."));

    SubHeader(TR(h, "Игрок", "Player"));
    h.Toggle(TR(h, "Рамка", "Box"), &cfg.espBox, cfg.espBoxColor);
    h.Toggle(TR(h, "Скелет", "Skeleton"), &cfg.espSkeleton, cfg.espSkelColor);
    h.Toggle(TR(h, "Голова", "Head"), &cfg.espHead);

    SubHeader(TR(h, "Инфо", "Info"));
    h.Toggle(TR(h, "Здоровье", "Health"), &cfg.espHealth);
    {
        const char* styles[2] = { TR(h, "Полоса", "Bar"), TR(h, "Число в плашке", "Text plaque") };
        int style = SanitizeHealthStyle(cfg.espHealthStyle);
        if (ChipRow(h, "esp_health_style", &style, styles, 2)) cfg.espHealthStyle = style;
    }
    h.Toggle(TR(h, "Оружие", "Weapon"), &cfg.espWeapon, cfg.espWeaponColor);
    h.Toggle(TR(h, "Ник", "Name"), &cfg.espName, cfg.espNameColor);
    h.Toggle(TR(h, "Дистанция", "Distance"), &cfg.espDistance);
    h.Toggle(TR(h, "Линия до цели", "Snapline"), &cfg.espSnapline, cfg.espBoxColor);

    SubHeader(TR(h, "Цвета", "Colors"));
    ColorRow(h, "##esp_box_col", TR(h, "Рамка", "Box"), cfg.espBoxColor);
    ColorRow(h, "##esp_skel_col", TR(h, "Скелет", "Skeleton"), cfg.espSkelColor);
    ColorRow(h, "##esp_name_col", TR(h, "Ник", "Name"), cfg.espNameColor);
    ColorRow(h, "##esp_weapon_col", TR(h, "Оружие", "Weapon"), cfg.espWeaponColor);

    HintText(TR(h, "Сдвиг элементов настраивается перетаскиванием в превью на вкладке Visual (ESP).",
                "Element offsets are dragged in the Visual (ESP) preview."));

    ImGui::PopID();
}

// ===========================================================================
// Chams
// ===========================================================================

void InspectChams(Host& h) {
    OverlayConfig& cfg = *h.cfg;
    ImGui::PushID("studio_chams");

    SubHeader("Chams");
    h.Toggle(TR(h, "Включить Chams", "Enable Chams"), &cfg.chamsEnabled, nullptr, &cfg.bindChams);

    const char* styles[5] = {
        TR(h, "Плоский", "Flat"),
        TR(h, "Затенённый", "Shaded"),
        TR(h, "Каркас", "Wire"),
        TR(h, "Свечение", "Glow"),
        TR(h, "Металл", "Metallic"),
    };

    SubHeader(TR(h, "Видимые", "Visible"));
    {
        int style = std::clamp(cfg.chamsVisStyle, 0, 4);
        if (WrapChipRow(h, "chams_vis_style", &style, styles, 5)) cfg.chamsVisStyle = style;
    }
    ColorRow(h, "##chams_vis_col", TR(h, "Цвет заливки", "Fill color"), cfg.chamsVisColor);

    SubHeader(TR(h, "За стенами", "Through walls"));
    {
        int style = std::clamp(cfg.chamsOccStyle, 0, 4);
        if (WrapChipRow(h, "chams_occ_style", &style, styles, 5)) cfg.chamsOccStyle = style;
    }
    ColorRow(h, "##chams_occ_col", TR(h, "Цвет заливки", "Fill color"), cfg.chamsOccColor);

    HintText(TR(h, "Плоский / Затенённый / Свечение / Металл: заливка модели, Каркас: контур (сетка). Цвет «за стенами» показан эхом-силуэтом позади модели.",
                "Flat / Shaded / Glow / Metallic: solid mesh fill, Wire: outline (wire cage). The through-walls colour is shown as a ghost silhouette behind the model."));

    ImGui::PopID();
}

// ===========================================================================
// Sound ESP
// ===========================================================================

void InspectSound(Host& h) {
    OverlayConfig& cfg = *h.cfg;
    ImGui::PushID("studio_sound");

    SubHeader("Sound ESP");
    h.Toggle(TR(h, "Sound ESP", "Sound ESP"), &cfg.soundEsp, cfg.soundEspColor, &cfg.bindSoundEsp);

    SubHeader(TR(h, "Стиль", "Style"));
    {
        const char* styles[3] = { TR(h, "Контур", "Contour"), TR(h, "Заливка", "Fill"), TR(h, "Волны", "Ripple") };
        int style = std::clamp(cfg.soundEspStyle, 0, 2);
        if (ChipRow(h, "snd_style", &style, styles, 3)) cfg.soundEspStyle = style;
    }
    h.Toggle(TR(h, "Заливка", "Fill"), &cfg.soundEspFill, cfg.soundEspColor);

    SubHeader(TR(h, "Кольцо", "Ring"));
    h.SliderF(TR(h, "Толщина", "Thickness"), &cfg.soundEspThickness, 0.8f, 6.f, "%.1f px");
    h.SliderF(TR(h, "Радиус кольца", "Ring radius"), &cfg.soundEspRadius, 6.f, 90.f, "%.0f");
    h.SliderF(TR(h, "Время жизни", "Lifetime"), &cfg.soundEspDuration, 0.25f, 2.5f, "%.2f s");
    h.SliderF(TR(h, "Fade-in, с", "Fade-in, s"), &cfg.soundEspFadeIn, 0.01f, 0.8f, "%.2f s");
    h.SliderF(TR(h, "Старт. масштаб", "Start scale"), &cfg.soundEspStartScale, 0.05f, 1.5f, "%.2f");
    h.SliderF(TR(h, "Кон. масштаб", "End scale"), &cfg.soundEspEndScale, 0.2f, 3.f, "%.2f");

    if (cfg.soundEspStyle == 2) {
        SubHeader(TR(h, "Волны (Ripple)", "Ripple"));
        h.SliderI(TR(h, "Колец", "Rings"), &cfg.soundEspRingCount, 1, 3);
        h.SliderF(TR(h, "Stagger, с", "Stagger, s"), &cfg.soundEspStagger, 0.01f, 0.5f, "%.2f s");
    }

    SubHeader(TR(h, "Шаг", "Step"));
    h.Toggle(TR(h, "Чамсы на шаг", "Chams on step"), &cfg.soundEspChamsBurst);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Пока враг топает, чамсы вспыхивают (даже only-visible)",
                                   "While the enemy steps, chams flash (even only-visible)"));
    h.SliderF(TR(h, "Мин. скорость", "Min speed"), &cfg.soundEspMinSpeed, 10.f, 200.f, "%.0f");
    h.SliderF(TR(h, "Дистанция", "Distance"), &cfg.soundEspMaxDist, 200.f, 2500.f, "%.0f");

    SubHeader(TR(h, "Цвет", "Color"));
    ColorRow(h, "##snd_color", TR(h, "Цвет колец", "Ring color"), cfg.soundEspColor);

    HintText(TR(h, "«Заливка» добавляет полупрозрачный круг к контуру или задаёт стиль заливки; «Волны»: несколько колец с задержкой Stagger.",
                "Fill adds a translucent disc to the contour or selects the fill style; Ripple emits several rings staggered by Stagger."));

    ImGui::PopID();
}

// ===========================================================================
// Grenade trajectory
// ===========================================================================

void InspectGrenade(Host& h) {
    OverlayConfig& cfg = *h.cfg;
    StudioUiState& ui = UiState();
    InitGrenadeDemoDefaults(ui);
    ImGui::PushID("studio_grenade");

    SubHeader(TR(h, "Траектория гранат", "Grenade trajectory"));
    h.Toggle(TR(h, "Включить", "Enable"), &cfg.grenadeTrajectory, nullptr, &cfg.bindGrenadeTraj);
    HintText(TR(h, "Дуга полёта гранаты в руке, отскоки, точка остановки и зона поражения. Цвет: акцентный; бинд Unbound = работает без клавиши.",
                "Arc of the held grenade, bounces, rest point and impact zone. Accent colour; unbound bind = works without a key."));

    SubHeader(TR(h, "Демо", "Demo"));
    {
        const char* rowA[3] = { TR(h, "Молотов", "Molotov"), TR(h, "Коктейль", "Incendiary"), TR(h, "Флешка", "Flash") };
        const char* rowB[3] = { TR(h, "ХЕ", "HE"), TR(h, "Дым", "Smoke"), TR(h, "Дека", "Decoy") };
        const int type = std::clamp(ui.demoType, 0, 5);
        // Row A edits indices 0..2; row B edits 3..5 through an offset copy so
        // ChipRow highlights the right pill in each row.
        int typeA = type;
        if (ChipRow(h, "nade_type_a", &typeA, rowA, 3) && typeA >= 0 && typeA < 3) ui.demoType = typeA;
        int typeB = type - 3;
        if (ChipRow(h, "nade_type_b", &typeB, rowB, 3) && typeB >= 0 && typeB < 3) ui.demoType = typeB + 3;
    }
    h.SliderF(TR(h, "Угол броска (yaw), °", "Throw yaw, °"), &ui.demoA, -60.f, 60.f, "%.0f°");
    h.SliderF(TR(h, "Наклон (pitch), °", "Pitch, °"), &ui.demoB, -35.f, 15.f, "%.0f°");
    h.SliderF(TR(h, "Сила броска", "Throw strength"), &ui.demoStrength, 0.f, 1.f, "%.2f");
    HintText(TR(h, "Отрицательный pitch: вверх (как в CS). Сила: 0 - недоброс, 0.5 - средний, 1 - полный бросок.",
                "Negative pitch looks up (as in CS). Strength: 0 underhand, 0.5 medium, 1 full throw."));
    {
        static const int kTypes[6] = { 46, 48, 43, 44, 45, 47 };
        const int def = kTypes[std::clamp(ui.demoType, 0, 5)];
        const float zone = GrenadeTrajectory::ImpactRadiusForDefIndex(def);
        char buf[160];
        if (zone > 0.f) {
            std::snprintf(buf, sizeof(buf),
                          TR(h, "Зона поражения: %.0f ед. по земле.", "Impact zone: %.0f units on the ground."),
                          zone);
        } else {
            std::snprintf(buf, sizeof(buf), "%s", TR(h, "Зона поражения: не отображается.", "Impact zone: not shown."));
        }
        HintText(buf);
    }
    HintText(TR(h, "Эти параметры меняют только демо-сцену предпросмотра и не сохраняются в конфиг.",
                "These parameters only affect the preview scene and are not saved to the config."));

    ImGui::PopID();
}

// ===========================================================================
// Per-feature reset (only that feature's OverlayConfig fields)
// ===========================================================================

void ResetEsp(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.espEnabled = d.espEnabled;
    cfg.espOnlyVisible = d.espOnlyVisible;
    cfg.espBox = d.espBox;
    cfg.espSkeleton = d.espSkeleton;
    cfg.espHead = d.espHead;
    cfg.espHealth = d.espHealth;
    cfg.espName = d.espName;
    cfg.espWeapon = d.espWeapon;
    cfg.espDistance = d.espDistance;
    cfg.espSnapline = d.espSnapline;
    Copy4(cfg.espBoxColor, d.espBoxColor);
    Copy4(cfg.espSkelColor, d.espSkelColor);
    Copy4(cfg.espNameColor, d.espNameColor);
    Copy4(cfg.espWeaponColor, d.espWeaponColor);
    cfg.espLayout = d.espLayout;
    cfg.espHealthStyle = d.espHealthStyle;
    cfg.espHealthPlacement = d.espHealthPlacement;
    cfg.bindEsp = d.bindEsp;
    cfg.bindEspOnlyVisible = d.bindEspOnlyVisible;
}

void ResetChams(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.chamsEnabled = d.chamsEnabled;
    Copy4(cfg.chamsVisColor, d.chamsVisColor);
    Copy4(cfg.chamsOccColor, d.chamsOccColor);
    cfg.chamsVisStyle = d.chamsVisStyle;
    cfg.chamsOccStyle = d.chamsOccStyle;
    cfg.bindChams = d.bindChams;
}

void ResetSound(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.soundEsp = d.soundEsp;
    cfg.soundEspChamsBurst = d.soundEspChamsBurst;
    Copy4(cfg.soundEspColor, d.soundEspColor);
    cfg.soundEspMaxDist = d.soundEspMaxDist;
    cfg.soundEspMinSpeed = d.soundEspMinSpeed;
    cfg.soundEspRadius = d.soundEspRadius;
    cfg.soundEspDuration = d.soundEspDuration;
    cfg.soundEspThickness = d.soundEspThickness;
    cfg.soundEspRingCount = d.soundEspRingCount;
    cfg.soundEspFill = d.soundEspFill;
    cfg.soundEspStyle = d.soundEspStyle;
    cfg.soundEspFadeIn = d.soundEspFadeIn;
    cfg.soundEspStartScale = d.soundEspStartScale;
    cfg.soundEspEndScale = d.soundEspEndScale;
    cfg.soundEspStagger = d.soundEspStagger;
    cfg.bindSoundEsp = d.bindSoundEsp;
}

void ResetGrenade(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.grenadeTrajectory = d.grenadeTrajectory;
    cfg.bindGrenadeTraj = d.bindGrenadeTraj;
    // Demo knobs are session-only; bring the preview back to its defaults.
    StudioUiState& ui = UiState();
    ui.demoType = 0;
    ui.demoA = 0.f;
    ui.demoB = -8.f;
    ui.demoStrength = 1.f;
}

} // namespace Studio
} // namespace Silenzio
