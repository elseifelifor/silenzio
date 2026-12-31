#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <atomic>
#include <cstdint>
#include <cstring>

#include "Silenzio/ESP/EspLayout.h"
#include "Silenzio/Input/KeyBind.h"
#include "Silenzio/Combat/AimActivation.h"
#include "Silenzio/Config/WeaponProfiles.h"
#include "Silenzio/Skins/SkinCatalog.h"
#include "Silenzio/Gui/HudLayout.h"
#include "Silenzio/Gui/SearchIndex.h"
#include "Silenzio/Gui/LiquidGlass.h"
#include "Silenzio/Config/ConfigManager.h"
#include "Silenzio/Nn/SelfTraining.h"

#include <string>
#include <vector>

struct ImFont;

// Font Awesome 6 solid — UTF-8 codepoints
#define ICON_FA_MOON        "\xef\x86\x86"  // U+F186
#define ICON_FA_SUN         "\xef\x86\x85"  // U+F185
#define ICON_FA_GEAR        "\xef\x80\x93"  // U+F013
#define ICON_FA_FLOPPY      "\xef\x83\x87"  // U+F0C7
#define ICON_FA_FOLDER      "\xef\x81\xbb"  // U+F07B
#define ICON_FA_LANGUAGE    "\xef\x86\xab"  // U+F1AB
#define ICON_FA_CROSSHAIR   "\xef\x81\x85"  // U+F05B
#define ICON_FA_EYE         "\xef\x81\xae"  // U+F06E
#define ICON_FA_BOLT        "\xef\x83\xa7"  // U+F0E7
#define ICON_FA_SLIDERS     "\xef\x87\x9e"  // U+F1DE
#define ICON_FA_SEARCH      "\xef\x80\x82"  // U+F002
#define ICON_FA_POWER       "\xef\x80\x91"  // U+F011 power-off
#define ICON_FA_BOMB        "\xef\x87\xa2"  // U+F1E2 bomb
#define ICON_FA_STOPWATCH   "\xef\x8b\xb2"  // U+F2F2 stopwatch
#define ICON_FA_EXPLOSION   "\xee\x93\xa9"  // U+E4E9 explosion
#define ICON_FA_CLOCK       "\xef\x80\x97"  // U+F017 clock
#define ICON_FA_SKULL       "\xef\x95\x8c"  // U+F54C skull
#define ICON_FA_ROCKET      "\xef\x84\xb5"  // U+F135 rocket
#define ICON_FA_PAINTBRUSH  "\xef\x87\xbc"  // U+F1FC paintbrush
#define ICON_FA_CHECK       "\xef\x80\x8c"  // U+F00C check

namespace Silenzio {

namespace Studio { struct Host; }

// Material chams settings per group (enemy/team/bomb/items/local/weapon).
struct MatChamsGroupCfg {
    int   visibleMaterial = 0; // 0 Flat, 1 Glow, 2 Hologram, 3 Metallic
    int   hiddenMaterial  = 0; // behind-walls style, independent from visible
    bool  visibleEnabled = false;
    float visibleColor[4] = { 1.f, 0.3f, 0.45f, 1.f };
    bool  hiddenEnabled = false;
    float hiddenColor[4]  = { 0.65f, 0.3f, 1.f, 1.f };
};

struct OverlayConfig {
    bool  showMenu      = true;
    bool  darkTheme     = true;
    bool  liquidGlassMenu = false; // GUI/menu Liquid Glass style (Classic when off/fallback)
    float guiScale      = 1.0f;   // menu/UI scale, 1.0 = 100% (presets 85/100/115/130%)
    bool  trustedMode   = false;  // effective-value reductions, see Config/TrustedMode.h

