#include "Silenzio/Studio/StudioShared.h"

#include <cstdint>

namespace Silenzio {
namespace Studio {

namespace {

constexpr float kPi      = 3.14159265358979f;
constexpr float kHalfPi  = kPi * 0.5f;
constexpr float kDeg2Rad = kPi / 180.f;

// Stage vertical FOV is 34 degrees (Preview3D.cpp: focal = 0.5*H / tan(17 deg)).
constexpr float kStageHalfFovRad = 17.f * kDeg2Rad;

// Shared studio scale for hitbox "units": 1 unit = 0.018 m on the 1.72 m
// mannequin, so the default 4-unit head radius is ~7 cm and reads clearly on
// screen while staying visually proportional to the body.
constexpr float kHitUnitToMetres = 0.018f;

constexpr int kRcsBullets = 30;

inline ImVec2 CanvasCentre(const SceneFrame& f) {
    return ImVec2(f.vp.x + f.vp.w * 0.5f, f.vp.y + f.vp.h * 0.5f);
}

inline float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

inline float Smooth01(float u) {
    u = Clamp01(u);
    return u * u * (3.f - 2.f * u);
}

inline float ScreenFocalPx(const SceneFrame& f) {
    return 0.5f * f.vp.h / std::tan(kStageHalfFovRad);
}

// Radius in screen pixels of an aimbot FOV cone (half-angle `fovDeg`).
float FovRadiusPx(const SceneFrame& f, float fovDeg) {
    const float deg = std::clamp(fovDeg, 0.5f, 30.f);
    return ScreenFocalPx(f) * std::tan(deg * 0.5f * kDeg2Rad);
}

// Projected rig anchor in screen pixels (plus optional view depth in metres).
bool AnchorScreen(const SceneFrame& f, int anchorIdx, ImVec2& out, float* depth = nullptr) {
    p3d::StagePoint p;
    if (!f.stage.anchor(anchorIdx, p)) return false;
    return ProjectWorld(f, p.x, p.y, p.z, out, depth);
}

// World radius (metres) -> screen pixels at the given view depth.
float RadiusPx(const SceneFrame& f, float depth, float radiusMetres) {
    if (depth <= 1e-3f) return 0.f;
    return ScreenFocalPx(f) * radiusMetres / depth;
}

int EditedWeapon(const OverlayConfig& cfg) {
    return WeaponProfiles::IsSelectableProfile(cfg.weaponSelected)
        ? cfg.weaponSelected
        : WeaponProfiles::SanitizeSelectedProfile(cfg.weaponSelected);
}

inline ImU32 Accent(const SceneFrame& f, float a) {
    return StudioCol(f.cfg.accentColor, Clamp01(a));
}
inline ImU32 White(float a)  { return StudioCol(1.f, 1.f, 1.f, Clamp01(a)); }
inline ImU32 Danger(float a) { return StudioCol(0.95f, 0.34f, 0.32f, Clamp01(a)); }
inline ImU32 Amber(float a)  { return StudioCol(1.f, 0.78f, 0.36f, Clamp01(a)); }

// Clips every overlay to the canvas rectangle for the lifetime of the guard.
struct CanvasClip {
    ImDrawList* dl = nullptr;
    CanvasClip(ImDrawList* d, const SceneFrame& f) : dl(d) {
        dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    }
    ~CanvasClip() { dl->PopClipRect(); }
    CanvasClip(const CanvasClip&) = delete;
    CanvasClip& operator=(const CanvasClip&) = delete;
};

void TextSh(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text, float gs, float shadowA) {
    if (!text || !text[0]) return;
    dl->AddText(ImVec2(pos.x + gs, pos.y + gs), StudioCol(0.f, 0.f, 0.f, Clamp01(shadowA)), text);
    dl->AddText(pos, col, text);
}

void TextCentreSh(ImDrawList* dl, ImVec2 centre, ImU32 col, const char* text, float gs, float shadowA) {
    if (!text || !text[0]) return;
    const ImVec2 ts = ImGui::CalcTextSize(text);
    TextSh(dl, ImVec2(centre.x - ts.x * 0.5f, centre.y - ts.y * 0.5f), col, text, gs, shadowA);
}

void DashedLine(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thick, float dash, float gap) {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    const float ux = dx / len;
    const float uy = dy / len;
    for (float d = 0.f; d < len; d += dash + gap) {
        const float e = std::min(d + dash, len);
        dl->AddLine(ImVec2(a.x + ux * d, a.y + uy * d), ImVec2(a.x + ux * e, a.y + uy * e), col, thick);
    }
}

// Studio crosshair: ring + four outer tick marks + centre dot.
void DrawCrosshair(ImDrawList* dl, ImVec2 p, float gs, ImU32 col, float radius, float thick, bool dot) {
    const float r = radius;
    const float t0 = r + 2.f * gs;
    const float t1 = t0 + 6.f * gs;
    dl->AddCircle(p, r, col, 28, thick);
    dl->AddLine(ImVec2(p.x, p.y - t1), ImVec2(p.x, p.y - t0), col, thick);
    dl->AddLine(ImVec2(p.x, p.y + t0), ImVec2(p.x, p.y + t1), col, thick);
    dl->AddLine(ImVec2(p.x - t1, p.y), ImVec2(p.x - t0, p.y), col, thick);
    dl->AddLine(ImVec2(p.x + t0, p.y), ImVec2(p.x + t1, p.y), col, thick);
    if (dot) dl->AddCircleFilled(p, std::max(1.4f, 0.20f * r), col, 12);
}

// Flowing row of HUD pills (wraps inside [left, right]).
struct ChipFlow {
    ImDrawList* dl = nullptr;
    float left = 0.f, right = 0.f, x = 0.f, y = 0.f;
    float gs = 1.f, gap = 5.f, padY = 6.f;

    void Add(const char* text, ImU32 bg, ImU32 fg, ImU32 border) {
        if (!text || !text[0]) return;
        const ImVec2 ts = ImGui::CalcTextSize(text);
        const float padX = 8.f * gs;
        const float w = ts.x + padX * 2.f;
        const float h = ts.y + padY * gs;
        if (x > left && x + w > right) {
            x = left;
            y += h + gap;
        }
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), bg, h * 0.5f);
        if ((border >> 24) != 0)
            dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), border, h * 0.5f, 0, 1.f * gs);
        dl->AddText(ImVec2(x + padX, y + padY * 0.5f * gs), fg, text);
        x += w + gap;
    }
};

