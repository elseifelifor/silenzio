#pragma once
// Silenzio - Gui/OverlayWidgets.h : self-contained overlay widgets
// (velocity graph + overlay radar, ported from the reference project).
//
// The module owns all runtime state internally (single overlay instance):
//   - velocity: horizontal local speed ring buffer sampled at a fixed rate
//   - radar:    cached alive players relative to the local player, projected
//               with the view-matrix right vector (or world axes when no_rotate)
//
// Render-thread usage:
//   Silenzio::OverlayWidgets::Config wcfg = ...;              // mapped from OverlayConfig
//   Silenzio::OverlayWidgets::DragState wdrag;                // persistent (static / member)
//   Silenzio::OverlayWidgets::Update(dt, g_proc, g_clientBase, entityList,
//                                    g_esp.LocalPawn(), g_offs, g_esp, wcfg);
//   bool moved = Silenzio::OverlayWidgets::Draw(ImGui::GetBackgroundDrawList(),
//                                   W, H, g_esp, wcfg, rc.showMenu, wdrag,
//                                   menuRectX, menuRectY, menuRectW, menuRectH);
//   if (moved) { rc.velocityPosX = wcfg.velocityPosX; ... }   // persist positions
//
// Dragging only works while menuOpen is true; positions are clamped to the
// screen and written back into Config (Draw returns true when they changed).
// Pass the menu's screen rectangle so clicks on the open menu never start a drag
// underneath it (0 size disables that guard).

#include <cstdint>

struct ImDrawList;

namespace Silenzio {

namespace Memory { class Process; }
struct Offsets;
class EspSystem;

namespace OverlayWidgets {

struct Config {
    // ---- Velocity graph ----
    bool  velocityEnabled      = false;
    int   velocitySampleRate   = 35;     // samples per second (clamped 5..120)
    float velocitySampleLength = 5.f;    // seconds shown (clamped 1..30)
    float velocitySizeW        = 400.f;
    float velocitySizeH        = 100.f;
    float velocityPosX         = 40.f;
    float velocityPosY         = 40.f;
    float velocityColor[4]     = { 26.f / 255.f, 199.f / 255.f, 189.f / 255.f, 1.f };
    float velocityFillColor[4] = { 26.f / 255.f, 199.f / 255.f, 189.f / 255.f, 0.18f };
    float velocityTextColor[4] = { 0.93f, 0.95f, 0.96f, 1.f };

    // ---- Overlay radar ----
    bool  radarEnabled    = false;
    bool  radarNoRotate   = false;       // true: world axes; false: rotate with view
    bool  radarShowTeam   = true;        // draw teammates (green) next to enemies (red)
    float radarRange      = 2000.f;      // world units from the local player to the rim
    float radarSizeW      = 200.f;
    float radarSizeH      = 200.f;
    float radarPosX       = 300.f;
    float radarPosY       = 40.f;
    float radarEnemyColor[4] = { 0.88f, 0.24f, 0.24f, 1.f };
    float radarTeamColor[4]  = { 0.22f, 0.86f, 0.40f, 1.f };
    float radarSelfColor[4]  = { 0.42f, 0.72f, 1.f, 1.f };

    // Shared UI colours.
    float accentColor[4] = { 26.f / 255.f, 199.f / 255.f, 189.f / 255.f, 1.f };
};

// Caller-owned drag state (keep one instance alive across frames).
// active: -1 = none, 0 = velocity graph, 1 = radar.
struct DragState {
    int   active = -1;
    float offX   = 0.f;
    float offY   = 0.f;
};

// Clears all cached runtime state (call on detach / map change).
void Reset();

// Per-frame sample update. Reads local velocity / health / team and scans the
// entity list for alive players (both teams) into the radar cache.
// cfg only gates the work and supplies sample rate/length; defaults to Config{}.
void Update(float dt,
            const Memory::Process& proc,
            uintptr_t clientBase,
            uintptr_t entityList,
            uintptr_t localPawn,
            const Offsets& offs,
            const EspSystem& esp,
            const Config& cfg = Config{});

// Draws enabled widgets into dl and handles dragging while menuOpen.
// Returns true when a widget position in cfg changed (needs saving/syncing).
// menuX/Y/W/H is the open menu rectangle to ignore for drag starts (optional).
bool Draw(ImDrawList* dl,
          int W, int H,
          const EspSystem& esp,
          Config& cfg,
          bool menuOpen,
          DragState& drag,
          float menuX = 0.f, float menuY = 0.f,
          float menuW = 0.f, float menuH = 0.f);

// ---- diagnostics / small accessors ----
float CurrentSpeed();   // floored horizontal speed in game units/s
bool  LocalAlive();     // local player alive as of the last Update
int   RadarDotCount();  // cached alive player dots (excluding the local player)

} // namespace OverlayWidgets
} // namespace Silenzio
