#include "Silenzio/Studio/StudioShared.h"

#include "Silenzio/Input/BindRegistry.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Silenzio {
namespace Studio {

namespace {

constexpr float kPi  = 3.14159265f;
constexpr float kTau = 6.2831853f;

constexpr ImU32 kInk        = IM_COL32(237, 242, 241, 255);
constexpr ImU32 kInkDim     = IM_COL32(168, 182, 179, 232);
constexpr ImU32 kInkFaint   = IM_COL32(132, 146, 143, 180);
constexpr ImU32 kDanger     = IM_COL32(235, 86, 88, 255);
constexpr ImU32 kWarn       = IM_COL32(245, 178, 66, 255);
constexpr ImU32 kCardBg     = IM_COL32(12, 16, 17, 226);
constexpr ImU32 kCardGlass  = IM_COL32(20, 29, 31, 188);
constexpr ImU32 kCardLine   = IM_COL32(237, 242, 241, 32);
constexpr ImU32 kCardLineG  = IM_COL32(237, 242, 241, 60);

inline float Frac(float x) { return x - std::floor(x); }

// Deterministic 0..1 hash (no state -> scrubbing and pausing stay stable).
inline float Hash01(unsigned int n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 16;
    return static_cast<float>(n & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

// Multiplies the existing alpha of a packed colour.
inline ImU32 Fade(ImU32 col, float mul) {
    const float a = static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFFu) / 255.f;
    const ImU32 ai = static_cast<ImU32>(std::clamp(a * mul, 0.f, 1.f) * 255.f + 0.5f);
    return (col & ~static_cast<ImU32>(IM_COL32_A_MASK)) | (ai << IM_COL32_A_SHIFT);
}

inline ImU32 AccentCol(const OverlayConfig& cfg, float a = 1.f) {
    return StudioCol(cfg.accentColor[0], cfg.accentColor[1], cfg.accentColor[2],
                     std::clamp(a * cfg.accentColor[3], 0.f, 1.f));
}

ImFont* BodyFont(const SceneFrame& f) { return f.host.r ? f.host.r->fontBody_ : nullptr; }
ImFont* BoldFont(const SceneFrame& f) { return f.host.r ? f.host.r->fontBold_ : nullptr; }

ImVec2 TextSizeF(ImFont* font, float size, const char* text) {
    if (!text || !text[0]) return ImVec2(0.f, 0.f);
    if (font) return font->CalcTextSizeA(size, 1.0e9f, 0.f, text);
    return ImGui::CalcTextSize(text);
}

void TextF(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text) {
    if (!text || !text[0]) return;
    if (font) dl->AddText(font, size, pos, col, text);
    else dl->AddText(pos, col, text);
}

// Rounded HUD-style card backing (solid or Liquid-Glass look from cfg).
void CardBack(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const OverlayConfig& cfg,
              float rounding, float alpha = 1.f) {
    dl->AddRectFilled(ImVec2(mn.x, mn.y + 2.f), ImVec2(mx.x + 1.f, mx.y + 3.f),
                      Fade(IM_COL32(0, 0, 0, 70), alpha), rounding);
    if (cfg.hudLiquidGlass) {
        dl->AddRectFilled(mn, mx, Fade(kCardGlass, alpha), rounding);
        const float gH = std::min((mx.y - mn.y) * 0.55f, 46.f);
        if (gH > 2.f) {
            dl->AddRectFilledMultiColor(ImVec2(mn.x + 2.f, mn.y + 2.f), ImVec2(mx.x - 2.f, mn.y + gH),
                                        Fade(IM_COL32(255, 255, 255, 26), alpha),
                                        Fade(IM_COL32(255, 255, 255, 26), alpha),
                                        Fade(IM_COL32(255, 255, 255, 0), alpha),
                                        Fade(IM_COL32(255, 255, 255, 0), alpha));
        }
        dl->AddRect(mn, mx, Fade(kCardLineG, alpha), rounding, 0, 1.f);
    } else {
        dl->AddRectFilled(mn, mx, Fade(kCardBg, alpha), rounding);
        dl->AddRect(mn, mx, Fade(kCardLine, alpha), rounding, 0, 1.f);
    }
}

// Small rounded pill with text; returns its bottom-right corner.
ImVec2 Chip(ImDrawList* dl, ImFont* font, float fs, ImVec2 pos, const char* text,
            ImU32 fg, ImU32 bg, float padX, float padY) {
    const ImVec2 ts = TextSizeF(font, fs, text);
    const ImVec2 mx(pos.x + ts.x + padX * 2.f, pos.y + ts.y + padY * 2.f);
    dl->AddRectFilled(pos, mx, bg, 5.f);
    TextF(dl, font, fs, ImVec2(pos.x + padX, pos.y + padY), fg, text);
    return mx;
}

// Free-floating label clamped inside bounds.
void Tag(ImDrawList* dl, ImFont* font, float fs, ImVec2 p, ImVec2 bmin, ImVec2 bmax,
         const char* text, ImU32 fg, ImU32 bg) {
    const ImVec2 ts = TextSizeF(font, fs, text);
    const float px = 5.f, py = 2.f;
    ImVec2 mn(p.x, p.y);
    mn.x = std::clamp(mn.x, bmin.x, std::max(bmin.x, bmax.x - ts.x - px * 2.f));
    mn.y = std::clamp(mn.y, bmin.y, std::max(bmin.y, bmax.y - ts.y - py * 2.f));
    dl->AddRectFilled(mn, ImVec2(mn.x + ts.x + px * 2.f, mn.y + ts.y + py * 2.f), bg, 5.f);
    TextF(dl, font, fs, ImVec2(mn.x + px, mn.y + py), fg, text);
}

void DrawCross(ImDrawList* dl, ImVec2 p, float gap, float len, float th, ImU32 col, bool outline) {
    if (outline) {
        const ImU32 sh = IM_COL32(0, 0, 0, 150);
        const float o = th + 2.2f;
        dl->AddLine(ImVec2(p.x - gap - len, p.y), ImVec2(p.x - gap, p.y), sh, o);
        dl->AddLine(ImVec2(p.x + gap, p.y), ImVec2(p.x + gap + len, p.y), sh, o);
        dl->AddLine(ImVec2(p.x, p.y - gap - len), ImVec2(p.x, p.y - gap), sh, o);
        dl->AddLine(ImVec2(p.x, p.y + gap), ImVec2(p.x, p.y + gap + len), sh, o);
    }
    dl->AddLine(ImVec2(p.x - gap - len, p.y), ImVec2(p.x - gap, p.y), col, th);
    dl->AddLine(ImVec2(p.x + gap, p.y), ImVec2(p.x + gap + len, p.y), col, th);
    dl->AddLine(ImVec2(p.x, p.y - gap - len), ImVec2(p.x, p.y - gap), col, th);
    dl->AddLine(ImVec2(p.x, p.y + gap), ImVec2(p.x, p.y + gap + len), col, th);
}

} // namespace

// ===========================================================================
// 1. Crosshair & world FX
// ===========================================================================
void DrawWorldScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    const float t = f.t;
    const float D = std::max(0.25f, f.player.duration);
    const float inten = std::clamp(cfg.fxIntensity, 0.05f, 1.f);
    const float area = std::clamp((w * h) / (520.f * 320.f), 0.35f, 4.f);
    const ImU32 accent = AccentCol(cfg, 1.f);

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // ---- Rain: slanted streaks falling in periodic cycles (seamless loop) ----
    if (cfg.fxRain) {
        const int count = std::clamp(static_cast<int>((70.f + 90.f * inten) * area), 16, 260);
        const ImU32 base = StudioCol(cfg.fxRainColor, 0.55f + 0.45f * inten);
        for (int i = 0; i < count; ++i) {
            const unsigned int seed = static_cast<unsigned int>(i) * 9781u + 1337u;
            const float r1 = Hash01(seed);
            const float r2 = Hash01(seed + 17u);
            const float r3 = Hash01(seed + 53u);
            const int cycles = 3 + (i % 3);
            const float ph = Frac(r2 + t * static_cast<float>(cycles) / D);
            const float len = (18.f + 22.f * r3) * gs;
            const float span = h + len * 2.f;
            const float yy = y0 - len + ph * span;
            const float xx = x0 + r1 * w;
            const ImU32 col = Fade(base, 0.45f + 0.55f * r3);
            dl->AddLine(ImVec2(xx, yy), ImVec2(xx - len * 0.28f, yy + len), col,
                        (1.2f + 1.0f * r3) * gs);
        }
    }

    // ---- Snow: slow soft dots with periodic sway ----
    if (cfg.fxSnow) {
        const int count = std::clamp(static_cast<int>((30.f + 45.f * inten) * area), 10, 180);
        const ImU32 base = StudioCol(cfg.fxSnowColor, 0.55f + 0.45f * inten);
        for (int i = 0; i < count; ++i) {
            const unsigned int seed = static_cast<unsigned int>(i) * 6151u + 7919u;
            const float r1 = Hash01(seed);
            const float r2 = Hash01(seed + 23u);
            const float r3 = Hash01(seed + 71u);
            const int cycles = 1 + (i % 2);
            const float ph = Frac(r2 + t * static_cast<float>(cycles) / D);
            const float yy = y0 - 8.f * gs + ph * (h + 16.f * gs);
            const float sway = std::sin(kTau * (static_cast<float>(1 + (i % 3)) * t / D + r3 + ph));
            const float xx = x0 - 14.f * gs + r1 * (w + 28.f * gs) + sway * 14.f * gs;
            const float edge = std::min(1.f, std::min(ph, 1.f - ph) * 8.f);
            const float rad = (1.1f + 1.9f * r3) * gs;
            const ImU32 col = Fade(base, 0.55f + 0.45f * r3);
            dl->AddCircleFilled(ImVec2(xx, yy), rad * 2.3f, Fade(col, 0.22f * edge), 12);
            dl->AddCircleFilled(ImVec2(xx, yy), rad, Fade(col, edge), 12);
        }
    }

