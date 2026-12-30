// Silenzio - Studio/StudioScenesVisual.cpp
// Live 3D demo scenes of the visual feature pages of the feature studio:
//   DrawEspScene      enemy ESP overlay over the CT mannequin
//   DrawChamsScene    chams tint/styles on the OBJ actor + through-walls echo
//   DrawSoundScene    footsteps + Sound ESP ground rings
//   DrawGrenadeScene  hand throw, predicted arc, bounces and impact zone
//
// Contract: every scene sets the stage pose/tint BEFORE RenderStage(f), then
// paints overlays on the window draw list clipped to f.vp. All parameters are
// read live from f.cfg / f.ui so inspector edits show up on the same frame.
// When the feature is disabled the demo is still drawn, muted to kMutedAlpha.

#include "Silenzio/Studio/StudioShared.h"

#include "Silenzio/ESP/EspDraw.h"
#include "Silenzio/ESP/SoundEsp.h"
#include "Silenzio/Misc/GrenadeTrajectory.h"

namespace Silenzio {
namespace Studio {
namespace {

constexpr float kMutedAlpha = 0.40f;    // demo strength while the feature is off
constexpr float kStepPeriod = 0.5f;     // Sound ESP: one footstep every 0.5 s
constexpr float kReleaseTime = 0.45f;   // Grenade: wind-up end / release moment
constexpr float kGrenadeScale = 0.012f; // Grenade: stage metres per game unit
constexpr int kGrenadeTypes[6] = { 46, 48, 43, 44, 45, 47 }; // demo chip -> def index (molotov, incendiary, flash, HE, smoke, decoy)

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

inline float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

inline float Smooth01(float u) {
    u = Clamp01(u);
    return u * u * (3.f - 2.f * u);
}

inline float LerpF(float a, float b, float t) { return a + (b - a) * t; }

// Multiplies the alpha channel of a packed ImU32 colour.
inline ImU32 ColMulA(ImU32 col, float mul) {
    const float a = static_cast<float>((col >> 24) & 0xFF) * Clamp01(mul);
    const ImU32 a8 = static_cast<ImU32>(std::clamp(a, 0.f, 255.f) + 0.5f);
    return (col & 0x00FFFFFFu) | (a8 << 24);
}

// Like ProjectWorld(), but also returns points outside the stage rectangle
// (they are clipped by the canvas clip rect) so lines/rings/quads never break
// at the viewport border. Returns false only when the point is behind the near
// plane (kNearPlane is 0.05 in Preview3D.cpp, so require a small margin).
bool ProjectAny(const SceneFrame& f, float wx, float wy, float wz, ImVec2& out) {
    p3d::ProjectedPoint p;
    f.stage.project(wx, wy, wz, p);
    if (!(p.depth > 0.06f)) return false;
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
    out = StageToScreen(f, p.x, p.y);
    return true;
}

// Ground-plane ring (XZ plane at height cy) on the window draw list. Caller
// must have pushed the viewport clip rect.
void DrawRingAny(const SceneFrame& f, float cx, float cy, float cz, float radius,
                 ImU32 col, float thickness, int segments = 44) {
    if (!(radius > 1e-4f) || thickness <= 0.f) return;
    segments = std::clamp(segments, 8, 128);
    ImDrawList* dl = f.host.dl();
    ImVec2 prev{};
    bool havePrev = false;
    for (int i = 0; i <= segments; ++i) {
        const float a = 6.2831853f * static_cast<float>(i % segments) / static_cast<float>(segments);
        ImVec2 p;
        if (ProjectAny(f, cx + std::cos(a) * radius, cy, cz + std::sin(a) * radius, p)) {
            if (havePrev) dl->AddLine(prev, p, col, thickness);
            prev = p;
            havePrev = true;
        } else {
            havePrev = false;
        }
    }
}

// Filled ground-plane disc built as a triangle fan around the centre.
void DrawDiscAny(const SceneFrame& f, float cx, float cy, float cz, float radius,
                 ImU32 col, int segments = 44) {
    if (!(radius > 1e-4f)) return;
    segments = std::clamp(segments, 8, 96);
    ImVec2 c;
    if (!ProjectAny(f, cx, cy, cz, c)) return;
    ImDrawList* dl = f.host.dl();
    ImVec2 prev{};
    bool havePrev = false;
    for (int i = 0; i <= segments; ++i) {
        const float a = 6.2831853f * static_cast<float>(i % segments) / static_cast<float>(segments);
        ImVec2 p;
        if (ProjectAny(f, cx + std::cos(a) * radius, cy, cz + std::sin(a) * radius, p)) {
            if (havePrev) dl->AddTriangleFilled(c, prev, p, col);
            prev = p;
            havePrev = true;
        } else {
            havePrev = false;
        }
    }
}

// Small rounded caption pill; returns its width so callers can chain pills.
float DrawPill(ImDrawList* dl, float x, float y, float gs, const char* text, ImU32 bg,
               ImU32 fg, ImU32 border = 0, bool dot = false, ImU32 dotCol = 0) {
    const ImVec2 ts = ImGui::CalcTextSize(text ? text : "");
    const float padX = 8.f * gs;
    const float padY = 4.f * gs;
    const float dotR = 3.2f * gs;
    const float dotW = dot ? dotR * 2.f + 6.f * gs : 0.f;
    const ImVec2 a(x, y);
    const ImVec2 b(x + ts.x + dotW + padX * 2.f, y + ts.y + padY * 2.f);
    dl->AddRectFilled(a, b, bg, 5.f * gs);
    if (border) dl->AddRect(a, b, border, 5.f * gs, 0, 1.f);
    if (dot) dl->AddCircleFilled(ImVec2(x + padX + dotR, y + padY + ts.y * 0.5f), dotR, dotCol, 16);
    dl->AddText(ImVec2(x + padX + dotW, y + padY), fg, text);
    return b.x - a.x;
}

// Pill with a colour swatch square in front of the text (chams legend).
float DrawSwatchPill(ImDrawList* dl, float x, float y, float gs, ImU32 swatch,
                     const char* text, ImU32 bg, ImU32 fg, ImU32 border = 0) {
    const ImVec2 ts = ImGui::CalcTextSize(text ? text : "");
    const float padX = 7.f * gs;
    const float padY = 4.f * gs;
    const float sq = std::max(6.f, ts.y - 3.f * gs);
    const float sqW = sq + 6.f * gs;
    const ImVec2 a(x, y);
    const ImVec2 b(x + ts.x + sqW + padX * 2.f, y + ts.y + padY * 2.f);
    dl->AddRectFilled(a, b, bg, 5.f * gs);
    if (border) dl->AddRect(a, b, border, 5.f * gs, 0, 1.f);
    const ImVec2 s0(x + padX, y + (b.y - a.y - sq) * 0.5f);
    const ImVec2 s1(s0.x + sq, s0.y + sq);
    dl->AddRectFilled(s0, s1, swatch, 2.f * gs);
    dl->AddRect(s0, s1, IM_COL32(255, 255, 255, 110), 2.f * gs, 0, 1.f);
    dl->AddText(ImVec2(x + padX + sqW, y + padY), fg, text);
    return b.x - a.x;
}

// Plain text with a 1 px dark offset for legibility over the 3D canvas.
void DrawShadowText(ImDrawList* dl, float x, float y, const char* text, ImU32 col) {
    dl->AddText(ImVec2(x + 1.f, y + 1.f), IM_COL32(0, 0, 0, 190), text);
    dl->AddText(ImVec2(x, y), col, text);
}

// Fills the canvas with a flat translucent veil (used for the only-visible cue).
void DrawCanvasVeil(const SceneFrame& f, ImU32 col) {
    f.host.dl()->AddRectFilled(ImVec2(f.vp.x, f.vp.y),
                               ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), col);
}

// ===========================================================================
// ESP
// ===========================================================================

// Shared variant of EspDraw::detail::DrawHealth with an alpha multiplier so
// the disabled demo can be muted uniformly (same geometry as the real ESP).
void DrawEspHealth(ImDrawList* dl, const EspDraw::PlayerView& pv, const EspLayout& layout,
                   float a) {
    if (pv.health <= 0) return;
    const EspElementOffset off = layout[EspElemHealth];
    const float ratio = std::clamp(static_cast<float>(pv.health) / 100.f, 0.f, 1.f);
    const ImU8 r = static_cast<ImU8>((1.f - ratio) * 255.f);
    const ImU8 g = static_cast<ImU8>(ratio * 255.f);
    const ImU32 fillCol = IM_COL32(r, g, 0, static_cast<int>(230.f * a + 0.5f));
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%d", pv.health);

    if (pv.healthStyle == EspHealthTextPlaque) {
        ImFont* font = ImGui::GetFont();
        const float fontSize = (std::max)(9.f, ImGui::GetFontSize() * 0.82f);
        const ImVec2 ts = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, buf);
        constexpr float padX = 2.f, padY = 1.f, round = 3.f;
        const EspRect q = HealthPlaqueRect(EspHealthLeft, pv.hx, pv.hy, pv.boxW, pv.boxH,
                                           ts.x, ts.y, off, padX, padY);
        dl->AddRectFilled(ImVec2(q.x + 1.f, q.y + 1.f), ImVec2(q.x + q.w + 1.f, q.y + q.h + 1.f),
                          IM_COL32(0, 0, 0, static_cast<int>(85.f * a + 0.5f)), round);
        dl->AddRectFilled(ImVec2(q.x, q.y), ImVec2(q.x + q.w, q.y + q.h),
                          IM_COL32(12, 14, 18, static_cast<int>(205.f * a + 0.5f)), round);
        dl->AddRect(ImVec2(q.x, q.y), ImVec2(q.x + q.w, q.y + q.h),
                    IM_COL32(r, g, 0, static_cast<int>(220.f * a + 0.5f)), round, 0, 1.0f);
        const ImVec2 tp(q.x + padX, q.y + padY);
        dl->AddText(font, fontSize, ImVec2(tp.x + 1.f, tp.y + 1.f),
                    IM_COL32(0, 0, 0, static_cast<int>(170.f * a + 0.5f)), buf);
        dl->AddText(font, fontSize, tp, IM_COL32(245, 247, 250, static_cast<int>(255.f * a + 0.5f)), buf);
        return;
    }

