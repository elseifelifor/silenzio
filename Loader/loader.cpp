// Silenzio Loader — single-file Win32 + GDI+ launcher.
// Build: see build_loader.bat (MinGW-w64 g++). GUI subsystem: no console window.
//
// Performance model: everything static (shadow, card, gradients, glows, static
// text, footer, border) is rasterized once into a cached DIB. Every dynamic
// element (logo, chips, buttons, labels, glows, particles) is a pre-rendered
// DIB sprite composited per frame with GDI BitBlt / AlphaBlend only — there is
// no GDI+ work and no text layout in the frame loop at all.
// Frame pacing: 30 fps idle, 60 fps while interacting, paused when minimized.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>
#include <propidl.h>
#include <gdiplus.h>
#include <tlhelp32.h>
#include <timeapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace Gdiplus;

namespace {

// ---------------------------------------------------------------------------
// Layout (logical pixels, 96 DPI). The window is drawn into a layered buffer
// with an extra transparent margin M for the soft outer shadow.
// ---------------------------------------------------------------------------
const float CW = 760.f;   // card width
const float CH = 520.f;   // card height
const float M  = 24.f;    // shadow margin
const float WW = CW + 2.f * M;
const float WH = CH + 2.f * M;
const int   kSpritePadPx = 2; // anti-alias padding around every sprite

const wchar_t* kWndClass = L"SilenzioLoaderWindow";
const wchar_t* kWndTitle = L"Silenzio Loader";

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
inline Color A(int a, int r, int g, int b) { return Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b); }

inline Color MixC(const Color& x, const Color& y, float k) {
    k = std::clamp(k, 0.f, 1.f);
    return Color(
        (BYTE)std::lround(x.GetA() + (y.GetA() - x.GetA()) * k),
        (BYTE)std::lround(x.GetR() + (y.GetR() - x.GetR()) * k),
        (BYTE)std::lround(x.GetG() + (y.GetG() - x.GetG()) * k),
        (BYTE)std::lround(x.GetB() + (y.GetB() - x.GetB()) * k));
}

inline float EaseInOut(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x < 0.5f ? 2.f * x * x : 1.f - std::pow(-2.f * x + 2.f, 2.f) * 0.5f;
}

double NowSec() {
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

void MakeRoundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    p.Reset();
    r = std::min(r, std::min(w, h) * 0.5f);
    const float d = r * 2.f;
    p.AddArc(x, y, d, d, 180.f, 90.f);
    p.AddArc(x + w - d, y, d, d, 270.f, 90.f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.f, 90.f);
    p.AddArc(x, y + h - d, d, d, 90.f, 90.f);
    p.CloseFigure();
}

// Soft radial glow from stacked translucent ellipses (no 8-bit banding rings).
void DrawGlow(Graphics& g, float cx, float cy, float rx, float ry, const Color& center, const Color& edge) {
    (void)edge;
    const int alpha = std::clamp((int)center.GetA(), 0, 255);
    if (alpha <= 0) return;
    const int N = 20;
    const int step = std::max(1, (int)std::lround((float)alpha / (float)N));
    for (int i = N; i >= 1; --i) {
        const float k = (float)i / (float)N;
        const float ex = rx * k, ey = ry * k;
        SolidBrush b(A(step, center.GetR(), center.GetG(), center.GetB()));
        g.FillEllipse(&b, cx - ex, cy - ey, ex * 2.f, ey * 2.f);
    }
}

float MeasureTracked(Graphics& g, const std::wstring& s, const Font& f, float tracking) {
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    float total = 0.f;
    for (size_t i = 0; i < s.size(); ++i) {
        RectF b;
        g.MeasureString(&s[i], 1, &f, PointF(0.f, 0.f), &fmt, &b);
        total += b.Width + tracking;
    }
    if (!s.empty()) total -= tracking;
    return total;
}

void DrawTracked(Graphics& g, const std::wstring& s, const Font& f, Brush& br, float x, float y, float tracking) {
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    float cx = x;
    for (size_t i = 0; i < s.size(); ++i) {
        g.DrawString(&s[i], 1, &f, PointF(cx, y), &fmt, &br);
        RectF b;
        g.MeasureString(&s[i], 1, &f, PointF(0.f, 0.f), &fmt, &b);
        cx += b.Width + tracking;
    }
}

float MeasureLineHeight(Graphics& g, const std::wstring& sample, const Font& f) {
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    RectF b;
    g.MeasureString(sample.c_str(), (INT)sample.size(), &f, PointF(0.f, 0.f), &fmt, &b);
    return b.Height;
}

void DrawTrackedC(Graphics& g, const std::wstring& s, const Font& f, Brush& br, float cx, float cy, float tracking) {
    float w = MeasureTracked(g, s, f, tracking);
    float h = MeasureLineHeight(g, s, f);
    DrawTracked(g, s, f, br, cx - w * 0.5f, cy - h * 0.5f, tracking);
}

std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L"\\/");
    return p == std::wstring::npos ? L"." : s.substr(0, p);
}

bool ProcessExists(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) { found = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

DWORD FindPidByName(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

bool ProcessAliveByPid(DWORD pid) {
    if (!pid) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) { found = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

struct OverlayEnumCtx { DWORD pid; bool found; };

BOOL CALLBACK OverlayEnumProc(HWND h, LPARAM lp) {
    auto* ctx = (OverlayEnumCtx*)lp;
    DWORD wpid = 0;
    GetWindowThreadProcessId(h, &wpid);
    if (wpid != ctx->pid) return TRUE;
    wchar_t cls[64]{};
    if (GetClassNameW(h, cls, 64) > 0 && wcscmp(cls, L"SilenzioOverlayClass") == 0) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}

// The cheat's overlay window exists for the whole lifetime of the client
// (hidden while in-game, destroyed only on shutdown), so its absence after it
// was once seen means the GUI was closed.
bool OverlayWindowExists(DWORD pid) {
    if (!pid) return false;
    OverlayEnumCtx ctx{ pid, false };
    EnumWindows(OverlayEnumProc, (LPARAM)&ctx);
    return ctx.found;
}

HANDLE MakeKillOnCloseJob() {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li))) {
        CloseHandle(job);
        return nullptr;
    }
    return job;
}

// ---------------------------------------------------------------------------
// Application
// ---------------------------------------------------------------------------
struct App {
    enum State { Idle = 0, Launching = 1, Running = 2, Error = 3 };

    // Pre-rendered DIB sprite (premultiplied 32bpp) ready for GDI AlphaBlend.
    // w/h are the full logical size (incl. padding), cw/ch the logical content.
    struct Sprite {
        HDC dc = nullptr;
        HBITMAP bmp = nullptr;
        HGDIOBJ old = nullptr;
        int pw = 0, ph = 0;
        float w = 0.f, h = 0.f;
        float cw = 0.f, ch = 0.f;

        Sprite() = default;
        Sprite(const Sprite&) = delete;
        Sprite& operator=(const Sprite&) = delete;
        Sprite(Sprite&& o) noexcept { *this = std::move(o); }
        Sprite& operator=(Sprite&& o) noexcept {
            if (this != &o) {
                Release();
                dc = o.dc; bmp = o.bmp; old = o.old;
                pw = o.pw; ph = o.ph;
                w = o.w; h = o.h; cw = o.cw; ch = o.ch;
                o.dc = nullptr; o.bmp = nullptr; o.old = nullptr;
            }
            return *this;
        }
        ~Sprite() { Release(); }
        void Release() {
            if (dc && old) SelectObject(dc, old);
            if (bmp) DeleteObject(bmp);
            if (dc) DeleteDC(dc);
            dc = nullptr; bmp = nullptr; old = nullptr;
        }
        bool ok() const { return dc != nullptr && bmp != nullptr; }
    };