    // ---- Sparks: embers rising near the bottom edge ----
    if (cfg.fxSparks) {
        const int count = std::clamp(static_cast<int>((16.f + 22.f * inten) * area), 6, 90);
        const ImU32 base = StudioCol(cfg.fxSparksColor, 0.6f + 0.4f * inten);
        for (int i = 0; i < count; ++i) {
            const unsigned int seed = static_cast<unsigned int>(i) * 4099u + 3331u;
            const float r1 = Hash01(seed);
            const float r2 = Hash01(seed + 29u);
            const float r3 = Hash01(seed + 61u);
            const int cycles = 2 + (i % 3);
            const float ph = Frac(r2 + t * static_cast<float>(cycles) / D); // 0 bottom -> 1 top
            const float rise = h * 0.42f * (0.45f + 0.55f * r3);
            const float yy = y1 - 4.f * gs - ph * rise;
            const float xx = x0 + r1 * w + std::sin(kTau * (ph * static_cast<float>(1 + (i % 2)) + r3)) * 10.f * gs;
            const float fade = std::sin(kPi * ph);
            const float rad = (1.1f + 1.5f * r3) * gs;
            dl->AddCircleFilled(ImVec2(xx, yy), rad * 2.8f, Fade(base, 0.16f * fade), 10);
            dl->AddCircleFilled(ImVec2(xx, yy), rad, Fade(base, fade), 10);
            dl->AddLine(ImVec2(xx, yy), ImVec2(xx + 0.8f * gs, yy + (5.f + 7.f * r3) * gs),
                        Fade(base, fade * 0.6f), 1.2f * gs);
        }
    }

    // ---- Crosshair at canvas centre (same geometry as DrawWorldPreview) ----
    const float sc = std::clamp(std::min(w, h) / 150.f, 1.0f, 2.6f);
    if (cfg.crosshairCustom) {
        const ImU32 col = StudioCol(cfg.crosshairColor);
        const float len = cfg.crosshairSize * sc;
        const float gap = cfg.crosshairGap * sc;
        const float th = std::max(1.f, cfg.crosshairThick * sc);
        const ImVec2 c(cx, cy);
        // dark outline for readability over the 3D scene
        const ImU32 outline = IM_COL32(0, 0, 0, 130);
        dl->AddLine(ImVec2(c.x - gap - len, c.y), ImVec2(c.x - gap, c.y), outline, th + 2.f);
        dl->AddLine(ImVec2(c.x + gap, c.y), ImVec2(c.x + gap + len, c.y), outline, th + 2.f);
        dl->AddLine(ImVec2(c.x, c.y - gap - len), ImVec2(c.x, c.y - gap), outline, th + 2.f);
        dl->AddLine(ImVec2(c.x, c.y + gap), ImVec2(c.x, c.y + gap + len), outline, th + 2.f);
        dl->AddLine(ImVec2(c.x - gap - len, c.y), ImVec2(c.x - gap, c.y), col, th);
        dl->AddLine(ImVec2(c.x + gap, c.y), ImVec2(c.x + gap + len, c.y), col, th);
        dl->AddLine(ImVec2(c.x, c.y - gap - len), ImVec2(c.x, c.y - gap), col, th);
        dl->AddLine(ImVec2(c.x, c.y + gap), ImVec2(c.x, c.y + gap + len), col, th);
    } else {
        dl->AddCircleFilled(ImVec2(cx, cy), 1.5f * sc, IM_COL32(140, 146, 154, 200), 10);
        const char* off = TR(f.host, "прицел выключен", "crosshair off");
        const float fs = 11.f * gs;
        const ImVec2 ts = TextSizeF(body, fs, off);
        TextF(dl, body, fs, ImVec2(cx - ts.x * 0.5f, cy + 14.f * gs), IM_COL32(190, 198, 196, 215), off);
    }

    // ---- Hitmarker: appears briefly every 1.5 s on the target's chest ----
    ImVec2 chest(cx, cy);
    ProjectWorld(f, 0.f, 1.32f, 0.f, chest);
    if (cfg.hitmarker) {
        const float period = 1.5f;
        const float c = std::fmod(t, period);
        const float dur = 0.38f;
        if (c < dur) {
            const float p = c / dur;
            const float alpha = (1.f - p) * (1.f - p);
            const float inner = (5.f + 4.f * p) * gs;
            const float outer = inner + (7.f - 2.5f * p) * gs;
            const ImU32 hc = Fade(IM_COL32(245, 245, 248, 255), 0.2f + 0.8f * alpha);
            const float th = 2.0f * gs;
            for (int i = 0; i < 4; ++i) {
                const float sx = (i == 0 || i == 2) ? -1.f : 1.f;
                const float sy = (i < 2) ? -1.f : 1.f;
                const float inv = 0.70710678f;
                dl->AddLine(ImVec2(chest.x + sx * inv * inner, chest.y + sy * inv * inner),
                            ImVec2(chest.x + sx * inv * outer, chest.y + sy * inv * outer), hc, th);
            }
            dl->AddCircle(chest, (10.f + 16.f * p) * gs, Fade(accent, 0.4f * alpha), 24, 1.4f * gs);
            dl->AddCircleFilled(chest, 1.8f * gs, Fade(IM_COL32(245, 245, 248, 255), 0.25f + 0.75f * alpha), 10);
        }
    }

    // ---- Kill animation: short burst + stylised skull every 3 s ----
    if (cfg.fxKillAnim) {
        const float period = 3.0f;
        const float c = std::fmod(t, period);
        const float dur = 1.1f;
        if (c < dur) {
            const float p = c / dur;
            const float fade = 1.f - p;
            ImVec2 head(cx, cy - 30.f * gs);
            ProjectWorld(f, 0.f, 1.60f, 0.f, head);
            const ImU32 kc = StudioCol(cfg.fxKillColor);
            const float r0 = (9.f + 26.f * p) * gs;
            const float r1 = r0 + (11.f - 5.f * p) * gs;
            const int rays = 12;
            for (int i = 0; i < rays; ++i) {
                const float a = kTau * static_cast<float>(i) / static_cast<float>(rays) + 0.25f;
                const ImVec2 d(std::cos(a), std::sin(a));
                dl->AddLine(ImVec2(head.x + d.x * r0, head.y + d.y * r0),
                            ImVec2(head.x + d.x * r1, head.y + d.y * r1),
                            Fade(kc, 0.85f * fade), (2.4f - 1.2f * p) * gs);
            }
            dl->AddCircle(head, (8.f + 22.f * p) * gs, Fade(kc, 0.5f * fade), 32, 1.8f * gs);
            // stylised skull marker
            const float skR = 8.5f * gs;
            dl->AddCircleFilled(head, skR + 2.5f * gs, IM_COL32(10, 12, 14, 180), 20);
            dl->AddCircleFilled(head, skR, Fade(kc, 0.4f + 0.45f * fade), 20);
            dl->AddCircle(head, skR, Fade(IM_COL32(245, 245, 248, 240), 0.35f + 0.65f * fade), 20, 1.6f * gs);
            dl->AddCircleFilled(ImVec2(head.x - 3.f * gs, head.y - 1.2f * gs), 2.0f * gs, IM_COL32(16, 14, 16, 235), 12);
            dl->AddCircleFilled(ImVec2(head.x + 3.f * gs, head.y - 1.2f * gs), 2.0f * gs, IM_COL32(16, 14, 16, 235), 12);
            dl->AddRectFilled(ImVec2(head.x - 2.2f * gs, head.y + 4.8f * gs),
                              ImVec2(head.x + 2.2f * gs, head.y + 8.4f * gs),
                              Fade(IM_COL32(245, 245, 248, 240), 0.35f + 0.65f * fade), 1.2f);
        }
    }

    // ---- Captions ----
    const bool anyOn = cfg.crosshairCustom || cfg.hitmarker || cfg.fxRain || cfg.fxSnow ||
                       cfg.fxSparks || cfg.fxKillAnim;
    {
        char line[128];
        std::snprintf(line, sizeof(line), "%s  ·  FX %.0f%%",
                      TR(f.host, "Прицел и мир", "Crosshair & world"), inten * 100.f);
        const float fs = 11.f * gs;
        Chip(dl, bold, fs, ImVec2(x0 + 10.f * gs, y0 + 10.f * gs), line,
             Fade(kInk, anyOn ? 0.94f : 0.6f), Fade(kCardBg, 0.86f), 8.f * gs, 4.f * gs);
    }
    {
        struct ChipItem { const char* label; ImU32 col; };
        ChipItem items[6];
        int n = 0;
        if (cfg.crosshairCustom)
            items[n++] = { TR(f.host, "прицел", "crosshair"),
                           StudioCol(cfg.crosshairColor[0], cfg.crosshairColor[1], cfg.crosshairColor[2], 1.f) };
        if (cfg.hitmarker)
            items[n++] = { "hitmarker", kInk };
        if (cfg.fxRain)
            items[n++] = { TR(f.host, "дождь", "rain"),
                           StudioCol(cfg.fxRainColor[0], cfg.fxRainColor[1], cfg.fxRainColor[2], 1.f) };
        if (cfg.fxSnow)
            items[n++] = { TR(f.host, "снег", "snow"),
                           StudioCol(cfg.fxSnowColor[0], cfg.fxSnowColor[1], cfg.fxSnowColor[2], 1.f) };
        if (cfg.fxSparks)
            items[n++] = { TR(f.host, "искры", "sparks"),
                           StudioCol(cfg.fxSparksColor[0], cfg.fxSparksColor[1], cfg.fxSparksColor[2], 1.f) };
        if (cfg.fxKillAnim)
            items[n++] = { TR(f.host, "kill fx", "kill fx"),
                           StudioCol(cfg.fxKillColor[0], cfg.fxKillColor[1], cfg.fxKillColor[2], 1.f) };
        const float cfs = 10.5f * gs;
        const float padX = 7.f * gs, padY = 3.f * gs;
        const float chipH = TextSizeF(body, cfs, "Ag").y + padY * 2.f;
        float px = x0 + 10.f * gs;
        const float py = y1 - 10.f * gs - chipH;
        for (int i = 0; i < n; ++i) {
            const float cw = TextSizeF(body, cfs, items[i].label).x + padX * 2.f;
            if (px + cw > x1 - 8.f * gs) break;
            Chip(dl, body, cfs, ImVec2(px, py), items[i].label, items[i].col,
                 Fade(kCardBg, 0.88f), padX, padY);
            px += cw + 5.f * gs;
        }
        if (n == 0) {
            TextF(dl, body, 11.f * gs, ImVec2(x0 + 10.f * gs, y1 - 26.f * gs), Fade(kInkDim, 0.9f),
                  TR(f.host, "включите эффекты справа", "enable effects on the right"));
        }
    }

