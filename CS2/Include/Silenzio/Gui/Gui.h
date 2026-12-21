#pragma once

#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <cstdint>
#include <cstring>

#include "Silenzio/ESP/EspLayout.h"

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

namespace Silenzio {

struct OverlayConfig {
    bool  showMenu      = true;
    bool  darkTheme     = true;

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
    float espBoxColor[4]   = { 0.95f, 0.20f, 0.22f, 1.f };
    float espSkelColor[4]  = { 1.f, 1.f, 1.f, 1.f };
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

    // ---- Chams ----
    bool  chamsEnabled     = false;
    float chamsVisColor[4] = { 0.20f, 0.90f, 0.45f, 1.f };
    float chamsOccColor[4] = { 0.90f, 0.20f, 0.25f, 1.f };
    int   chamsVisStyle    = 0; // 0 flat 1 shaded 2 wire 3 glow 4 metallic
    int   chamsOccStyle    = 0;

    // ---- Aimbot ----
    bool  aimbotEnabled = false;
    int   aimbotKey = VK_XBUTTON2;
    int   triggerKey = VK_XBUTTON1;
    bool  aimbotDrawFov = false;
    bool  aimbotDrawTarget = false;
    bool  aimbotFlashCheck = false;
    // Visibility is opt-in: when on, only targets the game reports as spotted are used.
    // Off by default so aim/trigger keep working if the spotted bitmask is unavailable.
    bool  aimbotOnlyVisible = false;
    bool  triggerOnlyVisible = false;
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

    // ---- Weapon profiles (ONE shared selection for aim / trigger / recoil) ----
    static constexpr int kWeaponCount = 14;
    // 0 pistols (rest) 1 ak 2 famas 3 galil 4 m249 5 m4a4 6 negev 7 m4a1s 8 awp
    // 9 ssg 10 mp9 11 nova 12 deagle 13 r8 revolver
    struct TriggerWeaponCfg {
        bool  enabled      = false;
        bool  useAim       = false;
        bool  sticky       = false;
        float delayBeforeMs= 0.f;
        float delayAfterMs = 50.f;
    };
    struct RcsCfg {
        bool  enabled      = false;
        float strengthX    = 100.f;
        float strengthY    = 100.f;
        int   startBullet  = 1;
        // Deliberate imperfection so recoil control is not identically perfect.
        float errorDeg     = 0.f;  // smooth wander amplitude, degrees
        float errorHz      = 1.2f; // wander frequency, Hz
        float errorJitter  = 0.f;  // extra random per-frame jitter, degrees @ 60 Hz
    };
    static constexpr int kTrigWeaponCount = kWeaponCount;
    static constexpr int kRcsWeaponCount  = kWeaponCount;

    TriggerWeaponCfg triggerWeapons[kWeaponCount]{};
    RcsCfg           rcsWeapons[kWeaponCount]{};
    bool             aimWeapons[kWeaponCount] = {
        true, true, true, true, true, true, true, true, true, true, true, true, true, true
    };
    int   weaponSelected       = 1;
    bool  triggerMaster        = false; // mirrors triggerWeapons[weaponSelected].enabled
    int   triggerHitboxMask    = 1;
    TriggerWeaponCfg triggerClipboard{};
    bool  triggerClipboardValid= false;

    bool  bhop          = false;
    bool  autoStrafe    = false;
    bool  autoStop      = false;
    bool  radarHack     = false;
    bool  noFlash       = false;
    bool  obsBypass     = false;

    // ---- Per-module binds (0 = always on when feature enabled) ----
    int   bindEsp       = 0;
    int   bindChams     = 0;
    int   bindBhop      = 0;
    int   bindRadar     = 0;
    int   bindNoFlash   = 0;
    int   bindGrenadeTraj = 0;
    int   bindSoundEsp  = 0;

    // world visuals / weather
    bool  fxRain        = false;
    bool  fxSnow        = false;
    bool  fxSparks      = false;
    bool  fxKillAnim    = true;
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
    int   soundEspRingCount  = 2;      // rings per footstep (1..3)
    bool  soundEspFill       = false;  // soft disc under the ring

    // extra visuals
    bool  hitmarker         = true;
    bool  crosshairCustom   = false;
    float crosshairColor[4] = { 0.f, 1.f, 0.4f, 1.f };
    float crosshairSize     = 6.f;
    float crosshairGap      = 3.f;
    float crosshairThick    = 1.6f;
    bool  spectatorList     = false;
    bool  grenadeTrajectory = false;

    int   lang          = 0; // 0=RU 1=EN
    int   activeTab     = 0; // 0=Aimbot 1=Visual 2=Recoil 3=Misc 4=Settings
    int   visualSubTab  = 0; // 0=enemies 1=chams 2=weapons 3=world 4=HUD

    bool  showWatermark = false;
    char  watermarkNick[32] = "silenzio";

    int   colorPreset   = 1;
    float accentColor[4] = { 0.90f, 0.18f, 0.18f, 1.f };
};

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

    HWND                 Hwnd()   const { return hwnd_;   }
    ID3D11Device*        Device() const { return device_; }
    ID3D11DeviceContext* Ctx()    const { return ctx_;    }
    int Width()  const { return width_;  }
    int Height() const { return height_; }

    OverlayConfig cfg;

    void PushToast(const char* msg, float seconds = 2.f);
    bool SaveConfig(const char* path = nullptr);
    bool LoadConfig(const char* path = nullptr);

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
    void DrawBrand();
    void DrawHeaderTabs(bool ru, float fillW);
    void DrawToolbar(bool ru);
    void DrawSearchBar(bool ru);
    void DrawWatermark();
    void DrawToasts();
    void DrawTabAimbot(bool ru);
    void DrawTabVisual(bool ru);
    void DrawEspEnemies(bool ru);
    void DrawEspWeapons(bool ru);
    void DrawChamsPanel(bool ru);
    void DrawWorldPanel(bool ru);
    void DrawHudPanel(bool ru);
    void DrawEspPreview(bool ru);
    void DrawTabRcs(bool ru);
    void DrawTabMisc(bool ru);
    void DrawTabSettings(bool ru);
    bool PassSearch(const char* label) const;
    bool CompactColorEdit(const char* label, float col[4]);
    bool ToggleRow(const char* label, bool* v, float* color = nullptr);
    // Shared weapon picker used by the aimbot, trigger and recoil tabs. `enabledFlags`
    // may be null; when present a dot marks weapons that already have a profile.
    void WeaponPicker(const char* id, int* selected, bool ru,
                      const bool* enabledFlags, float width);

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
    bool   menuWasOpen_  = false;

    bool  searchOpen_ = false;
    char  searchBuf_[64] = {};

    static constexpr int kMaxToasts = 6;
    struct Toast {
        char  text[96];
        float life;
        float maxLife;
        bool  active;
    };
    Toast toasts_[kMaxToasts]{};
};

} // namespace Silenzio
