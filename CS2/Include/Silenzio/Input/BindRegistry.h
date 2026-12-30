#pragma once
// Silenzio - Input/BindRegistry.h : single list of every key bind used by the
// Bind HUD and the HUD bind settings. Each entry knows how to read its bind and
// whether its feature is enabled/active.
//
// Include Gui.h first (this header relies on the complete OverlayConfig type).

#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Input/KeyBind.h"
#include "Silenzio/Input/KeyName.h"
#include <algorithm>
#include <string>
#include <vector>

namespace Silenzio {
namespace Binds {

struct Descriptor {
    const char* id;
    const char* nameRU;
    const char* nameEN;
    BindSlot    slot;
    KeyBind OverlayConfig::* bind; // nullptr for featBinds[] entries
    bool        isMenu;            // listed in settings, excluded from the HUD card
    bool      (*enabled)(const OverlayConfig&);
    int         featBind = -1;     // index into OverlayConfig::featBinds
};

inline bool MenuEnabled(const OverlayConfig&) { return true; }
inline bool AimbotEnabled(const OverlayConfig& c) {
    return c.aimbotEnabled && c.aimActivation == AimActivation::OnKey;
}
inline bool TriggerEnabled(const OverlayConfig& c) { return c.triggerMaster; }
inline bool EspEnabled(const OverlayConfig& c) { return c.espEnabled; }
inline bool EspOnlyVisibleEnabled(const OverlayConfig& c) { return c.espEnabled && c.espOnlyVisible; }
inline bool ChamsEnabled(const OverlayConfig& c) { return c.matChamsEnabled; }
inline bool SoundEspEnabled(const OverlayConfig& c) { return c.soundEsp; }
inline bool BhopEnabled(const OverlayConfig& c) { return c.bhop; }
inline bool RadarEnabled(const OverlayConfig& c) { return c.radarHack; }
inline bool NoFlashEnabled(const OverlayConfig& c) { return c.noFlash; }
inline bool GrenadeEnabled(const OverlayConfig& c) { return c.grenadeTrajectory; }

inline bool FeatureEnabled(const OverlayConfig& c, int feat) {
    if (feat >= static_cast<int>(FeatBind::ChamsEnemyVisible) &&
        feat < static_cast<int>(FeatBind::Count)) {
        const int k = feat - static_cast<int>(FeatBind::ChamsEnemyVisible);
        const int g = std::clamp(k / 2, 0, 5);
        return (k % 2 == 0) ? c.matChams[g].visibleEnabled : c.matChams[g].hiddenEnabled;
    }
    switch (static_cast<FeatBind>(feat)) {
#define SILENZIO_FEAT_ENABLED(name, field, ru, en) \
    case FeatBind::name: return c.field;
        SILENZIO_FEATURE_BIND_LIST(SILENZIO_FEAT_ENABLED)
#undef SILENZIO_FEAT_ENABLED
    default: return false;
    }
}

inline constexpr Descriptor kRegistry[] = {
    { "menu",        "Меню",            "Menu",         BindSlot::Menu,        &OverlayConfig::bindMenu,        true,  &MenuEnabled },
    { "aimbot",      "Аимбот",          "Aimbot",       BindSlot::Aimbot,      &OverlayConfig::aimBind,         false, &AimbotEnabled },
    { "triggerbot",  "Триггербот",      "Triggerbot",   BindSlot::Triggerbot,  &OverlayConfig::triggerBind,     false, &TriggerEnabled },
    { "esp",         "ESP",             "ESP",          BindSlot::Esp,         &OverlayConfig::bindEsp,         false, &EspEnabled },
    { "esp_only_visible", "Только видимые (ESP)", "Only visible (ESP)", BindSlot::EspOnlyVisible,
      &OverlayConfig::bindEspOnlyVisible, false, &EspOnlyVisibleEnabled },
    { "chams",       "Material Chams",  "Material Chams", BindSlot::Chams,     &OverlayConfig::bindChams,       false, &ChamsEnabled },
    { "sound_esp",   "Sound ESP",       "Sound ESP",    BindSlot::SoundEsp,    &OverlayConfig::bindSoundEsp,    false, &SoundEspEnabled },
    { "bhop",        "Банихоп",         "Bunny hop",    BindSlot::Bhop,        &OverlayConfig::bindBhop,        false, &BhopEnabled },
    { "radar",       "Радар",           "Radar",        BindSlot::Radar,       &OverlayConfig::bindRadar,       false, &RadarEnabled },
    { "no_flash",    "Без ослепления",  "No flash",     BindSlot::NoFlash,     &OverlayConfig::bindNoFlash,     false, &NoFlashEnabled },
    { "grenade",     "Траектории гранат", "Grenade trajectory", BindSlot::GrenadeTraj, &OverlayConfig::bindGrenadeTraj, false, &GrenadeEnabled },
#define SILENZIO_FEAT_DESC(name, field, ru, en) \
    { #name, ru, en, FeatureBindSlot(FeatBind::name), nullptr, false, nullptr, \
      static_cast<int>(FeatBind::name) },
    SILENZIO_FEATURE_BIND_LIST(SILENZIO_FEAT_DESC)
#undef SILENZIO_FEAT_DESC
#define SILENZIO_CHAMS_DESC(name, ru, en) \
    { #name, ru, en, FeatureBindSlot(FeatBind::name), nullptr, false, nullptr, \
      static_cast<int>(FeatBind::name) },
    SILENZIO_CHAMS_DESC(ChamsEnemyVisible, "Чамсы: враги видимые", "Chams: enemies visible")
    SILENZIO_CHAMS_DESC(ChamsEnemyHidden,  "Чамсы: враги за стенами", "Chams: enemies behind walls")
    SILENZIO_CHAMS_DESC(ChamsTeamVisible,  "Чамсы: союзники видимые", "Chams: team visible")
    SILENZIO_CHAMS_DESC(ChamsTeamHidden,   "Чамсы: союзники за стенами", "Chams: team behind walls")
    SILENZIO_CHAMS_DESC(ChamsBombVisible,  "Чамсы: бомба видимая", "Chams: bomb visible")
    SILENZIO_CHAMS_DESC(ChamsBombHidden,   "Чамсы: бомба за стенами", "Chams: bomb behind walls")
    SILENZIO_CHAMS_DESC(ChamsItemsVisible, "Чамсы: предметы видимые", "Chams: items visible")
    SILENZIO_CHAMS_DESC(ChamsItemsHidden,  "Чамсы: предметы за стенами", "Chams: items behind walls")
    SILENZIO_CHAMS_DESC(ChamsLocalVisible, "Чамсы: локальный видимый", "Chams: local visible")
    SILENZIO_CHAMS_DESC(ChamsLocalHidden,  "Чамсы: локальный за стенами", "Chams: local behind walls")
    SILENZIO_CHAMS_DESC(ChamsWeaponVisible,"Чамсы: оружие видимое", "Chams: weapon visible")
    SILENZIO_CHAMS_DESC(ChamsWeaponHidden, "Чамсы: оружие за стенами", "Chams: weapon behind walls")
#undef SILENZIO_CHAMS_DESC
};
inline constexpr int kRegistryCount = static_cast<int>(sizeof(kRegistry) / sizeof(kRegistry[0]));

inline const KeyBind& BindOf(const OverlayConfig& cfg, const Descriptor& d) {
    if (d.bind) return cfg.*(d.bind);
    const int idx = d.featBind;
    if (idx < 0 || idx >= static_cast<int>(FeatBind::Count)) return cfg.bindMenu;
    return cfg.featBinds[idx];
}

inline bool IsEnabled(const OverlayConfig& cfg, const Descriptor& d) {
    if (d.enabled) return d.enabled(cfg);
    if (d.featBind >= 0) return FeatureEnabled(cfg, d.featBind);
    return false;
}

// Read-only activity probe for the HUD (does not advance bind state).
inline bool IsActive(const OverlayConfig& cfg, const Descriptor& d) {
    if (!IsEnabled(cfg, d)) return false;
    const KeyBind& b = BindOf(cfg, d);
    if (!KeyBindValidVk(b.vk)) return true; // unbound = always while enabled
    const bool down = (GetAsyncKeyState(b.vk) & 0x8000) != 0;
    if (b.mode == BindMode::Hold) return down;
    const int idx = static_cast<int>(d.slot);
    const bool toggled = (idx >= 0 && idx < static_cast<int>(BindSlot::Count))
        ? g_keyBindStates[idx].toggleOn : false;
    return down || toggled;
}

inline bool IsMenuDescriptor(const Descriptor& d) { return d.isMenu; }

struct HudBindRow {
    std::string name;
    std::string key;
    std::string mode;
    bool active = false;
};

// HUD bind rules:
//   * Hold bind   -> row is visible ONLY while the key is held down;
//   * Toggle bind -> row is visible while the toggle is switched on (activated);
//   * disabled feature, unbound key and the menu service bind never appear.
inline bool HudBindVisible(const OverlayConfig& cfg, const Descriptor& d, bool keyDown) {
    if (d.isMenu) return false;
    if (!IsEnabled(cfg, d)) return false;
    const KeyBind& b = BindOf(cfg, d);
    if (!KeyBindValidVk(b.vk)) return false;
    if (b.mode == BindMode::Hold) return keyDown;
    const int idx = static_cast<int>(d.slot);
    if (idx < 0 || idx >= static_cast<int>(BindSlot::Count)) return false;
    return g_keyBindStates[idx].toggleOn;
}

inline std::vector<HudBindRow> BuildHudBindRows(const OverlayConfig& cfg, bool ru) {
    std::vector<HudBindRow> rows;
    for (int i = 0; i < kRegistryCount; ++i) {
        const Descriptor& d = kRegistry[i];
        if (d.isMenu) continue;
        const KeyBind& b = BindOf(cfg, d);
        const bool keyDown = KeyBindValidVk(b.vk) && (GetAsyncKeyState(b.vk) & 0x8000) != 0;
        if (!HudBindVisible(cfg, d, keyDown)) continue;
        HudBindRow r;
        r.name = ru ? d.nameRU : d.nameEN;
        r.key = KeyName(b.vk, ru);
        r.mode = (b.mode == BindMode::Toggle) ? (ru ? "\xd0\x9d\xd0\xb0\xd0\xb6\xd0\xb0\xd1\x82\xd0\xb8\xd0\xb5" : "Toggle")
                                              : (ru ? "\xd0\x97\xd0\xb0\xd0\xb6\xd0\xb0\xd1\x82\xd0\xb8\xd0\xb5" : "Hold");
        r.active = true;
        rows.push_back(std::move(r));
    }
    return rows;
}

} // namespace Binds
} // namespace Silenzio