    dl->PopClipRect();
}

// ===========================================================================
// 2. HUD
// ===========================================================================
void DrawHudScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    const float t = f.t;
    const float padX = 10.f * gs, padY = 7.f * gs;
    const ImU32 accent = AccentCol(cfg, 1.f);
    const ImU32 textCol = IM_COL32(237, 242, 241, 245);
    const ImU32 dimCol = IM_COL32(160, 176, 173, 225);

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // Darken the 3D backdrop so HUD cards read like over a game frame.
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(8, 11, 13, 96));

    // Top-left position from cfg.hudLayout (normalized 0..1 inside the canvas).
    auto cardPos = [&](int elem, float cw, float ch) -> ImVec2 {
        const HudElementPos& p = cfg.hudLayout[elem];
        const float nx = std::isfinite(p.nx) ? std::clamp(p.nx, 0.f, 1.f) : 0.f;
        const float ny = std::isfinite(p.ny) ? std::clamp(p.ny, 0.f, 1.f) : 0.f;
        const float px = x0 + 6.f * gs + nx * std::max(0.f, w - cw - 12.f * gs);
        const float py = y0 + 6.f * gs + ny * std::max(0.f, h - ch - 12.f * gs);
        return ImVec2(px, py);
    };

    // (a) Watermark ---------------------------------------------------------
    if (cfg.showWatermark) {
        char line[160];
        const char* nick = cfg.watermarkNick[0] ? cfg.watermarkNick : "player";
        std::snprintf(line, sizeof(line), "SILENZIO  |  %s  |  144 FPS", nick);
        const float fsWm = 12.5f * gs;
        const float barW = 3.f * gs;
        const ImVec2 ts = TextSizeF(bold, fsWm, line);
        const float cw = padX * 2.f + barW + 7.f * gs + ts.x;
        const float ch = ts.y + padY * 2.f;
        const ImVec2 mn = cardPos(HudElemWatermark, cw, ch);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 9.f * gs);
        dl->AddRectFilled(ImVec2(mn.x + padX, mn.y + padY),
                          ImVec2(mn.x + padX + barW, mn.y + ch - padY), accent, barW * 0.5f);
        const float tx = mn.x + padX + barW + 7.f * gs;
        const float ty = mn.y + padY;
        const char* brand = "SILENZIO";
        TextF(dl, bold, fsWm, ImVec2(tx, ty), accent, brand);
        const float bw = TextSizeF(bold, fsWm, brand).x;
        TextF(dl, bold, fsWm, ImVec2(tx + bw, ty), textCol, line + 8);
    }

    // (b) Bind HUD ----------------------------------------------------------
    if (cfg.showBindsHud) {
        struct Row { std::string name, key, mode; bool active; };
        std::vector<Row> rows;
        {
            const auto real = Binds::BuildHudBindRows(cfg, f.ru);
            for (const auto& r : real) {
                Row row;
                row.name = r.name; row.key = r.key; row.mode = r.mode; row.active = r.active;
                rows.push_back(row);
            }
        }
        if (rows.empty()) {
            // Preview fallback: show what the bind list looks like when binds are active.
            auto demo = [&](const char* ru, const char* en, const KeyBind& kb, int fallbackVk) {
                Row row;
                row.name = TR(f.host, ru, en);
                const int vk = KeyBindValidVk(kb.vk) ? kb.vk : fallbackVk;
                row.key = KeyName(vk, f.ru);
                row.mode = (kb.mode == BindMode::Toggle) ? TR(f.host, "Нажатие", "Toggle")
                                                         : TR(f.host, "Зажатие", "Hold");
                row.active = false;
                rows.push_back(row);
            };
            demo("ESP", "ESP", cfg.bindEsp, VK_XBUTTON1);
            demo("Аимбот", "Aimbot", cfg.aimBind, VK_XBUTTON2);
            demo("Триггербот", "Triggerbot", cfg.triggerBind, VK_XBUTTON1);
            demo("Банихоп", "Bunny hop", cfg.bindBhop, VK_SPACE);
        }
        const float fsRow = 12.f * gs;
        const float lineH = TextSizeF(body, fsRow, "Ag").y;
        const float titleH = lineH + 4.f * gs;
        const float rowH = lineH + 3.f * gs;
        const float dotW = 12.f * gs, colGap = 12.f * gs;
        float nameW = TextSizeF(bold, fsRow, "Binds").x;
        float keyW = 0.f, modeW = 0.f;
        for (const auto& r : rows) {
            nameW = std::max(nameW, TextSizeF(body, fsRow, r.name.c_str()).x);
            keyW = std::max(keyW, TextSizeF(body, fsRow, r.key.c_str()).x);
            modeW = std::max(modeW, TextSizeF(body, fsRow, r.mode.c_str()).x);
        }
        const float cw = padX * 2.f + dotW + nameW + colGap + keyW + colGap + modeW;
        const float ch = padY * 2.f + titleH + rowH * static_cast<float>(rows.size());
        const ImVec2 mn = cardPos(HudElemBinds, cw, ch);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 9.f * gs);
        float ty = mn.y + padY;
        TextF(dl, bold, fsRow, ImVec2(mn.x + padX + dotW, ty), accent, "Binds");
        ty += titleH;
        for (const auto& r : rows) {
            const float midY = ty + rowH * 0.5f;
            const float dx = mn.x + padX + dotW * 0.5f;
            if (r.active) {
                dl->AddCircleFilled(ImVec2(dx, midY), 3.2f * gs, accent, 12);
                dl->AddCircle(ImVec2(dx, midY), 5.4f * gs, Fade(accent, 0.35f), 16, 1.2f * gs);
            } else {
                dl->AddCircleFilled(ImVec2(dx, midY), 2.6f * gs, IM_COL32(112, 118, 128, 190), 10);
            }
            const float tx = mn.x + padX + dotW;
            const float ly = ty + (rowH - lineH) * 0.5f;
            TextF(dl, body, fsRow, ImVec2(tx, ly), r.active ? textCol : Fade(textCol, 0.72f), r.name.c_str());
            TextF(dl, body, fsRow, ImVec2(tx + nameW + colGap, ly), r.active ? accent : dimCol, r.key.c_str());
            TextF(dl, body, fsRow, ImVec2(tx + nameW + colGap + keyW + colGap, ly), dimCol, r.mode.c_str());
            ty += rowH;
        }
    }

    // (c) Bomb timer (mock: 35 s countdown from f.t) -------------------------
    if (cfg.showBombTimer) {
        const float period = 35.f;
        const float rem = period - std::fmod(t, period);
        const bool low = rem <= 10.f;
        const ImU32 timeCol = low ? kDanger : accent;
        char tb[24];
        const int whole = static_cast<int>(std::floor(rem));
        const int tenth = static_cast<int>((rem - static_cast<float>(whole)) * 10.f);
        std::snprintf(tb, sizeof(tb), "0:%02d.%d", whole, std::clamp(tenth, 0, 9));

        const float fTitle = 10.5f * gs, fTime = 20.f * gs, fStat = 10.f * gs, barH = 3.5f * gs;
        const char* title = TR(f.host, "ТАЙМЕР БОМБЫ", "BOMB TIMER");
        const char* status = low ? TR(f.host, "ВЗРЫВ", "EXPLODED") : TR(f.host, "БОМБА", "BOMB");
        const float iconBox = 34.f * gs;
        const ImVec2 timeSz = TextSizeF(bold, fTime, tb);
        const ImVec2 titleSz = TextSizeF(body, fTitle, title);
        const ImVec2 statSz = TextSizeF(body, fStat, status);
        const float barW = std::max(150.f * gs, std::max(timeSz.x, titleSz.x + 48.f * gs));
        const float textH = titleSz.y + timeSz.y + 3.f * gs + barH;
        const float cw = padX * 2.f + iconBox + 9.f * gs + barW;
        const float ch = padY * 2.f + std::max(iconBox, textH);
        const ImVec2 mn = cardPos(HudElemBombTimer, cw, ch);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 9.f * gs);

        const ImVec2 ib(mn.x + padX, mn.y + (ch - iconBox) * 0.5f);
        const ImU32 boxCol = low ? kDanger : accent;
        dl->AddRectFilled(ib, ImVec2(ib.x + iconBox, ib.y + iconBox), Fade(boxCol, 0.18f), 6.f * gs);
        dl->AddRect(ib, ImVec2(ib.x + iconBox, ib.y + iconBox), Fade(boxCol, 0.65f), 6.f * gs, 0, 1.2f * gs);
        const ImVec2 c4s = TextSizeF(bold, 11.f * gs, "C4");
        TextF(dl, bold, 11.f * gs,
              ImVec2(ib.x + (iconBox - c4s.x) * 0.5f, ib.y + (iconBox - c4s.y) * 0.5f), timeCol, "C4");

        const float tx = ib.x + iconBox + 9.f * gs;
        TextF(dl, body, fTitle, ImVec2(tx, mn.y + padY), low ? Fade(kDanger, 0.92f) : dimCol, title);
        TextF(dl, body, fStat, ImVec2(tx + barW - statSz.x,
                                      mn.y + padY + (titleSz.y - statSz.y) * 0.5f),
              low ? Fade(kDanger, 0.92f) : dimCol, status);
        const float timeY = mn.y + padY + titleSz.y;
        const float pulse = low ? (0.72f + 0.28f * std::sin(t * 9.f)) : 1.f;
        TextF(dl, bold, fTime, ImVec2(tx, timeY), Fade(timeCol, pulse), tb);

        const float barY = timeY + timeSz.y + 2.f * gs;
        dl->AddRectFilled(ImVec2(tx, barY), ImVec2(tx + barW, barY + barH), IM_COL32(255, 255, 255, 34), barH * 0.5f);
        const float frac = std::clamp(rem / period, 0.f, 1.f);
        if (frac > 0.01f) {
            dl->AddRectFilled(ImVec2(tx, barY), ImVec2(tx + barW * frac, barY + barH),
                              Fade(timeCol, pulse), barH * 0.5f);
        }
    }

    // (d) Spectator list -----------------------------------------------------
    if (cfg.spectatorList) {
        static const char* const kNames[] = { "player1", "Vitalik_CS2" };
        const int nNames = static_cast<int>(sizeof(kNames) / sizeof(kNames[0]));
        const float fsRow = 12.5f * gs;
        const float lineH = TextSizeF(body, fsRow, "Ag").y;
        const float rowH = lineH + 4.f * gs;
        char title[80];
        std::snprintf(title, sizeof(title), "%s (%d)", TR(f.host, "Наблюдатели", "Spectators"), nNames);
        const float titleW = TextSizeF(bold, fsRow, title).x;
        float nameW = 0.f;
        for (int i = 0; i < nNames; ++i)
            nameW = std::max(nameW, TextSizeF(body, fsRow, kNames[i]).x + 12.f * gs);
        const float cw = padX * 2.f + std::max(titleW, nameW);
        const float ch = padY * 2.f + rowH * (1.f + static_cast<float>(nNames)) + 2.f * gs;
        const ImVec2 mn = cardPos(HudElemSpectators, cw, ch);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 9.f * gs);
        float ty = mn.y + padY;
        TextF(dl, bold, fsRow, ImVec2(mn.x + padX, ty), accent, title);
        ty += rowH;
        for (int i = 0; i < nNames; ++i) {
            const float ly = ty + (rowH - lineH) * 0.5f;
            TextF(dl, body, fsRow, ImVec2(mn.x + padX, ly), kDanger, ">");
            TextF(dl, body, fsRow, ImVec2(mn.x + padX + 12.f * gs, ly), textCol, kNames[i]);
            ty += rowH;
        }
    }

    // Empty state hint -------------------------------------------------------
    if (!cfg.showWatermark && !cfg.showBindsHud && !cfg.showBombTimer && !cfg.spectatorList) {
        const char* msg = TR(f.host, "включите элементы HUD", "enable HUD elements");
        const float hfs = 14.f * gs;
        const ImVec2 ts = TextSizeF(bold, hfs, msg);
        const ImVec2 hp(cx - ts.x * 0.5f, cy - ts.y * 0.5f);
        dl->AddRectFilled(ImVec2(hp.x - 16.f * gs, hp.y - 9.f * gs),
                          ImVec2(hp.x + ts.x + 16.f * gs, hp.y + ts.y + 9.f * gs),
                          Fade(kCardBg, 0.9f), 8.f * gs);
        TextF(dl, bold, hfs, hp, Fade(kInkDim, 1.f), msg);
    }

    // Footer: style + layout hint -------------------------------------------
    {
        const char* style = cfg.hudLiquidGlass ? TR(f.host, "Стиль: Liquid Glass", "Style: Liquid Glass")
                                               : TR(f.host, "Стиль: Solid", "Style: Solid");
        const char* hint = TR(f.host, "  ·  раскладка плашек: Visual → HUD", "  ·  card layout: Visual → HUD");
        char foot[160];
        std::snprintf(foot, sizeof(foot), "%s%s", style, hint);
        TextF(dl, body, 10.5f * gs, ImVec2(x0 + 10.f * gs, y1 - 22.f * gs),
              IM_COL32(190, 200, 198, 190), foot);
    }

    dl->PopClipRect();
}