    HWND hwnd = nullptr;
    HINSTANCE inst = nullptr;
    std::wstring exeDir;

    // DPI / canvas
    float scale = 1.f;
    int bufW = 0, bufH = 0;
    HDC memDC = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ oldObj = nullptr;
    void* canvasBits = nullptr;

    // cached static layers: baseDC (no button) and idleDC (idle button + glow baked in)
    HDC baseDC = nullptr, idleDC = nullptr;
    HBITMAP baseDib = nullptr, idleDib = nullptr;
    HGDIOBJ baseOld = nullptr, idleOld = nullptr;
    void* baseBits = nullptr;
    void* idleBits = nullptr;

    // cached sprites
    Sprite heroLogo, glowBtnTeal, glowBtnRed, glowKnob, shimmer, topHL;
    Sprite minHover, closeHover, pressShade, progTrack, progFill;
    Sprite particleDot[3];
    Sprite chipCs2[2];
    Sprite btnLaunch[2], btnLaunching, btnStop[2];
    std::map<std::wstring, Sprite> textCache;

    // assets
    std::unique_ptr<Bitmap> logo;
    RectF logoCrop{ 0.f, 0.f, 1.f, 1.f };
    PrivateFontCollection pfc;
    FontFamily* fam = nullptr;

    // input
    float mx = -9999.f, my = -9999.f;
    bool trackingMouse = false;
    int pressed = 0; // 1 close, 2 minimize, 3 main button
    bool hoverClose = false, hoverMin = false, hoverBtn = false;
    float hvClose = 0.f, hvMin = 0.f, hvBtn = 0.f;

    // time
    double t = 0.0, lastT = 0.0;

    // state
    State state = Idle;
    double launchStart = 0.0;
    std::wstring note;
    int noteKind = 0; // 1 ok, 2 error
    double noteUntil = 0.0;

    // process
    HANDLE hProc = nullptr;
    HANDLE hJob = nullptr;
    DWORD pid = 0;

    // environment
    bool cs2 = false;
    double nextCs2Poll = 0.0;
    double nextProcPoll = 0.0;
    bool sawOverlay = false;

    struct Particle { float x, y, r, sp, ph, al; int size; };
    std::vector<Particle> parts;

    ~App() {
        StopProc();
        DestroyBase();
        DestroyCanvas();
        logo.reset();
        delete fam;
        fam = nullptr;
    }

    // ----- assets ----------------------------------------------------------
    void LoadFonts() {
        std::wstring reg = exeDir + L"\\Resources\\Roboto-Regular.ttf";
        std::wstring bold = exeDir + L"\\Resources\\Roboto-Bold.ttf";
        if (GetFileAttributesW(reg.c_str()) != INVALID_FILE_ATTRIBUTES) pfc.AddFontFile(reg.c_str());
        if (GetFileAttributesW(bold.c_str()) != INVALID_FILE_ATTRIBUTES) pfc.AddFontFile(bold.c_str());
        INT count = pfc.GetFamilyCount();
        if (count > 0) {
            std::vector<FontFamily> found((size_t)count);
            INT got = 0;
            pfc.GetFamilies(count, found.data(), &got);
            if (got > 0) fam = found[0].Clone();
        }
        if (!fam) fam = new FontFamily(L"Segoe UI");
    }

    void LoadLogo() {
        std::unique_ptr<Bitmap> src(new Bitmap((exeDir + L"\\logo.png").c_str()));
        if (src->GetLastStatus() != Ok) { src.reset(); return; }
        const int W = (int)src->GetWidth();
        const int H = (int)src->GetHeight();
        logoCrop = RectF(0.f, 0.f, (float)W, (float)H);
        Rect lockRect(0, 0, W, H);
        BitmapData bd{};
        if (src->LockBits(&lockRect, ImageLockModeRead, PixelFormat32bppARGB, &bd) == Ok) {
            int x0 = W, y0 = H, x1 = -1, y1 = -1;
            for (int y = 0; y < H; ++y) {
                const BYTE* row = (const BYTE*)bd.Scan0 + (size_t)y * (size_t)bd.Stride;
                for (int x = 0; x < W; ++x) {
                    if (row[(size_t)x * 4 + 3] > 80) {
                        if (x < x0) x0 = x;
                        if (x > x1) x1 = x;
                        if (y < y0) y0 = y;
                        if (y > y1) y1 = y;
                    }
                }
            }
            src->UnlockBits(&bd);
            if (x1 >= x0 && y1 >= y0) {
                logoCrop = RectF((float)x0, (float)y0, (float)(x1 - x0 + 1), (float)(y1 - y0 + 1));
            }
        }
        logo = std::move(src);
    }

    void DrawLogo(Graphics& g, float x, float y, float w, float h) {
        if (!logo) return;
        ImageAttributes ia;
        ColorMatrix cm = { {
            1.12f, 0.f, 0.f, 0.f, 0.f,
            0.f, 1.55f, 0.f, 0.f, 0.f,
            0.f, 0.f, 1.42f, 0.f, 0.f,
            0.f, 0.f, 0.f, 1.08f, 0.f,
            0.f, 0.f, 0.f, 0.f, 1.f
        } };
        ia.SetColorMatrix(&cm);
        g.DrawImage(logo.get(), RectF(x, y, w, h),
                    logoCrop.X, logoCrop.Y, logoCrop.Width, logoCrop.Height,
                    UnitPixel, &ia, nullptr, nullptr);
    }

    float LogoAspect() const {
        if (!logo || logoCrop.Height <= 0.f) return 1.f;
        return logoCrop.Width / logoCrop.Height;
    }

    // ----- canvas / base ---------------------------------------------------
    void DestroyCanvas() {
        if (memDC) {
            if (oldObj) SelectObject(memDC, oldObj);
            oldObj = nullptr;
        }
        if (dib) { DeleteObject(dib); dib = nullptr; }
        if (memDC) { DeleteDC(memDC); memDC = nullptr; }
        canvasBits = nullptr;
    }