    // ---- ESP enemies ----
    bool  espEnabled       = false;
    bool  espOnlyVisible   = false;
    bool  espBox           = false;
    bool  espSkeleton      = false;
    bool  espHead          = false;
    bool  espHealth        = false;
    bool  espName          = false;
    bool  espWeapon        = false;
    bool  espDistance      = false;
    bool  espSnapline      = false;
    bool  espTracers       = false;   // center-to-player tracer (reference style)
    int   espBoxStyle      = 0;       // 0 Full, 1 Corners, 2 Rounded, 3 Filled
    int   espTracerStyle   = 0;       // 0 legacy bottom snapline, 1 center tracer
    bool  espTrackerDot    = true;
    bool  espUseVisColors  = false;
    bool  espArmor         = false;
    bool  espFlags         = false;
    float espBoxColor[4]   = { 0.95f, 0.20f, 0.22f, 1.f };
    float espOccColor[4]   = { 0.95f, 0.20f, 0.22f, 1.f };
    float espSkelColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float espSkelOccColor[4] = { 1.f, 1.f, 1.f, 1.f };
    float espTrackerColor[4] = { 1.f, 1.f, 1.f, 1.f };
    float espNameColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float espWeaponColor[4]= { 0.85f, 0.85f, 0.90f, 1.f };
    // Shared element offsets (normalized + fixed px); all zero = default layout.
    EspLayout        espLayout{};
    WeaponEspLayout  espWeaponLayout{};

    // ---- ESP dropped weapons / world ----
    bool  espWeaponWorld      = false;
    bool  espWeaponBox        = false;
    bool  espWeaponDist       = false;
    bool  espWeaponName       = false;
    float espWeaponWorldColor[4] = { 0.95f, 0.75f, 0.20f, 1.f };

    // ---- Material chams (reference-style DrawArray hook + own materials) ----
    // (legacy regular chams were removed completely; this is the only chams renderer)
    bool matChamsEnabled = false;
    MatChamsGroupCfg matChams[6]; // 0 enemy, 1 team, 2 bomb, 3 items, 4 local, 5 weapon

    // ---- Extra visual removals / outline glow (reference Visuals) ----
    bool  noSmoke = false;
    bool  noScopeOverlay = false;
    bool  noScopeBlur = false;
    float flashMaxAlpha = 0.f; // 0..255, used by noFlash
    bool  glowBomb = false;
    bool  glowItems = false;
    bool  glowUtility = false;
    bool  glowDroppedBomb = false;
    bool  glowThrown = false;

    // ---- View: FOV / third person / viewmodel (reference ViewRuntime) ----
    bool  viewFovEnabled = false;
    int   viewFov = 90;                 // 60..140
    bool  viewThirdPerson = false;
    int   viewThirdPersonKey = 0;       // VK code, 0 = none
    int   viewThirdPersonMode = 0;      // 0 toggle, 1 hold, 2 always
    bool  viewThirdPersonScopedOff = true;
    bool  viewmodelEnabled = false;
    float viewmodelFov = 68.f;          // 40..120
    float viewmodelX = 0.f;
    float viewmodelY = 0.f;
    float viewmodelZ = 0.f;

    // ---- Kill effects / hit effects / self aura (reference KillFx) ----
    bool  killEffects = false;
    int   killEffect = 0;          // 0 Ashes .. 16 No gravity
    float killEffectGravity = 0.25f;
    bool  hitmarkerWorld = true;
    bool  hitmarkerDamage = true;
    float hitmarkerDuration = 0.45f;
    float hitmarkerSize = 10.f;
    float hitmarkerColor[4] = { 1.f, 1.f, 1.f, 1.f };
    float hitmarkerKillColor[4] = { 1.f, 0.25f, 0.25f, 1.f };
    bool  selfEffect = false;
    int   selfEffectIndex = 0;     // 0 Electric .. 12 Trail

    // ---- World ESP: grenades + dropped items (reference WorldEsp) ----
    bool  worldEspGrenades = false;
    bool  worldEspGrenadeTrails = true;
    bool  worldEspGrenadeTimers = true;
    bool  worldEspGrenadeLanding = true;
    bool  worldEspGrenadeSmokeArea = true;
    bool  worldEspGrenadeFireArea = true;
    bool  worldEspGrenadeNames = true;
    bool  worldEspItems = false;
    bool  worldEspItemWeapons = true;
    bool  worldEspItemUtility = true;
    bool  worldEspItemBomb = true;
    bool  worldEspItemKits = true;
    bool  worldEspItemNames = true;
    bool  worldEspItemAmmo = true;
    bool  worldEspItemIcons = true;
    bool  worldEspItemBox = true;
    float worldEspItemIconSize = 26.f;
    float worldEspItemTextSize = 11.f;
    // Per-type grenade palette shared by Grenade ESP trails and live trajectory:
    // 0 Smoke, 1 Molotov/Incendiary, 2 Flash, 3 HE, 4 Decoy.
    float grenadeColors[5][4] = {
        { 0.78f, 0.80f, 0.84f, 1.00f },
        { 1.00f, 0.55f, 0.16f, 1.00f },
        { 1.00f, 0.94f, 0.59f, 1.00f },
        { 1.00f, 0.31f, 0.31f, 1.00f },
        { 0.67f, 0.67f, 0.67f, 1.00f },
    };