// ===========================================================================
// 3. Movement (bhop / auto-strafe / auto-stop)
// ===========================================================================
void DrawMovementScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    const bool anyOn = cfg.bhop || cfg.autoStrafe || cfg.autoStop;
    // Pose must be set before RenderStage so the stage rebuilds the mannequin.
    f.stage.setPose(anyOn ? p3d::StagePose::Step : p3d::StagePose::Idle, f.t);
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float t = f.t;
    const float D = std::max(0.5f, f.player.duration);
    const float u = std::clamp(t / D, 0.f, 1.f);
    const float alphaBase = anyOn ? 1.f : 0.4f;
    const ImU32 accent = AccentCol(cfg, 1.f);
    const ImU32 trackCol = Fade(IM_COL32(230, 236, 240, 150), alphaBase);
    const ImVec2 bmin(x0 + 6.f * gs, y0 + 6.f * gs);
    const ImVec2 bmax(x1 - 6.f * gs, y1 - 6.f * gs);
    const float tagFs = 10.5f * gs;
    const ImU32 tagBg = Fade(IM_COL32(10, 14, 15, 205), 1.f);

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // ---- Schematic ground track (y = 0, z = 0.55 in front of the model) ----
    const float trackZ = 0.55f, trackY = 0.015f;
    const float xMin = -2.5f, xMax = 2.5f;
    {
        float pts[11][3];
        for (int i = 0; i <= 10; ++i) {
            pts[i][0] = xMin + (xMax - xMin) * static_cast<float>(i) / 10.f;
            pts[i][1] = trackY;
            pts[i][2] = trackZ;
        }
        DrawGroundCircle(f, 0.f, trackY, trackZ, 2.5f, Fade(trackCol, 0.22f), 1.2f * gs, 48);
        DrawWorldPolyline(f, pts, 11, trackCol, 2.0f * gs);
        for (int i = 0; i <= 10; ++i) {
            const float x = xMin + (xMax - xMin) * static_cast<float>(i) / 10.f;
            ImVec2 a, b;
            if (ProjectWorld(f, x, trackY, trackZ - 0.06f, a) &&
                ProjectWorld(f, x, trackY, trackZ + 0.06f, b)) {
                dl->AddLine(a, b, Fade(trackCol, 0.8f), (i % 5 == 0 ? 2.2f : 1.3f) * gs);
            }
        }
    }

    const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    const char* bhopKey = KeyBindValidVk(cfg.bindBhop.vk) ? KeyName(cfg.bindBhop.vk, f.ru)
                                                          : TR(f.host, "—", "—");
    char bhopLabel[80];
    std::snprintf(bhopLabel, sizeof(bhopLabel), "bhop [%s]", bhopKey);

    // ---- (1) Bunny hop: series of small hops timed ~0.45 s each -------------
    if (cfg.bhop) {
        const int hops = std::max(1, static_cast<int>(std::round(D / 0.45f)));
        const float hopDur = D / static_cast<float>(hops);
        const float phase = Frac(t / hopDur);
        const int hopIdx = std::min(hops - 1, static_cast<int>(std::floor(t / hopDur)));
        const float hopH = 0.18f;
        const float xA = xMin + 0.25f, xB = xMax - 0.25f;
        const float step = (xB - xA) / static_cast<float>(hops);
        for (int k = std::max(0, hopIdx - 6); k <= hopIdx; ++k) {
            const float segT = (k == hopIdx) ? phase : 1.f;
            const float xStart = xA + step * static_cast<float>(k);
            float ap[17][3];
            int cnt = 0;
            const int N = 16;
            for (int j = 0; j <= N; ++j) {
                const float s = static_cast<float>(j) / static_cast<float>(N) * segT;
                ap[cnt][0] = xStart + step * s;
                ap[cnt][1] = 0.03f + hopH * 4.f * s * (1.f - s);
                ap[cnt][2] = trackZ;
                ++cnt;
            }
            const float fade = (k == hopIdx) ? 1.f : (0.62f - 0.08f * static_cast<float>(hopIdx - k));
            if (cnt >= 2 && fade > 0.08f) {
                DrawWorldPolyline(f, ap, cnt, AccentCol(cfg, 0.9f * fade),
                                  (k == hopIdx ? 2.8f : 1.8f) * gs);
            }
        }
        const float sNow = phase;
        ImVec2 p(cx, cy);
        if (ProjectWorld(f, xA + step * static_cast<float>(hopIdx) + step * sNow,
                         0.04f + hopH * 4.f * sNow * (1.f - sNow), trackZ, p)) {
            dl->AddCircleFilled(p, 8.f * gs, Fade(accent, 0.22f), 18);
            dl->AddCircleFilled(p, 4.6f * gs, accent, 16);
            dl->AddCircle(p, 7.5f * gs, Fade(accent, 0.5f), 20, 1.4f * gs);
            Tag(dl, body, tagFs, ImVec2(p.x + 10.f * gs, p.y - 24.f * gs), bmin, bmax,
                bhopLabel, accent, tagBg);
        }
    }

    // ---- (2) Auto-strafe: zig-zag lateral path across the track ------------
    if (cfg.autoStrafe) {
        const float zBase = 0.55f, zAmp = 0.20f;
        const int cycles = 3;
        const int N = 48;
        const float xA = xMin + 0.15f, xB = xMax - 0.15f;
        float full[49][3];
        for (int j = 0; j <= N; ++j) {
            const float s = static_cast<float>(j) / static_cast<float>(N);
            full[j][0] = xA + (xB - xA) * s;
            full[j][1] = 0.03f;
            full[j][2] = zBase + zAmp * std::sin(kTau * static_cast<float>(cycles) * s);
        }
        DrawWorldPolyline(f, full, N + 1, Fade(IM_COL32(230, 236, 240, 80), alphaBase), 1.3f * gs);
        const int upTo = std::clamp(static_cast<int>(std::round(u * static_cast<float>(N))), 1, N);
        float done[49][3];
        for (int j = 0; j <= upTo; ++j) {
            done[j][0] = full[j][0];
            done[j][1] = full[j][1];
            done[j][2] = full[j][2];
        }
        DrawWorldPolyline(f, done, upTo + 1, AccentCol(cfg, 0.92f), 2.4f * gs);
        ImVec2 p(cx, cy);
        const float sz = zBase + zAmp * std::sin(kTau * static_cast<float>(cycles) * u);
        if (ProjectWorld(f, xA + (xB - xA) * u, 0.05f, sz, p)) {
            dl->AddCircleFilled(p, 7.f * gs, Fade(accent, 0.22f), 18);
            dl->AddCircleFilled(p, 4.2f * gs, accent, 16);
            Tag(dl, body, tagFs, ImVec2(p.x - 30.f * gs, p.y + 12.f * gs), bmin, bmax,
                TR(f.host, "автострейф", "auto-strafe"), accent, tagBg);
        }
    }

    // ---- (3) Auto-stop: accelerates then snaps to a stop with a ring --------
    if (cfg.autoStop) {
        const float period = D * 0.5f;
        const float c = Frac(t / period) * period;
        const float moveFrac = 0.42f;
        const float uu = c / period;
        const float xStart = -1.2f, xStop = 0.9f, zS = 0.55f;
        bool stopped = false;
        float stopP = 0.f;
        float xNow = xStart;
        if (uu < moveFrac) {
            const float k = uu / moveFrac;
            xNow = xStart + (xStop - xStart) * (k * k);
        } else {
            xNow = xStop;
            stopped = true;
            stopP = (uu - moveFrac) / (1.f - moveFrac);
        }
        const float seg[2][3] = { { xStart, 0.02f, zS }, { xStop, 0.02f, zS } };
        DrawWorldPolyline(f, seg, 2, Fade(IM_COL32(230, 236, 240, 110), alphaBase), 1.6f * gs);
        if (stopped) {
            DrawGroundCircle(f, xStop, 0.02f, zS, 0.10f, AccentCol(cfg, 0.92f), 2.2f * gs, 28);
            DrawGroundCircle(f, xStop, 0.02f, zS, 0.08f + 0.26f * stopP,
                             AccentCol(cfg, 0.8f * (1.f - stopP)), 2.4f * gs, 36);
        }
        ImVec2 p(cx, cy);
        if (ProjectWorld(f, xNow, 0.05f, zS, p)) {
            if (stopped) {
                const float sz = 4.6f * gs;
                dl->AddRectFilled(ImVec2(p.x - sz - 1.5f * gs, p.y - sz - 1.5f * gs),
                                  ImVec2(p.x + sz + 1.5f * gs, p.y + sz + 1.5f * gs),
                                  Fade(accent, 0.25f), 3.f * gs);
                dl->AddRectFilled(ImVec2(p.x - sz, p.y - sz), ImVec2(p.x + sz, p.y + sz), accent, 2.f * gs);
            } else {
                dl->AddCircleFilled(p, 7.f * gs, Fade(accent, 0.22f), 18);
                dl->AddCircleFilled(p, 4.2f * gs, accent, 16);
            }
            Tag(dl, body, tagFs, ImVec2(p.x + 9.f * gs, p.y + 8.f * gs), bmin, bmax,
                TR(f.host, "автостоп", "auto-stop"), accent, tagBg);
        }
    }

    // ---- Legend card (state + keys) ----------------------------------------
    {
        const float lfs = 11.5f * gs;
        const float padXl = 10.f * gs, padYl = 8.f * gs;
        const char* legLabel[3] = { bhopLabel, TR(f.host, "Автострейф", "Auto-strafe"),
                                    TR(f.host, "Автостоп", "Auto-stop") };
        const bool legOn[3] = { cfg.bhop, cfg.autoStrafe, cfg.autoStop };
        const char* stOn = TR(f.host, "вкл", "on");
        const char* stOff = TR(f.host, "выкл", "off");
        const float lineH = TextSizeF(body, lfs, "Ag").y;
        const float stateW = std::max(TextSizeF(body, lfs, stOn).x, TextSizeF(body, lfs, stOff).x);
        float nameW = 0.f;
        for (int i = 0; i < 3; ++i) nameW = std::max(nameW, TextSizeF(body, lfs, legLabel[i]).x);
        const float rowH = 18.f * gs;
        const float dotCol = 16.f * gs;
        const float legW = padXl * 2.f + dotCol + nameW + 12.f * gs + stateW;
        const float legH = padYl * 2.f + rowH * 3.f + 4.f * gs;
        const ImVec2 lmn(x0 + 10.f * gs, y0 + 10.f * gs);
        CardBack(dl, lmn, ImVec2(lmn.x + legW, lmn.y + legH), cfg, 8.f * gs, anyOn ? 1.f : 0.85f);
        for (int i = 0; i < 3; ++i) {
            const float ry = lmn.y + padYl + rowH * static_cast<float>(i) + 2.f * gs;
            const float midY = ry + rowH * 0.5f;
            const ImVec2 dp(lmn.x + padXl + 4.f * gs, midY);
            const float ly = ry + (rowH - lineH) * 0.5f;
            if (legOn[i]) {
                dl->AddCircleFilled(dp, 3.2f * gs, accent, 12);
                dl->AddCircle(dp, 5.6f * gs, Fade(accent, 0.4f), 16, 1.2f * gs);
            } else {
                dl->AddCircle(dp, 3.0f * gs, IM_COL32(120, 132, 130, 210), 12, 1.2f * gs);
            }
            TextF(dl, body, lfs, ImVec2(lmn.x + padXl + dotCol, ly),
                  legOn[i] ? kInk : Fade(kInkDim, 0.75f), legLabel[i]);
            const char* st = legOn[i] ? stOn : stOff;
            const float sw2 = TextSizeF(body, lfs, st).x;
            TextF(dl, body, lfs, ImVec2(lmn.x + legW - padXl - sw2, ly),
                  legOn[i] ? accent : kInkFaint, st);
        }
    }

    if (!anyOn) {
        const char* msg = TR(f.host, "включите движение справа", "enable movement on the right");
        const float hfs = 12.f * gs;
        const ImVec2 ts = TextSizeF(body, hfs, msg);
        TextF(dl, body, hfs, ImVec2(cx - ts.x * 0.5f, y1 - 30.f * gs), Fade(kInkDim, 0.9f), msg);
    }

    dl->PopClipRect();
}

