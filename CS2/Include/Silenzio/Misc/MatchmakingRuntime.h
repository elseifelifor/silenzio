#pragma once
// Silenzio - Misc/MatchmakingRuntime.h : working auto-accept + cancel-search.
//
// The pure gates live in Combat/Matchmaking.h; this module supplies the missing
// detection: a GDI screen scan of the CS2 client rect (the game is captured,
// never our overlay - it is a separate layered window). The mint-green ACCEPT
// prompt in the central band and the red Cancel Search button in the bottom
// band are found by pixel color + minimum area, then clicked with
// SetCursorPos + mouse_event (same injection pattern as Triggerbot).
//
// Everything here is Windows GDI + pure math; the classifier helpers are
// inline and unit-testable without a real screen.

#include <Windows.h>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <vector>

#include "Silenzio/Combat/Matchmaking.h"

namespace Silenzio {
namespace MatchmakingRuntime {

// ---- pure pixel classifiers -------------------------------------------------

// CS2 UI mint green: ACCEPT button fill (54,183,82) and its dark border (19,60,8).
inline bool IsAcceptGreen(unsigned r, unsigned g, unsigned b) {
    const int ri = static_cast<int>(r), gi = static_cast<int>(g), bi = static_cast<int>(b);
    const bool bright = std::abs(ri - 54) <= 30 && std::abs(gi - 183) <= 36 &&
                        std::abs(bi - 82) <= 36;
    const bool dark = std::abs(ri - 19) <= 18 && std::abs(gi - 60) <= 20 &&
                      std::abs(bi - 8) <= 20;
    return bright || dark;
}

// CS2 red action button (Cancel Search): saturated red, clearly not grey/white.
inline bool IsCancelRed(unsigned r, unsigned g, unsigned b) {
    return r >= 110 && r > g + 35 && r > b + 35;
}

// Relative scan bands (fractions of the client rect). The ACCEPT prompt sits in
// the middle of the lobby screen; Cancel Search is bottom-right. Bands avoid
// the green friends/notifications panel (top-right) and rank badges (right).
struct Band { float x0, y0, x1, y1; };
inline constexpr Band kAcceptBand{ 0.28f, 0.28f, 0.78f, 0.72f };
inline constexpr Band kCancelBand{ 0.45f, 0.78f, 0.98f, 1.00f };

inline bool InBand(const Band& b, float fx, float fy) {
    return fx >= b.x0 && fx <= b.x1 && fy >= b.y0 && fy <= b.y1;
}

// Scan a 32bpp top-down BGRA buffer. Returns the centroid of matched pixels
// in client-local pixels and reports the sampled match count.
inline bool FindCluster(const unsigned char* px, int w, int h, int stride,
                        const Band& band, int minMatches,
                        bool (*match)(unsigned, unsigned, unsigned),
                        POINT& outCentroid) {
    if (!px || w <= 8 || h <= 8 || stride < w * 4) return false;
    long long sx = 0, sy = 0;
    int count = 0;
    const int x0 = std::max(0, static_cast<int>(band.x0 * w));
    const int x1 = std::min(w, static_cast<int>(band.x1 * w));
    const int y0 = std::max(0, static_cast<int>(band.y0 * h));
    const int y1 = std::min(h, static_cast<int>(band.y1 * h));
    for (int y = y0; y < y1; y += 2) {
        const unsigned char* row = px + static_cast<size_t>(y) * stride;
        for (int x = x0; x < x1; x += 2) {
            const unsigned char* p = row + static_cast<size_t>(x) * 4; // B,G,R,A
            if (!match(p[2], p[1], p[0])) continue;
            sx += x;
            sy += y;
            ++count;
        }
    }
    if (count < minMatches) return false;
    outCentroid.x = static_cast<LONG>(sx / count);
    outCentroid.y = static_cast<LONG>(sy / count);
    return true;
}

// ---- click injection ---------------------------------------------------------

inline void LeftClickAt(POINT screenPt) {
    POINT prev{};
    const bool hadPrev = GetCursorPos(&prev) != FALSE;
    SetCursorPos(screenPt.x, screenPt.y);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    Sleep(25);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    if (hadPrev) SetCursorPos(prev.x, prev.y);
}

// ---- runtime -----------------------------------------------------------------

class Runtime {
public:
    // Call once per frame. acceptOn/cancelOn are the bind-gated effective
    // toggles. `inLobby` must be true while no map is loaded (main menu/queue).
    void Update(bool acceptOn, bool cancelOn, HWND game, bool cs2Foreground,
                bool inLobby, double nowSec) {
        if (!game || !cs2Foreground || (!acceptOn && !cancelOn)) return;
        if (nowSec < m_nextScan) return;
        m_nextScan = nowSec + kScanInterval;

        // Client rect on screen (DPI/multi-monitor aware).
        RECT cr{};
        if (!GetClientRect(game, &cr)) return;
        POINT tl{ cr.left, cr.top };
        if (!ClientToScreen(game, &tl)) return;
        const int w = cr.right - cr.left;
        const int h = cr.bottom - cr.top;
        if (w < 320 || h < 240) return;

        // Capture the CS2 client only (our overlay is a different window).
        HDC screen = GetDC(nullptr);
        if (!screen) return;
        HDC mem = CreateCompatibleDC(screen);
        if (!mem) { ReleaseDC(nullptr, screen); return; }

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool found = false;
        POINT clickLocal{};
        if (bmp && bits) {
            HGDIOBJ old = SelectObject(mem, bmp);
            if (BitBlt(mem, 0, 0, w, h, screen, tl.x, tl.y, SRCCOPY)) {
                const int stride = w * 4;
                const auto* px = static_cast<const unsigned char*>(bits);
                if (acceptOn && inLobby) {
                    POINT c{};
                    if (FindCluster(px, w, h, stride, kAcceptBand, kAcceptMinPixels,
                                    &IsAcceptGreen, c)) {
                        clickLocal = c;
                        found = true;
                        m_wantAccept = true;
                    }
                }
                if (cancelOn && !found) {
                    POINT c{};
                    if (FindCluster(px, w, h, stride, kCancelBand, kCancelMinPixels,
                                    &IsCancelRed, c)) {
                        clickLocal = c;
                        found = true;
                        m_wantCancel = true;
                    }
                }            }
            SelectObject(mem, old);
        }
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        if (!found) return;

        // Cooldown/edge gates (pure logic from Combat/Matchmaking.h).
        if (m_wantAccept) {
            m_wantAccept = false;
            if (m_ctrl.PollAccept(nowSec, true, true, true)) {
                LeftClickAt(POINT{ tl.x + clickLocal.x, tl.y + clickLocal.y });
            }
        } else if (m_wantCancel) {
            m_wantCancel = false;
            if (m_ctrl.PollCancel(nowSec, true, true, true, false)) {
                LeftClickAt(POINT{ tl.x + clickLocal.x, tl.y + clickLocal.y });
            }
        }
    }

    // Rising-edge tracker for the cancel bind; call every frame (cheap).
    void TrackCancel(bool cancelOn) {
        m_cancelPrev = cancelOn && m_cancelPrevLatch;
        m_cancelPrevLatch = cancelOn;
    }

    void Reset() {
        m_ctrl = Matchmaking::Controller{};
        m_nextScan = 0.0;
        m_wantAccept = m_wantCancel = false;
        m_cancelPrev = m_cancelPrevLatch = false;
    }

private:
    static constexpr double kScanInterval = 0.15; // ~6.6 scans/sec
    static constexpr int kAcceptMinPixels = 120;  // sampled every 2px
    static constexpr int kCancelMinPixels = 50;

    Matchmaking::Controller m_ctrl;
    double m_nextScan = 0.0;
    bool m_wantAccept = false;
    bool m_wantCancel = false;
    bool m_cancelPrev = false;
    bool m_cancelPrevLatch = false;
};

} // namespace MatchmakingRuntime
} // namespace Silenzio
