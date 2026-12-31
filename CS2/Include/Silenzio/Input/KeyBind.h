#pragma once
// Silenzio - Input/KeyBind.h : unified per-feature key bindings.
//
// A bind is either unbound (vk == 0, feature follows its normal "always while
// enabled" rule), Hold (active while the key is down) or Toggle (flipped on the
// key's press edge, ignoring auto-repeat).  The pure evaluator takes the key
// state as a bool so it can be unit-tested without Windows input.

#include <Windows.h>
#include <cstddef>

namespace Silenzio {

enum class BindMode : int {
    Hold   = 0,
    Toggle = 1
};

struct KeyBind {
    int      vk   = 0;             // 0 = unbound
    BindMode mode = BindMode::Hold;
};

struct KeyBindState {
    bool prevDown = false;
    bool toggleOn = false;
};

inline bool KeyBindValidVk(int vk) {
    return vk > 0 && vk < 256;
}

inline void ResetKeyBindState(KeyBindState& st) {
    st.prevDown = false;
    st.toggleOn = false;
}

inline void ClearKeyBind(KeyBind& bind) {
    bind.vk = 0;
    bind.mode = BindMode::Hold;
}

// Evaluates one bind against the current key state.  `down` is ignored for an
// unbound bind (returns true so the feature works while its enable is on).
inline bool KeyBindUpdate(const KeyBind& bind, KeyBindState& st, bool down) {
    if (!KeyBindValidVk(bind.vk)) {
        ResetKeyBindState(st);
        return true;
    }
    if (bind.mode == BindMode::Toggle) {
        if (down && !st.prevDown)
            st.toggleOn = !st.toggleOn;
        st.prevDown = down;
        return st.toggleOn;
    }
    st.toggleOn = false;
    st.prevDown = down;
    return down;
}

// Press-edge helper for one-shot global actions (e.g. the menu key).
inline bool KeyBindPressed(const KeyBind& bind, KeyBindState& st, bool down) {
    const bool valid = KeyBindValidVk(bind.vk);
    const bool edge = valid && down && !st.prevDown;
    st.prevDown = down;
    return edge;
}

// ---- per-feature binds -------------------------------------------------------------
// Single list of every feature toggle that has its own bind. The macro is expanded
// by the runtime gate (Gameplay.h), the bind registry/HUD (BindRegistry.h) and
// the GUI bind chips, so adding a feature here is enough to get a bind everywhere.
#define SILENZIO_FEATURE_BIND_LIST(X) \
    X(EspBox, espBox, "Рамка (ESP)", "Box (ESP)") \
    X(EspSkeleton, espSkeleton, "Скелет (ESP)", "Skeleton (ESP)") \
    X(EspHead, espHead, "Голова (ESP)", "Head (ESP)") \
    X(EspHealth, espHealth, "Здоровье (ESP)", "Health (ESP)") \
    X(EspName, espName, "Ник (ESP)", "Name (ESP)") \
    X(EspWeapon, espWeapon, "Оружие (ESP)", "Weapon (ESP)") \
    X(EspDistance, espDistance, "Дистанция (ESP)", "Distance (ESP)") \
    X(EspSnapline, espSnapline, "Линия (ESP)", "Snapline (ESP)") \
    X(EspTracers, espTracers, "Tracer (ESP)", "Tracer (ESP)") \
    X(EspTrackerDot, espTrackerDot, "Точка трекера", "Tracker dot") \
    X(EspVisColors, espUseVisColors, "Цвета за укрытием", "Hidden colors") \
    X(EspArmor, espArmor, "Броня (ESP)", "Armor (ESP)") \
    X(EspFlags, espFlags, "Флаги (ESP)", "Flags (ESP)") \
    X(SoundEspFill, soundEspFill, "Заливка Sound ESP", "Sound ESP fill") \
    X(GlowBomb, glowBomb, "Glow: бомба", "Glow: C4") \
    X(GlowItems, glowItems, "Glow: предметы", "Glow: items") \
    X(GlowUtility, glowUtility, "Glow: гранаты", "Glow: utility") \
    X(GlowDroppedBomb, glowDroppedBomb, "Glow: упавшая C4", "Glow: dropped C4") \
    X(GlowThrown, glowThrown, "Glow: брошенные", "Glow: thrown") \
    X(ViewFov, viewFovEnabled, "Свой FOV", "Custom FOV") \
    X(ViewThirdPerson, viewThirdPerson, "Третье лицо", "Third person") \
    X(ViewScopedOff, viewThirdPersonScopedOff, "Третье лицо в прицеле", "Third person scoped") \
    X(Viewmodel, viewmodelEnabled, "Viewmodel", "Viewmodel") \
    X(KillEffects, killEffects, "Эффекты убийства", "Kill effects") \
    X(SelfEffect, selfEffect, "Аура вокруг себя", "Self aura") \
    X(Hitmarker, hitmarker, "Хитмаркер", "Hitmarker") \
    X(HitmarkerWorld, hitmarkerWorld, "Хитмаркер 3D", "Hitmarker 3D") \
    X(HitmarkerDamage, hitmarkerDamage, "Урон текстом", "Damage text") \
    X(CrosshairCustom, crosshairCustom, "Кастом прицел", "Custom crosshair") \
    X(WorldEspGrenades, worldEspGrenades, "ESP гранат", "Grenade ESP") \
    X(WorldEspGrenadeTrails, worldEspGrenadeTrails, "Гранаты: траектории", "Grenades: trails") \
    X(WorldEspGrenadeTimers, worldEspGrenadeTimers, "Гранаты: таймеры", "Grenades: timers") \
    X(WorldEspGrenadeLanding, worldEspGrenadeLanding, "Гранаты: падение", "Grenades: landing") \
    X(WorldEspGrenadeSmokeArea, worldEspGrenadeSmokeArea, "Гранаты: дым", "Grenades: smoke") \
    X(WorldEspGrenadeFireArea, worldEspGrenadeFireArea, "Гранаты: огонь", "Grenades: fire") \
    X(WorldEspGrenadeNames, worldEspGrenadeNames, "Гранаты: названия", "Grenades: names") \
    X(WorldEspItems, worldEspItems, "ESP предметов", "Item ESP") \
    X(WorldEspItemWeapons, worldEspItemWeapons, "Предметы: оружие", "Items: weapons") \
    X(WorldEspItemUtility, worldEspItemUtility, "Предметы: гранаты", "Items: utility") \
    X(WorldEspItemBomb, worldEspItemBomb, "Предметы: C4", "Items: C4") \
    X(WorldEspItemKits, worldEspItemKits, "Предметы: наборы", "Items: kits") \
    X(WorldEspItemNames, worldEspItemNames, "Предметы: названия", "Items: names") \
    X(WorldEspItemAmmo, worldEspItemAmmo, "Предметы: патроны", "Items: ammo") \
    X(WorldEspItemIcons, worldEspItemIcons, "Предметы: иконки", "Items: icons") \
    X(WorldEspItemBox, worldEspItemBox, "Предметы: рамка", "Items: box") \
    X(NoSmoke, noSmoke, "Без дыма", "No smoke") \
    X(NoScopeOverlay, noScopeOverlay, "Без оверлея прицела", "No scope overlay") \
    X(NoScopeBlur, noScopeBlur, "Без размытия прицела", "No scope blur") \
    X(ObsBypass, obsBypass, "OBS Bypass", "OBS Bypass") \
    X(KnifeBot, knifeBot, "Кнайфбот", "Knife bot") \
    X(ZeusBot, zeusBot, "Зевсбот", "Zeus bot") \
    X(AutoAccept, autoAcceptMatch, "Автопринятие", "Auto accept") \
    X(CancelMatch, cancelMatchButton, "Кнопка отмены", "Cancel button") \
    X(AutoStrafe, autoStrafe, "Автострейф", "Auto-strafe") \
    X(AutoStop, autoStop, "Автостоп", "Auto-stop") \
    X(NullBinds, nullBinds, "Null binds", "Null binds") \
    X(JumpBug, jumpBug, "Jump bug", "Jump bug") \
    X(FxRain, fxRain, "Дождь", "Rain") \
    X(FxSnow, fxSnow, "Снег", "Snow") \
    X(FxSparks, fxSparks, "Искры / пыль", "Sparks / dust") \
    X(ShowWatermark, showWatermark, "Watermark", "Watermark") \
    X(ShowBindsHud, showBindsHud, "Bind HUD", "Bind HUD") \
    X(ShowBombTimer, showBombTimer, "Таймер бомбы", "Bomb timer") \
    X(SpectatorList, spectatorList, "Список наблюдателей", "Spectator list") \
    X(HudLiquidGlass, hudLiquidGlass, "HUD Liquid Glass", "HUD Liquid Glass") \
    X(VelocityGraph, velocityGraph, "График скорости", "Velocity graph") \
    X(RadarOverlay, radarOverlay, "Радар-оверлей", "Radar overlay") \
    X(RadarOverlayNoRotate, radarOverlayNoRotate, "Радар: без вращения", "Radar: no rotation") \
    X(RadarOverlayTeam, radarOverlayTeam, "Радар: союзники", "Radar: teammates") \
    X(AimbotDrawFov, aimbotDrawFov, "Показать FOV", "Show FOV") \
    X(AimbotDrawTarget, aimbotDrawTarget, "Показать цель", "Show target") \
    X(AimbotFlashCheck, aimbotFlashCheck, "Проверка слепоты", "Flash check") \
    X(GateVisibility, gateVisibility, "Жёсткий гейт", "Hard gate") \
    X(GateSmoke, gateSmoke, "Гейт: дым", "Gate: smoke") \
    X(GateFailOpen, gateFailOpen, "Fail-open", "Fail-open") \
    X(NnRanker, nnRanker, "NN ранкер", "NN ranker") \
    X(NnRecoil, nnRecoil, "NN отдача", "NN recoil") \
    X(NnRecord, nnRecord, "Запись данных NN", "Record NN data") \
    X(RcsMaster, rcsMaster, "Контроль отдачи", "Recoil control") \
    X(AiAim, aiAimEnabled, "AI-аим", "AI aim") \
    X(AiRecoil, aiRecoilEnabled, "AI-отдача", "AI recoil") \
    X(AiTrigger, aiTriggerEnabled, "AI-триггер", "AI trigger") \
    X(SkinsEnabled, skinsEnabled, "Включить скины", "Enable skins")

enum class FeatBind : int {
#define SILENZIO_FEAT_ENUM(name, field, ru, en) name,
    SILENZIO_FEATURE_BIND_LIST(SILENZIO_FEAT_ENUM)
#undef SILENZIO_FEAT_ENUM
    // Per-target-class Material Chams layer binds (visible / behind walls).
    ChamsEnemyVisible, ChamsEnemyHidden,
    ChamsTeamVisible, ChamsTeamHidden,
    ChamsBombVisible, ChamsBombHidden,
    ChamsItemsVisible, ChamsItemsHidden,
    ChamsLocalVisible, ChamsLocalHidden,
    ChamsWeaponVisible, ChamsWeaponHidden,
    Count
};
inline constexpr int kFeatBindCount = static_cast<int>(FeatBind::Count);
inline constexpr FeatBind ChamsVisibleBind(int group) {
    return static_cast<FeatBind>(static_cast<int>(FeatBind::ChamsEnemyVisible) +
                                 group * 2);
}
inline constexpr FeatBind ChamsHiddenBind(int group) {
    return static_cast<FeatBind>(static_cast<int>(FeatBind::ChamsEnemyVisible) +
                                 group * 2 + 1);
}

// ---- runtime plumbing -------------------------------------------------------------
// Slots identify independent bind instances.  The state arrays live in the
// header (inline variables) so main.cpp, Gameplay, Aimbot and Triggerbot share
// the same toggle/edge state without extra translation units.
enum class BindSlot : int {
    Menu = 0,
    Aimbot,
    Triggerbot,
    Esp,
    EspOnlyVisible,
    Chams,
    SoundEsp,
    Bhop,
    Radar,
    NoFlash,
    GrenadeTraj,
    FeatBase,
    Count = FeatBase + kFeatBindCount
};

inline constexpr BindSlot FeatureBindSlot(FeatBind bind) {
    return static_cast<BindSlot>(static_cast<int>(BindSlot::FeatBase) +
                                 static_cast<int>(bind));
}

inline KeyBindState g_keyBindStates[static_cast<int>(BindSlot::Count)]{};
// Set while a bind field is capturing a key: all global actions are suppressed.
inline bool g_keyBindCapture = false;

inline bool KeyBindIsDown(int vk) {
    return KeyBindValidVk(vk) && (GetAsyncKeyState(vk) & 0x8000) != 0;
}

inline KeyBindState& KeyBindStateFor(BindSlot slot) {
    const int i = static_cast<int>(slot);
    if (i < 0 || i >= static_cast<int>(BindSlot::Count)) return g_keyBindStates[0];
    return g_keyBindStates[i];
}

// Runtime evaluation.  While capture is active every bind reports inactive,
// so the key being assigned cannot trigger a feature or the menu.
inline bool EvalKeyBind(BindSlot slot, const KeyBind& bind) {
    KeyBindState& st = KeyBindStateFor(slot);
    if (g_keyBindCapture) {
        // Keep edge state in sync so releasing the capture key does not look
        // like a fresh press on the next frame.
        st.prevDown = KeyBindIsDown(bind.vk);
        return false;
    }
    return KeyBindUpdate(bind, st, KeyBindIsDown(bind.vk));
}

inline bool EvalKeyBindPressed(BindSlot slot, const KeyBind& bind) {
    KeyBindState& st = KeyBindStateFor(slot);
    const bool down = KeyBindIsDown(bind.vk);
    if (g_keyBindCapture) {
        st.prevDown = down;
        return false;
    }
    return KeyBindPressed(bind, st, down);
}

inline void ResetBindStates() {
    for (auto& st : g_keyBindStates) ResetKeyBindState(st);
}

// Focus loss / detach: feature toggles are dropped; the menu bind's edge tracker is
// kept so releasing it while unfocused cannot look like a fresh menu press.
inline void ResetFeatureBindStates() {
    for (int i = static_cast<int>(BindSlot::Aimbot); i < static_cast<int>(BindSlot::Count); ++i)
        ResetKeyBindState(g_keyBindStates[i]);
}

} // namespace Silenzio