// ===========================================================================
// 4. Knife bot
// ===========================================================================
void DrawKnifeScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    const float t = f.t;
    const float D = std::max(0.5f, f.player.duration);
    const float u = std::clamp(t / D, 0.f, 1.f);
    const bool on = cfg.knifeBot;
    const float am = on ? 1.f : 0.4f;
    const ImU32 accent = AccentCol(cfg, 1.f);

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // Target anchors on the OBJ actor (model at origin, ~1.72 m tall).
    ImVec2 chest(cx, cy);
    ProjectWorld(f, 0.f, 1.32f, 0.f, chest);
    ImVec2 top(cx, cy - 60.f * gs);
    ProjectWorld(f, 0.f, 1.82f, 0.f, top);

    // Health decays 100 -> 18 over the loop; <= 65 counts as lethal for a stab.
    const float hpMax = 100.f;
    const float lethalHp = 65.f;
    const float hp = std::clamp(hpMax - (hpMax - 18.f) * u, 18.f, hpMax);
    const bool lethal = hp <= lethalHp;

    // ---- Health bar above the target ---------------------------------------
    {
        const float barW = 78.f * gs, barH = 6.f * gs;
        const float bx0 = std::clamp(top.x - barW * 0.5f, x0 + 8.f * gs,
                                     std::max(x0 + 8.f * gs, x1 - barW - 8.f * gs));
        const float by0 = std::clamp(top.y - 28.f * gs, y0 + 30.f * gs,
                                     std::max(y0 + 30.f * gs, y1 - 40.f * gs));
        dl->AddRectFilled(ImVec2(bx0 - 2.f * gs, by0 - 2.f * gs),
                          ImVec2(bx0 + barW + 2.f * gs, by0 + barH + 2.f * gs),
                          Fade(IM_COL32(8, 12, 14, 205), on ? 1.f : 0.7f), 4.f * gs);
        // lethal zone shade (0..65)
        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + barW * (lethalHp / hpMax), by0 + barH),
                          Fade(accent, 0.20f * am), 2.f * gs);
        // current health fill
        const ImU32 hpCol = lethal ? accent : kWarn;
        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + barW * (hp / hpMax), by0 + barH),
                          Fade(hpCol, am), 2.f * gs);
        // threshold tick at 65%
        const float txTh = bx0 + barW * (lethalHp / hpMax);
        dl->AddLine(ImVec2(txTh, by0 - 3.f * gs), ImVec2(txTh, by0 + barH + 3.f * gs),
                    Fade(IM_COL32(240, 244, 244, 235), am), 1.6f * gs);
        char hpb[48];
        std::snprintf(hpb, sizeof(hpb), "HP %.0f", hp);
        const float fsHp = 10.f * gs;
        const ImVec2 hps = TextSizeF(body, fsHp, hpb);
        TextF(dl, body, fsHp,
              ImVec2(std::clamp(top.x - hps.x * 0.5f, x0 + 6.f * gs, std::max(x0 + 6.f * gs, x1 - hps.x - 6.f * gs)),
                     by0 - hps.y - 3.f * gs), Fade(kInk, am), hpb);
        const char* zone = TR(f.host, "зона укола", "stab zone");
        const float fsZ = 9.5f * gs;
        const ImVec2 zs = TextSizeF(body, fsZ, zone);
        TextF(dl, body, fsZ,
              ImVec2(std::clamp(txTh - zs.x * 0.5f, x0 + 6.f * gs, std::max(x0 + 6.f * gs, x1 - zs.x - 6.f * gs)),
                     by0 + barH + 5.f * gs), Fade(accent, 0.85f * am), zone);
    }

    // ---- Crosshair on the target's chest ------------------------------------
    if (on) {
        DrawCross(dl, chest, 4.f * gs, 7.f * gs, 1.8f * gs, accent, true);
        dl->AddCircleFilled(chest, 1.8f * gs, accent, 10);
        dl->AddCircle(chest, 13.f * gs, Fade(accent, 0.5f), 24, 1.3f * gs);
    } else {
        DrawCross(dl, chest, 4.f * gs, 6.f * gs, 1.4f * gs, Fade(accent, am), true);
    }

    // ---- Attack animation: stab (thrust line) or slash (arc sweep) ----------
    if (on) {
        const float atkPeriod = 0.6f;
        const float atkT = Frac(t / atkPeriod) * atkPeriod;
        const float hitT = 0.16f;
        const float p = std::clamp(atkT / hitT, 0.f, 1.f);
        const float after = atkT > hitT ? (atkT - hitT) / (atkPeriod - hitT) : 0.f;
        if (lethal) {
            // STAB: bright thrust line from the attacker's hand to the target.
            ImVec2 hand(cx, cy);
            ProjectWorld(f, 0.62f, 1.02f, 0.95f, hand);
            const float reach = p * p;
            const float retract = atkT > hitT ? std::clamp(after * 2.2f, 0.f, 1.f) : 0.f;
            const float k = reach * (1.f - 0.55f * retract);
            const ImVec2 tip(hand.x + (chest.x - hand.x) * k, hand.y + (chest.y - hand.y) * k);
            dl->AddCircleFilled(hand, 5.f * gs, Fade(accent, 0.35f), 16);
            dl->AddCircle(hand, 9.f * gs, Fade(accent, 0.6f), 20, 1.4f * gs);
            dl->AddLine(hand, tip, Fade(accent, 0.28f), 10.f * gs);
            dl->AddLine(hand, tip, Fade(accent, 0.9f), 4.5f * gs);
            dl->AddLine(hand, tip, IM_COL32(244, 255, 252, 240), 2.2f * gs);
            dl->AddCircleFilled(tip, 3.4f * gs, accent, 14);
            const float flash = atkT > hitT ? std::max(0.f, 1.f - after * 3.f) : 0.f;
            if (flash > 0.f) {
                dl->AddCircle(chest, (6.f + 22.f * (1.f - flash)) * gs, Fade(accent, flash), 28, 2.4f * gs);
                for (int i = 0; i < 8; ++i) {
                    const float a = kTau * static_cast<float>(i) / 8.f + 0.3f;
                    const ImVec2 dd(std::cos(a), std::sin(a));
                    const float r0 = 8.f * gs, r1 = (16.f + 12.f * (1.f - flash)) * gs;
                    dl->AddLine(ImVec2(chest.x + dd.x * r0, chest.y + dd.y * r0),
                                ImVec2(chest.x + dd.x * r1, chest.y + dd.y * r1),
                                Fade(accent, flash), 2.2f * gs);
                }
            }
        } else {
            // SLASH: projected knife arc sweeping across the chest.
            const float R = 0.40f;
            const int N = 20;
            const float a0 = -1.05f, a1 = 1.05f;
            const float sweep = p;
            float fullArc[21][3];
            float arc[21][3];
            for (int i = 0; i <= N; ++i) {
                const float kk = static_cast<float>(i) / static_cast<float>(N);
                const float ang = a0 + (a1 - a0) * kk;
                fullArc[i][0] = R * std::sin(ang);
                fullArc[i][1] = 1.32f + R * std::cos(ang);
                fullArc[i][2] = 0.34f;
                arc[i][0] = fullArc[i][0];
                arc[i][1] = fullArc[i][1];
                arc[i][2] = fullArc[i][2];
            }
            DrawWorldPolyline(f, fullArc, N + 1, Fade(IM_COL32(235, 240, 240, 255), 0.18f), 1.4f * gs);
            const float follow = atkT > hitT ? std::max(0.25f, 1.f - after * 1.3f) : 1.f;
            DrawWorldPolyline(f, arc, N + 1, AccentCol(cfg, 0.22f * follow), 9.f * gs);
            DrawWorldPolyline(f, arc, N + 1, Fade(kInk, 0.95f * follow), 2.8f * gs);
            // Blade tip + leading glow on the projected arc.
            const float angNow = a0 + (a1 - a0) * sweep;
            ImVec2 tipP(chest.x, chest.y);
            ProjectWorld(f, R * std::sin(angNow), 1.32f + R * std::cos(angNow), 0.34f, tipP);
            dl->AddCircleFilled(tipP, 9.f * gs, AccentCol(cfg, 0.28f * follow), 18);
            dl->AddCircleFilled(tipP, 4.f * gs, Fade(kInk, follow), 14);
            dl->AddCircle(tipP, 8.f * gs, AccentCol(cfg, 0.55f * follow), 18, 1.4f * gs);
            // Attacker hand indicator (knife grip) bottom-right of the target.
            ImVec2 hand(cx, cy);
            ProjectWorld(f, 0.62f, 1.02f, 0.95f, hand);
            dl->AddCircleFilled(hand, 4.f * gs, AccentCol(cfg, 0.5f * follow), 14);
            dl->AddCircle(hand, 8.f * gs, AccentCol(cfg, 0.6f * follow), 18, 1.3f * gs);
        }
    }

    // ---- State card ---------------------------------------------------------
    {
        const float fTitle = 11.f * gs, fBig = 17.f * gs, fSub = 10.5f * gs;
        const float padXc = 11.f * gs, padYc = 9.f * gs;
        const char* title = TR(f.host, "Нож", "Knife bot");
        const char* big = lethal ? "STAB / УДАР" : "SLASH / ПОРЕЗ";
        char sub1[128], sub2[128];
        if (lethal) {
            std::snprintf(sub1, sizeof(sub1), "HP %.0f <= %.0f · %s", hp, lethalHp,
                          TR(f.host, "летально — укол", "lethal — stab"));
        } else {
            std::snprintf(sub1, sizeof(sub1), "HP %.0f > %.0f · %s", hp, lethalHp,
                          TR(f.host, "не убивает — порез", "not lethal — slash"));
        }
        std::snprintf(sub2, sizeof(sub2), "%s %.1f %s · %s", TR(f.host, "Дистанция", "Distance"),
                      1.2f, TR(f.host, "м", "m"),
                      on ? TR(f.host, "в зоне удара", "in reach") : TR(f.host, "выключено", "off"));
        const float titleH = TextSizeF(body, fTitle, title).y;
        const float bigH = TextSizeF(bold, fBig, big).y;
        const float subW = std::max(TextSizeF(body, fSub, sub1).x, TextSizeF(body, fSub, sub2).x);
        const float cw = std::max(std::max(TextSizeF(body, fTitle, title).x, TextSizeF(bold, fBig, big).x),
                                  subW) + padXc * 2.f;
        const float rowH = 17.f * gs;
        const float ch = padYc * 2.f + titleH + 4.f * gs + bigH + 4.f * gs + rowH * 2.f;
        const ImVec2 mn(x0 + 10.f * gs, y0 + 10.f * gs);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 8.f * gs, on ? 1.f : 0.8f);
        float ty = mn.y + padYc;
        TextF(dl, body, fTitle, ImVec2(mn.x + padXc, ty), Fade(kInkDim, on ? 1.f : 0.65f), title);
        ty += titleH + 4.f * gs;
        TextF(dl, bold, fBig, ImVec2(mn.x + padXc, ty), lethal ? AccentCol(cfg, am) : Fade(kWarn, am), big);
        ty += bigH + 4.f * gs;
        TextF(dl, body, fSub, ImVec2(mn.x + padXc, ty), Fade(kInkDim, am), sub1);
        ty += rowH;
        TextF(dl, body, fSub, ImVec2(mn.x + padXc, ty), Fade(kInkDim, on ? 1.f : 0.65f), sub2);
    }

    dl->PopClipRect();
}

