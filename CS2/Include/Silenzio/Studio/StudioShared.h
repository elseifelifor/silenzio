#pragma once
// Silenzio - Studio/StudioShared.h : contracts shared by the studio UI shell,
// the per-feature scene renderers and the per-feature inspectors.
//
// Ownership map:
//   StudioUi.cpp                 layout, list, viewport chrome, helpers (DrawPage, RenderStage, ...)
//   StudioDispatch.cpp           DrawScene / DrawInspector / ResetFeature switches
//   StudioScenesCombat.cpp       DrawAimScene / DrawTriggerScene / DrawRcsScene
//   StudioInspectorsCombat.cpp   InspectAim / InspectTrigger / InspectRcs + Reset*
//   StudioScenesVisual.cpp       DrawEspScene / DrawChamsScene / DrawSoundScene / DrawGrenadeScene
//   StudioInspectorsVisual.cpp   InspectEsp / InspectChams / InspectSound / InspectGrenade + Reset*
//   StudioScenesMisc.cpp         DrawWorldScene / DrawHudScene / DrawMovementScene / DrawKnifeScene
//                                / DrawZeusScene / DrawRadarScene / DrawSkinsScene
//   StudioInspectorsMisc.cpp     InspectWorld / InspectHud / InspectMovement / InspectKnife / InspectZeus
//                                / InspectRadar / InspectSkins + Reset*
//
// Every scene is drawn inside the canvas rectangle f.vp (screen pixels). A scene
// must call RenderStage(f) first, then paint overlays with f.host.windowDrawList().

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Silenzio/Config/ConfigManager.h"
#include "Silenzio/Config/TrustedMode.h"
#include "Silenzio/Config/WeaponProfiles.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Gui/Preview3D.h"
#include "Silenzio/Gui/Preview3D_ImGui.h"
#include "Silenzio/Input/KeyBind.h"
#include "Silenzio/Input/KeyName.h"
#include "Silenzio/Studio/FeatureCatalog.h"

namespace Silenzio {
namespace Studio {

// Thin facade over Renderer helpers so scenes/inspectors never touch private
// Renderer state directly (Renderer declares `friend struct Studio::Host`).
struct Host {
    Renderer*      r = nullptr;
    OverlayConfig* cfg = nullptr;
    bool           ru = false;
    float          gs = 1.f;