    // ---- Aimbot ----
    bool  aimbotEnabled = false;
    int   aimVariant    = 0; // 0 = classic (current), 1 = gentle aim assist
    AimActivation aimActivation = AimActivation::OnKey; // Always / OnKey / OnAttack
    KeyBind aimBind { VK_XBUTTON2, BindMode::Hold };
    KeyBind triggerBind { VK_XBUTTON1, BindMode::Hold };
    bool  aimbotDrawFov = false;
    bool  aimbotDrawTarget = false;
    bool  aimbotFlashCheck = false;
    // Visibility is always enforced (CombatVisibility): no user override flags.
    float aimbotFov     = 5.f;   // degrees, radius from the crosshair
    float aimbotSmooth  = 3.f;
    int   aimbotBone    = 0;     // 0 nearest 1 head 2 body
    int   aimbotHitboxMask = 1;  // 1=Head 2=Body 4=Legs 8=Arms
    float aimbotTargetSwitchDelay = 0.f;
    // Configurable hitbox radii (world units) shared by trigger geometry / aim FOV
    // margin. Defaults equal AimMath::Radii; tune live per build/weapon.
    float hitHeadRadius = 4.0f;
    float hitBodyRadius = 9.0f;
    float hitLegsRadius = 5.5f;
    float hitArmsRadius = 3.5f;

    // ---- Visibility gate (Phase 0, hard anti-prefire gate) ----
    bool  gateVisibility  = true;   // spotted now OR spotted within gateMemoryMs
    int   gateMemoryMs    = 200;
    bool  gateSmoke       = true;   // drop targets whose segment crosses a smoke sphere
    float smokeRadius     = 144.f;  // [MINE] game units, tune live
    bool  gateFailOpen    = true;   // open the gate if the spotted mask stays empty >5 s

    // ---- NN module A: recoil prediction ----
    bool  nnRecoil         = false; // optional blend; off = exact analytic PunchAt path
    float nnRecoilStrength = 0.f;   // 0..1 blend knob; analytic keeps at least 50% weight
    bool  nnRecord         = false; // write nn_data/*.jsonl (recoil + ranker samples)

    // ---- NN module B: target ranker ----
    bool  nnRanker          = false;
    float nnRankerThreshold = 0.45f; // below -> fallback to nearest candidate

    // ---- Weapon profiles (stable ids from Config/WeaponProfiles.h) ----
    // The UI selection only chooses which profile is being edited; runtime
    // Triggerbot / RCS resolve the profile from the actually held weapon.
    static constexpr int kWeaponCount = WeaponProfiles::kProfileCount;
    // Per-weapon Aimbot profile: follows the held weapon at runtime; the UI
    // selection only chooses which profile is being edited.
    struct AimWeaponCfg {
        bool  enabled          = true;
        float smooth           = 3.f;
        float fov              = 5.f;
        float targetSwitchDelay= 0.f;
        int   hitboxMask       = 1;  // 1=Head 2=Body 4=Legs 8=Arms
    };
    struct TriggerWeaponCfg {
        bool  enabled      = true;
        bool  useAim       = false;
        bool  sticky       = false;
        float delayBeforeMs= 30.f;
        float delayAfterMs = 50.f;
        float sprayHoldMs  = 400.f; // automatic spray hold duration
    };
    struct RcsCfg {
        bool  enabled      = true;
        float strengthX    = 100.f;
        float strengthY    = 100.f;
        int   startBullet  = 1;
        // Deliberate imperfection so recoil control is not identically perfect.
        float errorDeg     = 0.f;  // smooth wander amplitude, degrees
        float errorHz      = 1.2f; // wander frequency, Hz
        float errorJitter  = 0.f;  // extra random per-frame jitter, degrees @ 60 Hz
    };
    static constexpr int kAimWeaponCount  = kWeaponCount;
    static constexpr int kTrigWeaponCount = kWeaponCount;
    static constexpr int kRcsWeaponCount  = kWeaponCount;

