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
    HintText(TR(h, "Цвет прицела — клик по образцу рядом с переключателем.",
                "Crosshair colour — click the swatch next to the toggle."));

    SubHeader(TR(h, "Эффекты", "Effects"));
    h.Toggle(TR(h, "Дождь", "Rain"), &cfg.fxRain, cfg.fxRainColor);
    h.Toggle(TR(h, "Снег", "Snow"), &cfg.fxSnow, cfg.fxSnowColor);
    h.Toggle(TR(h, "Искры / пыль", "Sparks / dust"), &cfg.fxSparks, cfg.fxSparksColor);
    h.Toggle(TR(h, "Анимация убийства", "Kill animation"), &cfg.fxKillAnim, cfg.fxKillColor);
    ImGui::SetNextItemWidth(-1.f);
    h.SliderF(TR(h, "Сила FX", "FX strength"), &cfg.fxIntensity, 0.1f, 1.f, "%.2f");
    HintText(TR(h, "Цвет по умолчанию = натуральный вид.",
                "Default colour = natural look."));

    SubHeader(TR(h, "Бой", "Combat"));
    h.Toggle(TR(h, "Хитмаркер", "Hitmarker"), &cfg.hitmarker);
    HintText(TR(h, "Рисуется поверх игры; живёт в «Мире», не в Худе.",
                "Drawn over the game; lives in World, not HUD."));
}

void InspectHud(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "HUD", "HUD"));
    h.Toggle(TR(h, "Watermark", "Watermark"), &cfg.showWatermark);
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##studio_hud_nick", TR(h, "Ник для watermark", "Watermark nick"),
                             cfg.watermarkNick, sizeof(cfg.watermarkNick));

    h.Toggle(TR(h, "Bind HUD", "Bind HUD"), &cfg.showBindsHud);
    HintText(TR(h, "Показываются только активные бинды: зажатие — пока клавиша зажата, нажатие — пока включено.",
                "Shows active binds only: hold — while the key is held, toggle — while switched on."));

    h.Toggle(TR(h, "Таймер бомбы", "Bomb timer"), &cfg.showBombTimer);
    HintText(TR(h, "В превью — демо-отсчёт 35 секунд; в игре время берётся из C4.",
                "The preview shows a demo 35 s countdown; in game the time comes from C4."));

    h.Toggle(TR(h, "Список наблюдателей", "Spectator list"), &cfg.spectatorList);
    h.Toggle(TR(h, "Liquid Glass", "Liquid Glass"), &cfg.hudLiquidGlass);
    HintText(TR(h, "Стеклянный стиль HUD-плашек (по умолчанию выкл.)",
                "Glass style for HUD cards (off by default)"));

    ImGui::Spacing();
    HintText(TR(h, "Раскладка плашек (перетаскивание) настраивается во вкладке Visual → HUD.",
                "Card layout (drag positions) is configured in Visual → HUD."));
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
    HintText(TR(h, "Банихоп работает по бинду (Unbound = всегда при включении). Автострейф и автостоп — без клавиши.",
                "Bunny hop follows its bind (Unbound = always while enabled). Auto-strafe and auto-stop need no key."));
    HintText(TR(h, "На превью: трасса y = 0, дуги прыжков, зигзаг стрейфа и остановка с кольцом.",
                "Preview: ground track, hop arcs, strafe zig-zag and the stop ring."));
}

void InspectKnife(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Ближний бой", "Close combat"));
    h.Toggle(TR(h, "Кнайфбот", "Knife bot"), &cfg.knifeBot);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Сам бьёт противника в досягаемости ножа: укол, если он убивает, иначе удар",
                                   "Melee attacks a nearby visible enemy: stab if it kills, otherwise slash"));
    HintText(TR(h, "Логика: если здоровье цели не выше порога летального укола (HP <= 65) — укол (STAB / УДАР), иначе порез (SLASH / ПОРЕЗ).",
                "Logic: if target health is at or below the lethal stab threshold (HP <= 65) it stabs (STAB / УДАР), otherwise it slashes (SLASH / ПОРЕЗ)."));
    HintText(TR(h, "Превью показывает падение HP, зону укола и анимацию удара по таймеру.",
                "The preview shows HP dropping, the stab zone and the attack animation timed by the loop."));
}

void InspectZeus(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Зевс", "Zeus"));
    h.Toggle(TR(h, "Зевсбот", "Zeus bot"), &cfg.zeusBot);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Стреляет из тазера в противника в зоне досягаемости и в поле зрения",
                                   "Fires the taser at a visible enemy in range and in the field of view"));
    HintText(TR(h, "Стреляет только по видимой цели в радиусе действия (~1.6 м) и в поле зрения (FOV).",
                "Fires only at a visible target within range (~1.6 m) and inside the field of view."));
    HintText(TR(h, "На превью: кольцо радиуса 1.6 м на земле, молния от руки к голове цели и прицел.",
                "Preview: 1.6 m ground range ring, lightning from the hand to the target head and a crosshair."));
}

void InspectRadar(Host& h) {
    OverlayConfig& cfg = *h.cfg;

    SubHeader(TR(h, "Радар", "Radar"));
    h.Toggle(TR(h, "Радар", "Radar"), &cfg.radarHack, nullptr, &cfg.bindRadar);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", TR(h, "Показывает противников на обычном игровом радаре.",
                                   "Shows enemies on the normal in-game radar."));
    HintText(TR(h, "Показывает противников на обычном игровом радаре (отметки красным).",
                "Shows enemies on the normal in-game radar (red blips)."));
    HintText(TR(h, "Отдельных настроек радиуса/зума нет — только переключатель и бинд.",
                "There is no separate radius/zoom setting — only the toggle and its bind."));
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
    HintText(info);

    if (StudioButton(h, TR(h, "Открыть вкладку «Скины»", "Open Skins tab"), false, 26.f))
        cfg.activeTab = 5; // Skins tab index

    HintText(TR(h, "Применяет выбранные скины оружия и агентов. Подробное 3D-превью и выбор скинов — во вкладке «Скины».",
                "Applies the selected weapon and agent skins. Detailed 3D preview and skin selection live in the Skins tab."));
}

// ===========================================================================
// Per-feature reset — only the fields owned by that feature are restored to
// OverlayConfig{} defaults; layout and other features stay untouched.
// ===========================================================================

void ResetWorld(OverlayConfig& cfg) {
    const OverlayConfig d{};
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
    const OverlayConfig d{};
    cfg.showWatermark = d.showWatermark;
    std::snprintf(cfg.watermarkNick, sizeof(cfg.watermarkNick), "%s", d.watermarkNick);
    cfg.showBindsHud = d.showBindsHud;
    cfg.showBombTimer = d.showBombTimer;
    cfg.spectatorList = d.spectatorList;
    cfg.hudLiquidGlass = d.hudLiquidGlass;
    // hudLayout is owned by Visual -> HUD (drag positions); not touched here.
}

void ResetMovement(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.bhop = d.bhop;
    cfg.autoStrafe = d.autoStrafe;
    cfg.autoStop = d.autoStop;
    cfg.bindBhop = d.bindBhop;
}

void ResetKnife(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.knifeBot = d.knifeBot;
}

void ResetZeus(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.zeusBot = d.zeusBot;
}

void ResetRadar(OverlayConfig& cfg) {
    const OverlayConfig d{};
    cfg.radarHack = d.radarHack;
    cfg.bindRadar = d.bindRadar;
}

void ResetSkins(OverlayConfig& cfg) {
    const OverlayConfig d{};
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