// ===========================================================================
// 5. Zeus bot
// ===========================================================================
void DrawZeusScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    const float t = f.t;
    const bool on = cfg.zeusBot;
    const float am = on ? 1.f : 0.4f;
    const ImU32 accent = AccentCol(cfg, 1.f);
    const float rangeM = 1.6f;

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // Range ring on the ground at the target's feet (~1.6 m).
    DrawGroundDisc(f, 0.f, 0.012f, 0.f, rangeM, AccentCol(cfg, 0.07f * am), 56);
    DrawGroundCircle(f, 0.f, 0.012f, 0.f, rangeM, AccentCol(cfg, 0.85f * am), 2.2f * gs, 56);
    DrawGroundCircle(f, 0.f, 0.012f, 0.f, rangeM * 0.5f, Fade(accent, 0.22f * am), 1.2f * gs, 40);

    ImVec2 rangePt(x1 - 120.f * gs, y1 - 48.f * gs);
    ProjectWorld(f, rangeM * 0.72f, 0.02f, rangeM * 0.72f, rangePt);
    {
        char rangeTxt[96];
        std::snprintf(rangeTxt, sizeof(rangeTxt), "range ok · %.1f %s", rangeM, TR(f.host, "м", "m"));
        const float fs = 10.5f * gs;
        const ImVec2 ts = TextSizeF(body, fs, rangeTxt);
        ImVec2 mp(rangePt.x - ts.x * 0.5f, rangePt.y + 6.f * gs);
        mp.x = std::clamp(mp.x, x0 + 8.f * gs, std::max(x0 + 8.f * gs, x1 - ts.x - 18.f * gs));
        mp.y = std::clamp(mp.y, y0 + 8.f * gs, std::max(y0 + 8.f * gs, y1 - ts.y - 10.f * gs));
        Chip(dl, body, fs, mp, rangeTxt, AccentCol(cfg, am), Fade(kCardBg, 0.88f), 6.f * gs, 3.f * gs);
    }

    // Target head / zeus hand anchors (OBJ actor at origin, faces +Z).
    ImVec2 head(cx, cy - 30.f * gs), hand(cx + 40.f * gs, cy + 30.f * gs);
    ProjectWorld(f, 0.f, 1.60f, 0.f, head);
    ProjectWorld(f, 0.45f, 0.95f, 0.35f, hand);

    // Lightning: 0.55 s bursts every 1.2 s, flickering deterministically with f.t.
    if (on) {
        const float period = 1.2f;
        const float active = 0.55f;
        const float fireT = std::fmod(t, period);
        if (fireT < active) {
            const float fp = fireT / active;
            const float env = std::sin(kPi * fp);
            const int seed = static_cast<int>(std::floor(t * 28.f));
            const ImVec2 d(head.x - hand.x, head.y - hand.y);
            const float dist = std::max(1.f, std::sqrt(d.x * d.x + d.y * d.y));
            const ImVec2 nrm(-d.y / dist, d.x / dist);
            const int N = 10;
            ImVec2 pts[11];
            for (int i = 0; i <= N; ++i) {
                const float s = static_cast<float>(i) / static_cast<float>(N);
                float off = 0.f;
                if (i > 0 && i < N) {
                    const float edge = std::sin(kPi * s);
                    off = (Hash01(static_cast<unsigned int>(seed * 131 + i * 977 + 7)) * 2.f - 1.f) *
                          26.f * gs * edge;
                }
                pts[i] = ImVec2(hand.x + d.x * s + nrm.x * off, hand.y + d.y * s + nrm.y * off);
            }
            for (int i = 1; i <= N; ++i) {
                dl->AddLine(pts[i - 1], pts[i], Fade(accent, 0.22f * env), 11.f * gs);
                dl->AddLine(pts[i - 1], pts[i], Fade(accent, 0.75f * env), 4.2f * gs);
                dl->AddLine(pts[i - 1], pts[i], Fade(IM_COL32(240, 255, 252, 255), env), 1.8f * gs);
            }
            // Short branches off the main bolt.
            for (int b = 0; b < 2; ++b) {
                const int k = 3 + b * 3;
                const unsigned int bh1 = static_cast<unsigned int>(seed * 53 + b * 11 + 3);
                const unsigned int bh2 = static_cast<unsigned int>(seed * 29 + b * 17 + 5);
                const float bx = pts[k].x + (b == 0 ? 1.f : -1.f) * (14.f + 8.f * Hash01(bh1)) * gs;
                const float by = pts[k].y - (8.f + 8.f * Hash01(bh2)) * gs;
                dl->AddLine(pts[k], ImVec2(bx, by), Fade(accent, 0.65f * env), 1.6f * gs);
            }
            dl->AddCircleFilled(hand, (7.f + 4.f * Hash01(static_cast<unsigned int>(seed * 7 + 1))) * gs,
                                Fade(accent, 0.5f * env), 16);
            dl->AddCircleFilled(hand, 3.5f * gs, Fade(IM_COL32(245, 255, 252, 255), env), 12);
            dl->AddCircle(head, (9.f + 10.f * fp) * gs, Fade(accent, 0.8f * env), 24, 2.2f * gs);
            dl->AddCircleFilled(head, 4.5f * gs, Fade(IM_COL32(245, 255, 252, 255), 0.85f * env), 12);
        }
    }

    // Emitter ring at the hand + crosshair on the target head.
    dl->AddCircle(hand, 9.f * gs, AccentCol(cfg, on ? 0.55f : 0.3f), 20, 1.4f * gs);
    DrawCross(dl, head, 4.f * gs, 7.f * gs, 1.8f * gs, AccentCol(cfg, am), true);
    dl->AddCircleFilled(head, 1.8f * gs, AccentCol(cfg, am), 10);

    // State card.
    {
        const float fTitle = 11.f * gs, fBig = 17.f * gs, fSub = 10.5f * gs;
        const float padXc = 11.f * gs, padYc = 9.f * gs;
        const char* title = TR(f.host, "Зевс", "Zeus bot");
        const char* big = on ? TR(f.host, "ЗЕВС · ВКЛ", "ZEUS · ON") : TR(f.host, "ЗЕВС · ВЫКЛ", "ZEUS · OFF");
        char sub1[128], sub2[128];
        std::snprintf(sub1, sizeof(sub1), "range ok · 1.6 %s · %s", TR(f.host, "м", "m"),
                      TR(f.host, "цель видима", "target visible"));
        std::snprintf(sub2, sizeof(sub2), "%s",
                      on ? TR(f.host, "Урон 500 · перезарядка 1.2 с", "Damage 500 · cooldown 1.2 s")
                         : TR(f.host, "включите зевсбот справа", "enable zeus bot on the right"));
        const float titleH = TextSizeF(body, fTitle, title).y;
        const float bigH = TextSizeF(bold, fBig, big).y;
        const float subW = std::max(TextSizeF(body, fSub, sub1).x, TextSizeF(body, fSub, sub2).x);
        const float cw = std::max(std::max(TextSizeF(body, fTitle, title).x, TextSizeF(bold, fBig, big).x),
                                  subW) + padXc * 2.f;
        const float rowH = 17.f * gs;
        const float ch = padYc * 2.f + titleH + 4.f * gs + bigH + 4.f * gs + rowH * 2.f;
        const ImVec2 mn(x0 + 10.f * gs, y0 + 10.f * gs);
        CardBack(dl, mn, ImVec2(mn.x + cw, mn.y + ch), cfg, 8.f * gs, on ? 1.f : 0.8f);
        float ty = mn.y + padYc;
        TextF(dl, body, fTitle, ImVec2(mn.x + padXc, ty), Fade(kInkDim, on ? 1.f : 0.65f), title);
        ty += titleH + 4.f * gs;
        TextF(dl, bold, fBig, ImVec2(mn.x + padXc, ty), AccentCol(cfg, on ? 1.f : 0.55f), big);
        ty += bigH + 4.f * gs;
        TextF(dl, body, fSub, ImVec2(mn.x + padXc, ty), Fade(kInkDim, on ? 1.f : 0.7f), sub1);
        ty += rowH;
        TextF(dl, body, fSub, ImVec2(mn.x + padXc, ty), Fade(kInkDim, on ? 1.f : 0.7f), sub2);
    }

    dl->PopClipRect();
}