    AimWeaponCfg     aimWeapons[kWeaponCount]{};
    TriggerWeaponCfg triggerWeapons[kWeaponCount]{};
    RcsCfg           rcsWeapons[kWeaponCount]{};
    int   weaponSelected       = WeaponProfiles::kAk47; // editing selection only
    bool  triggerMaster        = false; // global triggerbot switch, independent of UI weapon
    int   triggerFireMode      = 0;     // 0=crosshair target, 1=100% hit chance
    bool  rcsMaster            = false; // global recoil-control switch
    int   triggerHitboxMask    = 1;
    TriggerWeaponCfg triggerClipboard{};
    bool  triggerClipboardValid= false;

    bool  bhop          = false;
    bool  autoStrafe    = false;
    bool  autoStop      = false;  // quick stop (counter-strafe on Ground)
    bool  nullBinds     = false;  // newest opposite move key wins
    bool  jumpBug       = false;  // best-effort external jump bug
    bool  radarHack     = false;
    bool  noFlash       = false;
    bool  obsBypass     = false;

    // ---- Misc -> General: melee / matchmaking helpers ----
    bool  knifeBot          = false; // knife: stab when it kills, otherwise slash
    bool  zeusBot           = false; // taser: fire at visible enemy in range/FOV
    bool  autoAcceptMatch   = false; // accept matchmaking prompt when detected
    bool  cancelMatchButton = false; // cancel matchmaking before the match starts

    // ---- Per-module binds (vk == 0 = unbound / always while enabled) ----
    KeyBind bindMenu       { VK_DELETE, BindMode::Hold }; // global, works before attach
    KeyBind bindEsp        {};
    KeyBind bindEspOnlyVisible  {};
    KeyBind bindChams      {};
    KeyBind bindSoundEsp   {};
    KeyBind bindBhop       {};
    KeyBind bindRadar      {};
    KeyBind bindNoFlash    {};
    KeyBind bindGrenadeTraj{};
    // Every other feature toggle gets its own bind from the shared list.
    KeyBind featBinds[static_cast<int>(FeatBind::Count)]{};

    // world visuals / weather
    bool  fxRain        = false;
    bool  fxSnow        = false;
    bool  fxSparks      = false;
    bool  fxKillAnim    = false; // removed feature (legacy field kept for Studio struct compatibility)
    float fxIntensity   = 0.65f;
    float fxRainColor[4]   = { 0.55f, 0.65f, 0.85f, 0.55f };
    float fxSnowColor[4]   = { 0.95f, 0.97f, 1.00f, 0.90f };
    float fxSparksColor[4] = { 1.00f, 0.70f, 0.25f, 0.85f };
    float fxKillColor[4]   = { 0.95f, 0.25f, 0.20f, 0.85f };

    // Sound ESP — world-space ground ring under the enemy's feet
    bool  soundEsp           = false;
    bool  soundEspChamsBurst = true;
    float soundEspColor[4]   = { 0.25f, 0.85f, 1.00f, 0.85f };
    float soundEspMaxDist    = 1200.f; // game units
    float soundEspMinSpeed   = 40.f;   // units/s to count as step
    float soundEspRadius     = 26.f;   // ring radius, game units
    float soundEspDuration   = 0.85f;  // ring lifetime, seconds
    float soundEspThickness  = 2.0f;   // line width, px
    int   soundEspRingCount  = 1;      // Ripple rings per step (1..3)
    bool  soundEspFill       = false;
    int   soundEspStyle      = 0;      // 0 contour 1 fill 2 ripple
    float soundEspFadeIn     = 0.12f;  // fade-in seconds
    float soundEspStartScale = 0.35f;
    float soundEspEndScale   = 1.25f;
    float soundEspStagger    = 0.08f;  // ripple stagger, seconds
    int   espHealthPlacement = 0;      // 0 left 1 right 2 above 3 below
    int   espHealthStyle     = 0;      // 0 bar 1 text plaque

    // extra visuals
    bool  hitmarker         = true;
    bool  crosshairCustom   = false;
    float crosshairColor[4] = { 0.f, 1.f, 0.4f, 1.f };
    float crosshairSize     = 6.f;
    float crosshairGap      = 3.f;
    float crosshairThick    = 1.6f;
    bool  crosshairSniper   = false; // CS2-style crosshair on snipers while unscoped
    // Humanized aim: reaction delay on a newly acquired target, micro-jitter while
    // tracking, and a short cooldown before a lost target can be picked again.
    bool  aimHumanize       = true;
    float aimReactionMs     = 90.f;
    float aimJitterDeg      = 0.04f;
    float aimReacquireMs    = 250.f;
    bool  spectatorList     = false;
    bool  grenadeTrajectory = false;

