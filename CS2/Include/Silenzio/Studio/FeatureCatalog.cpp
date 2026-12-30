#include "Silenzio/Studio/FeatureCatalog.h"

#include "Silenzio/Gui/Gui.h"

namespace Silenzio {
namespace Studio {

namespace {

const FeatureInfo kFeatures[] = {
    { FeatureAim, GroupCombat, "Аимбот", "Aimbot",
      "Прицел плавно доводится до выбранной кости цели с учётом FOV и сглаживания.",
      "Crosshair eases onto the selected bone within the FOV and smoothing settings.",
      &OverlayConfig::aimbotEnabled, ActorObj, 0.65f, 0.12f, 4.6f, 0.95f, 2.4f },

    { FeatureTrigger, GroupCombat, "Триггербот", "Triggerbot",
      "Прицел на цели: задержка до выстрела, вспышка и пауза после.",
      "Crosshair on target: delay before the shot, fire pulse and pause after.",
      &OverlayConfig::triggerMaster, ActorObj, 0.65f, 0.12f, 4.6f, 0.95f, 2.4f },

    { FeatureRcs, GroupRecoil, "Контроль отдачи", "Recoil control",
      "Разброс уводит прицел вверх, контр-движение компенсирует его по силе и ошибке.",
      "Recoil kicks the crosshair up while counter-movement compensates by strength and error.",
      &OverlayConfig::rcsMaster, ActorObj, 0.90f, 0.10f, 5.0f, 0.95f, 3.0f },

    { FeatureEsp, GroupVisual, "ESP противников", "Enemy ESP",
      "Бокс, скелет, здоровье и подписи на модели противника.",
      "Box, skeleton, health and labels over the enemy model.",
      &OverlayConfig::espEnabled, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },

    { FeatureChams, GroupVisual, "Material Chams", "Material Chams",
      "Нативные материалы CS2: видимый слой и слой за стенами настраиваются отдельно для каждой цели.",
      "Native CS2 materials: visible and behind-walls layers per target.",
      &OverlayConfig::matChamsEnabled, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },

    { FeatureSoundEsp, GroupVisual, "Sound ESP", "Sound ESP",
      "Модель шагает на месте, от ступней расходятся кольца шагов.",
      "The model steps in place while footstep rings spread from its feet.",
      &OverlayConfig::soundEsp, ActorObj, 0.55f, 0.18f, 5.0f, 0.85f, 2.4f },

    { FeatureGrenade, GroupVisual, "Траектория гранат", "Grenade trajectory",
      "Модель бросает гранату: дуга полёта, отскоки и зона поражения в точке падения.",
      "The model throws a grenade: flight arc, bounces and impact zone at the landing point.",
      &OverlayConfig::grenadeTrajectory, ActorObj, 1.00f, 0.25f, 7.5f, 1.10f, 4.0f },

    { FeatureWorld, GroupVisual, "Прицел и мир", "Crosshair & world",
      "Кастомный прицел, хитмаркер и погодные эффекты.",
      "Custom crosshair, hitmarker and weather effects.",
      nullptr, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },

    { FeatureHud, GroupVisual, "HUD", "HUD",
      "Watermark, список биндов, таймер бомбы и наблюдатели на мок-кадре.",
      "Watermark, bind list, bomb timer and spectators over a mock frame.",
      nullptr, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },

    { FeatureMovement, GroupMisc, "Движение", "Movement",
      "Bunny hop, авто-стрейф и авто-стоп на схематичной трассе.",
      "Bunny hop, auto-strafe and auto-stop on a schematic track.",
      nullptr, ActorObj, 0.90f, 0.25f, 7.0f, 0.90f, 3.0f },

    { FeatureKnife, GroupMisc, "Нож", "Knife bot",
      "Удар ножом, когда хватает урона, иначе — порез.",
      "Stab when it kills, otherwise slash.",
      &OverlayConfig::knifeBot, ActorObj, 0.75f, 0.12f, 4.4f, 0.95f, 2.4f },

    { FeatureZeus, GroupMisc, "Зевс", "Zeus bot",
      "Выстрел тейзером по видимой цели в радиусе действия.",
      "Taser shot at a visible target within range.",
      &OverlayConfig::zeusBot, ActorObj, 0.75f, 0.12f, 4.4f, 0.95f, 2.4f },

    { FeatureRadar, GroupMisc, "Радар", "Radar",
      "Радар с отметками противников.",
      "Radar with enemy markers.",
      &OverlayConfig::radarHack, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },

    { FeatureSkins, GroupSkins, "Скины", "Skins",
      "Применение выбранных скинов; подробное 3D-превью — во вкладке «Скины».",
      "Applying the selected skins; the detailed 3D preview lives in the Skins tab.",
      &OverlayConfig::skinsEnabled, ActorObj, 0.55f, 0.12f, 5.2f, 0.90f, 3.0f },
};

constexpr int kCount = static_cast<int>(sizeof(kFeatures) / sizeof(kFeatures[0]));
static_assert(kCount == FeatureIdCount, "FeatureCatalog: kFeatures must match FeatureIdCount");

} // namespace

const FeatureInfo* Features() { return kFeatures; }
int FeatureCount() { return kCount; }

const FeatureInfo& Feature(FeatureId id) {
    const int i = static_cast<int>(id);
    if (i < 0 || i >= kCount) return kFeatures[0];
    return kFeatures[i];
}

const FeatureInfo* FeatureAt(int index) {
    if (index < 0 || index >= kCount) return nullptr;
    return &kFeatures[index];
}

const char* GroupNameRU(FeatureGroup g) {
    switch (g) {
    case GroupCombat:   return "Бой";
    case GroupRecoil:   return "Отдача";
    case GroupVisual:   return "Визуал";
    case GroupMisc:     return "Разное";
    case GroupSkins:    return "Скины";
    default:            return "";
    }
}

const char* GroupNameEN(FeatureGroup g) {
    switch (g) {
    case GroupCombat:   return "Combat";
    case GroupRecoil:   return "Recoil";
    case GroupVisual:   return "Visual";
    case GroupMisc:     return "Misc";
    case GroupSkins:    return "Skins";
    default:            return "";
    }
}

} // namespace Studio
} // namespace Silenzio
