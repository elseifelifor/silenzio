#pragma once

#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "../Input.h"
#include "Font.h"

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
#define ICON_FA_SHIRT       "\xef\x95\x93"  // U+F553 — FA6 actual (F5FF missing in font)
#define ICON_FA_SLIDERS     "\xef\x87\x9e"  // U+F1DE
#define ICON_FA_SEARCH      "\xef\x80\x82"  // U+F002
#define ICON_FA_POWER       "\xef\x80\x91"  // U+F011 power-off
#define ICON_FA_USER        "\xef\x80\x87"  // U+F007
#define ICON_FA_BONE        "\xef\x97\x8c"  // U+F5CC (approx bone/skeleton)

namespace Silenzio {

struct OverlayConfig {
    bool  showMenu      = true;
    bool  darkTheme     = true;

    // ---- ESP enemies ----
    bool  espEnabled       = false;
    bool  espOnlyVisible   = false;
    bool  espOnlyEnemy     = true;
    bool  espBox           = false;
    bool  espSkeleton      = false;
    bool  espHead          = false;
    bool  espHealth        = false;
    bool  espName          = false;
    bool  espWeapon        = false;
    bool  espArmor         = false;
    bool  espDistance      = false;
    bool  espFlash         = false;
    bool  espDefuser       = false;
    bool  espBomb          = false;
    bool  espGrenades      = false;
    float espBoxColor[4]   = { 0.95f, 0.20f, 0.22f, 1.f };
    float espSkelColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float espNameColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float espWeaponColor[4]= { 0.85f, 0.85f, 0.90f, 1.f };

    // ---- ESP dropped weapons / world ----
    bool  espWeaponWorld      = false;
    bool  espWeaponBox        = false;
    bool  espWeaponDist       = false;
    bool  espWeaponIcon       = false;
    bool  espWeaponName       = false;
    float espWeaponWorldColor[4] = { 0.95f, 0.75f, 0.20f, 1.f };

    // ---- Chams ----
    bool  chamsEnabled     = false;
    // visible
    bool  chamsVisFlat     = false;
    bool  chamsVisShaded   = false;
    bool  chamsVisWire     = false;
    bool  chamsVisGlow     = false;
    bool  chamsVisMetallic = false;
    float chamsVisColor[4] = { 0.20f, 0.90f, 0.45f, 1.f };
    // occluded / through walls
    bool  chamsOccFlat     = false;
    bool  chamsOccShaded   = false;
    bool  chamsOccWire     = false;
    bool  chamsOccGlow     = false;
    bool  chamsOccXQZ      = false; // xqz style
    float chamsOccColor[4] = { 0.90f, 0.20f, 0.25f, 1.f };

    // legacy aliases used elsewhere
    bool  showEsp       = false;
    bool  showChams     = false;
    float fovRadius     = 90.f;
    float espColor[4]   = { 1.f, 0.25f, 0.25f, 1.f };
    float chamsColor[4] = { 0.2f, 0.9f, 0.45f, 1.f };
    int   chamsMode     = 0;
    int   chamsVisStyle = 0; // 0 flat 1 shaded 2 wire 3 glow 4 metallic
    int   chamsOccStyle = 0;

    // ---- Aimbot ----
    bool  aimbotEnabled = false;
    int   aimbotKey = VK_XBUTTON2; // 0x05 (боковая кнопка мыши)
    int   triggerKey = VK_XBUTTON1;
    bool  aimbotDrawFov = false;
    bool  aimbotDrawTarget = false;
    bool  aimbotOnlyEnemy = true;
    bool  aimbotOnlyVisible = false;
    bool  aimbotFlashCheck = false;
    float aimbotFov     = 5.f;
    float aimbotSmooth  = 3.f;
    int   aimbotBone    = 0; // 0 nearest 1 head 2 body
    int   aimbotHitboxMask = 1; // 1=Head, 2=Body, 4=Legs, 8=Arms (по умолчанию только голова)
    float aimbotRcs     = 0.f;
    bool  aimbotRcsAuto = false;
    float aimbotTargetSwitchDelay = 0.f;

    // ---- Triggerbot ----
    struct TriggerWeaponCfg {
        bool  enabled      = false;
        bool  useAim       = false;
        bool  sticky       = false;
        float delayBeforeMs= 0.f;
        float delayAfterMs = 50.f;
    };
    static constexpr int kTrigWeaponCount = 12;
    // 0 pistols 1 ak 2 famas 3 galil 4 m249 5 m4a4 6 negev 7 m4a1s 8 awp 9 ssg 10 mp9 11 nova
    TriggerWeaponCfg triggerWeapons[kTrigWeaponCount]{};
    int   triggerSelected      = 1;
    bool  triggerMaster        = false;
    int   triggerHitboxMask    = 1; // bitmask: 1=Head 2=Body 4=Legs 8=Arms
    TriggerWeaponCfg triggerClipboard{};
    bool  triggerClipboardValid= false;