    // ---- Skins (paint kit only) ----
    bool  skinsEnabled   = false; // runtime application master switch (default off)
    int   skinPreviewTeam = Silenzio::Skins::kTeamCT; // 1=CT 2=T preview team
    int   skinAgentCT    = 0; // local agent index in the CT agent list
    int   skinAgentT      = 0; // local agent index in the T agent list
    // All weapon selections (selectors for knives/gloves are saved here too):
    // skill: skinKnifeType / skinGloveType are real CS2 item definition indices;
    // 0 = automatic (mapping default from the chosen finish).
    int   skinKnifeType   = 0;   // CT knife model (0 = automatic from the CT finish)
    int   skinGloveType   = 0;   // 0 = automatic from the chosen glove finish
    // T-side knife (independent model + finish + wear/seed from the CT knife,
    // which lives in skinKnifeType + skinSelections/skinWear/skinSeed[knife id]).
    int   skinKnifeTypeT  = 0;   // T knife model (0 = automatic from the T finish)
    int   skinKnifePaintT = 0;   // T knife finish (catalog synthetic 900-919; 0 = default)
    float skinKnifeWearT  = 0.f; // 0 = factory default
    int   skinKnifeSeedT  = 0;
    // Selected paint kit per stable SkinWeaponId (0 = default / no skin).
    int   skinSelections[Silenzio::Skins::kWeaponCount]{};
    // Per-weapon float / pattern seed (like the reference skin changer).
    float skinWear[Silenzio::Skins::kWeaponCount]{};
    int   skinSeed[Silenzio::Skins::kWeaponCount]{};
    int   skinsWeaponSelected = 0; // UI selection only (not serialized)

    // ---- AI policy runtime (section 10) ----
    // Weights are never stored in the config/share code: only model ids/hashes.
    bool  aiAimEnabled      = false;
    bool  aiRecoilEnabled   = false;
    bool  aiTriggerEnabled  = false;
    int   aiAimMode         = 0;   // 0 analytic, 1 NN, 2 blend
    int   aiRecoilMode      = 0;   // 0 analytic, 1 NN, 2 blend
    int   aiTriggerMode     = 0;   // 0 analytic (learn), 1 NN (play trained)
    float aiAimBlend        = 0.5f; // 0..1 NN weight in blend mode
    float aiRecoilBlend     = 0.5f;
    float aiTriggerThreshold= 0.5f; // trigger head probability threshold
    char  aiAimModelId[64]     = "default_aim";
    char  aiRecoilModelId[64]  = "default_recoil";
    char  aiTriggerModelId[64] = "default_trigger";
    char  aiAimModelHash[64]   = "";
    char  aiRecoilModelHash[64]= "";
    char  aiTriggerModelHash[64]="";
    char  aiStyleId[64]     = "average_pro";
    bool  aiRecordSelf      = false; // compact combat features -> .slzt (no network)
    bool  aiAutoTrain       = false;
    bool  aiAutoPromote     = false; // default off: manual approval
    int   aiStreamQualityCap= 720;   // 360..2160
    int   aiStreamBufferMb  = 64;    // bounded RAM ring buffer
    bool  aiKeepFeaturesInMemory = true; // memory-only: do not persist .slzt
    bool  aiShadowMode      = false; // compute candidate actions, never send input
    bool  aiCalibrated      = false; // FOV/sensitivity/frame-capture calibration done
    float aiCalibFovDeg     = 90.f;
    float aiCalibSensitivity= 1.f;
    int   aiComputeDevice   = 0;     // 0 CPU, 1 GPU
    int   aiThreads         = 2;
    // Video links are session-only and deliberately NOT part of OverlayConfig serialization.

    int   lang          = 0; // 0=RU 1=EN
    int   activeTab     = 0; // 0=Aimbot 1=Visual 2=Recoil 3=Misc 4=Configs 5=Skins 6=Settings
    bool  cfgAutosave   = false; // auto-save the active config on changes
    bool  uiToasts      = true; // show toast notifications
    int   visualSubTab  = 0; // 0=enemies 1=chams 2=weapons 3=world 4=HUD
    int   miscSubTab    = 0; // 0=movement 1=grenades 2=other (section 11)