// ===========================================================================
// 6. Radar
// ===========================================================================
void DrawRadarScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    f.stage.setMeshTint(1.f, 1.f, 1.f);
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const float t = f.t;
    const bool on = cfg.radarHack;
    const float am = on ? 1.f : 0.4f;
    const ImU32 accent = AccentCol(cfg, 1.f);

    // Circular radar in the bottom-left of the canvas.
    float R = 70.f * gs;
    R = std::min(R, std::min(w, h) * 0.24f);
    R = std::max(R, 34.f);
    const float margin = 14.f * gs;
    const ImVec2 c(x0 + margin + R, y1 - margin - R);

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    // Drop shadow, dark disc, inner range rings and cross lines.
    dl->AddCircleFilled(ImVec2(c.x, c.y + 2.f * gs), R + 2.f * gs, IM_COL32(0, 0, 0, 75), 64);
    dl->AddCircleFilled(c, R, IM_COL32(10, 15, 17, on ? 222 : 150), 64);
    dl->AddCircleFilled(c, R * 0.62f, IM_COL32(255, 255, 255, on ? 8 : 4), 48);
    dl->AddCircle(c, R * 0.66f, Fade(IM_COL32(237, 242, 241, 40), am), 48, 1.2f * gs);
    dl->AddCircle(c, R * 0.33f, Fade(IM_COL32(237, 242, 241, 32), am), 32, 1.2f * gs);
    dl->AddLine(ImVec2(c.x - R + 4.f, c.y), ImVec2(c.x + R - 4.f, c.y),
                Fade(IM_COL32(237, 242, 241, 22), am), 1.f);
    dl->AddLine(ImVec2(c.x, c.y - R + 4.f), ImVec2(c.x, c.y + R - 4.f),
                Fade(IM_COL32(237, 242, 241, 22), am), 1.f);

    // Sweep line + fading wedge rotating with f.t when the radar is on.
    if (on) {
        const float ang = t * 2.4f;
        const float sweepLen = 1.15f;
        const int steps = 14;
        for (int i = 0; i < steps; ++i) {
            const float a0 = ang - sweepLen * static_cast<float>(i) / static_cast<float>(steps);
            const float a1 = ang - sweepLen * static_cast<float>(i + 1) / static_cast<float>(steps);
            const float fq = 1.f - static_cast<float>(i) / static_cast<float>(steps);
            const ImU32 col = Fade(accent, 0.20f * fq * fq);
            dl->AddTriangleFilled(c,
                ImVec2(c.x + std::cos(a0) * R * 0.95f, c.y + std::sin(a0) * R * 0.95f),
                ImVec2(c.x + std::cos(a1) * R * 0.95f, c.y + std::sin(a1) * R * 0.95f), col);
        }
        dl->AddLine(c, ImVec2(c.x + std::cos(ang) * R * 0.95f, c.y + std::sin(ang) * R * 0.95f),
                    Fade(accent, 0.95f), 2.f * gs);
    }

    // Enemy blips (3) inside the disc.
    static const float kBlips[3][2] = { { -0.38f, -0.18f }, { 0.42f, -0.40f }, { 0.10f, 0.50f } };
    for (int i = 0; i < 3; ++i) {
        const ImVec2 bp(c.x + kBlips[i][0] * R, c.y + kBlips[i][1] * R);
        if (on) {
            const float pulse = 0.72f + 0.28f * std::sin(t * 4.f + static_cast<float>(i) * 1.7f);
            const ImU32 bc = Fade(kDanger, 0.75f + 0.25f * pulse);
            dl->AddCircle(bp, (7.f + 2.5f * pulse) * gs, Fade(kDanger, 0.35f * (1.1f - pulse)), 18, 1.3f * gs);
            dl->AddCircleFilled(bp, 3.4f * gs, bc, 14);
            dl->AddCircleFilled(bp, 1.4f * gs, IM_COL32(255, 232, 232, 220), 10);
        } else {
            dl->AddCircleFilled(bp, 2.6f * gs, Fade(IM_COL32(150, 158, 160, 200), 0.55f), 12);
        }
    }

    // Player arrow at the centre, rotated by heading.
    {
        const float hd = 0.45f * std::sin(t * 0.9f);
        const ImVec2 fwd(std::sin(hd), -std::cos(hd));
        const ImVec2 rgt(std::cos(hd), std::sin(hd));
        const ImVec2 tip(c.x + fwd.x * 9.f * gs, c.y + fwd.y * 9.f * gs);
        const ImVec2 left(c.x - fwd.x * 5.f * gs - rgt.x * 5.5f * gs,
                          c.y - fwd.y * 5.f * gs - rgt.y * 5.5f * gs);
        const ImVec2 right(c.x - fwd.x * 5.f * gs + rgt.x * 5.5f * gs,
                           c.y - fwd.y * 5.f * gs + rgt.y * 5.5f * gs);
        const ImVec2 notch(c.x - fwd.x * 1.5f * gs, c.y - fwd.y * 1.5f * gs);
        const ImU32 pc = on ? accent : Fade(IM_COL32(170, 182, 180, 255), 0.55f);
        dl->AddTriangleFilled(tip, left, notch, pc);
        dl->AddTriangleFilled(tip, notch, right, pc);
        if (on) dl->AddCircle(c, 11.f * gs, Fade(accent, 0.3f), 20, 1.2f * gs);
    }

    // Accent rim (muted when off).
    dl->AddCircle(c, R, on ? accent : Fade(IM_COL32(190, 200, 200, 255), 0.4f), 64, 2.2f * gs);
    dl->AddCircle(c, R + 3.5f * gs, Fade(IM_COL32(0, 0, 0, 95), on ? 1.f : 0.6f), 64, 1.5f * gs);

    // North marker inside the disc.
    {
        const float fs = 9.f * gs;
        const ImVec2 ns = TextSizeF(body, fs, "N");
        TextF(dl, body, fs, ImVec2(c.x - ns.x * 0.5f, c.y - R + 5.f * gs),
              Fade(kInk, on ? 0.8f : 0.4f), "N");
    }

    // Status label above the radar (bind + state).
    {
        const float fs = 11.f * gs;
        char keyTxt[48];
        if (KeyBindValidVk(cfg.bindRadar.vk))
            std::snprintf(keyTxt, sizeof(keyTxt), " [%s]", KeyName(cfg.bindRadar.vk, f.ru));
        else
            keyTxt[0] = 0;
        char line[128];
        std::snprintf(line, sizeof(line), "%s%s · %s", TR(f.host, "Радар", "Radar"), keyTxt,
                      on ? TR(f.host, "3 цели", "3 enemies") : TR(f.host, "выкл", "off"));
        const ImVec2 ts = TextSizeF(bold, fs, line);
        ImVec2 lp(c.x - R, c.y - R - ts.y - 14.f * gs);
        lp.x = std::clamp(lp.x, x0 + 6.f * gs, std::max(x0 + 6.f * gs, x1 - ts.x - 18.f * gs));
        lp.y = std::clamp(lp.y, y0 + 6.f * gs, std::max(y0 + 6.f * gs, y1 - ts.y - 18.f * gs));
        Chip(dl, bold, fs, lp, line, on ? accent : Fade(kInkDim, 1.f), Fade(kCardBg, 0.86f),
             7.f * gs, 4.f * gs);
    }

    // Centred "off" caption inside the dim radar when disabled.
    if (!on) {
        const float fs = 11.f * gs;
        const char* off = TR(f.host, "выкл", "off");
        const ImVec2 os = TextSizeF(bold, fs, off);
        TextF(dl, bold, fs, ImVec2(c.x - os.x * 0.5f, c.y + R * 0.16f), Fade(kInkDim, 1.f), off);
    }

    dl->PopClipRect();
}