    bool Toggle(const char* label, bool* v, float* color = nullptr,
                KeyBind* bind = nullptr, bool compact = false) const {
        return r->ToggleRow(label, v, color, bind, ru, compact);
    }
    bool SliderF(const char* label, float* v, float mn, float mx,
                 const char* fmt = "%.2f") const {
        return r->MinimalSliderFloat(label, v, mn, mx, fmt);
    }
    bool SliderI(const char* label, int* v, int mn, int mx,
                 const char* fmt = "%d") const {
        return r->MinimalSliderInt(label, v, mn, mx, fmt);
    }
    bool ColorEdit(const char* label, float col[4]) const {
        return r->CompactColorEdit(label, col);
    }
    void WeaponSelector(const char* id, int* selected, float width) const {
        r->DrawWeaponSelector(id, selected, ru, width);
    }
    ID3D11Device*        device() const { return r->Device(); }
    ID3D11DeviceContext* ctx()    const { return r->Ctx(); }
    bool  Dark() const { return cfg->darkTheme; }
    float AccentR() const { return cfg->accentColor[0]; }
    float AccentG() const { return cfg->accentColor[1]; }
    float AccentB() const { return cfg->accentColor[2]; }
    ImDrawList* dl() const { return ImGui::GetWindowDrawList(); }
};

inline const char* TR(const Host& h, const char* ru, const char* en) {
    return h.ru ? ru : en;
}

inline ImU32 StudioCol(const float c[4], float alphaMul = 1.f) {
    const float a = std::clamp(c[3] * alphaMul, 0.f, 1.f);
    return IM_COL32(static_cast<int>(std::clamp(c[0], 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(c[1], 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(c[2], 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(a * 255.f + 0.5f));
}

inline ImU32 StudioCol(float r, float g, float b, float a = 1.f) {
    return IM_COL32(static_cast<int>(std::clamp(r, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(g, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(b, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(a, 0.f, 1.f) * 255.f + 0.5f));
}

// Session-only state of the studio page (never serialized into OverlayConfig).
struct StudioPlayer {
    bool  playing = true;
    float speed = 1.f;
    float time = 0.f;      // seconds, 0..duration
    float duration = 3.f;

    void advance(float dt) {
        if (!playing || duration <= 1e-4f) return;
        time += dt * speed;
        if (time >= duration) time = std::fmod(time, duration);
        if (time < 0.f) time = 0.f;
    }
    void restart() { time = 0.f; }
};

struct Viewport {
    float x = 0.f, y = 0.f, w = 1.f, h = 1.f; // screen pixels of the 3D canvas
};

struct StudioUiState {
    int           selected = FeatureAim;
    StudioPlayer  player;
    // Orbit camera mirrors p3d::Stage; UI applies it every frame.
    float camYaw = 0.55f;
    float camPitch = 0.14f;
    float camDist = 5.2f;
    float camTargetY = 0.90f;
    // Feature-specific demo controls edited from the inspector (not cfg).
    int   demoType = 0;       // e.g. grenade type index
    float demoA = 0.f;        // e.g. throw yaw in degrees
    float demoB = 0.f;        // e.g. throw pitch in degrees
    float demoStrength = 1.f; // throw strength 0..1
    bool  listCompact = false;
};

struct SceneFrame {
    Host&                    host;
    OverlayConfig&           cfg;
    p3d::Stage&              stage;
    p3d::D3D11PreviewTexture& tex;
    const Viewport&          vp;
    StudioPlayer&            player;
    StudioUiState&           ui;
    float                    t = 0.f; // current demo time in seconds (player.time)
    float                    dt = 0.f;
    bool                     ru = false;
    float                    gs = 1.f;
};

// ---------------------------------------------------------------------------
// Page + helpers implemented in StudioUi.cpp
// ---------------------------------------------------------------------------

// Draws the whole studio page inside the current ImGui window (the menu's
// content child). Owns the stage, the texture and the session state.
void DrawPage(Renderer& r, bool ru);

// Access to the studio's session state (used by DrawScene / search jump).
StudioUiState& UiState();
// Selects a feature page (no-op if out of range). Resets player/camera/actor.
void SelectFeature(int featureId);

// Widgets used by inspectors (consistent with the rest of the menu).
void SubHeader(const char* label);
void HintText(const char* text);
// Pill buttons: labels[count], writes selected index into *value.
bool ChipRow(const Host& h, const char* id, int* value, const char* const* labels,
             int count, float height = 26.f);
// Accent button (accent=true) or neutral button.
bool StudioButton(const Host& h, const char* label, bool accent, float height = 0.f);

// Renders the stage into f.tex (resizing the stage to the canvas, capped for
// CPU cost) and draws the texture into f.vp. Returns true when a texture was
// drawn. Call this first in every scene.
bool RenderStage(SceneFrame& f);

// Stage pixel -> screen pixel mapping for the current canvas.
ImVec2 StageToScreen(const SceneFrame& f, float sx, float sy);
// Screen pixels per stage pixel (for scaling line widths/radii).
float StageScale(const SceneFrame& f);
// Project a world point into screen pixels. Returns false when behind the
// camera or outside the stage rectangle.
bool ProjectWorld(const SceneFrame& f, float wx, float wy, float wz, ImVec2& out,
                  float* depth = nullptr);
// Convenience: polylines / circles in world space (ground circles etc.).
void DrawWorldPolyline(const SceneFrame& f, const float (*pts)[3], int count,
                       ImU32 col, float thickness, bool closed = false);
void DrawGroundCircle(const SceneFrame& f, float cx, float cy, float cz, float radius,
                      ImU32 col, float thickness, int segments = 40);
void DrawGroundDisc(const SceneFrame& f, float cx, float cy, float cz, float radius,
                    ImU32 col, int segments = 40);

// ---------------------------------------------------------------------------
// Dispatch implemented in StudioDispatch.cpp
// ---------------------------------------------------------------------------
void DrawScene(FeatureId id, SceneFrame& f);
void DrawInspector(FeatureId id, Host& h);
void ResetFeature(FeatureId id, OverlayConfig& cfg);

// ---------------------------------------------------------------------------
// Scenes (StudioScenesCombat.cpp / StudioScenesVisual.cpp / StudioScenesMisc.cpp)
// ---------------------------------------------------------------------------
void DrawAimScene(SceneFrame& f);
void DrawTriggerScene(SceneFrame& f);
void DrawRcsScene(SceneFrame& f);
void DrawEspScene(SceneFrame& f);
void DrawChamsScene(SceneFrame& f);
void DrawSoundScene(SceneFrame& f);
void DrawGrenadeScene(SceneFrame& f);
void DrawWorldScene(SceneFrame& f);
void DrawHudScene(SceneFrame& f);
void DrawMovementScene(SceneFrame& f);
void DrawKnifeScene(SceneFrame& f);
void DrawZeusScene(SceneFrame& f);
void DrawRadarScene(SceneFrame& f);
void DrawSkinsScene(SceneFrame& f);

// ---------------------------------------------------------------------------
// Inspectors + per-feature reset (StudioInspectorsCombat.cpp / Visual / Misc)
// ---------------------------------------------------------------------------
void InspectAim(Host& h);
void InspectTrigger(Host& h);
void InspectRcs(Host& h);
void InspectEsp(Host& h);
void InspectChams(Host& h);
void InspectSound(Host& h);
void InspectGrenade(Host& h);
void InspectWorld(Host& h);
void InspectHud(Host& h);
void InspectMovement(Host& h);
void InspectKnife(Host& h);
void InspectZeus(Host& h);
void InspectRadar(Host& h);
void InspectSkins(Host& h);

void ResetAim(OverlayConfig& cfg);
void ResetTrigger(OverlayConfig& cfg);
void ResetRcs(OverlayConfig& cfg);
void ResetEsp(OverlayConfig& cfg);
void ResetChams(OverlayConfig& cfg);
void ResetSound(OverlayConfig& cfg);
void ResetGrenade(OverlayConfig& cfg);
void ResetWorld(OverlayConfig& cfg);
void ResetHud(OverlayConfig& cfg);
void ResetMovement(OverlayConfig& cfg);
void ResetKnife(OverlayConfig& cfg);
void ResetZeus(OverlayConfig& cfg);
void ResetRadar(OverlayConfig& cfg);
void ResetSkins(OverlayConfig& cfg);

} // namespace Studio
} // namespace Silenzio