    bool  showWatermark = false;
    char  watermarkNick[32] = "silenzio";
    bool  showBindsHud   = false;
    bool  showBombTimer  = false;
    // Additional reference-style overlay widgets.
    bool  velocityGraph = false;
    int   velocitySampleRate = 35;
    float velocitySampleLength = 5.f;
    float velocityPosX = 40.f;
    float velocityPosY = 40.f;
    bool  radarOverlay = false;
    bool  radarOverlayNoRotate = false;
    bool  radarOverlayTeam = true;
    float radarOverlayRange = 2000.f;
    float radarPosX = 300.f;
    float radarPosY = 40.f;
    bool  hudLiquidGlass = false; // HUD card glass style, off by default
    HudLayout hudLayout  = DefaultHudLayout();

    int   colorPreset   = 0;
    float accentColor[4] = { 10.f / 255.f, 132.f / 255.f, 1.f, 1.f };
};

inline KeyBind* FeatBindOf(OverlayConfig& c, FeatBind f) {
    return &c.featBinds[static_cast<int>(f)];
}
inline const KeyBind* FeatBindOf(const OverlayConfig& c, FeatBind f) {
    return &c.featBinds[static_cast<int>(f)];
}

class Renderer {
public:
    Renderer()  = default;
    ~Renderer() { Destroy(); }

    Renderer(const Renderer&)            = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Create(const wchar_t* title = L"Silenzio");
    void Destroy();

    bool Pump();
    void BeginFrame();
    void EndFrame();

    bool IsRunning() const { return running_.load(); }
    void RequestQuit()     { running_.store(false);  }
    bool IsQuitAnimating() const { return quitAnimActive_; }

    HWND                 Hwnd()   const { return hwnd_;   }
    ID3D11Device*        Device() const { return device_; }
    ID3D11DeviceContext* Ctx()    const { return ctx_;    }
    int Width()  const { return width_;  }
    int Height() const { return height_; }
    bool LiquidGlassActive() const { return liquidGlassActive_; }
    void SetOverlayActive(bool active);
    // Mirrors the weapon actually held in CS2 so the weapon list follows it.
    void SetHeldWeapon(int defIndex, int profileId);
    int HeldWeaponDef() const { return heldWeaponDef_; }
    int HeldWeaponProfile() const { return heldWeaponProfile_; }
    float MenuRectX() const { return menuRectX_; }
    float MenuRectY() const { return menuRectY_; }
    float MenuRectW() const { return menuRectW_; }
    float MenuRectH() const { return menuRectH_; }

    OverlayConfig cfg;

    // Undo/redo of config actions (Ctrl+Z / Ctrl+Y). Snapshots ignore UI-only state.
    std::vector<OverlayConfig> undoStack_;
    std::vector<OverlayConfig> redoStack_;
    OverlayConfig undoPrev_{};
    bool undoPrevValid_ = false;

    void PushToast(const char* msg, float seconds = 2.f);
    void MaterialStylePicker(const char* id, int& style, bool ru);
    bool SaveConfig(const char* path = nullptr);
    bool LoadConfig(const char* path = nullptr);

    // True while a "press key" bind control is waiting for the next key.
    // The menu toggle loop uses this so binding the menu key does not close the menu.
    bool IsCapturingKey() const;