// ===========================================================================
// 7. Skins (overview card + jump to the Skins tab)
// ===========================================================================
void DrawSkinsScene(SceneFrame& f) {
    OverlayConfig& cfg = f.cfg;
    const bool on = cfg.skinsEnabled;
    // Tint the actor from the accent colour while skins are applied.
    {
        const float k = on ? 0.55f : 0.f;
        const float tr = 1.f * (1.f - k) + cfg.accentColor[0] * k;
        const float tg = 1.f * (1.f - k) + cfg.accentColor[1] * k;
        const float tb = 1.f * (1.f - k) + cfg.accentColor[2] * k;
        f.stage.setMeshTint(tr, tg, tb);
    }
    RenderStage(f);

    ImDrawList* dl = f.host.dl();
    ImFont* body = BodyFont(f);
    ImFont* bold = BoldFont(f);
    const float gs = std::max(0.75f, f.gs);
    const float x0 = f.vp.x, y0 = f.vp.y;
    const float w = std::max(1.f, f.vp.w), h = std::max(1.f, f.vp.h);
    const float x1 = x0 + w, y1 = y0 + h;
    const ImU32 accent = AccentCol(cfg, 1.f);

    int applied = 0;
    for (int i = 0; i < Skins::kWeaponCount; ++i)
        if (cfg.skinSelections[i] != 0) ++applied;
    const bool teamT = (cfg.skinPreviewTeam == Skins::kTeamT);

    // ---- Card geometry (computed first so the button rect is exact) --------
    const float fTitle = 13.f * gs, fHint = 11.f * gs, fInfo = 10.5f * gs, fBtn = 12.f * gs;
    const float padX = 13.f * gs, padY = 11.f * gs;
    const float cardW = std::max(150.f, std::min(w - 20.f * gs, 380.f * gs));
    const char* title = on ? TR(f.host, "Скины применяются: вкл", "Skins applied: on")
                           : TR(f.host, "Скины применяются: выкл", "Skins applied: off");
    const char* hint1 = TR(f.host, "Подробное 3D-превью и выбор скинов —",
                           "Detailed 3D preview and skin selection");
    const char* hint2 = TR(f.host, "во вкладке «Скины»", "live in the Skins tab.");
    const char* btnLabel = TR(f.host, "Открыть вкладку «Скины»", "Open Skins tab");
    const float titleH = TextSizeF(bold, fTitle, title).y;
    const float hintLH = fHint * 1.32f;
    const float infoH = TextSizeF(body, fInfo, "Ag").y;
    const float btnH = 28.f * gs;
    const float cardH = padY + titleH + 8.f * gs + hintLH * 2.f + 6.f * gs + infoH + 10.f * gs +
                        btnH + padY;
    const float cardX = x0 + (w - cardW) * 0.5f;
    const float cardY = std::clamp(y1 - 12.f * gs - cardH, y0 + 8.f * gs,
                                   std::max(y0 + 8.f * gs, y1 - cardH));
    const ImVec2 cmn(cardX, cardY);
    const ImVec2 cmx(cardX + cardW, cardY + cardH);
    const ImVec2 btnMin(cmn.x + padX, cmx.y - padY - btnH);
    const ImVec2 btnMax(cmx.x - padX, cmx.y - padY);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool hoverBtn = ImGui::IsWindowHovered() &&
                          mouse.x >= btnMin.x && mouse.x <= btnMax.x &&
                          mouse.y >= btnMin.y && mouse.y <= btnMax.y;

    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);

    CardBack(dl, cmn, cmx, cfg, 10.f * gs, on ? 1.f : 0.88f);

    // Title row with status dot.
    {
        const float dotX = cmn.x + padX + 4.f * gs;
        const float dotY = cmn.y + padY + titleH * 0.5f;
        if (on) {
            dl->AddCircleFilled(ImVec2(dotX, dotY), 3.6f * gs, accent, 14);
            dl->AddCircle(ImVec2(dotX, dotY), 6.4f * gs, Fade(accent, 0.38f), 18, 1.2f * gs);
        } else {
            dl->AddCircle(ImVec2(dotX, dotY), 3.6f * gs, IM_COL32(130, 142, 140, 220), 14, 1.4f * gs);
        }
        TextF(dl, bold, fTitle, ImVec2(cmn.x + padX + 14.f * gs, cmn.y + padY),
              on ? kInk : Fade(kInkDim, 0.85f), title);
    }

    // Hint lines + applied count.
    {
        float ty = cmn.y + padY + titleH + 8.f * gs;
        TextF(dl, body, fHint, ImVec2(cmn.x + padX, ty), Fade(kInkDim, 0.95f), hint1);
        ty += hintLH;
        TextF(dl, body, fHint, ImVec2(cmn.x + padX, ty), Fade(kInkDim, 0.95f), hint2);
        ty += hintLH + 6.f * gs;
        char info[144];
        std::snprintf(info, sizeof(info), "%s %d / %d  ·  %s %s",
                      TR(f.host, "Выбрано скинов:", "Skins selected:"), applied, Skins::kWeaponCount,
                      TR(f.host, "команда:", "team:"), teamT ? "T" : "CT");
        TextF(dl, body, fInfo, ImVec2(cmn.x + padX, ty), Fade(kInkDim, 0.9f), info);
    }

    // Button visual (accent fill; hover lightens it).
    {
        const float hv = hoverBtn ? 1.f : 0.f;
        const float r = cfg.accentColor[0] + (1.f - cfg.accentColor[0]) * 0.16f * hv;
        const float g = cfg.accentColor[1] + (1.f - cfg.accentColor[1]) * 0.16f * hv;
        const float b = cfg.accentColor[2] + (1.f - cfg.accentColor[2]) * 0.16f * hv;
        dl->AddRectFilled(btnMin, btnMax, StudioCol(r, g, b, on ? 1.f : 0.85f), 7.f * gs);
        if (hoverBtn)
            dl->AddRect(btnMin, btnMax, IM_COL32(255, 255, 255, 120), 7.f * gs, 0, 1.2f * gs);
        const ImVec2 bs = TextSizeF(bold, fBtn, btnLabel);
        TextF(dl, bold, fBtn,
              ImVec2(btnMin.x + (btnMax.x - btnMin.x - bs.x) * 0.5f,
                     btnMin.y + (btnH - bs.y) * 0.5f),
              IM_COL32(8, 22, 20, 255), btnLabel);
    }

    dl->PopClipRect();

    // Working button. The canvas InvisibleButton ("##studio_canvas") is submitted
    // before this scene and owns the hover/active id for the whole canvas, so a
    // later overlapping ImGui::Button could not take clicks. Hit-test the drawn
    // rect directly: pressing it switches the main menu to the Skins tab (5).
    if (hoverBtn) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            cfg.activeTab = 5; // 5 = Skins tab (see OverlayConfig::activeTab)
    }
}

} // namespace Studio
} // namespace Silenzio