ChipFlow MakeFlow(ImDrawList* dl, const SceneFrame& f, float top, float gs) {
    ChipFlow fl;
    fl.dl = dl;
    fl.left = f.vp.x + 12.f * gs;
    fl.x = fl.left;
    fl.right = f.vp.x + f.vp.w - 12.f * gs;
    fl.y = top;
    fl.gs = gs;
    fl.gap = 5.f * gs;
    fl.padY = 6.f;
    return fl;
}

inline ImU32 ChipBg(float alpha) { return StudioCol(0.02f, 0.04f, 0.04f, 0.62f * alpha); }

// ---------------------------------------------------------------------------
// Hitbox highlights (shared by Aimbot and Triggerbot)
// ---------------------------------------------------------------------------

// radiusUnits is in the same "units" as OverlayConfig::hit*Radius.
void DrawHitboxRing(const SceneFrame& f, int anchorIdx, float radiusUnits, int bit, int mask,
                    int activeAnchor, float alpha) {
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool included = (mask & bit) != 0;
    ImVec2 p;
    float depth = 0.f;
    if (!AnchorScreen(f, anchorIdx, p, &depth)) return;
    const float r = RadiusPx(f, depth, std::max(0.5f, radiusUnits) * kHitUnitToMetres);
    if (r < 1.f) return;
    const bool active = included && anchorIdx == activeAnchor;
    if (included) {
        dl->AddCircleFilled(p, r, Accent(f, (active ? 0.20f : 0.09f) * alpha), 40);
        dl->AddCircle(p, r, Accent(f, (active ? 1.f : 0.78f) * alpha), 40, (active ? 2.4f : 1.6f) * gs);
        if (active) dl->AddCircle(p, r + 3.f * gs, Accent(f, 0.35f * alpha), 40, 1.2f * gs);
    } else {
        dl->AddCircle(p, r, White(0.15f * alpha), 32, 1.f * gs);
    }
}

void DrawHitboxes(const SceneFrame& f, int mask, int activeAnchor, float alpha) {
    const OverlayConfig& cfg = f.cfg;
    DrawHitboxRing(f, 4, cfg.hitHeadRadius, 1, mask, activeAnchor, alpha);
    DrawHitboxRing(f, 2, cfg.hitBodyRadius, 2, mask, activeAnchor, alpha);
    DrawHitboxRing(f, 12, cfg.hitLegsRadius, 4, mask, activeAnchor, alpha);
    DrawHitboxRing(f, 15, cfg.hitLegsRadius, 4, mask, activeAnchor, alpha);
    DrawHitboxRing(f, 6, cfg.hitArmsRadius, 8, mask, activeAnchor, alpha);
    DrawHitboxRing(f, 9, cfg.hitArmsRadius, 8, mask, activeAnchor, alpha);
}

void AppendPart(char* out, size_t n, const char* s) {
    const size_t len = std::strlen(out);
    if (len + 1 >= n) return;
    std::snprintf(out + len, n - len, "%s%s", len ? ", " : "", s);
}

void MaskToString(int mask, bool ru, char* out, size_t n) {
    if (!out || n == 0) return;
    out[0] = 0;
    if (mask & 1) AppendPart(out, n, ru ? "голова" : "head");
    if (mask & 2) AppendPart(out, n, ru ? "тело" : "body");
    if (mask & 4) AppendPart(out, n, ru ? "ноги" : "legs");
    if (mask & 8) AppendPart(out, n, ru ? "руки" : "arms");
    if (!out[0]) std::snprintf(out, n, "%s", ru ? "нет" : "none");
}

void DrawLegendLines(ImDrawList* dl, const SceneFrame& f, const char* l1, const char* l2, float alpha) {
    const float gs = f.gs;
    const float lineH = ImGui::GetTextLineHeight();
    const ImVec2 pos(f.vp.x + 12.f * gs, f.vp.y + f.vp.h - (2.f * lineH + 18.f * gs));
    TextSh(dl, pos, White(0.86f * alpha), l1, gs, 0.55f * alpha);
    TextSh(dl, ImVec2(pos.x, pos.y + lineH + 3.f * gs), White(0.66f * alpha), l2, gs, 0.55f * alpha);
}

// Deterministic hash -> [0, 1) used by the RCS per-frame jitter.
float Hash01(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

} // namespace

// ---------------------------------------------------------------------------
// Aimbot scene
// ---------------------------------------------------------------------------