    // Vertical bar on the left side of the box (base anchor; the preview drag
    // offset in espLayout moves it, mirroring EspDraw::detail::DrawHealth).
    const EspRect b = HealthBarRect(EspHealthLeft, pv.hx, pv.hy, pv.boxW, pv.boxH, off);
    dl->AddRectFilled(ImVec2(b.x, b.y), ImVec2(b.x + b.w, b.y + b.h),
                      IM_COL32(0, 0, 0, static_cast<int>(160.f * a + 0.5f)));
    dl->AddRectFilled(ImVec2(b.x, b.y + b.h * (1.f - ratio)), ImVec2(b.x + b.w, b.y + b.h), fillCol);
    const float tx = b.x - ImGui::CalcTextSize(buf).x - 2.f;
    const float ty = b.y + b.h * (1.f - ratio) - 12.f;
    EspDraw::TextClean(dl, ImVec2(tx, ty), IM_COL32(255, 255, 255, static_cast<int>(200.f * a + 0.5f)), buf);
}

} // namespace

void DrawEspScene(SceneFrame& f) {
    OverlayConfig& c = f.cfg;
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool on = c.espEnabled;
    const float a = on ? 1.f : kMutedAlpha;

    // Pose/tint first so the rasterized texture matches this frame.
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    f.stage.setSkeletonVisible(false);
    f.stage.setPose(p3d::StagePose::Idle, 0.f);
    RenderStage(f);

    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);

    // "Only visible" cue: slightly dim the scene so the tag is felt on the model.
    if (c.espOnlyVisible) DrawCanvasVeil(f, IM_COL32(0, 0, 0, 44));

    // Build the shared PlayerView in screen space from the stage silhouette
    // bounds + rig anchors (same layout helpers as the real overlay).
    EspDraw::PlayerView pv{};
    pv.health = 75;
    pv.name = c.watermarkNick[0] ? c.watermarkNick : "enemy";
    pv.weapon = "AK-47";
    pv.distance = 18.f;
    pv.healthPlacement = EspHealthLeft;
    pv.healthStyle = SanitizeHealthStyle(c.espHealthStyle);
    pv.hasBones = false;

    static constexpr int kRigToSlot[17] = {
        4, 3, 2, 1, 0, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
    };
    float boneX[17]{};
    float boneY[17]{};
    bool  boneOk[17]{};
    int   okBones = 0;
    float bMinX = 1e9f, bMinY = 1e9f, bMaxX = -1e9f, bMaxY = -1e9f;

    for (int i = 0; i < 17; ++i) {
        p3d::StagePoint sp;
        ImVec2 scr;
        if (f.stage.anchor(kRigToSlot[i], sp) && ProjectWorld(f, sp.x, sp.y, sp.z, scr)) {
            boneX[i] = scr.x;
            boneY[i] = scr.y;
            boneOk[i] = true;
            ++okBones;
            bMinX = std::min(bMinX, scr.x);
            bMaxX = std::max(bMaxX, scr.x);
            bMinY = std::min(bMinY, scr.y);
            bMaxY = std::max(bMaxY, scr.y);
        }
    }
    pv.boneX = boneX;
    pv.boneY = boneY;
    pv.boneOk = boneOk;
    pv.boneCount = 17;
    pv.hasBones = okBones >= 8;

    // Box from the projected silhouette, padded a little like a real ESP box.
    const p3d::ScreenBounds sb = f.stage.bounds();
    if (sb.valid) {
        const ImVec2 p0 = StageToScreen(f, sb.minX, sb.minY);
        const ImVec2 p1 = StageToScreen(f, sb.maxX, sb.maxY);
        if (p1.x - p0.x > 1.f && p1.y - p0.y > 1.f) {
            const float padX = std::max(3.f, (p1.x - p0.x) * 0.04f);
            const float padTop = std::max(4.f, (p1.y - p0.y) * 0.03f);
            pv.hx = (p0.x + p1.x) * 0.5f;
            pv.hy = p0.y - padTop;
            pv.boxW = (p1.x - p0.x) + padX * 2.f;
            pv.boxH = (p1.y - p0.y) + padTop;
            pv.sx = pv.hx;
            pv.sy = p1.y;
        }
    }
    if (pv.boxW <= 2.f && pv.hasBones) {
        pv.hx = (bMinX + bMaxX) * 0.5f;
        pv.hy = bMinY;
        pv.boxW = (bMaxX - bMinX) + 6.f;
        pv.boxH = (bMaxY - bMinY) + 4.f;
        pv.sx = pv.hx;
        pv.sy = bMaxY;
    }

    const ImU32 colBox = StudioCol(c.espBoxColor, a);
    const ImU32 colSkel = StudioCol(c.espSkelColor, a);
    const ImU32 colName = StudioCol(c.espNameColor, a);
    const ImU32 colWeapon = StudioCol(c.espWeaponColor, a);
    const ImU32 colDist = IM_COL32(255, 255, 255, static_cast<int>(255.f * a + 0.5f));
    const ImU32 colHead = IM_COL32(80, 200, 255, static_cast<int>(255.f * a + 0.5f));
    const ImU32 colShadow = IM_COL32(0, 0, 0, static_cast<int>(200.f * a + 0.5f));
    const EspLayout& layout = c.espLayout;
    const bool geoOk = pv.boxW > 2.f && pv.boxH > 2.f;

    if (geoOk) {
        // Snapline from the bottom-centre of the canvas to the feet anchor.
        if (c.espSnapline) {
            const ImVec2 dst = EspDraw::ElementCenter(pv, EspElemSnapline, layout);
            const ImVec2 origin(f.vp.x + f.vp.w * 0.5f, f.vp.y + f.vp.h);
            dl->AddLine(ImVec2(origin.x + 1.f, origin.y), ImVec2(dst.x + 1.f, dst.y),
                        IM_COL32(0, 0, 0, static_cast<int>(120.f * a + 0.5f)), 2.4f);
            dl->AddLine(origin, dst, colBox, 1.f);
        }

        // Box: dark backing + coloured frame (matches EspDraw::detail::DrawBox).
        if (c.espBox) {
            const float hw = pv.boxW * 0.5f;
            dl->AddRect(ImVec2(pv.hx - hw - 1.f, pv.hy - 1.f),
                        ImVec2(pv.hx + hw + 1.f, pv.hy + pv.boxH + 1.f), colShadow, 0.f, 0, 2.5f);
            dl->AddRect(ImVec2(pv.hx - hw, pv.hy),
                        ImVec2(pv.hx + hw, pv.hy + pv.boxH), colBox, 0.f, 0, 1.8f);
            // Slightly thicker corner ticks in the same colour.
            const float tick = std::min(10.f, pv.boxW * 0.18f);
            dl->AddLine(ImVec2(pv.hx - hw, pv.hy), ImVec2(pv.hx - hw + tick, pv.hy), colBox, 2.8f);
            dl->AddLine(ImVec2(pv.hx + hw - tick, pv.hy), ImVec2(pv.hx + hw, pv.hy), colBox, 2.8f);
            dl->AddLine(ImVec2(pv.hx - hw, pv.hy + pv.boxH), ImVec2(pv.hx - hw + tick, pv.hy + pv.boxH), colBox, 2.8f);
            dl->AddLine(ImVec2(pv.hx + hw - tick, pv.hy + pv.boxH), ImVec2(pv.hx + hw, pv.hy + pv.boxH), colBox, 2.8f);
        }

        // Skeleton: rig edges in ESP slot order (0 head ... 16 footR).
        if (c.espSkeleton) {
            static constexpr int kEdges[][2] = {
                { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 },
                { 2, 5 }, { 5, 6 }, { 6, 7 },
                { 2, 8 }, { 8, 9 }, { 9, 10 },
                { 0, 11 }, { 11, 12 }, { 12, 13 },
                { 0, 14 }, { 14, 15 }, { 15, 16 }
            };
            if (pv.hasBones) {
                for (const auto& e : kEdges) {
                    if (!boneOk[e[0]] || !boneOk[e[1]]) continue;
                    dl->AddLine(ImVec2(boneX[e[0]], boneY[e[0]]), ImVec2(boneX[e[1]], boneY[e[1]]), colSkel, 1.6f);
                }
                if (boneOk[4]) dl->AddCircle(ImVec2(boneX[4], boneY[4]), 3.5f, colSkel, 12, 1.5f);
            } else {
                // Synthetic fallback skeleton in the box (no anchors available).
                const ImVec2 d = EspDraw::OffsetPx(layout[EspElemSkeleton], pv.boxW, pv.boxH);
                const float cx = pv.hx + d.x;
                const float top = pv.hy + d.y;
                const float h = pv.boxH;
                const float shoulder = pv.boxW * 0.48f;
                const float hipW = pv.boxW * 0.28f;
                dl->AddCircle(ImVec2(cx, top + h * 0.10f), pv.boxW * 0.16f, colSkel, 14, 1.6f);
                dl->AddLine(ImVec2(cx, top + h * 0.18f), ImVec2(cx, top + h * 0.55f), colSkel, 1.6f);
                dl->AddLine(ImVec2(cx - shoulder, top + h * 0.30f), ImVec2(cx + shoulder, top + h * 0.30f), colSkel, 1.6f);
                dl->AddLine(ImVec2(cx, top + h * 0.55f), ImVec2(cx - hipW, top + h * 0.98f), colSkel, 1.5f);
                dl->AddLine(ImVec2(cx, top + h * 0.55f), ImVec2(cx + hipW, top + h * 0.98f), colSkel, 1.5f);
            }
        }

        // Head marker: dot on the head bone (EspDraw's signature blue).
        if (c.espHead) {
            const ImVec2 hc = EspDraw::ElementCenter(pv, EspElemHead, layout);
            dl->AddCircleFilled(hc, 6.5f, colHead, 24);
            dl->AddCircle(hc, 6.5f, colShadow, 24, 1.8f);
        }

        if (c.espHealth) DrawEspHealth(dl, pv, layout, a);

        if (c.espName && pv.name && pv.name[0]) {
            const ImVec2 ctr = EspDraw::ElementCenter(pv, EspElemName, layout);
            const ImVec2 ts = ImGui::CalcTextSize(pv.name);
            EspDraw::TextClean(dl, ImVec2(ctr.x - ts.x * 0.5f, ctr.y - ts.y * 0.5f), colName, pv.name);
        }
        if (c.espWeapon && pv.weapon && pv.weapon[0]) {
            const ImVec2 ctr = EspDraw::ElementCenter(pv, EspElemWeapon, layout);
            const ImVec2 ts = ImGui::CalcTextSize(pv.weapon);
            EspDraw::TextClean(dl, ImVec2(ctr.x - ts.x * 0.5f, ctr.y - ts.y * 0.5f), colWeapon, pv.weapon);
        }
        if (c.espDistance) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%.0fm", pv.distance);
            const ImVec2 ctr = EspDraw::ElementCenter(pv, EspElemDistance, layout);
            const ImVec2 ts = ImGui::CalcTextSize(buf);
            EspDraw::TextClean(dl, ImVec2(ctr.x - ts.x * 0.5f, ctr.y - ts.y * 0.5f), colDist, buf);
        }
    }

    // Status pills (top-left).
    {
        const ImU32 acc = StudioCol(c.accentColor);
        const float px0 = f.vp.x + 10.f * gs;
        const float py = f.vp.y + 10.f * gs;
        float x = px0;
        x += DrawPill(dl, x, py, gs,
                      on ? TR(f.host, "ESP включён", "ESP on") : TR(f.host, "ESP выключен", "ESP off"),
                      IM_COL32(10, 14, 18, 195), on ? IM_COL32(236, 244, 242, 255) : IM_COL32(176, 186, 184, 235),
                      on ? ColMulA(acc, 0.75f) : IM_COL32(255, 255, 255, 26), true,
                      on ? acc : IM_COL32(120, 130, 128, 230));
        if (c.espOnlyVisible) {
            x += 6.f * gs;
            DrawPill(dl, x, py, gs, TR(f.host, "Только видимые", "Visible only"),
                     IM_COL32(10, 14, 18, 195), ColMulA(acc, 0.95f), ColMulA(acc, 0.65f));
        }
    }

    dl->PopClipRect();
}

