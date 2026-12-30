#include "Silenzio/Studio/StudioShared.h"

namespace Silenzio {
namespace Studio {

// ===========================================================================
// Inspectors — right-hand panel controls, writing directly into OverlayConfig.
// Labels, ranges and units mirror the normal panels (Gui.cpp / DrawWorldPanel,
// DrawHudPanel, DrawTabMisc).
// ===========================================================================

void InspectWorld(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Прицел", "Crosshair"));
    h.Toggle(TR(h, "Кастом прицел", "Custom crosshair"), &cfg.crosshairCustom, cfg.crosshairColor);
    ImGui::BeginDisabled(!cfg.crosshairCustom);
    ImGui::SetNextItemWidth(-1.f);
    h.SliderF(TR(h, "Размер", "Size"), &cfg.crosshairSize, 2.f, 20.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    h.SliderF(TR(h, "Зазор", "Gap"), &cfg.crosshairGap, 0.f, 12.f, "%.1f");
    ImGui::SetNextItemWidth(-1.f);
    h.SliderF(TR(h, "Толщина", "Thickness"), &cfg.crosshairThick, 0.5f, 4.f, "%.1f");
    ImGui::EndDisabled();

    SubHeader(TR(h, "Эффекты", "Effects"));
    h.Toggle(TR(h, "Дождь", "Rain"), &cfg.fxRain, cfg.fxRainColor);
    h.Toggle(TR(h, "Снег", "Snow"), &cfg.fxSnow, cfg.fxSnowColor);
    h.Toggle(TR(h, "Искры / пыль", "Sparks / dust"), &cfg.fxSparks, cfg.fxSparksColor);
    ImGui::SetNextItemWidth(-1.f);
    h.SliderF(TR(h, "Сила FX", "FX strength"), &cfg.fxIntensity, 0.1f, 1.f, "%.2f");

    SubHeader(TR(h, "Бой", "Combat"));
    h.Toggle(TR(h, "Хитмаркер", "Hitmarker"), &cfg.hitmarker);
}

void InspectHud(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "HUD", "HUD"));
    h.Toggle(TR(h, "Watermark", "Watermark"), &cfg.showWatermark);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##studio_hud_nick", TR(h, "Ник для watermark", "Watermark nick"),
                             cfg.watermarkNick, sizeof(cfg.watermarkNick));

    h.Toggle(TR(h, "Bind HUD", "Bind HUD"), &cfg.showBindsHud);

    h.Toggle(TR(h, "Таймер бомбы", "Bomb timer"), &cfg.showBombTimer);

    h.Toggle(TR(h, "Список наблюдателей", "Spectator list"), &cfg.spectatorList);
    h.Toggle(TR(h, "Liquid Glass", "Liquid Glass"), &cfg.hudLiquidGlass);

    ImGui::Spacing();
}

void InspectMovement(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Движение", "Movement"));
    h.Toggle(TR(h, "Банихоп", "Bunny hop"), &cfg.bhop, nullptr, &cfg.bindBhop);
    h.Toggle(TR(h, "Автострейф", "Auto-strafe"), &cfg.autoStrafe);
    h.Toggle(TR(h, "Автостоп", "Auto-stop"), &cfg.autoStop);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Кратко гасит WASD при прицеливании — меньше разброс",
                                   "Briefly releases WASD while aiming — less spread"));
}

void InspectKnife(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Ближний бой", "Close combat"));
    h.Toggle(TR(h, "Кнайфбот", "Knife bot"), &cfg.knifeBot);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Сам бьёт противника в досягаемости ножа: укол, если он убивает, иначе удар",
                                   "Melee attacks a nearby visible enemy: stab if it kills, otherwise slash"));
}

void InspectZeus(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Зевс", "Zeus"));
    h.Toggle(TR(h, "Зевсбот", "Zeus bot"), &cfg.zeusBot);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Стреляет из тазера в противника в зоне досягаемости и в поле зрения",
                                   "Fires the taser at a visible enemy in range and in the field of view"));
}