    // ---- Контроль отдачи (RCS) — per weapon ----
    struct RcsCfg {
        bool  enabled      = false;
        float strengthX    = 50.f;  // горизонталь 0..100
        float strengthY    = 100.f; // вертикаль   0..100
    };
    static constexpr int kRcsWeaponCount = 12; // same indexing as trigger
    RcsCfg rcsWeapons[kRcsWeaponCount]{};
    int    rcsSelected = 1; // mirrors triggerSelected by default

    bool  bhop          = false;
    bool  autoStrafe    = false;  // А-D автострейф в воздухе
    bool  autoStop      = false;  // легитный автостоп при аиме
    bool  radarHack     = false;
    bool  noFlash       = false;

    // ---- Per-module binds (0 = always on when feature enabled) ----
    // Rule: enabled && (key==0 || key held) → active
    int   bindEsp       = 0;
    int   bindChams     = 0;
    int   bindAimbot    = 0; // mirrors aimbotKey if set; 0 = hold aimbotKey only when aiming
    int   bindTrigger   = 0;
    int   bindBhop      = 0;
    int   bindRadar     = 0;
    int   bindNoFlash   = 0;
    int   bindGrenadeTraj = 0;
    int   bindSoundEsp  = 0;

    // world visuals / weather
    bool  fxRain        = false;
    bool  fxSnow        = false;
    bool  fxSparks      = false;
    bool  fxKillAnim    = true;   // кастомная анимация убийства
    float fxIntensity   = 0.65f;
    // default = natural look (rain translucent blue-grey, snow white, sparks warm)
    float fxRainColor[4]   = { 0.55f, 0.65f, 0.85f, 0.55f };
    float fxSnowColor[4]   = { 0.95f, 0.97f, 1.00f, 0.90f };
    float fxSparksColor[4] = { 1.00f, 0.70f, 0.25f, 0.85f };
    float fxKillColor[4]   = { 0.95f, 0.25f, 0.20f, 0.85f };

    // Sound ESP — footprint pulse when enemy moves
    bool  soundEsp           = false;
    bool  soundEspChamsBurst = true;   // temp chams while footsteps
    float soundEspColor[4]   = { 0.25f, 0.85f, 1.00f, 0.85f };
    float soundEspMaxDist    = 1200.f; // units
    float soundEspMinSpeed   = 40.f;   // units/s to count as step
    float soundEspRadius     = 28.f;   // base ring radius px at near

    // extra visuals
    bool  hitmarker         = true;
    bool  hitmarkerSound    = false;
    bool  crosshairCustom   = false;
    float crosshairColor[4] = { 0.f, 1.f, 0.4f, 1.f };
    float crosshairSize     = 6.f;
    float crosshairGap      = 3.f;
    float crosshairThick    = 1.6f;
    bool  spectatorList     = false;
    bool  grenadeTrajectory = false;
    bool  bombTimer         = true;
    bool  sniperCrosshair   = true;

    bool  skinChanger   = false;
    bool  knifeChanger  = false;

    int   lang          = 0; // 0=RU 1=EN
    int   activeTab     = 0; // 0=Aimbot 1=Visual 2=Misc 3=Inventory 4=Settings
    int   visualSubTab  = 0; // 0=enemies 1=chams 2=weapons 3=world 4=HUD

    bool  hudEnabled    = false;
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
    void DrawNewFeatures();
    void DrawHudPanel(bool ru);
    void DrawEspPreview(bool ru);
    void DrawTabRcs(bool ru);
    void DrawTabMisc(bool ru);
    void DrawTabInventory(bool ru);
    void DrawTabSettings(bool ru);
    bool PassSearch(const char* label) const;
    bool CompactColorEdit(const char* label, float col[4]);
    bool ToggleSwitch(const char* label, bool* v);
    bool ToggleRow(const char* label, bool* v, float* color = nullptr);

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

    bool   themeApplied_ = false;
    bool   lastDark_     = true;
    bool   menuWasOpen_  = false;
    bool   cursorWasVisible_ = true; // cursor state before menu open

    public:
    	ImFont* fontBody_  = nullptr;
    	ImFont* fontBold_  = nullptr;
    	ImFont* fontTitle_ = nullptr;
    	ImFont* fontIcons_ = nullptr;
    private:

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