    ImFont* fontBody_  = nullptr;
    ImFont* fontBold_  = nullptr;
    ImFont* fontTitle_ = nullptr;
    ImFont* fontIcons_ = nullptr;

private:
    bool InitD3D();
    void CleanupD3D();
    bool CreateRenderTarget();
    void CleanupRenderTarget();
    void ApplyTheme(bool dark);
    void ApplyAccent();
    void ApplyColorPreset(int preset);
    void DrawMenu();
    void ApplyMenuAnimToDrawData();
    void StartQuitShatter();
    void DrawQuitShatter();
    void DrawBrand();
    void DrawHeaderTabs(bool ru, float fillW);
    float sidebarSelection_ = -1.f;
    float sidebarExpansion_[3]{};
    int collapsedSidebarGroup_ = -1;
    int menuPage_ = -1;
    int menuPageFrom_ = -1;
    float menuPageProgress_ = 1.f;
    void DrawToolbar(bool ru);
    void DrawSearchField(bool ru, float width);
    void DrawSearchDropdown(bool ru);
    void DrawTrustedModal(bool ru);
    void DrawHudLayer();
    void DrawToasts();
    void DrawTabAimbot(bool ru);
    void DrawAimbotPanel(bool ru);
    void DrawTriggerbotPanel(bool ru);
    void DrawTabVisual(bool ru);
    void DrawEspEnemies(bool ru);
    void DrawWorldCamera(bool ru);
    void DrawEspWeapons(bool ru);
    void DrawChamsPanel(bool ru);
    void DrawWorldPanel(bool ru);
    void DrawWorldPreview(bool ru);
    void DrawHudPanel(bool ru);
    void DrawEspPreview(bool ru);
    void DrawTabRcs(bool ru);
    void DrawTabMisc(bool ru);
    void DrawTabSettings(bool ru);
    void DrawTabConfigs(bool ru);
    void DrawTabSkins(bool ru);
    void DrawTabStudio(bool ru);
    friend struct Studio::Host;
    void SelectSearchResult(int resultIndex, bool ru);
    void SearchAnchor(const char* id);
    void ApplyLoadedConfig(const OverlayConfig& c);
    void InitConfigLibrary();
    void TickConfigAutosave(float dt);
    void HandleUndoShortcuts();
    void TrackUndoState();
    void ApplyUndoSnapshot(const OverlayConfig& snap);
    // Widest icon decides the one height every selector icon is drawn at.
    float WeaponIconUniformHeight(ID3D11Device* device, float maxCellW, float wantH);
    // enabledFlags (optional, indexed by profile id): profiles with false are
    // drawn dimmed so the strip doubles as a per-weapon on/off overview.
    void DrawWeaponSelector(const char* id, int* selected, bool ru, float width,
                            const bool* enabledFlags = nullptr);
    bool CompactColorEdit(const char* label, float col[4]);
    bool ToggleRow(const char* label, bool* v, float* color = nullptr,
                   KeyBind* bindCtx = nullptr, bool ru = false, bool compact = false);
    bool MiniCheckbox(const char* label, bool* v);
    bool MinimalSliderFloat(const char* label, float* value, float min, float max,
                            const char* format = "%.3f");
    bool MinimalSliderInt(const char* label, int* value, int min, int max,
                          const char* format = "%d");
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

    HWND                     hwnd_      = nullptr;
    HINSTANCE                instance_  = nullptr;
    int                      width_     = 0;
    int                      height_    = 0;
    std::atomic<bool>        running_   { false };

    ID3D11Device*            device_    = nullptr;
    ID3D11DeviceContext*     ctx_       = nullptr;
    IDXGISwapChain*          swapchain_ = nullptr;
    ID3D11RenderTargetView*  rtv_       = nullptr;

    LARGE_INTEGER lastPresent_{};

    bool   themeApplied_ = false;
    bool   lastDark_     = true;
    float  lastScale_    = 1.0f;
    bool   dcompActive_  = false;
    IDCompositionDevice* dcompDevice_ = nullptr;
    IDCompositionTarget* dcompTarget_ = nullptr;
    IDCompositionVisual* dcompVisual_ = nullptr;
    LiquidGlass liquidGlass_;
    bool   overlayHidden_ = false;
    bool   liquidGlassActive_    = false;
    bool   liquidGlassInitTried_ = false;
    // Smooth theme/palette transition flash + modal fade.
    float  themeFlash_ = 0.f;
    float  themeFlashStrength_ = 1.f;
    float  themeFlashColor_[4] = { 0.f, 0.f, 0.f, 1.f };
    bool   lastDrawnValid_ = false;
    bool   lastDrawnDark_ = true;
    float  lastDrawnAccent_[4] = { 0.f, 0.f, 0.f, 1.f };
    float  modalAnim_ = 0.f;
    int    heldWeaponDef_ = 0;
    int    heldWeaponProfile_ = -1;
    int    lastAutoWeaponProfile_ = -2;
    bool   menuWasOpen_  = false;
    bool   menuCentered_ = false;
    bool   menuUserMoved_ = false;
    float  menuCenterX_ = 0.f;
    float  menuCenterY_ = 0.f;

    int   aimSubTab_ = 0; // 0=Aimbot 1=Triggerbot sub-tab (top-level Aimbot tab)