// ===========================================================================
// Chams
// ===========================================================================

namespace {

const char* ChamsStyleName(int style, bool ru) {
    static const char* const kRu[5] = { "Плоский", "Затенённый", "Каркас", "Свечение", "Металл" };
    static const char* const kEn[5] = { "Flat", "Shaded", "Wire", "Glow", "Metallic" };
    const int i = std::clamp(style, 0, 4);
    return ru ? kRu[i] : kEn[i];
}

// Mesh tint + exit colour for a chams style. Mirrors the look of the visual
// tab preview: 0 flat, 1 shaded, 2 wire, 3 glow, 4 metallic.
void ChamsStyleTint(const float col[4], int style, float& r, float& g, float& b) {
    r = std::clamp(col[0], 0.f, 1.f);
    g = std::clamp(col[1], 0.f, 1.f);
    b = std::clamp(col[2], 0.f, 1.f);
    // Near-black picks would make the actor invisible on the dark canvas.
    if (r + g + b < 0.18f) { r = 0.20f; g = 0.90f; b = 0.45f; }
    switch (std::clamp(style, 0, 4)) {
    case 1: // shaded — slightly darker fill
        r *= 0.88f; g *= 0.88f; b *= 0.88f;
        break;
    case 2: { // wire — dark desaturated base, wire cage drawn on top
        const float l = (r + g + b) / 3.f;
        r = 0.10f + l * 0.10f; g = 0.10f + l * 0.10f; b = 0.12f + l * 0.10f;
        break;
    }
    case 3: // glow — brighter fill + halo behind the model
        r = std::min(1.f, r * 1.25f); g = std::min(1.f, g * 1.25f); b = std::min(1.f, b * 1.25f);
        break;
    case 4: // metallic — lifted, slightly cool sheen
        r = std::min(1.f, (r * 0.70f + 0.30f) * 0.90f);
        g = std::min(1.f, (g * 0.70f + 0.33f) * 0.97f);
        b = std::min(1.f, (b * 0.70f + 0.36f) * 1.00f);
        break;
    default: // flat
        break;
    }
}

// Draws the current stage texture cropped to the actor's screen bounds and
// scaled by `scale` around the actor centre (with a pixel shift), tinted by
// `col`. Used for the through-walls echo drawn before the real model.
void DrawGhostEcho(const SceneFrame& f, const ImVec2& bmin, const ImVec2& bmax,
                   float scale, const ImVec2& shift, ImU32 col) {
    if (!f.tex.srv() || f.tex.width() <= 0) return;
    if (!(f.vp.w > 1.f) || !(f.vp.h > 1.f)) return;
    const ImVec2 uv0((bmin.x - f.vp.x) / f.vp.w, (bmin.y - f.vp.y) / f.vp.h);
    const ImVec2 uv1((bmax.x - f.vp.x) / f.vp.w, (bmax.y - f.vp.y) / f.vp.h);
    const ImVec2 c((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
    const ImVec2 a(c.x + (bmin.x - c.x) * scale + shift.x, c.y + (bmin.y - c.y) * scale + shift.y);
    const ImVec2 b(c.x + (bmax.x - c.x) * scale + shift.x, c.y + (bmax.y - c.y) * scale + shift.y);
    f.host.dl()->AddImage(reinterpret_cast<ImTextureID>(f.tex.srv()), a, b, uv0, uv1, col);
}

// Soft radial halo behind the model (glow style / occ glow).
void DrawHalo(const SceneFrame& f, const ImVec2& bmin, const ImVec2& bmax, ImU32 col, float strength) {
    ImDrawList* dl = f.host.dl();
    const ImVec2 c((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
    const float h = std::max(24.f, bmax.y - bmin.y);
    const float pulse = 0.5f + 0.5f * std::sin(f.t * 3.2f);
    for (int i = 0; i < 4; ++i) {
        const float k = 0.60f - 0.095f * static_cast<float>(i);
        const float a = (0.09f + 0.065f * static_cast<float>(i)) * (0.82f + 0.18f * pulse) * strength;
        dl->AddCircleFilled(c, h * k * (1.f + 0.03f * pulse), ColMulA(col, a), 40);
    }
}

// 3D wire cage around the normalized OBJ actor (stands at origin, 1.72 m).
void DrawWireCage(const SceneFrame& f, ImU32 col, float thickness, ImU32 ringCol) {
    const float hx = 0.32f;
    const float hz = 0.42f;
    const float h = 1.72f;
    ImDrawList* dl = f.host.dl();
    ImVec2 p[8];
    bool ok[8];
    for (int i = 0; i < 8; ++i) {
        const float x = (i == 0 || i == 3 || i == 4 || i == 7) ? -hx : hx;
        const float z = (i < 2 || i == 4 || i == 5) ? -hz : hz;
        const float y = (i < 4) ? 0.f : h;
        ok[i] = ProjectAny(f, x, y, z, p[i]);
    }
    static constexpr int kEdges[12][2] = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
        { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
        { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
    };
    for (const auto& e : kEdges) {
        if (!ok[e[0]] || !ok[e[1]]) continue;
        dl->AddLine(p[e[0]], p[e[1]], col, thickness);
    }
    // Horizontal scan rings at 1/3 and 2/3 height.
    for (int r = 0; r < 2; ++r) {
        const float y = h * (0.34f + 0.33f * static_cast<float>(r));
        const int seg = 28;
        ImVec2 prev{};
        bool have = false;
        for (int i = 0; i <= seg; ++i) {
            const float ang = 6.2831853f * static_cast<float>(i % seg) / static_cast<float>(seg);
            ImVec2 q;
            if (ProjectAny(f, std::cos(ang) * hx, y, std::sin(ang) * hz, q)) {
                if (have) dl->AddLine(prev, q, ringCol, std::max(1.f, thickness * 0.8f));
                prev = q;
                have = true;
            } else {
                have = false;
            }
        }
    }
}

} // namespace

void DrawChamsScene(SceneFrame& f) {
    OverlayConfig& c = f.cfg;
    ImDrawList* dl = f.host.dl();
    const bool ru = f.ru;
    const float gs = f.gs;
    const auto& mcg = c.matChams[0];
    const bool on = c.matChamsEnabled && (mcg.visibleEnabled || mcg.hiddenEnabled);
    // Preview mapping: Material style -> existing preview style enum
    // (0 flat, 2 wire, 3 glow, 4 metallic).
    auto mapStyle = [](int material) {
        switch (material) {
        case 1: return 3; // glow
        case 2: return 2; // hologram shown as wire-like ghost
        case 3: return 4; // metallic
        default: return 0; // flat
        }
    };
    const int visStyle = mapStyle(std::clamp(mcg.visibleMaterial, 0, 3));
    const int occStyle = mapStyle(std::clamp(mcg.hiddenMaterial, 0, 3));

    // Pose/tint first, then render the stage image.
    float tr = 1.f, tg = 1.f, tb = 1.f;
    if (on) ChamsStyleTint(mcg.visibleEnabled ? mcg.visibleColor : mcg.hiddenColor, visStyle, tr, tg, tb);
    f.stage.setMeshTint(tr, tg, tb);
    f.stage.setSkeletonVisible(false);
    RenderStage(f);

    // Actor screen bounds (computed from mesh + camera; valid after render).
    ImVec2 bmin(f.vp.x, f.vp.y), bmax(f.vp.x + f.vp.w, f.vp.y + f.vp.h);
    bool haveBox = false;
    {
        const p3d::ScreenBounds sb = f.stage.bounds();
        if (sb.valid) {
            const ImVec2 p0 = StageToScreen(f, sb.minX, sb.minY);
            const ImVec2 p1 = StageToScreen(f, sb.maxX, sb.maxY);
            if (p1.x - p0.x > 1.f && p1.y - p0.y > 1.f) {
                bmin = p0;
                bmax = p1;
                haveBox = true;
            }
        }
    }

    const float muteA = on ? 1.f : kMutedAlpha;

    // Through-walls colour / style (which "behind the wall" chams would use).
    float orr = 0.9f, ogg = 0.2f, obb = 0.25f;
    ChamsStyleTint(mcg.hiddenColor, occStyle, orr, ogg, obb);
    const ImU32 occRgb = StudioCol(orr, ogg, obb, 1.f);
    float vr = 0.20f, vg = 0.90f, vb = 0.45f;
    ChamsStyleTint(mcg.visibleColor, 0, vr, vg, vb); // flat + near-black fallback
    const ImU32 visRgb = StudioCol(vr, vg, vb, 1.f);

    // ---- behind-the-model layer (halo + echoes, re-composited under actor) --
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    if (haveBox) {
        // Visible glow: soft halo behind the actor.
        if (visStyle == 3) {
            DrawHalo(f, bmin, bmax, ColMulA(visRgb, 1.f), (on ? 1.f : 0.45f));
        }
        // Through-walls ghost echoes in the occ colour and style.
        float echoA1 = 0.52f, echoA2 = 0.24f, sc1 = 1.07f, sc2 = 1.16f;
        switch (occStyle) {
        case 1: echoA1 = 0.42f; echoA2 = 0.20f; break;                      // shaded
        case 2: echoA1 = 0.30f; echoA2 = 0.14f; sc1 = 1.05f; sc2 = 1.10f; break; // wire: thin ghost
        case 3: echoA1 = 0.62f; echoA2 = 0.34f; sc1 = 1.08f; sc2 = 1.20f; break; // glow: wider
        case 4: echoA1 = 0.48f; echoA2 = 0.22f; break;                      // metallic
        default: break;
        }
        if (occStyle == 3) DrawHalo(f, bmin, bmax, ColMulA(occRgb, 1.f), 0.75f * (on ? 1.f : 0.5f));
        const float pulse = 1.f + 0.035f * std::sin(f.t * 2.6f);
        DrawGhostEcho(f, bmin, bmax, sc2 * pulse, ImVec2(9.f * gs, -4.f * gs),
                      ColMulA(occRgb, echoA2 * muteA));
        DrawGhostEcho(f, bmin, bmax, sc1, ImVec2(5.f * gs, -2.f * gs),
                      ColMulA(occRgb, echoA1 * muteA));
    }
    // Halo / echoes were painted over the stage image; re-composite the actor
    // texture above them so they read as "behind the model" (transparent texels
    // let everything underneath show through).
    if (f.tex.srv() && f.tex.width() > 0) {
        const ImVec2 v0(f.vp.x, f.vp.y), v1(f.vp.x + f.vp.w, f.vp.y + f.vp.h);
        dl->AddImage(reinterpret_cast<ImTextureID>(f.tex.srv()), v0, v1,
                     ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), IM_COL32_WHITE);
    }
    dl->PopClipRect();

    // ---- in-front overlays --------------------------------------------------
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    if (haveBox) {
        if (visStyle == 2) {
            // Wire: bright 3D cage in the visible colour over the dark mesh.
            const float pulse = 0.82f + 0.18f * std::sin(f.t * 4.0f);
            DrawWireCage(f, ColMulA(visRgb, (0.70f + 0.25f * pulse) * muteA), 1.6f,
                         ColMulA(visRgb, 0.45f * muteA));
        } else if (visStyle == 3) {
            // Glow: pulsing rim ring around the silhouette box.
            const float pulse = 0.5f + 0.5f * std::sin(f.t * 3.2f);
            const ImVec2 pad(6.f * gs + 4.f * pulse, 6.f * gs + 4.f * pulse);
            dl->AddRect(ImVec2(bmin.x - pad.x, bmin.y - pad.y), ImVec2(bmax.x + pad.x, bmax.y + pad.y),
                        ColMulA(visRgb, (0.16f + 0.26f * pulse) * muteA), 10.f * gs, 0, 2.2f);
        } else if (visStyle == 4) {
            // Metallic: moving sheen band clipped to the actor silhouette box.
            const ImVec2 q0(std::max(f.vp.x, bmin.x - 4.f * gs), std::max(f.vp.y, bmin.y - 4.f * gs));
            const ImVec2 q1(std::min(f.vp.x + f.vp.w, bmax.x + 4.f * gs), std::min(f.vp.y + f.vp.h, bmax.y + 4.f * gs));
            if (q1.x > q0.x && q1.y > q0.y) {
                dl->PushClipRect(q0, q1, true);
                const float sweep = std::fmod(std::max(0.f, f.t) / 3.0f, 1.f);
                const float bandW = std::max(16.f * gs, (q1.x - q0.x) * 0.24f);
                const float sx = q0.x - bandW + (q1.x - q0.x + bandW * 2.f) * sweep;
                const ImU8 hi = static_cast<ImU8>(std::clamp(86.f * muteA, 0.f, 255.f));
                dl->AddRectFilledMultiColor(ImVec2(sx - bandW, q0.y), ImVec2(sx + bandW, q1.y),
                                            IM_COL32(225, 238, 255, 0), IM_COL32(225, 238, 255, hi),
                                            IM_COL32(225, 238, 255, hi), IM_COL32(225, 238, 255, 0));
                dl->PopClipRect();
            }
        }
        if (occStyle == 2) {
            // Wire through-walls echo: thin occ-coloured cage behind the actor.
            DrawWireCage(f, ColMulA(occRgb, 0.55f * muteA), 1.2f, ColMulA(occRgb, 0.30f * muteA));
        }
    }

    // Legend + status pills (top-left).
    {
        const float px = f.vp.x + 10.f * gs;
        float py = f.vp.y + 10.f * gs;
        const ImU32 acc = StudioCol(c.accentColor);
        DrawPill(dl, px, py, gs,
                 on ? TR(f.host, "Chams включён", "Chams on") : TR(f.host, "Chams выключен", "Chams off"),
                 IM_COL32(10, 14, 18, 195), on ? IM_COL32(236, 244, 242, 255) : IM_COL32(176, 186, 184, 235),
                 on ? ColMulA(acc, 0.75f) : IM_COL32(255, 255, 255, 26), true,
                 on ? acc : IM_COL32(120, 130, 128, 230));
        py += ImGui::GetTextLineHeight() + 13.f * gs;

        char line[96];
        std::snprintf(line, sizeof(line), "%s: %s", TR(f.host, "Видимые", "Visible"), ChamsStyleName(visStyle, ru));
        DrawSwatchPill(dl, px, py, gs, visRgb, line, IM_COL32(10, 14, 18, 190),
                       on ? IM_COL32(232, 240, 238, 255) : IM_COL32(182, 192, 190, 230),
                       ColMulA(visRgb, on ? 0.55f : 0.25f));
        py += ImGui::GetTextLineHeight() + 12.f * gs;

        std::snprintf(line, sizeof(line), "%s: %s", TR(f.host, "За стенами", "Through walls"), ChamsStyleName(occStyle, ru));
        DrawSwatchPill(dl, px, py, gs, occRgb, line, IM_COL32(10, 14, 18, 190),
                       on ? IM_COL32(232, 240, 238, 255) : IM_COL32(182, 192, 190, 230),
                       ColMulA(occRgb, on ? 0.55f : 0.25f));
    }

    dl->PopClipRect();
}

// ===========================================================================
// Sound ESP
// ===========================================================================

void DrawSoundScene(SceneFrame& f) {
    OverlayConfig& c = f.cfg;
    ImDrawList* dl = f.host.dl();
    const float gs = f.gs;
    const bool on = c.soundEsp;
    const float masterA = on ? 1.f : kMutedAlpha;

    f.stage.setMeshTint(1.f, 1.f, 1.f);
    f.stage.setSkeletonVisible(false);

    // Rest positions of both feet: at t = 0 the Step pose has both legs
    // planted, so the anchors equal the base foot positions. Sampling them
    // from the rig avoids hardcoding and keeps the rings pinned to the ground
    // while the feet lift (the planted foot slides slightly during a step).
    f.stage.setPose(p3d::StagePose::Step, 0.f);
    p3d::StagePoint footL{ 0.12f, 0.f, 0.05f };
    p3d::StagePoint footR{ -0.12f, 0.f, 0.05f };
    if (!f.stage.anchor(13, footL)) footL = p3d::StagePoint{ 0.12f, 0.f, 0.05f };
    if (!f.stage.anchor(16, footR)) footR = p3d::StagePoint{ -0.12f, 0.f, 0.05f };

    // Then pose for the current demo time and render.
    f.stage.setPose(p3d::StagePose::Step, f.t);
    RenderStage(f);

    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);

    const int style = std::clamp(c.soundEspStyle, 0, 2);
    const bool fillStyle = (style == 1) || (style == 0 && c.soundEspFill);
    const int ringCount = (style == 2) ? std::clamp(c.soundEspRingCount, 1, 3) : 1;
    const float dur = std::max(0.05f, c.soundEspDuration);
    const float fadeIn = std::max(0.001f, c.soundEspFadeIn);
    const float startScale = std::max(0.01f, c.soundEspStartScale);
    const float endScale = std::max(0.02f, c.soundEspEndScale);
    const float stagger = std::max(0.001f, c.soundEspStagger);
    // cfg.soundEspRadius is in game units; the diorama amplifies it (1 unit =
    // 4 cm) so the rings read clearly around the 1.7 m actor on the stage.
    const float baseRadius = std::max(1.f, c.soundEspRadius) * 0.04f;
    const float thickness = std::clamp(c.soundEspThickness * StageScale(f), 0.8f, 10.f);
    const float totalLife = dur + static_cast<float>(ringCount - 1) * stagger;
    const float cr = c.soundEspColor[0];
    const float cg = c.soundEspColor[1];
    const float cb = c.soundEspColor[2];
    const float baseAlpha = c.soundEspColor[3] * masterA;
    const float acc[4] = { c.accentColor[0], c.accentColor[1], c.accentColor[2], 1.f };

    // One footstep every 0.5 s. Event k (at t = k * 0.5): even -> right foot
    // has just planted (left leg starts lifting), odd -> left foot.
    const int kMin = std::max(0, static_cast<int>(std::floor((f.t - totalLife) / kStepPeriod)));
    const int kMax = static_cast<int>(std::floor(f.t / kStepPeriod));

    for (int k = kMin; k <= kMax; ++k) {
        const float eventT = static_cast<float>(k) * kStepPeriod;
        const float age = f.t - eventT;
        if (age < 0.f) continue;
        const p3d::StagePoint& foot = (k & 1) ? footL : footR;
        const float cx = foot.x;
        const float cz = foot.z;

        for (int s = 0; s < ringCount; ++s) {
            const float subAge = age - static_cast<float>(s) * stagger;
            if (subAge < 0.f) continue;
            const SoundEsp::Anim an = SoundEsp::Evaluate(subAge, dur, fadeIn, startScale, endScale);
            if (!an.alive || an.alpha <= 0.003f || an.scale <= 0.002f) continue;
            const float a = std::clamp(an.alpha * baseAlpha, 0.f, 1.f);
            const float radius = baseRadius * an.scale;

            // Translucent ground disc (fill style, and contour style with Fill on).
            if (fillStyle && s == 0) {
                DrawDiscAny(f, cx, 0.004f, cz, radius, IM_COL32(
                    static_cast<int>(std::clamp(cr, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(cg, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(std::clamp(cb, 0.f, 1.f) * 255.f + 0.5f),
                    static_cast<int>(a * 90.f + 0.5f)), 40);
            }
            // Dark underlay + bright contour (same layered look as ESP.cpp).
            DrawRingAny(f, cx, 0.006f, cz, radius, IM_COL32(0, 0, 0, static_cast<int>(a * 120.f + 0.5f)),
                        thickness + 1.4f, 44);
            DrawRingAny(f, cx, 0.006f, cz, radius, StudioCol(cr, cg, cb, a), thickness, 44);
        }

        // Chams-on-step burst: accent flash at the foot contact.
        if (c.soundEspChamsBurst) {
            const float bDur = 0.26f;
            if (age < bDur) {
                const float p = age / bDur;
                const float pa = (1.f - p) * (1.f - p) * masterA;
                const float rr = baseRadius * (0.35f + 1.15f * p);
                DrawDiscAny(f, cx, 0.009f, cz, baseRadius * 0.55f,
                            StudioCol(acc, 0.50f * (1.f - p) * masterA), 28);
                DrawRingAny(f, cx, 0.010f, cz, rr, StudioCol(acc, 0.90f * pa),
                            std::max(1.2f, thickness * 1.35f), 40);
            }
        }
    }

    // ---- labels -------------------------------------------------------------
    {
        const ImU32 accU = StudioCol(c.accentColor);
        const float px0 = f.vp.x + 10.f * gs;
        const float py = f.vp.y + 10.f * gs;
        float x = px0;
        x += DrawPill(dl, x, py, gs,
                      on ? TR(f.host, "Sound ESP включён", "Sound ESP on") : TR(f.host, "Sound ESP выключен", "Sound ESP off"),
                      IM_COL32(10, 14, 18, 195), on ? IM_COL32(236, 244, 242, 255) : IM_COL32(176, 186, 184, 235),
                      on ? ColMulA(accU, 0.75f) : IM_COL32(255, 255, 255, 26), true,
                      on ? accU : IM_COL32(120, 130, 128, 230));
        x += 6.f * gs;
        const char* styleName = style == 0 ? TR(f.host, "Контур", "Contour")
                              : style == 1 ? TR(f.host, "Заливка", "Fill")
                                           : TR(f.host, "Волны", "Ripple");
        char styleBuf[96];
        if (style == 2) std::snprintf(styleBuf, sizeof(styleBuf), "%s ×%d", styleName, ringCount);
        else if (fillStyle) std::snprintf(styleBuf, sizeof(styleBuf), "%s + %s", styleName, TR(f.host, "заливка", "fill"));
        else std::snprintf(styleBuf, sizeof(styleBuf), "%s", styleName);
        x += DrawPill(dl, x, py, gs, styleBuf, IM_COL32(10, 14, 18, 195),
                      IM_COL32(230, 240, 238, 255), IM_COL32(255, 255, 255, 30));
        if (c.soundEspChamsBurst) {
            x += 6.f * gs;
            DrawPill(dl, x, py, gs, TR(f.host, "чамсы на шаг", "chams on step"),
                     IM_COL32(10, 14, 18, 195), ColMulA(accU, 0.92f), ColMulA(accU, 0.45f));
        }
    }
    {
        // Bottom-left: step cadence + the live filter conditions.
        char l1[128];
        char l2[128];
        std::snprintf(l1, sizeof(l1), TR(f.host,
            "Шаг каждые 0.5 с · радиус %.0f ед. · жизнь %.2f с",
            "Step every 0.5 s · radius %.0f units · lifetime %.2f s"),
            std::max(1.f, c.soundEspRadius), dur);
        std::snprintf(l2, sizeof(l2), TR(f.host,
            "Условие шага: скорость от %.0f ед/с · дистанция до %.0f ед.",
            "Step gate: speed from %.0f u/s · distance up to %.0f u"),
            std::max(0.f, c.soundEspMinSpeed), std::max(0.f, c.soundEspMaxDist));
        const float lh = ImGui::GetTextLineHeight();
        const float bx = f.vp.x + 10.f * gs;
        const float by2 = f.vp.y + f.vp.h - 8.f * gs - lh;
        const float by1 = by2 - lh - 3.f * gs;
        DrawShadowText(dl, bx, by1, l1, on ? IM_COL32(222, 234, 232, 240) : IM_COL32(170, 182, 180, 220));
        DrawShadowText(dl, bx, by2, l2, on ? IM_COL32(156, 172, 170, 225) : IM_COL32(138, 150, 148, 205));
    }

    dl->PopClipRect();
}

// ===========================================================================
// Grenade trajectory
// ===========================================================================

namespace {

// Studio demo defaults: the first time the page is shown, pitch starts at -8°
// (slightly up, the typical lob). StudioUi resets demo fields on page entry.
void InitGrenadeDemo(StudioUiState& ui) {
    static bool s_done = false;
    const FeatureInfo& fi = Feature(FeatureGrenade);
    const bool fresh = ui.player.time <= 0.0001f &&
                       ui.player.duration == fi.loopSeconds &&
                       ui.camYaw == fi.camYaw && ui.camPitch == fi.camPitch &&
                       ui.camDist == fi.camDist && ui.camTargetY == fi.camTargetY;
    if (!fresh) {
        s_done = false;
        return;
    }
    if (s_done) return;
    s_done = true;
    if (ui.demoType == 0 && ui.demoA == 0.f && ui.demoB == 0.f && ui.demoStrength == 1.f)
        ui.demoB = -8.f;
}

// Game units (X forward-ish, Y right, Z up) -> stage metres:
//   game +X -> stage -Z (into the scene, to the right of the default camera)
//   game +Y -> stage +X (screen right / towards the camera)
//   game +Z -> stage +Y (up)
inline GrenadeTrajectory::Vec3 GToStage(const GrenadeTrajectory::Vec3& g) {
    return { g.y * kGrenadeScale, g.z * kGrenadeScale, -g.x * kGrenadeScale };
}

// Collision boxes in game units. One tall wall slab ~2.9 m in front of the
// default throw (it bounces the default lob back to the actor's feet) plus a
// low crate beside it that catches right-yaw throws.
void BuildGrenadeColliders(GrenadeTrajectory::Box out[2], int& count) {
    count = 2;
    // Wall: game x [230..270] -> stage z [-3.24..-2.76]; y [-120..120] -> stage x [-1.44..1.44]; height 250 u = 3.0 m.
    out[0].min = { 230.f, -120.f, 0.f };
    out[0].max = { 270.f,  120.f, 250.f };
    // Crate: x [200..240] -> z [-2.88..-2.40]; y [120..175] -> x [1.44..2.10]; z [0..130] -> height 1.56 m.
    out[1].min = { 200.f, 120.f, 0.f };
    out[1].max = { 240.f, 175.f, 130.f };
}

// Sample the simulated flight at sim time s (seconds since release).
GrenadeTrajectory::Vec3 SampleResult(const GrenadeTrajectory::Result& r, float s) {
    if (r.pointCount <= 0) return r.restPos;
    if (s <= r.times[0]) return r.points[0];
    for (int i = 0; i + 1 < r.pointCount; ++i) {
        if (s <= r.times[i + 1]) {
            const float t0 = r.times[i];
            const float t1 = r.times[i + 1];
            const float u = (t1 > t0 + 1e-6f) ? Clamp01((s - t0) / (t1 - t0)) : 1.f;
            const GrenadeTrajectory::Vec3& a = r.points[i];
            const GrenadeTrajectory::Vec3& b = r.points[i + 1];
            return { LerpF(a.x, b.x, u), LerpF(a.y, b.y, u), LerpF(a.z, b.z, u) };
        }
    }
    return r.points[r.pointCount - 1];
}

const char* GrenadeName(int typeIdx, bool ru) {
    static const char* const kRu[6] = { "Молотов", "Зажигательная", "Световая", "Осколочная", "Дымовая", "Ложная" };
    static const char* const kEn[6] = { "Molotov", "Incendiary", "Flashbang", "HE grenade", "Smoke", "Decoy" };
    const int i = std::clamp(typeIdx, 0, 5);
    return ru ? kRu[i] : kEn[i];
}

// Draws an axis-aligned game-unit box as a translucent hologram with edges.
void DrawColliderBox(const SceneFrame& f, const GrenadeTrajectory::Box& b, ImU32 fill, ImU32 edge, float thickness) {
    using GrenadeTrajectory::Vec3;
    const Vec3 g[8] = {
        { b.min.x, b.min.y, b.min.z }, { b.max.x, b.min.y, b.min.z },
        { b.max.x, b.max.y, b.min.z }, { b.min.x, b.max.y, b.min.z },
        { b.min.x, b.min.y, b.max.z }, { b.max.x, b.min.y, b.max.z },
        { b.max.x, b.max.y, b.max.z }, { b.min.x, b.max.y, b.max.z }
    };
    ImVec2 p[8];
    bool ok[8];
    for (int i = 0; i < 8; ++i) {
        const Vec3 s = GToStage(g[i]);
        ok[i] = ProjectAny(f, s.x, s.y, s.z, p[i]);
    }
    ImDrawList* dl = f.host.dl();
    static constexpr int kFaces[6][4] = {
        { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 0, 3, 7, 4 },
        { 1, 2, 6, 5 }, { 0, 1, 5, 4 }, { 3, 2, 6, 7 }
    };
    for (const auto& fc : kFaces) {
        if (!ok[fc[0]] || !ok[fc[1]] || !ok[fc[2]] || !ok[fc[3]]) continue;
        const ImVec2 quad[4] = { p[fc[0]], p[fc[1]], p[fc[2]], p[fc[3]] };
        dl->AddConvexPolyFilled(quad, 4, fill);
    }
    static constexpr int kEdges[12][2] = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
        { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
    };
    for (const auto& e : kEdges) {
        if (ok[e[0]] && ok[e[1]]) dl->AddLine(p[e[0]], p[e[1]], edge, thickness);
    }
}

inline ImU32 MixRgb(ImU32 a, ImU32 b, float t) {
    const float u = Clamp01(t);
    const int r = static_cast<int>(LerpF(static_cast<float>(a & 0xFF), static_cast<float>(b & 0xFF), u) + 0.5f);
    const int g = static_cast<int>(LerpF(static_cast<float>((a >> 8) & 0xFF), static_cast<float>((b >> 8) & 0xFF), u) + 0.5f);
    const int bl = static_cast<int>(LerpF(static_cast<float>((a >> 16) & 0xFF), static_cast<float>((b >> 16) & 0xFF), u) + 0.5f);
    return IM_COL32(r, g, bl, 255);
}

// Glowing grenade sprite with a short fading trail along the simulated path.
void DrawGrenadeSprite(const SceneFrame& f, const ImVec2& pos, ImU32 core, float scale,
                       float alpha, ImU32 ringCol, bool held, float tAnim) {
    if (alpha <= 0.004f) return;
    ImDrawList* dl = f.host.dl();
    dl->AddCircleFilled(pos, 10.f * scale, ColMulA(core, 0.22f * alpha), 24);
    dl->AddCircleFilled(pos, 6.2f * scale, ColMulA(core, 0.42f * alpha), 24);
    dl->AddCircleFilled(pos, 4.2f * scale, ColMulA(core, 0.95f * alpha), 20);
    dl->AddCircleFilled(pos, 2.1f * scale, IM_COL32(255, 255, 255, static_cast<int>(235.f * alpha + 0.5f)), 16);
    dl->AddCircle(pos, 4.4f * scale, IM_COL32(0, 0, 0, static_cast<int>(150.f * alpha + 0.5f)), 20, 1.2f);
    if (held) {
        const float pulse = 0.5f + 0.5f * std::sin(tAnim * 6.0f);
        dl->AddCircle(pos, (8.5f + 2.5f * pulse) * scale, ColMulA(ringCol, (0.55f + 0.35f * pulse) * alpha), 24, 1.6f);
    }
}

} // namespace

void DrawGrenadeScene(SceneFrame& f) {
    OverlayConfig& c = f.cfg;
    StudioUiState& ui = f.ui;
    InitGrenadeDemo(ui);
    ImDrawList* dl = f.host.dl();
    const bool ru = f.ru;
    const float gs = f.gs;
    const bool on = c.grenadeTrajectory;
    const float masterA = on ? 1.f : 0.42f;
    const float t = f.t;

    const int typeIdx = std::clamp(ui.demoType, 0, 5);
    const int def = kGrenadeTypes[typeIdx];
    static constexpr int kPaletteSlot[6] = { 1, 1, 2, 3, 0, 4 };
    const int pslot = kPaletteSlot[typeIdx];
    float typeCol[3] = {
        std::clamp(c.grenadeColors[pslot][0], 0.f, 1.f),
        std::clamp(c.grenadeColors[pslot][1], 0.f, 1.f),
        std::clamp(c.grenadeColors[pslot][2], 0.f, 1.f),
    };
    const ImU32 gcol = StudioCol(typeCol[0], typeCol[1], typeCol[2], 1.f); // rgb, alpha 1

    // ---- pose BEFORE RenderStage -------------------------------------------
    if (t < kReleaseTime) {
        f.stage.setPose(p3d::StagePose::Throw, Clamp01(t / kReleaseTime));
    } else {
        f.stage.setPose(p3d::StagePose::Idle, 0.f);
    }
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    f.stage.setSkeletonVisible(false);

    // ---- simulation in game units ------------------------------------------
    const float yawRad = ui.demoA * (3.14159265f / 180.f);
    const float pitchRad = ui.demoB * (3.14159265f / 180.f);
    GrenadeTrajectory::Params params{};
    params.eye = { 0.f, 0.f, 56.f }; // standing eye, floor at groundZ = 0
    // CS convention: negative pitch looks up; forward.z = -sin(pitch).
    params.forward = { std::cos(pitchRad) * std::cos(yawRad),
                       std::cos(pitchRad) * std::sin(yawRad),
                       -std::sin(pitchRad) };
    params.groundZ = 0.f;
    params.throwStrength = std::clamp(ui.demoStrength, 0.f, 1.f);
    params.maxTime = 4.0f;
    GrenadeTrajectory::Box colliders[2];
    int colliderCount = 0;
    BuildGrenadeColliders(colliders, colliderCount);
    params.boxes = colliders;
    params.boxCount = colliderCount;
    const GrenadeTrajectory::Result res = GrenadeTrajectory::Compute(params);
    const bool valid = res.valid && res.pointCount > 0;
    const float restTime = valid ? std::max(0.f, res.restTime) : 0.f;
    const float simT = std::max(0.f, t - kReleaseTime);
    const bool landed = valid && simT >= restTime;
    const float radiusG = GrenadeTrajectory::ImpactRadiusForDefIndex(def);
    const float radiusW = radiusG * kGrenadeScale;

    GrenadeTrajectory::Vec3 spath[GrenadeTrajectory::Result::kMaxPoints];
    if (valid) {
        for (int i = 0; i < res.pointCount; ++i) spath[i] = GToStage(res.points[i]);
    }
    const GrenadeTrajectory::Vec3 restS = valid ? GToStage(res.restPos) : GrenadeTrajectory::Vec3{};
    const GrenadeTrajectory::Vec3 spawnS = valid ? GToStage(res.spawn)
                                                 : GrenadeTrajectory::Vec3{ 0.f, 0.70f, -0.19f };

    // ---- stage image --------------------------------------------------------
    RenderStage(f);

    // ---- colliders: painted over the stage image, then the actor texture is
    // re-composited above them so the actor naturally occludes the wall -----
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    const ImU32 wallFill = IM_COL32(124, 154, 196, static_cast<int>(17.f * masterA + 0.5f));
    const ImU32 wallEdge = IM_COL32(162, 192, 228, static_cast<int>(125.f * masterA + 0.5f));
    for (int i = 0; i < colliderCount; ++i)
        DrawColliderBox(f, colliders[i], wallFill, wallEdge, 1.3f);
    if (f.tex.srv() && f.tex.width() > 0) {
        const ImVec2 v0(f.vp.x, f.vp.y), v1(f.vp.x + f.vp.w, f.vp.y + f.vp.h);
        dl->AddImage(reinterpret_cast<ImTextureID>(f.tex.srv()), v0, v1,
                     ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), IM_COL32_WHITE);
    }
    dl->PopClipRect();

    // ---- overlays -----------------------------------------------------------
    dl->PushClipRect(ImVec2(f.vp.x, f.vp.y), ImVec2(f.vp.x + f.vp.w, f.vp.y + f.vp.h), true);
    const float ks = std::clamp(StageScale(f), 0.75f, 1.6f);
    const ImU32 whiteU = IM_COL32(255, 255, 255, 255);
    const ImU32 gHot = MixRgb(gcol, whiteU, 0.35f);

    // 1) Full predicted arc, faint.
    if (valid && res.pointCount >= 2) {
        ImVec2 prev{};
        bool havePrev = false;
        for (int i = 0; i < res.pointCount; ++i) {
            ImVec2 p;
            if (ProjectAny(f, spath[i].x, spath[i].y, spath[i].z, p)) {
                if (havePrev) dl->AddLine(prev, p, ColMulA(gcol, 0.30f * masterA), 1.5f);
                prev = p;
                havePrev = true;
            } else {
                havePrev = false;
            }
        }
    }

    // 2) Bright travelled part up to the animated playhead.
    if (valid && t >= kReleaseTime) {
        const float sNow = std::min(simT, restTime);
        ImVec2 prev{};
        bool havePrev = false;
        auto pushSeg = [&](const ImVec2& p) {
            if (havePrev) {
                dl->AddLine(prev, p, ColMulA(gcol, 0.16f * masterA), 5.5f);
                dl->AddLine(prev, p, ColMulA(gcol, 0.55f * masterA), 3.0f);
                dl->AddLine(prev, p, ColMulA(gHot, 0.95f * masterA), 1.6f);
            }
            prev = p;
            havePrev = true;
        };
        for (int i = 0; i < res.pointCount; ++i) {
            if (res.times[i] > sNow) break;
            ImVec2 p;
            if (ProjectAny(f, spath[i].x, spath[i].y, spath[i].z, p)) pushSeg(p);
            else havePrev = false;
        }
        const GrenadeTrajectory::Vec3 cs = landed ? restS : GToStage(SampleResult(res, sNow));
        ImVec2 hp;
        if (ProjectAny(f, cs.x, cs.y, cs.z, hp)) pushSeg(hp);
    }

    // 3) Bounce markers (with a small ping when the playhead passes them).
    if (valid) {
        for (int i = 0; i < res.bounceCount; ++i) {
            const GrenadeTrajectory::Vec3 bs = GToStage(res.bounces[i].pos);
            ImVec2 p;
            if (!ProjectAny(f, bs.x, bs.y, bs.z, p)) continue;
            const bool hitYet = simT >= res.bounces[i].time;
            const float ba = (hitYet ? 0.95f : 0.45f) * masterA;
            dl->AddCircleFilled(p, 4.2f * ks, IM_COL32(10, 12, 16, static_cast<int>(175.f * masterA + 0.5f)), 16);
            dl->AddCircle(p, 4.2f * ks, ColMulA(gcol, ba), 16, 1.8f);
            dl->AddCircleFilled(p, 1.7f * ks, ColMulA(whiteU, ba), 12);
            if (hitYet) {
                const float ph = (simT - res.bounces[i].time) / 0.45f;
                if (ph < 1.f) {
                    dl->AddCircle(p, (5.f + 24.f * Smooth01(ph)) * ks,
                                  ColMulA(whiteU, (1.f - ph) * 0.75f * masterA), 24, 1.6f);
                }
            }
        }
    }

    // 4) Landing marker, landing flash and impact zone.
    if (valid) {
        const float gx = restS.x;
        const float gz = restS.z;
        const float gy = 0.012f;
        const float zoneAppear = simT - restTime; // < 0 before landing
        const float la = (landed ? 0.95f : 0.50f) * masterA;

        // Ground ring + vertical pin at the rest point.
        DrawRingAny(f, gx, gy, gz, 0.11f, IM_COL32(0, 0, 0, static_cast<int>(150.f * la + 0.5f)), 3.4f, 28);
        DrawRingAny(f, gx, gy, gz, 0.11f, ColMulA(gcol, la), 1.8f, 28);
        ImVec2 p0, p1;
        if (ProjectAny(f, gx, gy, gz, p0) && ProjectAny(f, gx, restS.y + 0.42f, gz, p1)) {
            dl->AddLine(p0, p1, IM_COL32(0, 0, 0, static_cast<int>(150.f * la + 0.5f)), 3.2f);
            dl->AddLine(p0, p1, ColMulA(gcol, la), 1.8f);
            dl->AddCircleFilled(p1, 3.2f * ks, ColMulA(gcol, la), 14);
            dl->AddCircle(p1, 3.2f * ks, IM_COL32(0, 0, 0, static_cast<int>(150.f * la + 0.5f)), 14, 1.2f);
        }

        // Faint predicted zone outline before landing, so the area reads early.
        if (radiusG > 0.f && !landed) {
            const float prA = 0.22f * masterA * (1.f + 0.12f * std::sin(t * 5.f));
            DrawDiscAny(f, gx, gy, gz, radiusW, ColMulA(gcol, prA * 0.20f), 56);
            DrawRingAny(f, gx, gy + 0.002f, gz, radiusW, ColMulA(gcol, prA),
                        std::max(1.2f, 1.4f * ks), 64);
        }

        // Expanding landing flash.
        if (landed && zoneAppear >= 0.f && zoneAppear < 0.55f) {
            const float p = zoneAppear / 0.55f;
            const float rad = 0.10f + 0.85f * Smooth01(p);
            DrawRingAny(f, gx, gy, gz, rad,
                        ColMulA(gHot, (1.f - p) * (1.f - p) * 0.90f * masterA), 2.4f, 40);
        }

        // Impact zone for grenades with an area effect.
        if (radiusG > 0.f && landed) {
            const float zoneIn = Clamp01(zoneAppear / 0.32f);
            const bool fire = (def == 46 || def == 48);
            const float flickA = 0.5f + 0.5f * std::sin(t * 19.f);
            const float flickB = 0.5f + 0.5f * std::sin(t * 31.f + 1.3f);
            const float flick = fire ? (0.68f + 0.32f * (0.65f * flickA + 0.35f * flickB))
                              : (def == 43 ? (0.74f + 0.26f * flickB) : (0.84f + 0.16f * flickA));
            const float wobble = fire ? (1.f + 0.016f * std::sin(t * 23.f) + 0.010f * std::sin(t * 37.f + 0.7f))
                                      : (1.f + 0.010f * std::sin(t * 9.f + 0.4f));
            const float za = zoneIn * flick * masterA;
            const float rw = radiusW * wobble;
            const float zc0 = typeCol[0], zc1 = typeCol[1], zc2 = typeCol[2];
            // Larger zones stay subtle so the canvas does not drown in colour.
            const float fillA = std::clamp(0.34f / (1.f + radiusW * 0.45f), 0.06f, 0.34f) * za;

            DrawDiscAny(f, gx, gy, gz, rw, StudioCol(zc0, zc1, zc2, fillA), 56);
            if (fire) {
                DrawDiscAny(f, gx, gy, gz, rw * 0.66f, StudioCol(zc0, zc1, zc2, fillA * 0.85f), 44);
                DrawDiscAny(f, gx, gy, gz, rw * 0.34f, StudioCol(1.f, 0.82f, 0.38f, fillA * 0.95f), 36);
            } else if (def == 43) {
                DrawDiscAny(f, gx, gy, gz, rw * 0.25f, StudioCol(1.f, 1.f, 0.85f, fillA * 1.10f), 36);
            }

            const float edgeThick = std::max(1.8f, 2.4f * ks);
            DrawRingAny(f, gx, gy + 0.002f, gz, rw, IM_COL32(0, 0, 0, static_cast<int>(140.f * za + 0.5f)),
                        edgeThick + 1.6f, 64);
            DrawRingAny(f, gx, gy + 0.002f, gz, rw,
                        StudioCol(std::min(1.f, zc0 * 1.08f), std::min(1.f, zc1 * 1.08f),
                                  std::min(1.f, zc2 * 1.08f), 0.95f * za), edgeThick, 64);
            DrawRingAny(f, gx, gy + 0.002f, gz, rw * 0.965f,
                        StudioCol(zc0, zc1, zc2, 0.35f * za), std::max(1.f, 1.2f * ks), 56);
        }
    }

    // 5) Grenade sprite + short fading trail.
    {
        GrenadeTrajectory::Vec3 cur{};
        bool isHeld = false;
        if (t < kReleaseTime) {
            isHeld = true;
            p3d::StagePoint hand{ -0.38f, 1.12f, 0.18f };
            p3d::StagePoint h;
            if (f.stage.anchor(10, h)) hand = h;
            // Hold in the throwing hand, then ease into the simulated spawn
            // during the forward snap so the release has no visible jump.
            const float u = Smooth01((t - 0.34f) / std::max(0.01f, kReleaseTime - 0.34f));
            cur = { LerpF(hand.x, spawnS.x, u), LerpF(hand.y, spawnS.y, u), LerpF(hand.z, spawnS.z, u) };
        } else if (valid) {
            cur = landed ? restS : GToStage(SampleResult(res, std::min(simT, restTime)));
        } else {
            cur = spawnS;
        }

        if (valid && t >= kReleaseTime) {
            for (int k = 10; k >= 1; --k) {
                const float ts = simT - static_cast<float>(k) * 0.016f;
                if (ts < 0.f) continue;
                const GrenadeTrajectory::Vec3 q = GToStage(SampleResult(res, std::min(ts, restTime)));
                ImVec2 p;
                if (!ProjectAny(f, q.x, q.y, q.z, p)) continue;
                const float fa = 1.f - static_cast<float>(k) / 11.f;
                dl->AddCircleFilled(p, (4.6f - 0.30f * static_cast<float>(k)) * ks,
                                    ColMulA(gcol, 0.42f * fa * masterA), 16);
            }
        }
        ImVec2 sp;
        if (ProjectAny(f, cur.x, cur.y, cur.z, sp)) {
            DrawGrenadeSprite(f, sp, gcol, ks * (isHeld ? 0.86f : 1.f), on ? 1.f : 0.55f,
                              StudioCol(c.accentColor, 1.f), isHeld, t);
        }
    }

    // 6) Labels.
    {
        const ImU32 acc = StudioCol(c.accentColor);
        const float px = f.vp.x + 10.f * gs;
        const float py = f.vp.y + 10.f * gs;
        DrawPill(dl, px, py, gs,
                 on ? TR(f.host, "Траектория гранат", "Grenade trajectory")
                    : TR(f.host, "Траектория выключена", "Trajectory off"),
                 IM_COL32(10, 14, 18, 195), on ? IM_COL32(236, 244, 242, 255) : IM_COL32(176, 186, 184, 235),
                 on ? ColMulA(acc, 0.75f) : IM_COL32(255, 255, 255, 26), true,
                 on ? acc : IM_COL32(120, 130, 128, 230));
        DrawSwatchPill(dl, px, py + ImGui::GetTextLineHeight() + 13.f * gs, gs, gcol,
                       GrenadeName(typeIdx, ru), IM_COL32(10, 14, 18, 185),
                       IM_COL32(232, 240, 238, 250), ColMulA(gcol, 0.45f));
    }
    {
        char buf[192];
        const float tl = valid ? kReleaseTime + restTime : 0.f;
        if (valid && radiusG > 0.f) {
            std::snprintf(buf, sizeof(buf),
                          TR(f.host, "%s · падение t = %.2f с · зона: %.0f ед.",
                                     "%s · landing t = %.2f s · zone: %.0f u"),
                          GrenadeName(typeIdx, ru), tl, radiusG);
        } else if (valid) {
            std::snprintf(buf, sizeof(buf),
                          TR(f.host, "%s · падение t = %.2f с · без зоны",
                                     "%s · landing t = %.2f s · no zone"),
                          GrenadeName(typeIdx, ru), tl);
        } else {
            std::snprintf(buf, sizeof(buf), "%s", GrenadeName(typeIdx, ru));
        }
        const float tw = ImGui::CalcTextSize(buf).x;
        const float lh = ImGui::GetTextLineHeight();
        const float bx = f.vp.x + 10.f * gs;
        const float by = f.vp.y + f.vp.h - 8.f * gs - lh;
        dl->AddRectFilled(ImVec2(bx - 6.f * gs, by - 4.f * gs),
                          ImVec2(bx + tw + 7.f * gs, by + lh + 4.f * gs),
                          IM_COL32(10, 14, 18, 175), 5.f * gs);
        DrawShadowText(dl, bx, by, buf,
                       on ? IM_COL32(230, 240, 238, 245) : IM_COL32(176, 188, 186, 225));
    }

    dl->PopClipRect();
}

} // namespace Studio
} // namespace Silenzio