    bool CreateCanvas() {
        DestroyCanvas();
        bufW = std::max(1, (int)std::lround(WW * scale));
        bufH = std::max(1, (int)std::lround(WH * scale));

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = bufW;
        bi.bmiHeader.biHeight = -bufH; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        HDC screen = GetDC(nullptr);
        memDC = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        if (!memDC) return false;

        dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &canvasBits, nullptr, 0);
        if (!dib || !canvasBits) return false;
        oldObj = SelectObject(memDC, dib);
        memset(canvasBits, 0, (size_t)bufW * (size_t)bufH * 4);
        return true;
    }

    void DestroyBaseLayer(HDC& dc, HBITMAP& bmp, HGDIOBJ& old, void*& bits) {
        if (dc) {
            if (old) SelectObject(dc, old);
            old = nullptr;
        }
        if (bmp) { DeleteObject(bmp); bmp = nullptr; }
        if (dc) { DeleteDC(dc); dc = nullptr; }
        bits = nullptr;
    }

    void DestroyBase() {
        DestroyBaseLayer(baseDC, baseDib, baseOld, baseBits);
        DestroyBaseLayer(idleDC, idleDib, idleOld, idleBits);
    }

    bool CreateBaseLayer(HDC& outDC, HBITMAP& outDib, HGDIOBJ& outOld, void*& outBits, bool withIdleButton) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = bufW;
        bi.bmiHeader.biHeight = -bufH;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        HDC screen = GetDC(nullptr);
        HDC dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        if (!dc) return false;

        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) { DeleteDC(dc); return false; }
        HGDIOBJ old = SelectObject(dc, dib);
        memset(bits, 0, (size_t)bufW * (size_t)bufH * 4);

        Bitmap base(bufW, bufH, bufW * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        if (base.GetLastStatus() != Ok) {
            SelectObject(dc, old); DeleteObject(dib); DeleteDC(dc);
            return false;
        }
        Graphics g(&base);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.SetCompositingQuality(CompositingQualityHighQuality);
        g.ScaleTransform(scale, scale);
        DrawBaseContent(g, withIdleButton);

        outDC = dc; outDib = dib; outOld = old; outBits = bits;
        return true;
    }

    bool CreateBase() {
        DestroyBase();
        if (!CreateBaseLayer(baseDC, baseDib, baseOld, baseBits, false)) return false;
        if (!CreateBaseLayer(idleDC, idleDib, idleOld, idleBits, true)) return false;
        return true;
    }

    // ----- sprites ---------------------------------------------------------
    template <typename Fn>
    Sprite MakeSprite(float logicalW, float logicalH, Fn draw) {
        Sprite sp;
        const int pw = std::max(1, (int)std::ceil(logicalW * scale) + kSpritePadPx * 2);
        const int ph = std::max(1, (int)std::ceil(logicalH * scale) + kSpritePadPx * 2);

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = pw;
        bi.bmiHeader.biHeight = -ph;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        HDC screen = GetDC(nullptr);
        HDC dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        if (!dc) return sp;

        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp || !bits) { DeleteDC(dc); return sp; }
        memset(bits, 0, (size_t)pw * (size_t)ph * 4);
        HGDIOBJ old = SelectObject(dc, bmp);
        {
            Bitmap wrap(pw, ph, pw * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&wrap);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            g.SetCompositingQuality(CompositingQualityHighQuality);
            g.ScaleTransform(scale, scale);
            g.TranslateTransform((float)kSpritePadPx / scale, (float)kSpritePadPx / scale);
            draw(g);
        }

        sp.dc = dc;
        sp.bmp = bmp;
        sp.old = old;
        sp.pw = pw;
        sp.ph = ph;
        sp.w = (float)pw / scale;
        sp.h = (float)ph / scale;
        sp.cw = logicalW;
        sp.ch = logicalH;
        return sp;
    }

    Sprite MakeGlowSprite(float rx, float ry, int alpha, int r, int gr, int b) {
        return MakeSprite(rx * 2.f, ry * 2.f, [&](Graphics& g) {
            DrawGlow(g, rx, ry, rx, ry, A(alpha, r, gr, b), A(0, r, gr, b));
        });
    }

    float PadLog() const { return (float)kSpritePadPx / scale; }
    int Px(float v) const { return (int)std::lround(v * scale); }

    void BlendSprite(HDC dst, const Sprite& sp, int x, int y, int alpha255 = 255) {
        if (!sp.ok()) return;
        alpha255 = std::clamp(alpha255, 0, 255);
        if (alpha255 <= 0) return;
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, (BYTE)alpha255, AC_SRC_ALPHA };
        AlphaBlend(dst, x, y, sp.pw, sp.ph, sp.dc, 0, 0, sp.pw, sp.ph, bf);
    }

    void BlendSpriteA(HDC dst, const Sprite& sp, float xLog, float yLog, float alpha = 1.f) {
        BlendSprite(dst, sp, Px(xLog), Px(yLog), (int)std::lround(std::clamp(alpha, 0.f, 1.f) * 255.f));
    }

    void BlendCentered(HDC dst, const Sprite& sp, float cx, float cy, float alpha = 1.f) {
        BlendSpriteA(dst, sp, cx - sp.w * 0.5f, cy - sp.h * 0.5f, alpha);
    }

    const Sprite& GetTextSprite(const std::wstring& s, float px, float tracking, const Color& col) {
        std::wstring key = s;
        key.push_back(L'\x1F');
        key += std::to_wstring((int)std::lround(px * 100.f));
        key.push_back(L'\x1F');
        key += std::to_wstring((int)std::lround(tracking * 100.f));
        key.push_back(L'\x1F');
        key += std::to_wstring((unsigned long)(col.GetValue() & 0xFFFFFFFFu));
        auto it = textCache.find(key);
        if (it != textCache.end()) return it->second;

        Font f(fam, px, FontStyleBold, UnitPixel);
        float tw = 0.f, th = 0.f;
        {
            Bitmap scratch(1, 1, PixelFormat32bppPARGB);
            Graphics mg(&scratch);
            tw = MeasureTracked(mg, s, f, tracking);
            th = MeasureLineHeight(mg, s, f);
        }
        Sprite sp = MakeSprite(tw, th, [&](Graphics& g) {
            SolidBrush br(col);
            DrawTracked(g, s, f, br, 0.f, 0.f, tracking);
        });
        auto res = textCache.emplace(std::move(key), std::move(sp));
        return res.first->second;
    }

    Sprite MakeChipSprite(const std::wstring& text, bool active) {
        Font f(fam, 9.8f, FontStyleBold, UnitPixel);
        float tw = 0.f;
        {
            Bitmap scratch(1, 1, PixelFormat32bppPARGB);
            Graphics mg(&scratch);
            tw = MeasureTracked(mg, text, f, 1.7f);
        }
        const float h = 28.f;
        const float w = 14.f + 7.f + 9.f + tw + 15.f;
        return MakeSprite(w, h, [&](Graphics& g) {
            GraphicsPath p;
            MakeRoundRect(p, 0.f, 0.f, w, h, h * 0.5f);
            SolidBrush bg(active ? A(22, 0, 190, 170) : A(12, 255, 255, 255));
            g.FillPath(&bg, &p);
            Pen pen(active ? A(86, 0, 205, 185) : A(34, 255, 255, 255), 1.f);
            g.DrawPath(&pen, &p);

            const float dx = 14.f + 3.5f;
            if (active) {
                DrawGlow(g, dx, h * 0.5f, 11.f, 11.f, A(98, 50, 235, 216), A(0, 50, 235, 216));
                SolidBrush db(A(255, 76, 240, 220));
                g.FillEllipse(&db, dx - 3.5f, h * 0.5f - 3.5f, 7.f, 7.f);
            } else {
                SolidBrush db(A(255, 74, 102, 100));
                g.FillEllipse(&db, dx - 3.5f, h * 0.5f - 3.5f, 7.f, 7.f);
            }
            SolidBrush tb(active ? A(255, 216, 249, 244) : A(255, 132, 158, 155));
            DrawTrackedC(g, text, f, tb, 14.f + 7.f + 9.f + tw * 0.5f, h * 0.5f, 1.7f);
        });
    }

    void DrawButtonFace(Graphics& g, float ox, float oy, int kind) {
        // 0 launch normal, 1 launch hover, 2 launching, 3 stop normal, 4 stop hover
        const float bw = 300.f, bh = 54.f, cy = 27.f;
        GraphicsPath bp;
        MakeRoundRect(bp, ox, oy, bw, bh, bh * 0.5f);

        if (kind == 0 || kind == 1) {
            const float hv = kind == 1 ? 1.f : 0.f;
            Color c1 = MixC(A(255, 13, 187, 168), A(255, 44, 224, 207), hv);
            Color c2 = MixC(A(255, 0, 129, 114), A(255, 7, 158, 138), hv);
            LinearGradientBrush bgb(PointF(ox, oy), PointF(ox + bw, oy + bh), c1, c2);
            g.FillPath(&bgb, &bp);

            GraphicsState st = g.Save();
            g.SetClip(&bp, CombineModeIntersect);
            LinearGradientBrush hb(PointF(ox, oy), PointF(ox, oy + bh), A(70, 255, 255, 255), A(0, 255, 255, 255));
            Pen hp(&hb, 2.f);
            GraphicsPath ip;
            MakeRoundRect(ip, ox, oy, bw, bh, bh * 0.5f);
            g.DrawPath(&hp, &ip);
            g.Restore(st);

            Font lf(fam, 14.f, FontStyleBold, UnitPixel);
            const std::wstring label = L"ЗАПУСТИТЬ";
            const float tw = MeasureTracked(g, label, lf, 3.0f);
            const float iconW = 10.f, gap = 12.f;
            const float total = iconW + gap + tw;
            float ix = ox + bw * 0.5f - total * 0.5f;
            SolidBrush tb(A(255, 255, 255, 255));
            PointF tri[3] = { PointF(ix, oy + cy - 6.5f), PointF(ix + 10.5f, oy + cy), PointF(ix, oy + cy + 6.5f) };
            g.FillPolygon(&tb, tri, 3);
            ix += iconW + gap;
            DrawTrackedC(g, label, lf, tb, ix + tw * 0.5f, oy + cy, 3.0f);
        } else if (kind == 2) {
            LinearGradientBrush bgb(PointF(ox, oy), PointF(ox + bw, oy + bh),
                                    A(255, 0, 150, 134), A(255, 0, 104, 91));
            g.FillPath(&bgb, &bp);
        } else {
            const float hv = kind == 4 ? 1.f : 0.f;
            Color fill = MixC(A(22, 0, 178, 160), A(38, 231, 84, 84), hv);
            Color border = MixC(A(128, 0, 200, 180), A(190, 232, 90, 90), hv);
            Color text = MixC(A(255, 196, 246, 240), A(255, 255, 206, 206), hv);
            SolidBrush fb(fill);
            g.FillPath(&fb, &bp);
            Pen pen(border, 1.3f);
            g.DrawPath(&pen, &bp);

            Font lf(fam, 13.f, FontStyleBold, UnitPixel);
            const std::wstring label = L"ОСТАНОВИТЬ";
            const float tw = MeasureTracked(g, label, lf, 2.8f);
            const float iconW = 10.f, gap = 12.f;
            const float total = iconW + gap + tw;
            float ix = ox + bw * 0.5f - total * 0.5f;
            SolidBrush tb(text);
            GraphicsPath sq;
            MakeRoundRect(sq, ix, oy + cy - 5.f, 10.f, 10.f, 2.5f);
            g.FillPath(&tb, &sq);
            ix += iconW + gap;
            DrawTrackedC(g, label, lf, tb, ix + tw * 0.5f, oy + cy, 2.8f);
        }
    }

    Sprite MakeButtonSprite(int kind) {
        return MakeSprite(300.f, 54.f, [&](Graphics& g) { DrawButtonFace(g, 0.f, 0.f, kind); });
    }

    void BuildSprites() {
        textCache.clear();

        if (logo) {
            const float lh = 128.f, lw = lh * LogoAspect();
            heroLogo = MakeSprite(lw, lh, [&](Graphics& g) { DrawLogo(g, 0.f, 0.f, lw, lh); });
        }

        glowBtnTeal = MakeGlowSprite(168.f, 46.f, 100, 0, 204, 182);
        glowBtnRed = MakeGlowSprite(168.f, 46.f, 100, 224, 72, 72);
        glowKnob = MakeGlowSprite(8.f, 8.f, 150, 120, 248, 232);

        shimmer = MakeSprite(92.f, 54.f, [&](Graphics& g) {
            PointF q[4] = { PointF(0.f, 0.f), PointF(52.f, 0.f), PointF(92.f, 54.f), PointF(40.f, 54.f) };
            GraphicsPath band;
            band.AddPolygon(q, 4);
            PathGradientBrush sb(&band);
            sb.SetCenterPoint(PointF(46.f, 27.f));
            sb.SetCenterColor(A(54, 255, 255, 255));
            int pc = band.GetPointCount();
            std::vector<Color> cols((size_t)std::max(pc, 1), A(0, 255, 255, 255));
            sb.SetSurroundColors(cols.data(), &pc);
            g.FillPath(&sb, &band);
        });

        topHL = MakeSprite(240.f, 1.6f, [&](Graphics& g) {
            LinearGradientBrush lh(PointF(0.f, 0.f), PointF(120.f, 0.f), A(0, 70, 240, 220), A(110, 80, 242, 224));
            g.FillRectangle(&lh, RectF(0.f, 0.f, 120.f, 1.6f));
            LinearGradientBrush rh(PointF(120.f, 0.f), PointF(240.f, 0.f), A(110, 80, 242, 224), A(0, 70, 240, 220));
            g.FillRectangle(&rh, RectF(120.f, 0.f, 120.f, 1.6f));
        });

        minHover = MakeSprite(30.f, 30.f, [&](Graphics& g) {
            SolidBrush bg(A(28, 255, 255, 255));
            g.FillEllipse(&bg, 0.f, 0.f, 30.f, 30.f);
            Pen p(A(255, 255, 255, 255), 1.6f);
            p.SetStartCap(LineCapRound);
            p.SetEndCap(LineCapRound);
            g.DrawLine(&p, 9.8f, 15.2f, 20.2f, 15.2f);
        });
        closeHover = MakeSprite(30.f, 30.f, [&](Graphics& g) {
            SolidBrush bg(A(235, 224, 74, 74));
            g.FillEllipse(&bg, 0.f, 0.f, 30.f, 30.f);
            Pen p(A(255, 255, 255, 255), 1.6f);
            p.SetStartCap(LineCapRound);
            p.SetEndCap(LineCapRound);
            g.DrawLine(&p, 10.2f, 10.2f, 19.8f, 19.8f);
            g.DrawLine(&p, 19.8f, 10.2f, 10.2f, 19.8f);
        });

        pressShade = MakeSprite(300.f, 54.f, [&](Graphics& g) {
            GraphicsPath p;
            MakeRoundRect(p, 0.f, 0.f, 300.f, 54.f, 27.f);
            SolidBrush b(A(46, 0, 0, 0));
            g.FillPath(&b, &p);
        });

        progTrack = MakeSprite(240.f, 3.f, [&](Graphics& g) {
            GraphicsPath p;
            MakeRoundRect(p, 0.f, 0.f, 240.f, 3.f, 1.5f);
            SolidBrush b(A(70, 0, 0, 0));
            g.FillPath(&b, &p);
        });
        progFill = MakeSprite(240.f, 3.f, [&](Graphics& g) {
            GraphicsPath p;
            MakeRoundRect(p, 0.f, 0.f, 240.f, 3.f, 1.5f);
            LinearGradientBrush fb(PointF(0.f, 0.f), PointF(240.f, 0.f),
                                   A(255, 50, 236, 216), A(255, 170, 252, 240));
            g.FillPath(&fb, &p);
        });

        const float dotD[3] = { 1.8f, 3.2f, 4.6f };
        for (int i = 0; i < 3; ++i) {
            const float d = dotD[i];
            particleDot[i] = MakeSprite(d, d, [&](Graphics& g) {
                SolidBrush b(A(255, 70, 232, 214));
                g.FillEllipse(&b, 0.f, 0.f, d, d);
            });
        }

        chipCs2[0] = MakeChipSprite(L"CS2 НЕ ЗАПУЩЕНА", false);
        chipCs2[1] = MakeChipSprite(L"CS2 ЗАПУЩЕНА", true);

        btnLaunch[0] = MakeButtonSprite(0);
        btnLaunch[1] = MakeButtonSprite(1);
        btnLaunching = MakeButtonSprite(2);
        btnStop[0] = MakeButtonSprite(3);
        btnStop[1] = MakeButtonSprite(4);
    }

    bool BuildCaches() {
        if (!CreateBase()) return false;
        BuildSprites();
        return true;
    }

    // ----- static base content --------------------------------------------
    void DrawBaseContent(Graphics& g, bool withIdleButton) {
        // soft drop shadow
        for (int i = 20; i >= 1; --i) {
            const float e = (float)i * 0.72f;
            GraphicsPath sp;
            MakeRoundRect(sp, M - e, M - e + 5.f, CW + 2.f * e, CH + 2.f * e + 3.f, 20.f + e * 0.5f);
            SolidBrush sb(A(5 + (i <= 4 ? 2 : 0), 0, 0, 0));
            g.FillPath(&sb, &sp);
        }

        GraphicsPath card;
        MakeRoundRect(card, M, M, CW, CH, 20.f);
        g.SetClip(&card, CombineModeReplace);

        LinearGradientBrush bg(PointF(M, M), PointF(M, M + CH), A(255, 11, 23, 25), A(255, 4, 9, 10));
        g.FillRectangle(&bg, RectF(M, M, CW, CH));

        // teal ambient lights (static average of the old pulse)
        DrawGlow(g, M + 380.f, M + 128.f, 330.f, 185.f, A(30, 0, 190, 170), A(0, 0, 190, 170));
        DrawGlow(g, M + 30.f, M + 510.f, 290.f, 190.f, A(20, 0, 150, 132), A(0, 0, 150, 132));
        DrawGlow(g, M + 750.f, M + 10.f, 230.f, 160.f, A(14, 0, 178, 160), A(0, 0, 178, 160));

        LinearGradientBrush vg(PointF(M, M + CH - 190.f), PointF(M, M + CH), A(0, 0, 0, 0), A(110, 0, 0, 0));
        g.FillRectangle(&vg, RectF(M, M + CH - 190.f, CW, 190.f));

        // title bar: large app logo, brand, version pill
        const float logoH = 34.f, logoW = logoH * LogoAspect();
        DrawLogo(g, M + 26.f, M + 28.f - logoH * 0.5f, logoW, logoH);
        const float brandX = M + 26.f + logoW + 13.f;
        {
            Font bf(fam, 13.5f, FontStyleBold, UnitPixel);
            const std::wstring brand = L"SILENZIO";
            const float bwid = MeasureTracked(g, brand, bf, 4.2f);
            SolidBrush bb(A(255, 214, 245, 239));
            DrawTrackedC(g, brand, bf, bb, brandX + bwid * 0.5f, M + 28.f, 4.2f);

            Font vf(fam, 8.5f, FontStyleBold, UnitPixel);
            const std::wstring ver = L"v0.1.0";
            const float vw = MeasureTracked(g, ver, vf, 1.0f);
            const float pillW = vw + 22.f;
            const float pillX = brandX + bwid + 14.f;
            GraphicsPath pill;
            MakeRoundRect(pill, pillX, M + 28.f - 9.f, pillW, 18.f, 9.f);
            SolidBrush pb(A(22, 0, 190, 170));
            g.FillPath(&pb, &pill);
            Pen pp(A(80, 0, 205, 185), 1.0f);
            g.DrawPath(&pp, &pill);
            SolidBrush pt(A(255, 140, 230, 220));
            DrawTrackedC(g, ver, vf, pt, pillX + pillW * 0.5f, M + 28.f, 1.0f);
        }

        // window button icons (normal state; hover overlays are dynamic sprites)
        {
            auto icon = [&](float cx, float cy, bool closeBtn) {
                Pen p(A(255, 140, 170, 167), 1.6f);
                p.SetStartCap(LineCapRound);
                p.SetEndCap(LineCapRound);
                if (closeBtn) {
                    g.DrawLine(&p, cx - 4.8f, cy - 4.8f, cx + 4.8f, cy + 4.8f);
                    g.DrawLine(&p, cx + 4.8f, cy - 4.8f, cx - 4.8f, cy + 4.8f);
                } else {
                    g.DrawLine(&p, cx - 5.2f, cy + 0.2f, cx + 5.2f, cy + 0.2f);
                }
            };
            icon(M + 682.f, M + 28.f, false);
            icon(M + 722.f, M + 28.f, true);
        }

        // hero: static glow + wordmark
        const float cx = M + 380.f;
        DrawGlow(g, cx, M + 134.f, 150.f, 105.f, A(50, 0, 205, 184), A(0, 0, 205, 184));
        {
            Font wf(fam, 36.f, FontStyleBold, UnitPixel);
            const std::wstring word = L"SILENZIO";
            const float tracking = 11.f;
            const float ww = MeasureTracked(g, word, wf, tracking);
            const float wh = MeasureLineHeight(g, word, wf);
            const float wx = cx - ww * 0.5f;
            const float wy = M + 226.f - wh * 0.5f;
            LinearGradientBrush wb(PointF(wx, wy), PointF(wx, wy + wh), A(255, 255, 255, 255), A(255, 158, 238, 228));
            DrawTracked(g, word, wf, wb, wx, wy, tracking);
        }

        // footer
        {
            const float fyL = M + 452.f;
            LinearGradientBrush dl(PointF(M + 28.f, fyL), PointF(M + 380.f, fyL), A(0, 255, 255, 255), A(28, 255, 255, 255));
            Pen dp(&dl, 1.f);
            g.DrawLine(&dp, M + 28.f, fyL, M + 380.f, fyL);
            LinearGradientBrush dr(PointF(M + 380.f, fyL), PointF(M + 732.f, fyL), A(28, 255, 255, 255), A(0, 255, 255, 255));
            Pen dpr(&dr, 1.f);
            g.DrawLine(&dpr, M + 380.f, fyL, M + 732.f, fyL);

            Font lf(fam, 9.5f, FontStyleBold, UnitPixel);
            const float fy = M + 480.f;
            SolidBrush lb(A(255, 96, 130, 127));
            const std::wstring men = L"МЕНЮ";
            const float mw = MeasureTracked(g, men, lf, 2.0f);
            DrawTrackedC(g, men, lf, lb, M + 28.f + mw * 0.5f, fy, 2.0f);

            const float kx = M + 28.f + mw + 12.f;
            const std::wstring key = L"DELETE";
            Font kf(fam, 9.f, FontStyleBold, UnitPixel);
            const float kw = MeasureTracked(g, key, kf, 1.6f);
            const float pillW = kw + 24.f, pillH = 24.f;
            GraphicsPath kp;
            MakeRoundRect(kp, kx, fy - pillH * 0.5f, pillW, pillH, 7.f);
            SolidBrush kb(A(24, 0, 178, 160));
            g.FillPath(&kb, &kp);
            Pen kpen(A(96, 0, 205, 185), 1.f);
            g.DrawPath(&kpen, &kp);
            SolidBrush kt(A(255, 190, 244, 238));
            DrawTrackedC(g, key, kf, kt, kx + pillW * 0.5f, fy, 1.6f);
        }

        // idle button + its steady glow are baked into the idle base layer
        if (withIdleButton) {
            const float bx = M + 230.f, by = M + 324.f, bw = 300.f, bh = 54.f;
            DrawGlow(g, bx + bw * 0.5f, by + bh * 0.5f + 14.f, 168.f, 46.f,
                     A(48, 0, 204, 182), A(0, 0, 204, 182));
            DrawButtonFace(g, bx, by, 0);
        }

        // card border on top
        g.ResetClip();
        LinearGradientBrush br2(PointF(M, M), PointF(M, M + CH), A(120, 0, 205, 185), A(40, 190, 250, 242));
        Pen pen(&br2, 1.2f);
        g.DrawPath(&pen, &card);
    }

    void Present() {
        if (!hwnd || !memDC) return;
        POINT src{ 0, 0 };
        SIZE sz{ bufW, bufH };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(hwnd, nullptr, nullptr, &sz, memDC, &src, 0, &bf, ULW_ALPHA);
    }

    // ----- geometry / hit testing -----------------------------------------
    bool InCard(float x, float y) const {
        const float r = 20.f;
        const float lx = x - M, ly = y - M;
        if (lx < 0.f || ly < 0.f || lx > CW || ly > CH) return false;
        const float qx = std::clamp(lx, r, CW - r);
        const float qy = std::clamp(ly, r, CH - r);
        const float dx = lx - qx, dy = ly - qy;
        return dx * dx + dy * dy <= r * r;
    }

    bool HitClose(float x, float y) const {
        const float dx = x - (M + 722.f), dy = y - (M + 28.f);
        return dx * dx + dy * dy <= 17.f * 17.f;
    }
    bool HitMin(float x, float y) const {
        const float dx = x - (M + 682.f), dy = y - (M + 28.f);
        return dx * dx + dy * dy <= 17.f * 17.f;
    }
    bool HitBtn(float x, float y) const {
        return x >= M + 230.f && x <= M + 530.f && y >= M + 324.f && y <= M + 378.f;
    }
    bool InDragZone(float x, float y) const {
        return x >= M + 12.f && x <= M + CW - 110.f && y >= M + 6.f && y <= M + 54.f;
    }

    void SetMouse(float x, float y) {
        mx = x;
        my = y;
        hoverClose = HitClose(x, y);
        hoverMin = HitMin(x, y);
        hoverBtn = HitBtn(x, y);
        const bool any = hoverClose || hoverMin || hoverBtn;
        SetCursor(LoadCursorW(nullptr, any ? IDC_HAND : IDC_ARROW));
    }

    // ----- lifecycle -------------------------------------------------------
    bool Init(HINSTANCE hInstance) {
        inst = hInstance;
        exeDir = GetExeDir();
        srand(0x51E2);

        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        typedef BOOL(WINAPI* SetDpiCtxFn)(HANDLE);
        typedef UINT(WINAPI* GetDpiForSystemFn)();
        if (auto fn = (SetDpiCtxFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
            fn((HANDLE)-4); // PER_MONITOR_AWARE_V2
        UINT dpi = 96;
        if (auto fn = (GetDpiForSystemFn)GetProcAddress(user32, "GetDpiForSystem")) dpi = fn();
        scale = (float)dpi / 96.f;

        LoadFonts();
        LoadLogo();

        for (int i = 0; i < 30; ++i) {
            Particle p;
            p.x = 32.f + (float)(rand() % (int)(CW - 64.f));
            p.y = 6.f + (float)(rand() % (int)(CH - 12.f));
            p.r = 0.7f + (float)(rand() % 100) / 100.f * 1.6f;
            p.sp = 4.f + (float)(rand() % 100) / 100.f * 12.f;
            p.ph = (float)(rand() % 628) / 100.f;
            p.al = 12.f + (float)(rand() % 100) / 100.f * 34.f;
            p.size = p.r < 1.15f ? 0 : (p.r < 1.85f ? 1 : 2);
            parts.push_back(p);
        }

        if (!CreateCanvas()) return false;
        if (!BuildCaches()) return false;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInstance;
        wc.hIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        wc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_SHARED);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClass;
        RegisterClassExW(&wc);

        const int winW = (int)std::lround(WW * scale);
        const int winH = (int)std::lround(WH * scale);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int x = work.left + ((work.right - work.left) - winW) / 2;
        const int y = work.top + ((work.bottom - work.top) - winH) / 2;

        hwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_LAYERED, kWndClass, kWndTitle,
                               WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                               x, y, winW, winH, nullptr, nullptr, hInstance, this);
        if (!hwnd) return false;

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);

        AdoptExisting();
        cs2 = ProcessExists(L"cs2.exe");
        nextCs2Poll = NowSec() + 0.8;
        return true;
    }

    void OnDpiChanged(UINT newDpi, RECT* suggested) {
        scale = (float)newDpi / 96.f;
        CreateCanvas();
        BuildCaches();
        if (suggested) {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    // ----- process control -------------------------------------------------
    std::wstring FindSilenzioExe() const {
        const std::wstring cands[] = {
            exeDir + L"\\Silenzio.exe",
            exeDir + L"\\..\\build\\Silenzio.exe",
            exeDir + L"\\..\\_b\\Silenzio.exe",
        };
        wchar_t full[MAX_PATH * 4];
        for (const auto& c : cands) {
            if (GetFileAttributesW(c.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            DWORD n = GetFullPathNameW(c.c_str(), (DWORD)(sizeof(full) / sizeof(full[0])), full, nullptr);
            if (n > 0 && n < (DWORD)(sizeof(full) / sizeof(full[0]))) return std::wstring(full, n);
            return c;
        }
        return L"";
    }

    void StopProc() {
        if (hProc) {
            if (WaitForSingleObject(hProc, 0) == WAIT_TIMEOUT) {
                if (hJob) TerminateJobObject(hJob, 1);
                TerminateProcess(hProc, 0);
                WaitForSingleObject(hProc, 2000);
            }
            CloseHandle(hProc);
            hProc = nullptr;
        }
        if (hJob) { CloseHandle(hJob); hJob = nullptr; }
        pid = 0;
        sawOverlay = false;
    }

    bool LaunchProc(const std::wstring& exe) {
        StopProc();
        hJob = MakeKillOnCloseJob();

        std::wstring wd = exe;
        size_t slash = wd.find_last_of(L"\\/");
        if (slash != std::wstring::npos) wd.resize(slash);

        std::wstring cmd = L"\"" + exe + L"\" --silent";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;

        PROCESS_INFORMATION pi{};
        // CREATE_NO_WINDOW: no console window; the overlay is WS_EX_TOOLWINDOW.
        BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, wd.c_str(), &si, &pi);
        if (!ok) {
            if (hJob) { CloseHandle(hJob); hJob = nullptr; }
            return false;
        }
        if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        hProc = pi.hProcess;
        pid = pi.dwProcessId;
        return true;
    }

    void AdoptExisting() {
        DWORD existing = FindPidByName(L"Silenzio.exe");
        if (!existing) return;
        HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, existing);
        if (!h) return;
        hJob = MakeKillOnCloseJob();
        if (hJob) AssignProcessToJobObject(hJob, h);
        hProc = h;
        pid = existing;
        sawOverlay = OverlayWindowExists(existing);
        state = Running;
    }

    void SetNote(const std::wstring& msg, int kind, double dur) {
        note = msg;
        noteKind = kind;
        noteUntil = dur > 0.0 ? t + dur : 0.0;
    }

    void Trigger() {
        if (state == Launching) return;
        if (state == Running) {
            StopProc();
            state = Idle;
            SetNote(L"SILENZIO ОСТАНОВЛЕН", 1, 3.2);
            return;
        }
        std::wstring exe = FindSilenzioExe();
        if (exe.empty()) {
            state = Error;
            SetNote(L"SILENZIO.EXE НЕ НАЙДЕН", 2, 0.0);
            return;
        }
        if (!LaunchProc(exe)) {
            state = Error;
            SetNote(L"НЕ УДАЛОСЬ ЗАПУСТИТЬ SILENZIO", 2, 0.0);
            return;
        }
        note.clear();
        noteUntil = 0.0;
        state = Launching;
        launchStart = t;
    }

    // ----- per-frame update ------------------------------------------------
    void Update() {
        const double now = NowSec();
        const float dt = (float)std::clamp(now - lastT, 0.0, 0.05);
        lastT = now;
        t = now;

        for (auto& p : parts) {
            p.y -= p.sp * dt;
            if (p.y < 6.f) {
                p.y = CH - 6.f;
                p.x = 32.f + (float)(rand() % (int)(CW - 64.f));
            }
        }

        bool childGone = false;
        if (hProc && WaitForSingleObject(hProc, 0) == WAIT_OBJECT_0) childGone = true;

        // Safety poll: reconcile by PID and by the overlay window, so closing the
        // GUI with its own power button always flips the loader back to "launch".
        if (!childGone && pid && (state == Running || state == Launching) && now >= nextProcPoll) {
            nextProcPoll = now + 0.5;
            if (!ProcessAliveByPid(pid)) childGone = true;
            else if (OverlayWindowExists(pid)) sawOverlay = true;
            else if (sawOverlay && state == Running) childGone = true;
        }
        if ((state == Running || state == Launching) && !hProc) childGone = true;

        if (childGone) {
            if (hProc) {
                if (WaitForSingleObject(hProc, 0) == WAIT_TIMEOUT) {
                    if (hJob) TerminateJobObject(hJob, 1);
                    TerminateProcess(hProc, 0);
                }
                CloseHandle(hProc);
            }
            hProc = nullptr;
            if (hJob) { CloseHandle(hJob); hJob = nullptr; }
            pid = 0;
            nextProcPoll = 0.0;
            sawOverlay = false;
            if (state == Launching) {
                state = Error;
                SetNote(L"SILENZIO ЗАВЕРШИЛСЯ ПРИ ЗАПУСКЕ", 2, 0.0);
            } else if (state == Running) {
                state = Idle;
                SetNote(L"SILENZIO ЗАКРЫТ", 1, 3.2);
            }
        }
        if (state == Launching && t - launchStart >= 1.15) {
            state = Running;
            SetNote(L"SILENZIO ЗАПУЩЕН", 1, 3.0);
        }
        if (now >= nextCs2Poll) {
            nextCs2Poll = now + 0.8;
            cs2 = ProcessExists(L"cs2.exe");
        }
        if (noteUntil > 0.0 && t >= noteUntil) {
            note.clear();
            noteUntil = 0.0;
        }

        const float k = std::min(1.f, dt * 14.f);
        hvClose += ((hoverClose ? 1.f : 0.f) - hvClose) * k;
        hvMin += ((hoverMin ? 1.f : 0.f) - hvMin) * k;
        hvBtn += ((hoverBtn ? 1.f : 0.f) - hvBtn) * k;
    }

    // ----- dynamic drawing (pure GDI: AlphaBlend of cached sprites) --------
    void DrawParticlesGdi(HDC dst) {
        for (const auto& p : parts) {
            const float x = M + p.x + std::sin((float)t * 0.5f + p.ph) * 10.f;
            const float y = M + p.y;
            float a = p.al * (0.55f + 0.45f * std::sin((float)t * 1.25f + p.ph));
            a = std::clamp(a, 0.f, 255.f);
            const Sprite& dot = particleDot[p.size];
            BlendSprite(dst, dot, Px(x - dot.cw * 0.5f), Px(y - dot.ch * 0.5f), (int)std::lround(a));
        }
    }

    void DrawTopHighlightGdi(HDC dst) {
        const float u = (float)std::fmod(t * 0.14, 1.0);
        const float x0 = M - 180.f + (CW + 360.f) * u;
        BlendSpriteA(dst, topHL, x0 - 120.f - PadLog(), M - PadLog());
    }

    void DrawHeroGdi(HDC dst) {
        if (!heroLogo.ok()) return;
        const float cx = M + 380.f;
        const float lf = std::sin((float)t * 0.85f) * 3.f;
        const float logoCy = M + 134.f + lf;
        BlendSpriteA(dst, heroLogo, cx - heroLogo.w * 0.5f, logoCy - heroLogo.h * 0.5f);
    }

    void DrawWindowButtonsGdi(HDC dst) {
        if (hvMin > 0.004f) BlendCentered(dst, minHover, M + 682.f, M + 28.f, hvMin);
        if (hvClose > 0.004f) BlendCentered(dst, closeHover, M + 722.f, M + 28.f, hvClose);
    }

    void DrawChipsGdi(HDC dst) {
        const Sprite& c1 = chipCs2[cs2 ? 1 : 0];
        const float cy = M + 290.f;
        BlendSpriteA(dst, c1, M + 380.f - c1.w * 0.5f, cy - c1.h * 0.5f);
    }

    void DrawButtonGdi(HDC dst) {
        const float bx = M + 230.f, byBase = M + 324.f, bw = 300.f, bh = 54.f;
        const bool down = (pressed == 3 && hoverBtn);
        const float by = byBase + (down ? 1.5f : 0.f);
        const float bcx = bx + bw * 0.5f;
        const float bcy = by + bh * 0.5f;
        const float pad = PadLog();

        if (state == Idle || state == Error) {
            // Idle button + steady glow are baked into idleDC; draw only hover/press/shimmer deltas.
            if (hvBtn > 0.004f) {
                BlendCentered(dst, glowBtnTeal, bcx, byBase + bh * 0.5f + 14.f, 0.52f * hvBtn);
                BlendSprite(dst, btnLaunch[1], Px(bx - pad), Px(by - pad), (int)std::lround(hvBtn * 255.f));
            }
            if (down) BlendSprite(dst, pressShade, Px(bx - pad), Px(by - pad));

            const float cyc = (float)std::fmod(t, 3.4);
            if (cyc < 1.05f) {
                const float u = cyc / 1.05f;
                const float x0 = bx - 90.f + (bw + 180.f) * u;
                const int saved = SaveDC(dst);
                HRGN rgn = CreateRoundRectRgn(Px(bx), Px(by), Px(bx + bw) + 1, Px(by + bh) + 1, Px(bh), Px(bh));
                if (rgn) SelectClipRgn(dst, rgn);
                BlendSpriteA(dst, shimmer, x0 - 26.f - pad, by - pad);
                if (saved) RestoreDC(dst, saved);
                if (rgn) DeleteObject(rgn);
            }
        } else if (state == Launching) {
            BlendCentered(dst, glowBtnTeal, bcx, bcy + 12.f, 0.36f);
            BlendSprite(dst, btnLaunching, Px(bx - pad), Px(by - pad));

            const int dots = 1 + ((int)(t * 3.0) % 3);
            static const wchar_t* kDots[3] = { L"ЗАПУСК.", L"ЗАПУСК..", L"ЗАПУСК..." };
            const Sprite& lbl = GetTextSprite(kDots[dots - 1], 12.5f, 3.0f, A(255, 214, 248, 243));
            BlendCentered(dst, lbl, bcx, bcy - 4.f);

            const float p = EaseInOut((float)((t - launchStart) / 1.05));
            const float px = bx + 30.f, pw = bw - 60.f, py = by + bh - 12.5f, ph = 3.f;
            BlendSpriteA(dst, progTrack, px - pad, py - pad);

            const float fw = std::max(ph, pw * p);
            const int cropW = std::max(1, Px(fw));
            const int cropH = std::max(1, Px(ph));
            BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            AlphaBlend(dst, Px(px), Px(py), cropW, cropH,
                       progFill.dc, kSpritePadPx, kSpritePadPx, cropW, cropH, bf);
            BlendCentered(dst, glowKnob, px + fw, py + ph * 0.5f, 0.9f);
        } else { // Running
            BlendCentered(dst, glowBtnTeal, bcx, bcy + 14.f, 0.36f * (1.f - hvBtn));
            BlendCentered(dst, glowBtnRed, bcx, bcy + 14.f, 0.44f * hvBtn);
            BlendSprite(dst, btnStop[0], Px(bx - pad), Px(by - pad), (int)std::lround((1.f - hvBtn) * 255.f));
            if (hvBtn > 0.004f) BlendSprite(dst, btnStop[1], Px(bx - pad), Px(by - pad), (int)std::lround(hvBtn * 255.f));
        }
    }

    void DrawStatusGdi(HDC dst) {
        std::wstring st;
        Color sc = A(255, 104, 144, 140);
        if (!note.empty()) {
            st = note;
            sc = (noteKind == 2) ? A(255, 255, 138, 138) : A(255, 118, 224, 210);
        } else if (state == Idle) {
            st = L"ГОТОВ К ЗАПУСКУ";
        } else if (state == Launching) {
            st = L"ПОДКЛЮЧЕНИЕ К SILENZIO";
            sc = A(255, 118, 224, 210);
        } else if (state == Running) {
            st = cs2 ? L"SILENZIO РАБОТАЕТ  ·  ОВЕРЛЕЙ ПОВЕРХ CS2"
                     : L"SILENZIO РАБОТАЕТ  ·  ОЖИДАНИЕ CS2";
            sc = A(255, 110, 226, 211);
        } else {
            st = L"ОШИБКА ЗАПУСКА";
            sc = A(255, 255, 138, 138);
        }
        const Sprite& sp = GetTextSprite(st, 9.8f, 2.0f, sc);
        BlendCentered(dst, sp, M + 380.f, M + 402.f);
    }

    void Render() {
        if (!memDC || !baseDC || !idleDC) return;

        // 1) cached base layer: raw GDI blit
        const bool idleBase = (state == Idle || state == Error);
        BitBlt(memDC, 0, 0, bufW, bufH, idleBase ? idleDC : baseDC, 0, 0, SRCCOPY);

        // 2) particles stay inside the card by construction: no clip region needed
        DrawParticlesGdi(memDC);

        // 3) dynamic sprites
        DrawTopHighlightGdi(memDC);
        DrawHeroGdi(memDC);
        DrawWindowButtonsGdi(memDC);
        DrawChipsGdi(memDC);
        DrawButtonGdi(memDC);
        DrawStatusGdi(memDC);

        Present();
    }

    void Run() {
        timeBeginPeriod(1);
        lastT = NowSec();
        double nextFrame = lastT;
        bool running = true;
        // MsgWaitForMultipleObjectsEx needs a non-empty handle array; this event is
        // never signalled and only serves as a placeholder so the wait actually sleeps.
        HANDLE waitEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        while (running) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { running = false; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!running) break;

            const double now = NowSec();
            if (now >= nextFrame) {
                Update();
                const bool minimized = IsIconic(hwnd) != FALSE || !IsWindowVisible(hwnd);
                if (!minimized) Render();

                const bool busy = (state == Launching) || pressed != 0 ||
                    std::abs(hvBtn - (hoverBtn ? 1.f : 0.f)) > 0.002f ||
                    std::abs(hvClose - (hoverClose ? 1.f : 0.f)) > 0.002f ||
                    std::abs(hvMin - (hoverMin ? 1.f : 0.f)) > 0.002f;
                const double interval = minimized ? 0.25 : (busy ? (1.0 / 60.0) : (1.0 / 25.0));
                nextFrame = now + interval; // now = frame start; stays on a steady cadence
            }

            const double wait = nextFrame - NowSec();
            const DWORD ms = wait <= 0.0 ? 0 : (DWORD)(wait * 1000.0);
            MsgWaitForMultipleObjectsEx(1, &waitEvt, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        if (waitEvt) CloseHandle(waitEvt);
        timeEndPeriod(1);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        App* app = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = (CREATESTRUCTW*)lParam;
            app = (App*)cs->lpCreateParams;
            app->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
        } else {
            app = (App*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        }
        if (!app) return DefWindowProcW(hwnd, msg, wParam, lParam);

        switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_NCHITTEST: {
            POINT pt{ (short)LOWORD(lParam), (short)HIWORD(lParam) };
            ScreenToClient(hwnd, &pt);
            const float x = (float)pt.x / app->scale;
            const float y = (float)pt.y / app->scale;
            return app->InCard(x, y) ? HTCLIENT : HTTRANSPARENT;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                const bool any = app->hoverClose || app->hoverMin || app->hoverBtn;
                SetCursor(LoadCursorW(nullptr, any ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            const float x = (float)(short)LOWORD(lParam) / app->scale;
            const float y = (float)(short)HIWORD(lParam) / app->scale;
            app->SetMouse(x, y);
            if (!app->trackingMouse) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                app->trackingMouse = true;
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            app->trackingMouse = false;
            app->SetMouse(-9999.f, -9999.f);
            return 0;

        case WM_LBUTTONDOWN: {
            const float x = (float)(short)LOWORD(lParam) / app->scale;
            const float y = (float)(short)HIWORD(lParam) / app->scale;
            app->SetMouse(x, y);
            if (app->hoverClose) app->pressed = 1;
            else if (app->hoverMin) app->pressed = 2;
            else if (app->hoverBtn) app->pressed = 3;
            else if (app->InDragZone(x, y)) {
                app->pressed = 0;
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const float x = (float)(short)LOWORD(lParam) / app->scale;
            const float y = (float)(short)HIWORD(lParam) / app->scale;
            app->SetMouse(x, y);
            const int p = app->pressed;
            app->pressed = 0;
            if (p == 1 && app->hoverClose) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            else if (p == 2 && app->hoverMin) ShowWindow(hwnd, SW_MINIMIZE);
            else if (p == 3 && app->hoverBtn) app->Trigger();
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_RETURN && (app->state == Idle || app->state == Error)) app->Trigger();
            return 0;

        case WM_DPICHANGED:
            app->OnDpiChanged(HIWORD(wParam), (RECT*)lParam);
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            app->StopProc();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, nullptr) != Ok) return 1;

    int rc = 0;
    {
        App* app = new App();
        if (!app->Init(hInstance)) {
            rc = 1;
        } else {
            app->Run();
        }
        delete app;
    }
    GdiplusShutdown(token);
    return rc;
}