    bool  searchActive_ = false;
    char  searchBuf_[96] = {};
    int   searchSel_ = 0;
    float searchFocusAnim_ = 0.f;
    float searchOpenAnim_ = 0.f;
    float searchFieldX_ = 0.f;
    float searchFieldY_ = 0.f;
    float searchFieldBottom_ = 0.f;
    float searchFieldWidth_ = 0.f;
    bool  searchScrollToSelection_ = false;
    std::vector<Search::Result> searchResults_;
    std::string searchPulseId_;
    float searchPulseTimer_ = 0.f;
    bool  searchJumpPending_ = false;
    struct PulseRect { float x0, y0, x1, y1; };
    std::vector<PulseRect> searchPulseRects_;

    // Trusted Mode confirmation modal: 0 none, 1 enable, 2 disable.
    int   trustedPending_ = 0;
    bool  trustedModalOpen_ = false;

    // Configs manager + autosave state.
    ConfigManager cfgMgr_;
    std::string   cfgSelectedId_;
    char          cfgNameBuf_[64] = "silenzio";
    char          cfgImportBuf_[2048] = {};
    char          cfgSearchBuf_[64] = {};
    char          cfgStatusMsg_[160] = {};
    float         cfgStatusFlash_ = 0.f;
    bool          cfgDirty_ = false;
    float         cfgDirtyTimer_ = 0.f;
    float         cfgPollTimer_ = 0.f;
    float         cfgSavedFlash_ = 0.f;
    std::string   cfgBaselineText_;
    bool          cfgInitialized_ = false;
    bool          cfgRenameOpen_ = false;

    // Settings -> AI training session state (video links are session-only and
    // deliberately never serialized into OverlayConfig/share codes).
    struct AiLink {
        std::string url;
        std::string style;
    };
    std::vector<AiLink> aiLinks_;
    char aiLinkInput_[512] = {};
    char aiLinkStyle_[64] = "pro";
    bool aiTrainingRunning_ = false;
    bool aiTrainingPaused_ = false;
    float aiTrainingProgress_ = 0.f;
    float aiTrainingTimer_ = 0.f;
    int  aiFramesProcessed_ = 0;
    float aiFramesPerSec_ = 0.f;
    float aiBufferUsedMb_ = 0.f;
    std::vector<std::string> aiLogs_;
    bool aiHasMetrics_ = false;
    Silenzio::Nn::CandidateMetrics aiMetrics_{};
    std::vector<Silenzio::Nn::ModelRegistryEntry> aiModels_;
    int  aiSelectedModel_ = -1;
    std::string aiRollbackId_;
    std::string aiRollbackModelId_;
    std::string aiRollbackModelHash_;
    std::string aiRollbackStyle_;
    float aiModelScanTimer_ = 0.f;

    // HUD drag / edit mode state.
    int   hudDragElem_ = -1;
    float hudDragOffX_ = 0.f;
    float hudDragOffY_ = 0.f;
    float  menuRectX_ = -1.f, menuRectY_ = -1.f, menuRectW_ = 0.f, menuRectH_ = 0.f;

    // Menu open/close animation (0 = hidden, 1 = fully shown). Applied as a
    // vertex transform (scale + slide + fade) over the menu's draw lists so it
    // covers custom-drawn backgrounds, child windows, popups and widgets alike.
    float  menuAnim_ = 0.f;
    bool   menuAnimClosing_ = false;

    // "Quit client" Apple-style close animation (window folds into the power
    // button, like macOS minimize-to-Dock).
    bool   quitAnimActive_ = false;
    float  quitAnimT_ = 0.f;
    float  quitOriginX_ = 0.f, quitOriginY_ = 0.f;   // target point (power button)
    float  quitRectX_ = 0.f, quitRectY_ = 0.f;
    float  quitRectW_ = 0.f, quitRectH_ = 0.f;
    float  powerBtnX_ = 0.f, powerBtnY_ = 0.f;
    bool   powerBtnValid_ = false;

    static constexpr int kMaxToasts = 6;
    struct Toast {
        char  text[96];
        float life;
        float maxLife;
        bool  active;
    };
    Toast toasts_[kMaxToasts]{};
    bool toastDragging_ = false;
    float toastDragOffsetX_ = 0.f;
    float toastDragOffsetY_ = 0.f;
};

} // namespace Silenzio