void DrawAimScene(SceneFrame& f) {
    RenderStage(f);
    OverlayConfig& cfg = f.cfg;
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool enabled = cfg.aimbotEnabled;
    const float alpha = enabled ? 1.f : 0.40f;
    const float dur = std::max(0.4f, f.player.duration);
    const float t = std::clamp(f.t, 0.f, dur);

    // The held weapon's profile drives the runtime; when no valid profile is
    // selected fall back to the top-level editing defaults.
    const bool hasWeapon = WeaponProfiles::IsSelectableProfile(cfg.weaponSelected);
    const int widx = EditedWeapon(cfg);
    const auto& aw = cfg.aimWeapons[widx];
    const float fovDeg  = hasWeapon ? aw.fov : cfg.aimbotFov;
    const float smooth  = hasWeapon ? aw.smooth : cfg.aimbotSmooth;
    const int   mask    = hasWeapon ? aw.hitboxMask : cfg.aimbotHitboxMask;
    const float swDelay = hasWeapon ? aw.targetSwitchDelay : cfg.aimbotTargetSwitchDelay;

    CanvasClip clip(dl, f);
    const ImVec2 c = CanvasCentre(f);
    const float fovPx = FovRadiusPx(f, fovDeg);

    // Target bone: 0 "nearest" picks whichever of head / chest projects closer
    // to the canvas centre; 1 = head; 2 = chest.
    int targetAnchor = 2;
    if (cfg.aimbotBone == 1) {
        targetAnchor = 4;
    } else if (cfg.aimbotBone == 2) {
        targetAnchor = 2;
    } else {
        ImVec2 ph, pc;
        const bool hh = AnchorScreen(f, 4, ph);
        const bool hc = AnchorScreen(f, 2, pc);
        if (hh && hc) {
            const float dh = (ph.x - c.x) * (ph.x - c.x) + (ph.y - c.y) * (ph.y - c.y);
            const float dc = (pc.x - c.x) * (pc.x - c.x) + (pc.y - c.y) * (pc.y - c.y);
            targetAnchor = (dh <= dc) ? 4 : 2;
        } else if (hh) {
            targetAnchor = 4;
        }
    }

    DrawHitboxes(f, mask, targetAnchor, alpha);

    ImVec2 target = c;
    float targetDepth = 4.f;
    if (!AnchorScreen(f, targetAnchor, target, &targetDepth)) {
        target = c;
        targetDepth = 4.f;
    }
    float targetUnits = cfg.hitBodyRadius;
    if (targetAnchor == 4) targetUnits = cfg.hitHeadRadius;
    else if (targetAnchor == 2) targetUnits = cfg.hitBodyRadius;
    const float targetRPx = RadiusPx(f, targetDepth, std::max(0.5f, targetUnits) * kHitUnitToMetres);

    // Timing: idle 0..0.35 s, move 0.35..0.35+moveDur, hold until restart.
    // moveDur grows with smoothness (higher smooth = slower approach).
    const float idle = 0.35f;
    const float maxMove = std::max(0.25f, dur - idle - 0.20f);
    const float moveDur = std::min(0.25f + 0.35f * std::clamp(smooth, 0.5f, 10.f), maxMove);
    const float u = (t <= idle) ? 0.f : (t - idle) / moveDur;
    const bool locked = t >= idle + moveDur;
    const float ease = Smooth01(u);

    // Start 22% of the FOV radius to the upper-left of the target, with a small
    // floor so the approach stays visible at narrow FOVs (5 deg -> ~32 px radius).
    const float off = std::max(0.22f * fovPx, 26.f * gs);
    const ImVec2 start(target.x - off * 0.70710678f, target.y - off * 0.70710678f);
    const ImVec2 aim(start.x + (target.x - start.x) * ease,
                     start.y + (target.y - start.y) * ease);

    // FOV circle around the canvas centre (bright when "Draw FOV" is on).
    if (cfg.aimbotDrawFov) {
        dl->AddCircleFilled(c, fovPx, Accent(f, 0.05f * alpha), 64);
        dl->AddCircle(c, fovPx, Accent(f, 0.85f * alpha), 64, 1.8f * gs);
        dl->AddCircle(c, fovPx + 4.f * gs, White(0.16f * alpha), 64, 1.f * gs);
    } else {
        dl->AddCircle(c, fovPx, Accent(f, 0.18f * alpha), 64, 1.f * gs);
    }

    // Straight target line (optional) and the approach trail.
    if (cfg.aimbotDrawTarget) {
        DashedLine(dl, c, target, Accent(f, 0.75f * alpha), 1.4f * gs, 6.f * gs, 4.f * gs);
        dl->AddCircleFilled(target, 3.f * gs, Accent(f, 0.9f * alpha), 12);
    }
    DashedLine(dl, start, target, Accent(f, 0.28f * alpha), 1.1f * gs, 5.f * gs, 5.f * gs);
    dl->AddLine(start, aim, Accent(f, 0.85f * alpha), 1.8f * gs);
    dl->AddCircle(start, 3.2f * gs, Accent(f, 0.55f * alpha), 16, 1.2f * gs);

    // Studio crosshair at the canvas centre (where the player is aiming).
    DrawCrosshair(dl, c, gs, White(0.50f * alpha), 4.f * gs, 1.2f * gs, true);

    // Lock ring on the target bone.
    if (locked) {
        const float pulse = 0.5f + 0.5f * std::sin((t - idle - moveDur) * 7.f);
        dl->AddCircle(target, targetRPx + (3.f + 2.f * pulse) * gs,
                      Accent(f, (0.75f + 0.25f * pulse) * alpha), 48, 2.f * gs);
    } else {
        dl->AddCircle(target, targetRPx + 2.f * gs, Accent(f, 0.30f * alpha), 48, 1.1f * gs);
    }

    // Aim crosshair easing onto the target.
    DrawCrosshair(dl, aim, gs, Accent(f, (locked ? 1.f : 0.88f) * alpha), 9.f * gs, 1.8f * gs, true);
    if (locked) dl->AddCircle(aim, 14.f * gs, Accent(f, 0.30f * alpha), 32, 1.f * gs);

    const float lineH = ImGui::GetTextLineHeight();
    if (locked) {
        const char* lt = TR(f.host, "цель", "target locked");
        const float lw = ImGui::CalcTextSize(lt).x;
        float lx = target.x + targetRPx + 9.f * gs;
        if (lx + lw > f.vp.x + f.vp.w - 8.f * gs) lx = target.x - targetRPx - 9.f * gs - lw;
        const float ly = target.y - lineH * 0.5f - 16.f * gs;
        TextSh(dl, ImVec2(lx, ly), Accent(f, alpha), lt, gs, 0.55f * alpha);
    }

    // ---- HUD chips (top-left) ----
    ChipFlow fl = MakeFlow(dl, f, f.vp.y + 10.f * gs, gs);
    char act[160];
    switch (cfg.aimActivation) {
    case AimActivation::Always:
        std::snprintf(act, sizeof(act), "%s", TR(f.host, "Всегда", "Always"));
        break;
    case AimActivation::OnAttack:
        std::snprintf(act, sizeof(act), "%s", TR(f.host, "При атаке · 2-4 пули", "On attack · 2-4 bullets"));
        break;
    case AimActivation::OnKey:
    default:
        std::snprintf(act, sizeof(act), "%s %s", TR(f.host, "По кнопке:", "On key:"),
                      KeyName(cfg.aimBind.vk, f.ru));
        break;
    }
    fl.Add(act, ChipBg(alpha), Accent(f, alpha), Accent(f, 0.75f * alpha));

    fl.Add(cfg.aimVariant == 1 ? TR(f.host, "Помощь в доводке", "Aim assist")
                               : TR(f.host, "Как сейчас", "Classic"),
           ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));

    if (cfg.aimbotDrawFov) {
        char fovTxt[64];
        std::snprintf(fovTxt, sizeof(fovTxt), "FOV %.2f°", std::clamp(fovDeg, 0.f, 30.f));
        fl.Add(fovTxt, ChipBg(alpha), White(0.85f * alpha), Accent(f, 0.45f * alpha));
    }
    if (cfg.aimbotFlashCheck) {
        fl.Add(TR(f.host, "Проверка ослепления", "Flash check"), ChipBg(alpha),
               White(0.85f * alpha), White(0.18f * alpha));
    }
    if (cfg.gateVisibility) {
        char gateTxt[80];
        std::snprintf(gateTxt, sizeof(gateTxt), "%s · %d ms", TR(f.host, "Гейт", "Gate"),
                      std::clamp(cfg.gateMemoryMs, 0, 9999));
        fl.Add(gateTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
    }
    if (swDelay > 0.f) {
        char swTxt[80];
        std::snprintf(swTxt, sizeof(swTxt), "%s %.0f ms", TR(f.host, "Смена цели", "Switch"), swDelay);
        fl.Add(swTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
    }

    // ---- Legend (bottom-left) ----
    const char* boneName = TR(f.host, "ближайшая", "nearest");
    if (cfg.aimbotBone == 1) boneName = TR(f.host, "голова", "head");
    else if (cfg.aimbotBone == 2) boneName = TR(f.host, "тело", "body");

    char maskStr[96];
    MaskToString(mask, f.ru, maskStr, sizeof(maskStr));

    char l1[192], l2[224];
    std::snprintf(l1, sizeof(l1), "%s  ·  FOV %.2f°  ·  %s %.2f",
                  WeaponProfiles::Name(widx, f.ru), std::clamp(fovDeg, 0.f, 30.f),
                  TR(f.host, "плавность", "smooth"), smooth);
    std::snprintf(l2, sizeof(l2), "%s: %s  ·  %s: %s",
                  TR(f.host, "Кость", "Bone"), boneName,
                  TR(f.host, "Хитбокс", "Hitbox"), maskStr);
    DrawLegendLines(dl, f, l1, l2, alpha);
}

// ---------------------------------------------------------------------------
// Triggerbot scene
// ---------------------------------------------------------------------------

void DrawTriggerScene(SceneFrame& f) {
    RenderStage(f);
    OverlayConfig& cfg = f.cfg;
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool enabled = cfg.triggerMaster;
    const float alpha = enabled ? 1.f : 0.40f;
    const float dur = std::max(0.6f, f.player.duration);
    const float t = std::clamp(f.t, 0.f, dur);

    const bool hasWeapon = WeaponProfiles::IsSelectableProfile(cfg.weaponSelected);
    const int widx = EditedWeapon(cfg);
    const auto& tw = cfg.triggerWeapons[widx];
    const auto& aw = cfg.aimWeapons[widx];
    const int aimMask = hasWeapon ? aw.hitboxMask : cfg.aimbotHitboxMask;
    const int mask = tw.useAim ? aimMask : cfg.triggerHitboxMask;

    CanvasClip clip(dl, f);
    const ImVec2 c = CanvasCentre(f);

    // Selected target anchors in priority order: head, body, legs (left knee),
    // arms (left elbow). Consecutive trigger cycles rotate through them so every
    // enabled hitbox is shown firing.
    int parts[4] = { 4, 2, 12, 6 };
    int partCount = 0;
    if (mask & 1) parts[partCount++] = 4;
    if (mask & 2) parts[partCount++] = 2;
    if (mask & 4) parts[partCount++] = 12;
    if (mask & 8) parts[partCount++] = 6;
    const bool maskEmpty = (partCount == 0);
    if (maskEmpty) partCount = 1; // parts[0] = head, used only to place the crosshair

    // Demo timing (real ms settings are stretched so the phases are visible):
    //   acquire          fixed 0.16 s
    //   delayBeforeMs    max(0.35 s, ms * 3 / 1000)      (label shows real ms)
    //   sprayHoldMs      1:1 seconds clamped to 0.25..1.2 s (burst length)
    //   shots in burst   every 0.13 s, first at burst start
    //   delayAfterMs     max(0.20 s, ms * 3 / 1000)      (label shows real ms)
    // sticky: one burst, then the crosshair holds the target until the loop restarts.
    const float acquireDur = 0.16f;
    const float beforeReal = std::max(0.f, tw.delayBeforeMs);
    const float afterReal  = std::max(0.f, tw.delayAfterMs);
    const float beforeDur  = std::max(0.35f, beforeReal * 0.001f * 3.f);
    const float afterDur   = std::max(0.20f, afterReal * 0.001f * 3.f);
    const float fireDur    = std::clamp(tw.sprayHoldMs * 0.001f, 0.25f, 1.2f);
    const float shotGap    = 0.13f;
    const float cycleDur   = acquireDur + beforeDur + fireDur + (tw.sticky ? 0.f : afterDur);

    enum class Phase { Acquire, Before, Fire, After, Sticky };
    Phase phase = Phase::Acquire;
    float local = 0.f;
    float phaseP = 1.f;
    int cycleIdx = 0;
    if (maskEmpty) {
        phase = Phase::Acquire;
        phaseP = 1.f;
    } else if (tw.sticky && t >= cycleDur) {
        phase = Phase::Sticky;
        local = t - cycleDur;
        phaseP = 1.f;
    } else {
        if (!tw.sticky) {
            cycleIdx = static_cast<int>(std::floor(t / std::max(0.05f, cycleDur)));
            if (cycleIdx < 0) cycleIdx = 0;
        }
        const float ct = tw.sticky ? t : t - static_cast<float>(cycleIdx) * cycleDur;
        if (ct < acquireDur) {
            phase = Phase::Acquire; local = ct; phaseP = local / acquireDur;
        } else if (ct < acquireDur + beforeDur) {
            phase = Phase::Before; local = ct - acquireDur; phaseP = local / beforeDur;
        } else if (ct < acquireDur + beforeDur + fireDur) {
            phase = Phase::Fire; local = ct - acquireDur - beforeDur; phaseP = local / fireDur;
        } else {
            phase = Phase::After; local = ct - acquireDur - beforeDur - fireDur;
            phaseP = afterDur > 1e-4f ? local / afterDur : 1.f;
        }
    }
    phaseP = Clamp01(phaseP);

    const int shotCount = std::max(1, static_cast<int>(std::floor((fireDur - 1e-4f) / shotGap)) + 1);
    int shotIdx = 0;
    float sinceShot = 99.f;
    if (phase == Phase::Fire) {
        shotIdx = std::min(shotCount - 1, std::max(0, static_cast<int>(std::floor(local / shotGap))));
        sinceShot = std::max(0.f, local - static_cast<float>(shotIdx) * shotGap);
    }

    const int curAnchor  = parts[cycleIdx % partCount];
    const int prevAnchor = parts[(cycleIdx + partCount - 1) % partCount];

    ImVec2 curP = c, prevP = c;
    float curDepth = 4.f;
    if (!AnchorScreen(f, curAnchor, curP, &curDepth)) {
        curP = c;
        curDepth = 4.f;
    }
    if (!AnchorScreen(f, prevAnchor, prevP)) prevP = curP;

    float curUnits = cfg.hitBodyRadius;
    if (curAnchor == 4) curUnits = cfg.hitHeadRadius;
    else if (curAnchor == 2) curUnits = cfg.hitBodyRadius;
    else if (curAnchor == 12 || curAnchor == 15) curUnits = cfg.hitLegsRadius;
    else curUnits = cfg.hitArmsRadius;
    const float targetRPx = RadiusPx(f, curDepth, std::max(0.5f, curUnits) * kHitUnitToMetres);

    // Hitbox highlights: included parts accent, active target part bright.
    DrawHitboxes(f, mask, curAnchor, alpha);

    // Crosshair position: slides between bones during acquire, kicks up on each shot.
    ImVec2 xhair = curP;
    if (phase == Phase::Acquire) {
        const float e = Smooth01(phaseP);
        xhair.x = prevP.x + (curP.x - prevP.x) * e;
        xhair.y = prevP.y + (curP.y - prevP.y) * e;
        const float settle = 1.f - Smooth01(phaseP);
        xhair.x += std::sin(phaseP * 9.f) * 1.6f * gs * settle;
    } else if (phase == Phase::Fire) {
        const float k = std::exp(-sinceShot * 20.f);
        xhair.x += std::sin(static_cast<float>(shotIdx) * 2.4f + 0.5f) * 3.5f * gs * k;
        xhair.y += -11.f * gs * k;
    }

    // Lock ring on the target part.
    if (!maskEmpty) {
        const float ringA = (phase == Phase::Fire) ? 0.85f : 0.55f;
        dl->AddCircle(curP, targetRPx + 3.f * gs, Accent(f, ringA * alpha), 44, 1.8f * gs);
    }

    // Studio reference crosshair at the canvas centre.
    DrawCrosshair(dl, c, gs, White(0.35f * alpha), 4.f * gs, 1.1f * gs, true);

    // Aim crosshair.
    DrawCrosshair(dl, xhair, gs, Accent(f, (maskEmpty ? 0.55f : 0.95f) * alpha),
                  9.f * gs, 1.8f * gs, true);

    // Countdown / phase ring around the crosshair.
    const float ringR = 24.f * gs;
    char ringTxt[64];
    ringTxt[0] = 0;
    if (!maskEmpty) {
        if (phase == Phase::Acquire) {
            const float rr = ringR * (1.25f - 0.25f * Smooth01(phaseP));
            dl->AddCircle(xhair, rr, White(0.38f * alpha), 48, 1.2f * gs);
        } else if (phase == Phase::Before) {
            const float startA = -kHalfPi;
            const float sweep = 2.f * kPi * (1.f - phaseP); // remaining time
            dl->AddCircle(xhair, ringR, White(0.18f * alpha), 48, 1.2f * gs);
            if (sweep > 0.02f) {
                dl->PathArcTo(xhair, ringR, startA, startA + sweep, 40);
                dl->PathStroke(Accent(f, 0.95f * alpha), 0, 2.4f * gs);
            }
            std::snprintf(ringTxt, sizeof(ringTxt), "%.0f ms", beforeReal * (1.f - phaseP));
        } else if (phase == Phase::Fire) {
            dl->AddCircle(xhair, ringR, Accent(f, 0.40f * alpha), 48, 1.4f * gs);
            const float startA = -kHalfPi;
            const float sweep = 2.f * kPi * phaseP;
            if (sweep > 0.02f) {
                dl->PathArcTo(xhair, ringR, startA, startA + sweep, 40);
                dl->PathStroke(Amber(0.85f * alpha), 0, 2.2f * gs);
            }
        } else if (phase == Phase::After) {
            const float startA = -kHalfPi;
            const float sweep = 2.f * kPi * (1.f - phaseP);
            dl->AddCircle(xhair, ringR, White(0.18f * alpha), 48, 1.2f * gs);
            if (sweep > 0.02f) {
                dl->PathArcTo(xhair, ringR, startA, startA + sweep, 40);
                dl->PathStroke(White(0.55f * alpha), 0, 2.0f * gs);
            }
            std::snprintf(ringTxt, sizeof(ringTxt), "%.0f ms", afterReal * (1.f - phaseP));
        } else { // Sticky
            const float pulse = 0.5f + 0.5f * std::sin(local * 6.f);
            dl->AddCircle(xhair, ringR + 2.f * pulse * gs, Accent(f, (0.6f + 0.3f * pulse) * alpha), 48, 2.f * gs);
        }
    }
    if (ringTxt[0]) {
        const ImVec2 tp(xhair.x, xhair.y + ringR + 16.f * gs);
        TextCentreSh(dl, tp, White(0.9f * alpha), ringTxt, gs, 0.55f * alpha);
    }

    // Muzzle flash star + tracer from the weapon side (bottom-right) to the target.
    const ImVec2 muzzle(f.vp.x + f.vp.w * 0.86f, f.vp.y + f.vp.h * 0.90f);
    if (phase == Phase::Fire && sinceShot < 0.16f) {
        const float fade = 1.f - sinceShot / 0.16f;
        const float headT = Clamp01(sinceShot / 0.04f);
        const ImVec2 head(muzzle.x + (curP.x - muzzle.x) * headT,
                          muzzle.y + (curP.y - muzzle.y) * headT);
        dl->AddLine(muzzle, curP, Accent(f, 0.35f * fade * alpha), 1.4f * gs);
        dl->AddLine(muzzle, head, StudioCol(1.f, 0.95f, 0.80f, 0.95f * fade * alpha), 2.2f * gs);

        const float fr = (10.f + 20.f * fade) * gs;
        for (int k = 0; k < 8; ++k) {
            const float a = kPi * 0.25f * static_cast<float>(k) + 0.35f
                            + static_cast<float>(shotIdx) * 0.7f;
            const float len = (k & 1) ? fr * 0.62f : fr;
            dl->AddLine(muzzle, ImVec2(muzzle.x + std::cos(a) * len, muzzle.y + std::sin(a) * len),
                        Amber(0.85f * fade * alpha), ((k & 1) ? 1.4f : 2.0f) * gs);
        }
        dl->AddCircleFilled(muzzle, fr * 0.34f,
                            StudioCol(1.f, 0.96f, 0.82f, 0.9f * fade * alpha), 20);
        dl->AddCircle(curP, (8.f + 16.f * (1.f - fade)) * gs,
                      StudioCol(1.f, 0.95f, 0.85f, 0.6f * fade * alpha), 24, 1.6f * gs);
    } else {
        dl->AddCircle(muzzle, 4.f * gs, White(0.18f * alpha), 16, 1.2f * gs);
    }

    // ---- HUD chips (top-left) ----
    ChipFlow fl = MakeFlow(dl, f, f.vp.y + 10.f * gs, gs);
    {
        char keyTxt[96];
        std::snprintf(keyTxt, sizeof(keyTxt), "%s %s", TR(f.host, "Клавиша:", "Key:"),
                      KeyName(cfg.triggerBind.vk, f.ru));
        fl.Add(keyTxt, ChipBg(alpha), Accent(f, alpha), Accent(f, 0.75f * alpha));
    }
    fl.Add(cfg.triggerFireMode == 1 ? TR(f.host, "Шанс 100%", "100% hit chance")
                                    : TR(f.host, "По перекрестию", "Crosshair target"),
           ChipBg(alpha), White(0.85f * alpha),
           cfg.triggerFireMode == 1 ? Accent(f, 0.55f * alpha) : White(0.18f * alpha));
    fl.Add(tw.useAim ? TR(f.host, "Хитбокс аима", "Aim hitbox")
                     : TR(f.host, "Хитбокс триггера", "Trigger hitbox"),
           ChipBg(alpha), White(0.85f * alpha),
           tw.useAim ? Accent(f, 0.45f * alpha) : White(0.18f * alpha));
    if (tw.sticky) {
        fl.Add(TR(f.host, "Липкий режим", "Sticky"), ChipBg(alpha), White(0.85f * alpha),
               Amber(0.55f * alpha));
    }

    if (maskEmpty) {
        fl.Add(TR(f.host, "Хитбокс пуст — нет выстрела", "Hitbox empty — no fire"),
               StudioCol(0.95f, 0.34f, 0.32f, 0.32f * alpha), Danger(alpha), Danger(0.75f * alpha));
    } else {
        char stateTxt[128];
        bool hot = false;
        switch (phase) {
        case Phase::Acquire:
            std::snprintf(stateTxt, sizeof(stateTxt), "%s", TR(f.host, "Захват цели", "Acquiring"));
            break;
        case Phase::Before:
            std::snprintf(stateTxt, sizeof(stateTxt), "%s %.0f ms",
                          TR(f.host, "Задержка", "Delay before"), beforeReal);
            break;
        case Phase::Fire:
            hot = true;
            std::snprintf(stateTxt, sizeof(stateTxt), "%s · %d / %d",
                          TR(f.host, "Огонь", "Firing"), shotIdx + 1, shotCount);
            break;
        case Phase::After:
            std::snprintf(stateTxt, sizeof(stateTxt), "%s %.0f ms",
                          TR(f.host, "Пауза", "Delay after"), afterReal);
            break;
        case Phase::Sticky:
            hot = true;
            std::snprintf(stateTxt, sizeof(stateTxt), "%s",
                          TR(f.host, "Липкий режим · держит цель", "Sticky hold"));
            break;
        }
        if (hot) {
            fl.Add(stateTxt, StudioCol(0.95f, 0.55f, 0.22f, 0.34f * alpha), Amber(alpha),
                   Amber(0.75f * alpha));
        } else {
            fl.Add(stateTxt, ChipBg(alpha), Accent(f, alpha), Accent(f, 0.55f * alpha));
        }
    }

    // ---- Legend (bottom-left) ----
    char maskStr[96];
    MaskToString(mask, f.ru, maskStr, sizeof(maskStr));
    char l1[192], l2[224];
    std::snprintf(l1, sizeof(l1), "%s  ·  %s: %s",
                  WeaponProfiles::Name(widx, f.ru), TR(f.host, "хитбокс", "hitbox"), maskStr);
    std::snprintf(l2, sizeof(l2), "%s %.0f ms  ·  %s %.0f ms  ·  %s %.0f ms",
                  TR(f.host, "до", "before"), beforeReal,
                  TR(f.host, "после", "after"), afterReal,
                  TR(f.host, "удержание", "spray hold"), tw.sprayHoldMs);
    DrawLegendLines(dl, f, l1, l2, alpha);
}

// ---------------------------------------------------------------------------
// Recoil control scene
// ---------------------------------------------------------------------------

void DrawRcsScene(SceneFrame& f) {
    RenderStage(f);
    OverlayConfig& cfg = f.cfg;
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool enabled = cfg.rcsMaster;
    const float alpha = enabled ? 1.f : 0.40f;
    const float dur = std::max(0.6f, f.player.duration);
    const float t = std::clamp(f.t, 0.f, dur * (1.f - 1e-4f));

    const int widx = EditedWeapon(cfg);
    const auto& rc = cfg.rcsWeapons[widx];
    const float sx = std::clamp(rc.strengthX, 0.f, 100.f) * 0.01f;
    const float sy = std::clamp(rc.strengthY, 0.f, 100.f) * 0.01f;
    const int startBullet = std::clamp(rc.startBullet, 1, kRcsBullets);
    const int startIdx = startBullet - 1; // 0-based first compensated bullet

    // Deterministic spray pattern (per-shot kick in degrees: x right, y up):
    // upward kick decays ~1.2 -> ~0.9 deg per bullet, horizontal sway is sin-based.
    float noX[kRcsBullets], noY[kRcsBullets]; // cumulative without control
    float ctX[kRcsBullets], ctY[kRcsBullets]; // cumulative with control
    {
        float ax = 0.f, ay = 0.f, cx = 0.f, cy = 0.f;
        for (int b = 0; b < kRcsBullets; ++b) {
            const float fb = static_cast<float>(b) / static_cast<float>(kRcsBullets - 1);
            const float up = (1.20f - 0.30f * fb) *
                             (0.96f + 0.04f * std::sin(static_cast<float>(b) * 1.9f + 0.3f));
            const float env = 0.12f + 0.55f * std::sin(kPi * fb);
            const float side = env * std::sin(static_cast<float>(b) * 0.64f + 0.35f);
            const bool comp = (b + 1) >= startBullet;
            ax += side;
            ay += up;
            cx += side * (comp ? (1.f - sx) : 1.f);
            cy += up * (comp ? (1.f - sy) : 1.f);
            noX[b] = ax; noY[b] = ay;
            ctX[b] = cx; ctY[b] = cy;
        }
    }

    // 30 bullets across the loop (0.1 s per bullet at the default 3.0 s loop).
    const float shotSec = dur / static_cast<float>(kRcsBullets);
    const float bt = t / shotSec;
    int cur = static_cast<int>(std::floor(bt)) + 1; // 1-based bullet that just fired
    if (cur < 1) cur = 1;
    if (cur > kRcsBullets) cur = kRcsBullets;
    const int idx = cur - 1;
    const float sub = Clamp01(bt - std::floor(bt));
    // Kick lands during the first 45% of the slot so the crosshair glides per shot.
    const float ease = Smooth01(sub / 0.45f);

    float nX = 0.f, nY = 0.f, cX = 0.f, cY = 0.f;
    {
        const float pnx = (idx > 0) ? noX[idx - 1] : 0.f;
        const float pny = (idx > 0) ? noY[idx - 1] : 0.f;
        const float pcx = (idx > 0) ? ctX[idx - 1] : 0.f;
        const float pcy = (idx > 0) ? ctY[idx - 1] : 0.f;
        nX = pnx + (noX[idx] - pnx) * ease;
        nY = pny + (noY[idx] - pny) * ease;
        cX = pcx + (ctX[idx] - pcx) * ease;
        cY = pcy + (ctY[idx] - pcy) * ease;
    }

    // Deliberate control error: smooth wander + deterministic per-frame jitter.
    // Applied only once compensation has started (bullet >= startBullet).
    if (cur >= startBullet) {
        const float w = 2.f * kPi * std::max(0.1f, rc.errorHz) * t;
        const float amp = std::max(0.f, rc.errorDeg);
        const float jit = std::max(0.f, rc.errorJitter);
        const uint32_t fr = static_cast<uint32_t>(std::max(0, static_cast<int>(std::floor(t * 60.f))));
        const float jx = Hash01(fr * 2654435761u + 11u) * 2.f - 1.f;
        const float jy = Hash01(fr * 2246822519u + 47u) * 2.f - 1.f;
        cX += amp * std::sin(w + 0.6f) + jit * jx;
        cY += amp * 0.7f * std::sin(w * 1.31f + 2.0f) + jit * jy;
    }

    CanvasClip clip(dl, f);
    const ImVec2 c = CanvasCentre(f);
    // Degrees -> screen pixels: the full ~27 deg climb fits inside half the canvas.
    const float pxPerDeg = std::min(f.vp.w, f.vp.h) / 60.f;
    auto toScreen = [&](float degX, float degY) {
        return ImVec2(c.x + degX * pxPerDeg, c.y - degY * pxPerDeg);
    };

    // ---- Pattern 1: without control (dim red) ----
    for (int b = 1; b < kRcsBullets; ++b) {
        const bool firedSeg = b <= idx;
        dl->AddLine(toScreen(noX[b - 1], noY[b - 1]), toScreen(noX[b], noY[b]),
                    Danger((firedSeg ? 0.55f : 0.16f) * alpha),
                    (firedSeg ? 1.4f : 1.0f) * gs);
    }
    for (int b = 0; b < kRcsBullets; ++b) {
        const ImVec2 p = toScreen(noX[b], noY[b]);
        const bool fired = b <= idx;
        const bool comp = b >= startIdx;
        if (fired)
            dl->AddCircleFilled(p, (b == idx ? 3.6f : 2.6f) * gs,
                                Danger((comp ? 0.95f : 0.72f) * alpha), 12);
        else
            dl->AddCircleFilled(p, 2.0f * gs, Danger((comp ? 0.30f : 0.16f) * alpha), 10);
    }

    // ---- Pattern 2: with control (accent), starts at bullet startBullet ----
    for (int b = startIdx + 1; b < kRcsBullets; ++b) {
        const bool firedSeg = b <= idx;
        dl->AddLine(toScreen(ctX[b - 1], ctY[b - 1]), toScreen(ctX[b], ctY[b]),
                    Accent(f, (firedSeg ? 0.80f : 0.24f) * alpha),
                    (firedSeg ? 1.6f : 1.0f) * gs);
    }
    for (int b = startIdx; b < kRcsBullets; ++b) {
        const ImVec2 p = toScreen(ctX[b], ctY[b]);
        const bool fired = b <= idx;
        if (fired)
            dl->AddCircleFilled(p, (b == idx ? 3.4f : 2.4f) * gs, Accent(f, 0.95f * alpha), 12);
        else
            dl->AddCircleFilled(p, 1.8f * gs, Accent(f, 0.26f * alpha), 10);
    }

    // Start-bullet marker (bullets before it are not compensated).
    {
        const ImVec2 mp = toScreen(noX[startIdx], noY[startIdx]);
        dl->AddCircle(mp, 9.f * gs, Amber(0.90f * alpha), 24, 1.6f * gs);
        dl->AddCircle(mp, 11.5f * gs, Amber(0.32f * alpha), 24, 1.f * gs);
        char st[64];
        std::snprintf(st, sizeof(st), "%s %d", TR(f.host, "старт с №", "start #"), startBullet);
        const float lw = ImGui::CalcTextSize(st).x;
        const float lineH = ImGui::GetTextLineHeight();
        float lx = mp.x + 15.f * gs;
        if (lx + lw > f.vp.x + f.vp.w - 8.f * gs) lx = mp.x - 15.f * gs - lw;
        float ly = mp.y - lineH * 0.5f;
        ly = std::clamp(ly, f.vp.y + 44.f * gs, f.vp.y + f.vp.h - lineH - 44.f * gs);
        TextSh(dl, ImVec2(lx, ly), Amber(0.95f * alpha), st, gs, 0.6f * alpha);
    }

    // True aim / "wall" centre.
    DrawCrosshair(dl, c, gs, White(0.42f * alpha), 4.f * gs, 1.2f * gs, true);
    dl->AddCircleFilled(c, 2.2f * gs, White(0.75f * alpha), 12);

    // Crosshairs: uncontrolled (dim red) and controlled (accent).
    const ImVec2 pNo = toScreen(nX, nY);
    const ImVec2 pCt = toScreen(cX, cY);
    DrawCrosshair(dl, pNo, gs, Danger(0.82f * alpha), 8.f * gs, 1.5f * gs, true);
    DrawCrosshair(dl, pCt, gs, Accent(f, 0.98f * alpha), 10.f * gs, 2.0f * gs, true);

    // ---- HUD chips (top-left) ----
    ChipFlow fl = MakeFlow(dl, f, f.vp.y + 10.f * gs, gs);
    fl.Add(WeaponProfiles::Name(widx, f.ru), ChipBg(alpha), Accent(f, alpha), Accent(f, 0.75f * alpha));
    {
        char sxTxt[96], syTxt[96], errTxt[128];
        std::snprintf(sxTxt, sizeof(sxTxt), "Sx %.0f%%", std::clamp(rc.strengthX, 0.f, 100.f));
        std::snprintf(syTxt, sizeof(syTxt), "Sy %.0f%%", std::clamp(rc.strengthY, 0.f, 100.f));
        fl.Add(sxTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
        fl.Add(syTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
        std::snprintf(errTxt, sizeof(errTxt), "%s %.2f° @ %.1f Hz",
                      TR(f.host, "Ошибка", "Error"), std::max(0.f, rc.errorDeg),
                      std::max(0.1f, rc.errorHz));
        if (rc.errorDeg > 0.001f || rc.errorJitter > 0.0005f) {
            fl.Add(errTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
            if (rc.errorJitter > 0.0005f) {
                char jitTxt[96];
                std::snprintf(jitTxt, sizeof(jitTxt), "%s %.3f°",
                              TR(f.host, "Джиттер", "Jitter"), std::max(0.f, rc.errorJitter));
                fl.Add(jitTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
            }
        } else {
            fl.Add(TR(f.host, "Идеальный контроль", "Perfect control"), ChipBg(alpha),
                   White(0.85f * alpha), White(0.18f * alpha));
        }
    }
    {
        char stTxt[96];
        std::snprintf(stTxt, sizeof(stTxt), "%s: %d", TR(f.host, "С пули", "Start bullet"), startBullet);
        fl.Add(stTxt, ChipBg(alpha), White(0.85f * alpha), White(0.18f * alpha));
        if (cur < startBullet) {
            fl.Add(TR(f.host, "Без компенсации", "Not compensated"),
                   StudioCol(0.95f, 0.62f, 0.22f, 0.30f * alpha), Amber(alpha), Amber(0.70f * alpha));
        } else {
            fl.Add(TR(f.host, "Компенсация", "Compensated"),
                   StudioCol(f.cfg.accentColor, 0.20f * alpha), Accent(f, alpha), Accent(f, 0.70f * alpha));
        }
    }

    // ---- Bullet counter (top-right) ----
    {
        const float lineH = ImGui::GetTextLineHeight();
        char cnt[32];
        std::snprintf(cnt, sizeof(cnt), "%d / %d", cur, kRcsBullets);
        const char* cap = TR(f.host, "ПУЛЯ", "BULLET");
        const float cw = ImGui::CalcTextSize(cnt).x;
        const float lw = ImGui::CalcTextSize(cap).x;
        const float rx = f.vp.x + f.vp.w - 14.f * gs;
        TextSh(dl, ImVec2(rx - lw, f.vp.y + 10.f * gs), White(0.55f * alpha), cap, gs, 0.55f * alpha);
        TextSh(dl, ImVec2(rx - cw, f.vp.y + 10.f * gs + lineH + 2.f * gs),
               Accent(f, alpha), cnt, gs, 0.55f * alpha);
    }

    // ---- Bottom-left readout + legend ----
    {
        char info[224];
        std::snprintf(info, sizeof(info), "Sx %.0f%%  ·  Sy %.0f%%  ·  %s %.2f° @ %.1f Hz  ·  %s %.3f°",
                      std::clamp(rc.strengthX, 0.f, 100.f), std::clamp(rc.strengthY, 0.f, 100.f),
                      TR(f.host, "ошибка", "error"), std::max(0.f, rc.errorDeg),
                      std::max(0.1f, rc.errorHz),
                      TR(f.host, "джиттер", "jitter"), std::max(0.f, rc.errorJitter));
        const float lineH = ImGui::GetTextLineHeight();
        const float ly = f.vp.y + f.vp.h - (2.f * lineH + 20.f * gs);
        TextSh(dl, ImVec2(f.vp.x + 12.f * gs, ly), White(0.86f * alpha), info, gs, 0.55f * alpha);

        const float legendY = f.vp.y + f.vp.h - lineH - 10.f * gs;
        float lx = f.vp.x + 12.f * gs;
        auto item = [&](ImU32 col, const char* text) {
            dl->AddCircleFilled(ImVec2(lx + 4.f * gs, legendY + lineH * 0.5f), 3.5f * gs, col, 12);
            lx += 13.f * gs;
            TextSh(dl, ImVec2(lx, legendY), White(0.85f * alpha), text, gs, 0.55f * alpha);
            lx += ImGui::CalcTextSize(text).x + 16.f * gs;
        };
        item(Danger(0.9f * alpha), TR(f.host, "без контроля", "no control"));
        item(Accent(f, 0.95f * alpha), TR(f.host, "с контролем", "with control"));
        item(White(0.8f * alpha), TR(f.host, "истинный прицел", "true aim"));
    }
}

} // namespace Studio
} // namespace Silenzio
