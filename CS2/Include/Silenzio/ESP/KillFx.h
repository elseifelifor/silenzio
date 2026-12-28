#pragma once
// Silenzio - ESP/KillFx.h : overlay-only kill finishers, hitmarkers and self auras.
//
// Ported from the reference project's KillEffect (overlay StrikeKind finishers),
// HitEffects (hit/kill event detection) and Overlays::RenderStrikes / RenderHitmarkers /
// RenderSelfAura. Self-contained: memory reads + ImGui draw list only, no game writes,
// no particle systems, no extra assets/fonts.
//
// Integration:
//   KillFx::Update(g_esp, dt, &g_proc, g_clientBase, &g_offs);   // every frame after g_esp.Update()
//   KillFx::Draw(drawList, W, H, g_esp.ViewMatrix(), cfg);       // every frame in the render pass
//   KillFx::Reset();                                             // detach / round reset

#include <cstdint>
#include <vector>

#include "Silenzio/ESP/ESP.h"

namespace Silenzio {
namespace KillFx {

// Order matches the reference menu (KillEffect.cpp EFFECTS[]).
enum class Effect : int {
    Ashes = 0,
    Explosion,
    Blood,
    Electric,
    Zeus,
    Singularity,
    Shatter,
    Glitch,
    Ascend,
    Frost,
    Slash,
    Pixels,
    Meteor,
    Tornado,
    TvOff,
    Supernova,
    NoGravity,
    Count
};

// Overlay finisher kinds. The twelve reference values keep their original numeric ids;
// the four particle effects and "No gravity" get overlay approximations of their own.
enum class StrikeKind : int {
    Ashes = 100,
    Explosion = 101,
    Blood = 102,
    Electric = 103,
    NoGravity = 104,

    Zeus = 1,
    Singularity = 2,
    Shatter = 3,
    Glitch = 4,
    Ascend = 5,
    Frost = 7,
    Slash = 8,
    Pixels = 10,
    Meteor = 11,
    Tornado = 12,
    TvOff = 13,
    Supernova = 14
};

// Self-effect order matches the reference menu (KillEffect.cpp SELF_EFFECTS[]).
// Reference names 0 and 1 (Electric, Ashes) are particle effects there; here they
// are approximated as small overlay auras around the local body.
enum class SelfEffect : int {
    Electric = 0,
    Ashes,
    Storm,
    Void,
    Halo,
    Frost,
    Rings,
    Fireflies,
    Sakura,
    Blades,
    Matrix,
    Shield,
    Trail,
    Count
};

constexpr int kEffectCount = static_cast<int>(Effect::Count);
constexpr int kSelfEffectCount = static_cast<int>(SelfEffect::Count);

struct Config {
    bool  killEffectsEnabled = false;
    int   killEffectIndex    = 0;      // 0 .. kEffectCount-1, see Names()
    float gravity            = 0.25f;  // -1..1, overlay-visual only (No gravity float speed)
    bool  hitCrosshair       = true;
    bool  hitWorld           = true;
    bool  hitDamage          = true;
    float hitDuration        = 0.45f;  // seconds, clamped to 0.1..2.0 when drawing
    float hitSize            = 10.f;   // pixels, length of a hitmarker arm
    float hitColor[4]        = { 1.f, 1.f, 1.f, 1.f };
    float killColor[4]       = { 1.f, 0.25f, 0.25f, 1.f };
    bool  selfEffectEnabled  = false;
    int   selfEffectIndex    = 0;      // 0 .. kSelfEffectCount-1, see SelfNames()
};

// Effect name list in reference order:
// Ashes, Explosion, Blood, Electric, Zeus, Singularity, Shatter, Glitch, Ascend,
// Frost, Slash, Pixels, Meteor, Tornado, TV Off, Supernova, No gravity.
const std::vector<const char*>& Names();
const char* Name(int effectIndex);

// Self-effect names in reference order:
// Electric, Ashes, Storm, Void, Halo, Frost, Rings, Fireflies, Sakura, Blades,
// Matrix, Shield, Trail.
const std::vector<const char*>& SelfNames();
const char* SelfName(int selfEffectIndex);

StrikeKind KindForEffect(int effectIndex);
float Duration(StrikeKind kind);
float DurationForEffect(int effectIndex);
bool Floats(int effectIndex); // true for "No gravity"

// Tracks health drops, hit/kill counters (safe reads with health-drop fallback) and the
// last seen world body (center, feet, bones) of every alive enemy. Never writes memory.
void Update(const EspSystem& esp,
            float dt,
            const Memory::Process* proc,
            uintptr_t clientBase,
            const Silenzio::Offsets* offs);

// Draws active kill finishers, hitmarkers and (optionally) the self aura.
void Draw(ImDrawList* dl,
          int W, int H,
          const Matrix4x4& view,
          const Config& cfg);

// Clears every tracked enemy, active strike, hitmarker and self-aura trail.
void Reset();

} // namespace KillFx
} // namespace Silenzio