void InspectRadar(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Радар", "Radar"));
    h.Toggle(TR(h, "Радар", "Radar"), &cfg.radarHack, nullptr, &cfg.bindRadar);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Показывает противников на обычном игровом радаре.",
                                   "Shows enemies on the normal in-game radar."));
}

void InspectSkins(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Скины", "Skins"));
    h.Toggle(TR(h, "Включить скины", "Enable skins"), &cfg.skinsEnabled);

    const char* teamLabels[2] = { "CT", "T" };
    int teamIdx = (cfg.skinPreviewTeam == Skins::kTeamT) ? 1 : 0;
    if (ChipRow(h, "studio_skin_team", &teamIdx, teamLabels, 2, 24.f))
        cfg.skinPreviewTeam = (teamIdx == 1) ? Skins::kTeamT : Skins::kTeamCT;

    int applied = 0;
    for (int i = 0; i < Skins::kWeaponCount; ++i)
        if (cfg.skinSelections[i] != 0) ++applied;
    char info[96];
    std::snprintf(info, sizeof(info), "%s %d / %d", TR(h, "Выбрано скинов:", "Skins selected:"),
                  applied, Skins::kWeaponCount);

    if (StudioButton(h, TR(h, "Открыть вкладку «Скины»", "Open Skins tab"), false, 26.f))
        cfg.activeTab = 5; // Skins tab index

}

// ===========================================================================
// Per-feature reset — only the fields owned by that feature are restored to
// OverlayConfig defaults; layout and other features stay untouched.
// ===========================================================================

void ResetWorld(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.hitmarker = d.hitmarker;
    cfg.crosshairCustom = d.crosshairCustom;
    for (int i = 0; i < 4; ++i) {
        cfg.crosshairColor[i] = d.crosshairColor[i];
        cfg.fxRainColor[i] = d.fxRainColor[i];
        cfg.fxSnowColor[i] = d.fxSnowColor[i];
        cfg.fxSparksColor[i] = d.fxSparksColor[i];
        cfg.fxKillColor[i] = d.fxKillColor[i];
    }
    cfg.crosshairSize = d.crosshairSize;
    cfg.crosshairGap = d.crosshairGap;
    cfg.crosshairThick = d.crosshairThick;
    cfg.fxRain = d.fxRain;
    cfg.fxSnow = d.fxSnow;
    cfg.fxSparks = d.fxSparks;
    cfg.fxKillAnim = d.fxKillAnim;
    cfg.fxIntensity = d.fxIntensity;
}

void ResetHud(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.showWatermark = d.showWatermark;
    std::snprintf(cfg.watermarkNick, sizeof(cfg.watermarkNick), "%s", d.watermarkNick);
    cfg.showBindsHud = d.showBindsHud;
    cfg.showBombTimer = d.showBombTimer;
    cfg.spectatorList = d.spectatorList;
    cfg.hudLiquidGlass = d.hudLiquidGlass;
    // hudLayout is owned by Visual -> HUD (drag positions); not touched here.
}

void ResetMovement(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.bhop = d.bhop;
    cfg.autoStrafe = d.autoStrafe;
    cfg.autoStop = d.autoStop;
    cfg.bindBhop = d.bindBhop;
}

void ResetKnife(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.knifeBot = d.knifeBot;
}

void ResetZeus(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.zeusBot = d.zeusBot;
}

void ResetRadar(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.radarHack = d.radarHack;
    cfg.bindRadar = d.bindRadar;
}

void ResetSkins(OverlayConfig& cfg) {
    const OverlayConfig d;
    cfg.skinsEnabled = d.skinsEnabled;
    cfg.skinPreviewTeam = d.skinPreviewTeam;
    cfg.skinAgentCT = d.skinAgentCT;
    cfg.skinAgentT = d.skinAgentT;
    for (int i = 0; i < Skins::kWeaponCount; ++i)
        cfg.skinSelections[i] = d.skinSelections[i];
    // skinsWeaponSelected is UI-only (which weapon is being edited); left as is.
}

} // namespace Studio
} // namespace Silenzio
