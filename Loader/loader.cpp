// Silenzio Loader — native Win32 + Direct2D/DirectWrite (DirectComposition).
// Rewritten after the burmalda loader: fluenta motion (Motion/Follow/Spring),
// DPI-aware, composited per-monitor, single-instance mutex, game detection by
// process name, Silenzio.exe lifetime owned by a kill-on-close job.
//
// Build (MinGW-w64): see build_loader.bat.
//
// Performance model: 120 fps while interacting, 30 fps idle; the whole UI is
// drawn with D2D vector primitives each frame (cheap: one swapchain surface,
// cached text layouts), presented through DirectComposition with per-frame
// opacity animation of the window.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <dwrite.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;
using Color = D2D1_COLOR_F;

namespace {

inline Color rgb(unsigned value, float alpha = 1.0f) {
    return D2D1::ColorF(value, alpha);
}

namespace palette {
inline const Color background = rgb(0x171719);
inline const Color sidebar    = rgb(0x1e1e21);
inline const Color group      = rgb(0x242427);
inline const Color hover      = rgb(0x2d2d31);
inline const Color line       = rgb(0x363639);
inline const Color text       = rgb(0xf5f5f7);
inline const Color secondary  = rgb(0xa1a1a8);
inline const Color tertiary   = rgb(0x777780);
inline const Color blue       = rgb(0x0a84ff);
inline const Color green      = rgb(0x30d158);
inline const Color red        = rgb(0xff453a);
} // namespace palette

// ---------------------------------------------------------------------------
// Layout (logical px, 96 DPI). Same rounded "app card" proportions as the old
// GDI+ loader but at burmalda's 440x460 size.
// ---------------------------------------------------------------------------
constexpr float kWidth  = 440.0f;
constexpr float kHeight = 460.0f;
constexpr float kRadius = 44.0f;

constexpr wchar_t kWndClass[] = L"SilenzioLoaderSurface";
constexpr wchar_t kOverlayClass[] = L"SilenzioOverlayClass";
constexpr wchar_t kClientExe[] = L"cs2.exe";
constexpr wchar_t kTargetExe[] = L"Silenzio.exe";
constexpr wchar_t kTitle[] = L"Silenzio — loader";

// ---------------------------------------------------------------------------
// Motion primitives (from burmalda core.hpp).
// ---------------------------------------------------------------------------
struct Rect {
    float x{}, y{}, w{}, h{};
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

inline float ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return 1.0f - std::pow(1.0f - t, 3.0f);
}

class Motion {
    float start_{}, target_{}, elapsed_{1.0f}, duration_{0.24f};
public:
    float value{};
    explicit Motion(float initial = 0.0f)
        : start_(initial), target_(initial), value(initial) {}
    void to(float target, float duration = 0.24f) {
        if (target == target_) return;
        start_ = value;
        target_ = target;
        elapsed_ = 0.0f;
        duration_ = std::max(duration, 0.001f);
    }
    void tick(float dt) {
        elapsed_ = std::min(elapsed_ + std::max(dt, 0.0f), duration_);
        value = start_ + (target_ - start_) * ease(elapsed_ / duration_);
    }
};

class Follow {
public:
    float value{};
    explicit Follow(float initial = 0.0f) : value(initial) {}
    void tick(float target, float dt) {
        value = target + (value - target) * std::exp(-32.0f * std::max(dt, 0.0f));
        if (std::abs(value - target) < 0.0001f) value = target;
    }
};

class Spring {
    float velocity_{};
public:
    float value{};
    explicit Spring(float initial = 0) : value(initial) {}
    void tick(float target, float dt) {
        constexpr float frequency = 25.0f, damping = 0.72f;
        constexpr float decay = frequency * damping;
        const float angular = frequency * std::sqrt(1 - damping * damping);
        dt = std::clamp(dt, 0.0f, 0.1f);
        const float offset = value - target;
        const float second = (velocity_ + decay * offset) / angular;
        const float cosine = std::cos(angular * dt), sine = std::sin(angular * dt),
                    envelope = std::exp(-decay * dt);
        const float next = envelope * (offset * cosine + second * sine);
        velocity_ = envelope * ((-offset * angular * sine + second * angular * cosine) -
                                decay * (offset * cosine + second * sine));
        value = target + next;
        if (std::abs(next) < 0.0001f && std::abs(velocity_) < 0.001f) {
            value = target;
            velocity_ = 0;
        }
    }
};

class Handle {
    HANDLE value_{};
public:
    Handle() = default;
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) reset(std::exchange(other.value_, nullptr));
        return *this;
    }
    void reset(HANDLE value = nullptr) {
        if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_);
        value_ = value;
    }
    HANDLE release() {
        const HANDLE value = value_;
        value_ = nullptr;
        return value;
    }
    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
};

// ---------------------------------------------------------------------------
// Renderer: D3D11 + D2D device context + DirectComposition, per-frame vector
// drawing with cached text layouts and rounded-rect path geometries.
// ---------------------------------------------------------------------------
void check(HRESULT result) {
    if (FAILED(result)) {
        char buffer[48]{};
        sprintf_s(buffer, "Windows API failed: 0x%08lX", static_cast<unsigned long>(result));
        throw std::runtime_error(buffer);
    }
}

class Renderer {
    ComPtr<ID2D1Factory1> factory_;
    ComPtr<IDWriteFactory> write_;
    ComPtr<ID3D11Device> graphics_;
    ComPtr<ID3D11DeviceContext> graphicsContext_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID2D1Device> device_;
    ComPtr<ID2D1DeviceContext> target_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> compositionTarget_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<IDCompositionEffectGroup> effect_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    std::map<std::pair<int, int>, ComPtr<IDWriteTextFormat>> formats_;
    std::map<std::tuple<float, float, float>, ComPtr<ID2D1PathGeometry>> shapes_;
    std::map<std::tuple<std::wstring, int, float, float, int, int>, ComPtr<IDWriteTextLayout>>
        layouts_;
    std::map<std::filesystem::path, ComPtr<ID2D1Bitmap1>> images_;
    ComPtr<ID2D1LinearGradientBrush> imageFade_;
    HWND window_{};
    int width_{}, height_{};
    BYTE alpha_{255};
    float scale_{1.0f};
    void createDevice();
    void createSurface();
    void rebuildDevice();
    void color(Color value) { brush_->SetColor(value); }
public:
    Renderer();
    ~Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    void attach(HWND window);
    void resize(int width, int height, float scale);
    void begin(float zoom = 1.0f);
    void end(BYTE alpha);
    void shape(Rect rect, float radius, Color fill);
    void rounded(Rect rect, float radius, Color fill);
    void circle(float x, float y, float radius, Color fill);
    void ellipse(float x, float y, float rx, float ry, Color color, float thickness = 1.0f);
    void line(float x1, float y1, float x2, float y2, Color fill, float width = 1.0f);
    void text(const std::wstring& value, Rect rect, float size = 14.0f,
              Color fill = palette::text, bool semibold = false,
              DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING);
    void image(const std::filesystem::path& path, Rect rect, float radius,
               float opacity = 1.0f, bool fade = false);
    const std::wstring& font() const { return family_; }
    std::wstring family_;
};

void Renderer::createDevice() {
    HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                       D3D11_SDK_VERSION, &graphics_, nullptr,
                                       &graphicsContext_);
    if (FAILED(result)) {
        check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                D3D11_SDK_VERSION, &graphics_, nullptr, &graphicsContext_));
    }
    ComPtr<IDXGIDevice1> dxgi;
    check(graphics_.As(&dxgi));
    check(dxgi->SetMaximumFrameLatency(1));
    check(factory_->CreateDevice(dxgi.Get(), &device_));
    check(device_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &target_));
    check(target_->CreateSolidColorBrush(palette::text, &brush_));
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check(DCompositionCreateDevice(dxgi.Get(), __uuidof(IDCompositionDevice),
                                   reinterpret_cast<void**>(composition_.GetAddressOf())));
}

void Renderer::attach(HWND window) {
    window_ = window;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    check(graphics_.As(&dxgi));
    check(dxgi->GetAdapter(&adapter));
    check(adapter->GetParent(IID_PPV_ARGS(&factory)));
    DXGI_SWAP_CHAIN_DESC1 descriptor{};
    descriptor.Width = 1;
    descriptor.Height = 1;
    descriptor.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    descriptor.SampleDesc.Count = 1;
    descriptor.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    descriptor.BufferCount = 2;
    descriptor.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    descriptor.Scaling = DXGI_SCALING_STRETCH;
    descriptor.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    check(factory->CreateSwapChainForComposition(graphics_.Get(), &descriptor, nullptr, &swapChain_));
    check(composition_->CreateTargetForHwnd(window_, TRUE, &compositionTarget_));
    check(composition_->CreateVisual(&visual_));
    check(composition_->CreateEffectGroup(&effect_));
    check(visual_->SetContent(swapChain_.Get()));
    check(effect_->SetOpacity(static_cast<float>(alpha_) / 255.0f));
    check(visual_->SetEffect(effect_.Get()));
    check(compositionTarget_->SetRoot(visual_.Get()));
    check(composition_->Commit());
}

void Renderer::resize(int width, int height, float scale) {
    scale_ = scale;
    if (width_ == width && height_ == height && surface_) return;
    target_->SetTarget(nullptr);
    surface_.Reset();
    graphicsContext_->ClearState();
    graphicsContext_->Flush();
    width_ = width;
    height_ = height;
    const HRESULT result = swapChain_->ResizeBuffers(2, static_cast<UINT>(width),
                                                     static_cast<UINT>(height),
                                                     DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) {
        rebuildDevice();
        return;
    }
    check(result);
    createSurface();
}

void Renderer::createSurface() {
    ComPtr<IDXGISurface> surface;
    check(swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface)));
    const auto properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    check(target_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &surface_));
    target_->SetTarget(surface_.Get());
}

void Renderer::rebuildDevice() {
    target_->SetTarget(nullptr);
    surface_.Reset();
    images_.clear();
    imageFade_.Reset();
    visual_.Reset();
    effect_.Reset();
    compositionTarget_.Reset();
    composition_.Reset();
    swapChain_.Reset();
    brush_.Reset();
    target_.Reset();
    device_.Reset();
    graphicsContext_.Reset();
    graphics_.Reset();
    createDevice();
    attach(window_);
    const int width = width_, height = height_;
    width_ = height_ = 0;
    resize(width, height, scale_);
}

Renderer::Renderer() {
    const D2D1_FACTORY_OPTIONS options{};
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                            &options, reinterpret_cast<void**>(factory_.GetAddressOf())));
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(write_.GetAddressOf())));
    ComPtr<IDWriteFontCollection> fonts;
    check(write_->GetSystemFontCollection(&fonts));
    family_ = L"Segoe UI";
    for (const auto* name : {L"SF Pro Rounded", L"SF Pro Rounded Regular"}) {
        UINT32 index{};
        BOOL found{};
        check(fonts->FindFamilyName(name, &index, &found));
        if (found) { family_ = name; break; }
    }
    createDevice();
}

void Renderer::begin(float zoom) {
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->Clear(D2D1::ColorF(0, 0.0f));
    const D2D1_POINT_2F center{static_cast<float>(width_) / scale_ / 2.0f,
                               static_cast<float>(height_) / scale_ / 2.0f};
    target_->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom, center) *
                          D2D1::Matrix3x2F::Scale(scale_, scale_));
}

void Renderer::end(BYTE alpha) {
    const HRESULT result = target_->EndDraw();
    if (result == D2DERR_RECREATE_TARGET) { rebuildDevice(); return; }
    check(result);
    if (alpha_ != alpha) {
        alpha_ = alpha;
        check(effect_->SetOpacity(static_cast<float>(alpha) / 255.0f));
        check(composition_->Commit());
    }
    const HRESULT presented = swapChain_->Present(0, 0);
    if (presented == DXGI_ERROR_DEVICE_REMOVED || presented == DXGI_ERROR_DEVICE_RESET) {
        rebuildDevice();
        return;
    }
    check(presented);
}

void Renderer::shape(Rect r, float radius, Color fill) {
    radius = std::min({radius, r.w / 2.0f, r.h / 2.0f});
    auto& path = shapes_[{r.w, r.h, radius}];
    if (!path) {
        ComPtr<ID2D1GeometrySink> sink;
        check(factory_->CreatePathGeometry(&path));
        check(path->Open(&sink));
        const std::array<D2D1_POINT_2F, 4> centers{{
            {r.w - radius, radius}, {r.w - radius, r.h - radius},
            {radius, r.h - radius}, {radius, radius}
        }};
        bool first = true;
        for (size_t corner = 0; corner < centers.size(); ++corner) {
            for (int step = 0; step <= 24; ++step) {
                const float angle = (-0.5f + static_cast<float>(corner) * 0.5f +
                                     static_cast<float>(step) / 48.0f) *
                                    std::numbers::pi_v<float>;
                const float c = std::cos(angle), s = std::sin(angle);
                const D2D1_POINT_2F point{
                    centers[corner].x + radius * std::copysign(std::pow(std::abs(c), 0.58f), c),
                    centers[corner].y + radius * std::copysign(std::pow(std::abs(s), 0.58f), s)};
                if (first) { sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED); first = false; }
                else sink->AddLine(point);
            }
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        check(sink->Close());
    }
    D2D1_MATRIX_3X2_F transform;
    target_->GetTransform(&transform);
    target_->SetTransform(D2D1::Matrix3x2F::Translation(r.x, r.y) * transform);
    color(fill);
    target_->FillGeometry(path.Get(), brush_.Get());
    target_->SetTransform(transform);
}

void Renderer::rounded(Rect r, float radius, Color fill) {
    color(fill);
    target_->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h), radius, radius),
        brush_.Get());
}

void Renderer::circle(float x, float y, float radius, Color fill) {
    color(fill);
    target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius), brush_.Get());
}

void Renderer::ellipse(float x, float y, float rx, float ry, Color value, float thickness) {
    color(value);
    target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), rx, ry), brush_.Get(), thickness);
}

void Renderer::line(float x1, float y1, float x2, float y2, Color fill, float width) {
    color(fill);
    target_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush_.Get(), width);
}

void Renderer::text(const std::wstring& value, Rect r, float size, Color fill, bool semibold,
                    DWRITE_TEXT_ALIGNMENT align) {
    const auto key = std::pair{static_cast<int>(std::lround(size * 10.0f)), semibold ? 1 : 0};
    auto& format = formats_[key];
    if (!format) {
        check(write_->CreateTextFormat(family_.c_str(), nullptr,
                                       semibold ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                                : DWRITE_FONT_WEIGHT_NORMAL,
                                       DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                       size, L"ru-RU", &format));
        check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        check(write_->CreateEllipsisTrimmingSign(format.Get(), &ellipsis));
        check(format->SetTrimming(&trimming, ellipsis.Get()));
    }
    if (layouts_.size() > 1024) layouts_.clear();
    const auto layoutKey =
        std::tuple{value, key.first, r.w, r.h, key.second, static_cast<int>(align)};
    auto& layout = layouts_[layoutKey];
    if (!layout) {
        check(write_->CreateTextLayout(value.c_str(), static_cast<UINT32>(value.size()),
                                       format.Get(), r.w, r.h, &layout));
        check(layout->SetTextAlignment(align));
    }
    color(fill);
    target_->DrawTextLayout(D2D1::Point2F(r.x, r.y), layout.Get(), brush_.Get(),
                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Renderer::image(const std::filesystem::path& path, Rect r, float radius,
                     float opacity, bool fade) {
    using Microsoft::WRL::ComPtr;
    auto& bitmap = images_[path];
    if (!bitmap) {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&wic)))) return;
        if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnLoad, &decoder))) return;
        if (FAILED(decoder->GetFrame(0, &frame))) return;
        if (FAILED(wic->CreateFormatConverter(&converter))) return;
        if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapDitherTypeNone, nullptr, 0,
                                         WICBitmapPaletteTypeCustom))) return;
        if (FAILED(target_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &bitmap))) return;
    }
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    check(factory_->CreateRoundedRectangleGeometry(
        D2D1::RoundedRect(D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h), radius, radius), &mask));
    if (fade && !imageFade_) {
        const D2D1_GRADIENT_STOP stops[]{{0, rgb(0xffffff, 0)}, {0.35f, rgb(0xffffff, 0.02f)},
                                         {1, rgb(0xffffff, 0.94f)}};
        ComPtr<ID2D1GradientStopCollection> collection;
        check(target_->CreateGradientStopCollection(stops, 3, &collection));
        check(target_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({r.x, r.y}, {r.x + r.w, r.y}),
            collection.Get(), &imageFade_));
    }
    if (fade) {
        imageFade_->SetStartPoint({r.x, r.y});
        imageFade_->SetEndPoint({r.x + r.w, r.y});
    }
    const auto layer = D2D1::LayerParameters1(
        D2D1::InfiniteRect(), mask.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::Matrix3x2F::Identity(), opacity, fade ? imageFade_.Get() : nullptr);
    target_->PushLayer(layer, nullptr);
    const auto size = bitmap->GetSize();
    const float factor = std::max(r.w / size.width, r.h / size.height);
    const float sw = r.w / factor, sh = r.h / factor;
    const D2D1_RECT_F source{(size.width - sw) / 2, (size.height - sh) / 2,
                             (size.width + sw) / 2, (size.height + sh) / 2};
    target_->DrawBitmap(bitmap.Get(), D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h), 1,
                        D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, source);
    target_->PopLayer();
}

// ---------------------------------------------------------------------------
// Process helpers
// ---------------------------------------------------------------------------
std::wstring exeDirectory() {
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                            static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return L".";
    std::filesystem::path p(path.data());
    return p.parent_path().wstring();
}

DWORD findPidByName(const wchar_t* name) {
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap || snap.get() == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap.get(), &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) return pe.th32ProcessID;
        } while (Process32NextW(snap.get(), &pe));
    }
    return 0;
}

bool processAlive(DWORD pid) {
    if (!pid) return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(process.get(), &code)) return false;
    return code == STILL_ACTIVE;
}

// The client's overlay window exists for the whole client lifetime (hidden
// while in-game, destroyed only at shutdown); its presence means "running".
struct OverlayEnumCtx { DWORD pid; bool found; };

BOOL CALLBACK overlayEnumProc(HWND window, LPARAM param) {
    auto* ctx = reinterpret_cast<OverlayEnumCtx*>(param);
    DWORD wpid = 0;
    GetWindowThreadProcessId(window, &wpid);
    if (wpid != ctx->pid) return TRUE;
    wchar_t cls[64]{};
    if (GetClassNameW(window, cls, 64) > 0 &&
        wcscmp(cls, kOverlayClass) == 0) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}

bool overlayWindowExists(DWORD pid) {
    if (!pid) return false;
    OverlayEnumCtx ctx{pid, false};
    EnumWindows(overlayEnumProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

HANDLE makeKillOnCloseJob() {
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                 &info, sizeof(info))) {
        return nullptr;
    }
    return job.release();
}

// ---------------------------------------------------------------------------
// Application
// ---------------------------------------------------------------------------
class Application {
    struct Hit {
        Rect bounds;
        std::function<void()> action;
    };

    Renderer renderer_;
    HWND window_{};
    Handle mutex_;
    Handle job_;
    Handle child_;
    std::filesystem::path exeDir_;

    enum class State { Idle, Launching, Running, Error };
    State state_ = State::Idle;
    double launchStart_ = 0.0;
    std::wstring message_;
    double messageUntil_ = 0.0;

    bool cs2Running_ = false;
    double nextCs2Poll_ = 0.0;
    double nextProcPoll_ = 0.0;
    bool sawOverlay_ = false;
    DWORD pid_ = 0;

    // animation
    Motion opening_{0.0f};
    Motion closeHover_{0.0f};
    Motion buttonHover_{0.0f};
    Motion focusHover_{0.0f};
    Spring pressSpring_{0.0f};
    Follow progress_{0.0f};
    float width_ = kWidth, height_ = kHeight;
    float scale_ = 1.0f;
    float dt_ = 0.016f;
    float mouseX_ = -1.0f, mouseY_ = -1.0f;
    double t_ = 0.0;
    bool tracking_ = false;
    bool closing_ = false;
    bool moving_ = false;
    POINT moveOrigin_{};
    RECT moveWindow_{};
    std::chrono::steady_clock::time_point last_;
    std::vector<Hit> hits_;

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam,
                                      LPARAM lparam);
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);
    void frame();
    void paint();
    void loader();
    void button(int id, Rect rect, const std::wstring& label, std::function<void()> action,
                bool enabled = true, bool primary = false);
    void iconButton(Rect rect, std::function<void()> action);
    float animate(int id, float target);
    void changed();
    void start();
    void stop();
    void launch();
    void terminate();
    void setStatus(const std::wstring& message, double duration = 0.0);
    bool interactive() const { return opening_.value > 0.99f && !closing_; }

public:
    explicit Application(std::filesystem::path exeDir);
    ~Application();
    int run(HINSTANCE instance);
};

float Application::animate(int id, float target) {
    static std::map<int, Motion> motions;
    auto [it, created] = motions.try_emplace(id, target);
    (void)created;
    it->second.to(target);
    it->second.tick(static_cast<float>(dt_));
    return it->second.value;
}

Application::Application(std::filesystem::path exeDir) : exeDir_(std::move(exeDir)) {
    opening_.to(1.0f, 0.32f);
}

Application::~Application() {
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
}

int Application::run(HINSTANCE instance) {
    mutex_.reset(CreateMutexW(nullptr, FALSE, L"Local\\Silenzio.Loader.Mutex"));
    const DWORD mutexError = GetLastError();
    if (!mutex_) throw std::runtime_error("CreateMutexW failed");
    if (mutexError == ERROR_ALREADY_EXISTS) return 2;

    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = procedure;
    type.hInstance = instance;
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    type.hIconSm = type.hIcon;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = kWndClass;
    if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("RegisterClassExW failed");
    const DWORD extra = WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW;
    window_ = CreateWindowExW(extra, type.lpszClassName, kTitle, WS_POPUP, 0, 0,
                              static_cast<int>(width_), static_cast<int>(height_),
                              nullptr, nullptr, instance, this);
    if (!window_) throw std::runtime_error("CreateWindowExW failed");
    renderer_.attach(window_);

    scale_ = static_cast<float>(GetDpiForWindow(window_)) / 96.0f;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    scale_ = std::min({scale_,
                       static_cast<float>(work.right - work.left - 32) / width_,
                       static_cast<float>(work.bottom - work.top - 32) / height_});
    const int w = static_cast<int>(std::ceil(width_ * scale_));
    const int h = static_cast<int>(std::ceil(height_ * scale_));
    SetWindowPos(window_, nullptr, work.left + (work.right - work.left - w) / 2,
                 work.top + (work.bottom - work.top - h) / 2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    renderer_.resize(w, h, scale_);
    ShowWindow(window_, SW_SHOW);

    // Adopt an already-running Silenzio.exe so the button shows "Unload".
    if (const DWORD existing = findPidByName(kTargetExe)) {
        Handle process(OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE |
                                       PROCESS_QUERY_LIMITED_INFORMATION,
                                   FALSE, existing));
        if (process) {
            job_.reset(makeKillOnCloseJob());
            if (job_) AssignProcessToJobObject(job_.get(), process.get());
            child_.reset(process.release());
            pid_ = existing;
            sawOverlay_ = overlayWindowExists(existing);
            state_ = State::Running;
        }
    }

    last_ = std::chrono::steady_clock::now();
    Handle timer(CreateWaitableTimerExW(nullptr, nullptr,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE));
    if (!timer) throw std::runtime_error("CreateWaitableTimerExW failed");
    auto next = last_;
    MSG message{};
    for (;;) {
        for (int count = 0;
             count < 128 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++count) {
            if (message.message == WM_QUIT) return static_cast<int>(message.wParam);
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= next) {
            frame();
            const bool interactive =
                buttonHover_.value > 0.01f || closeHover_.value > 0.01f ||
                focusHover_.value > 0.01f || opening_.value < 0.999f;
            const auto period = std::chrono::nanoseconds(interactive ? 8333333 : 33333333);
            next += period;
            if (next < std::chrono::steady_clock::now()) next = std::chrono::steady_clock::now();
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(
            next - std::chrono::steady_clock::now()).count();
        LARGE_INTEGER due;
        due.QuadPart = -std::max<long long>(remaining / 100, 1);
        if (!SetWaitableTimerEx(timer.get(), &due, 0, nullptr, nullptr, nullptr, 0))
            throw std::runtime_error("SetWaitableTimerEx failed");
        const HANDLE handle = timer.get();
        if (MsgWaitForMultipleObjectsEx(1, &handle, INFINITE, QS_ALLINPUT,
                                        MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
            throw std::runtime_error("MsgWaitForMultipleObjectsEx failed");
        }
    }
}

LRESULT CALLBACK Application::procedure(HWND window, UINT message, WPARAM wparam,
                                        LPARAM lparam) {
    auto* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Application*>(
            reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        app->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, wparam, lparam);
    try {
        return app->handle(message, wparam, lparam);
    } catch (const std::exception& error) {
        MessageBoxA(window, error.what(), "Silenzio", MB_OK | MB_ICONERROR);
        DestroyWindow(window);
        PostQuitMessage(1);
        return 0;
    }
}

LRESULT Application::handle(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_SETCURSOR: {
        if (LOWORD(lparam) != HTCLIENT) break;
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(window_, &point);
        const float x = static_cast<float>(point.x) / scale_;
        const float y = static_cast<float>(point.y) / scale_;
        LPCWSTR cursor = IDC_ARROW;
        if (interactive()) {
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (it->bounds.contains(x, y)) { cursor = IDC_HAND; break; }
            }
        }
        SetCursor(LoadCursorW(nullptr, cursor));
        return TRUE;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window_, &paint);
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window_, 0};
            TrackMouseEvent(&tracking);
            tracking_ = true;
        }
        mouseX_ = static_cast<float>(GET_X_LPARAM(lparam)) / scale_;
        mouseY_ = static_cast<float>(GET_Y_LPARAM(lparam)) / scale_;
        if (moving_) {
            POINT cursor{};
            GetCursorPos(&cursor);
            SetWindowPos(window_, nullptr,
                         moveWindow_.left + cursor.x - moveOrigin_.x,
                         moveWindow_.top + cursor.y - moveOrigin_.y, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        mouseX_ = mouseY_ = -1.0f;
        tracking_ = false;
        return 0;
    case WM_LBUTTONDOWN:
        if (!interactive()) return 0;
        mouseX_ = static_cast<float>(GET_X_LPARAM(lparam)) / scale_;
        mouseY_ = static_cast<float>(GET_Y_LPARAM(lparam)) / scale_;
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if (!it->bounds.contains(mouseX_, mouseY_)) continue;
            pressSpring_.tick(1.0f, 0.05f);
            it->action();
            return 0;
        }
        // Free top area drags the window (same rule as burmalda).
        if (mouseY_ < 108.0f) {
            moving_ = true;
            GetCursorPos(&moveOrigin_);
            GetWindowRect(window_, &moveWindow_);
            SetCapture(window_);
        }
        return 0;
    case WM_LBUTTONUP:
        pressSpring_.tick(0.0f, 0.05f);
        moving_ = false;
        if (GetCapture() == window_) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        moving_ = false;
        return 0;
    case WM_KILLFOCUS:
        moving_ = false;
        return 0;
    case WM_DPICHANGED: {
        scale_ = static_cast<float>(HIWORD(wparam)) / 96.0f;
        const auto* rect = reinterpret_cast<RECT*>(lparam);
        const int w = static_cast<int>(std::ceil(width_ * scale_));
        const int h = static_cast<int>(std::ceil(height_ * scale_));
        SetWindowPos(window_, nullptr, rect->left, rect->top, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        renderer_.resize(w, h, scale_);
        return 0;
    }
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) { SendMessageW(window_, WM_CLOSE, 0, 0); return 0; }
        break;
    case WM_CLOSE:
        closing_ = true;
        opening_.to(0.0f, 0.18f);
        return 0;
    case WM_DESTROY:
        // Job object kills the client when the loader dies.
        if (job_) { CloseHandle(job_.get()); job_.release(); }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

void Application::setStatus(const std::wstring& message, double duration) {
    message_ = message;
    messageUntil_ = duration > 0.0 ? t_ + duration : 0.0;
}

void Application::terminate() {
    if (child_ && WaitForSingleObject(child_.get(), 0) == WAIT_TIMEOUT) {
        if (job_) TerminateJobObject(job_.get(), 1);
        TerminateProcess(child_.get(), 0);
        WaitForSingleObject(child_.get(), 2000);
    }
    child_.reset();
    if (job_) { CloseHandle(job_.get()); job_.release(); }
    pid_ = 0;
    sawOverlay_ = false;
}

void Application::launch() {
    terminate();
    job_.reset(makeKillOnCloseJob());
    const std::wstring exe = (exeDir_ / kTargetExe).wstring();
    const std::wstring candidates[] = {
        exe,
        (exeDir_ / L"..\\build\\Silenzio.exe").wstring(),
        (exeDir_ / L"..\\_b\\Silenzio.exe").wstring()
    };
    std::wstring found;
    for (const auto& candidate : candidates) {
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
            wchar_t full[1024]{};
            if (GetFullPathNameW(candidate.c_str(), 1024, full, nullptr) > 0) {
                found = full;
            } else {
                found = candidate;
            }
            break;
        }
    }
    if (found.empty()) {
        state_ = State::Error;
        setStatus(L"Silenzio.exe не найден");
        return;
    }
    std::wstring workdir = found;
    const size_t slash = workdir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) workdir.resize(slash);

    std::wstring command = L"\"" + found + L"\" --silent";
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(found.c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                        workdir.c_str(), &startup, &process)) {
        if (job_) { CloseHandle(job_.get()); job_.release(); }
        state_ = State::Error;
        setStatus(L"Не удалось запустить Silenzio");
        return;
    }
    if (job_) AssignProcessToJobObject(job_.get(), process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    child_.reset(process.hProcess);
    pid_ = process.dwProcessId;
    state_ = State::Launching;
    launchStart_ = t_;
}

void Application::start() {
    message_.clear();
    launch();
}

void Application::stop() {
    message_.clear();
    terminate();
    state_ = State::Idle;
    setStatus(L"Silenzio выгружен", 3.2);
}

void Application::frame() {
    const auto now = std::chrono::steady_clock::now();
    const float interval = std::chrono::duration<float, std::milli>(now - last_).count();
    dt_ = std::min(interval / 1000.0f, 0.1f);
    last_ = now;
    t_ = std::chrono::duration<double>(now.time_since_epoch()).count();

    bool childGone = false;
    if (child_ && WaitForSingleObject(child_.get(), 0) == WAIT_OBJECT_0) childGone = true;
    if (!childGone && pid_ && (state_ == State::Running || state_ == State::Launching) &&
        t_ >= nextProcPoll_) {
        nextProcPoll_ = t_ + 0.5;
        if (!processAlive(pid_)) childGone = true;
        else if (overlayWindowExists(pid_)) sawOverlay_ = true;
        else if (sawOverlay_ && state_ == State::Running) childGone = true;
    }
    if ((state_ == State::Running || state_ == State::Launching) && !child_) childGone = true;

    if (childGone) {
        terminate();
        if (state_ == State::Launching) {
            state_ = State::Error;
            setStatus(L"Silenzio завершился раньше времени");
        } else if (state_ == State::Running) {
            state_ = State::Idle;
            setStatus(L"Silenzio закрыт", 3.2);
        }
    }
    if (state_ == State::Launching && t_ - launchStart_ >= 1.15) {
        state_ = State::Running;
        setStatus(L"Silenzio запущен", 3.0);
    }
    if (t_ >= nextCs2Poll_) {
        nextCs2Poll_ = t_ + 0.8;
        cs2Running_ = findPidByName(kClientExe) != 0;
    }
    if (messageUntil_ > 0.0 && t_ >= messageUntil_) {
        message_.clear();
        messageUntil_ = 0.0;
    }

    opening_.tick(dt_);
    closeHover_.tick(dt_);
    buttonHover_.tick(dt_);
    focusHover_.tick(dt_);
    paint();
    if (closing_ && opening_.value <= 0.001f) DestroyWindow(window_);
}

void Application::button(int id, Rect rect, const std::wstring& label,
                         std::function<void()> action, bool enabled, bool primary) {
    const bool hover = enabled && rect.contains(mouseX_, mouseY_);
    const float progress = animate(id, hover ? 1.0f : 0.0f);
    const Color base = primary && enabled ? palette::blue : palette::group;
    Color fill{base.r + progress * 0.035f, base.g + progress * 0.035f,
               base.b + progress * 0.035f, 1.0f};
    renderer_.shape(rect, 18.0f, fill);
    renderer_.text(label, rect, 16.0f, enabled ? palette::text : palette::tertiary, true,
                   DWRITE_TEXT_ALIGNMENT_CENTER);
    if (enabled) hits_.push_back({rect, std::move(action)});
}

void Application::iconButton(Rect rect, std::function<void()> action) {
    hits_.push_back({rect, std::move(action)});
    const bool hover = rect.contains(mouseX_, mouseY_);
    // Lighter plate than the sidebar, hover brightens it further.
    Color plate = rgb(0x2a2a2e);
    if (hover) plate = rgb(0x3a3a3f);
    renderer_.rounded(rect, 10.0f, plate);
    // Close icon (X)
    const float cx = rect.x + rect.w / 2, cy = rect.y + rect.h / 2;
    const float r = 6.0f;
    renderer_.line(cx - r, cy - r, cx + r, cy + r, palette::text, 1.8f);
    renderer_.line(cx + r, cy - r, cx - r, cy + r, palette::text, 1.8f);
}

void Application::paint() {
    hits_.clear();
    renderer_.begin(0.965f + opening_.value * 0.035f);
    loader();
    renderer_.end(255);
}

void Application::loader() {
    renderer_.shape({0, 0, width_, height_}, kRadius, palette::background);
    renderer_.shape({8, 8, width_ - 16, height_ - 16}, 38, palette::sidebar);

    // Silenzio mark (Logo.png) + wordmark.
    renderer_.image(exeDir_ / L"Logo.png", {32, 26, 40, 40}, 10);
    renderer_.text(L"Silenzio", {84, 30, 220, 40}, 29, palette::text, true);
    renderer_.text(L"CS2 external client", {84, 74, 320, 24}, 13, palette::secondary);

    iconButton({width_ - 56, 24, 36, 36}, [this] { SendMessageW(window_, WM_CLOSE, 0, 0); });

    // Game status card with CS2 banner art on the right (fades in from the left).
    renderer_.shape({32, 116, width_ - 64, 120}, 22, palette::group);
    renderer_.image(exeDir_ / L"assets\\cs2-banner.png",
                    {32, 116, width_ - 64, 120}, 22, 0.88f, true);
    renderer_.text(L"Counter-Strike 2", {52, 134, 292, 32}, 21, palette::text, true);
    const wchar_t* gameStatus =
        cs2Running_ ? L"Игра запущена" : L"Ожидание запуска игры";
    renderer_.text(gameStatus, {52, 174, 292, 26}, 14, palette::secondary);

    // Status line: state / message.
    std::wstring status;
    Color statusColor = palette::secondary;
    if (!message_.empty()) {
        status = message_;
        statusColor = state_ == State::Error ? rgb(0xff9f9a) : rgb(0x9fe8df);
    } else {
        switch (state_) {
        case State::Idle:     status = L"Готов к запуску"; break;
        case State::Launching: status = L"Запуск..."; statusColor = rgb(0x9fe8df); break;
        case State::Running:  status = cs2Running_
                                  ? L"Silenzio подключён к CS2"
                                  : L"Silenzio запущен — CS2 не найден";
                              statusColor = rgb(0x9fe8df); break;
        case State::Error:    status = L"Ошибка запуска";
                              statusColor = rgb(0xff9f9a); break;
        }
    }
    renderer_.text(status, {32, 250, width_ - 64, 26}, 14, statusColor);

    // Launch / stop button.
    const bool running = state_ == State::Running || state_ == State::Launching;
    const wchar_t* label = running ? (state_ == State::Launching ? L"Запуск..." : L"Выгрузить")
                                   : L"Загрузить";
    const bool enabled = state_ != State::Launching;
    button(401, {32, 286, width_ - 64, 56}, label, [this] {
        if (state_ == State::Running) stop();
        else if (state_ != State::Launching) start();
    }, enabled, !running);

    renderer_.text(running ? L"Клиент активен" : L"Клиент не запущен",
                   {32, 356, width_ - 64, 24}, 13, palette::secondary);

    button(402, {32, 388, width_ - 64, 44}, L"Перейти в игру", [this] {        if (cs2Running_) {
            const DWORD cs2pid = findPidByName(kClientExe);
            Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
            // Simple foreground switch: find the CS2 window by PID.
            struct Ctx { DWORD pid; HWND hwnd; } ctx{cs2pid, nullptr};
            EnumWindows([](HWND h, LPARAM lp) -> BOOL {
                auto* c = reinterpret_cast<Ctx*>(lp);
                DWORD wpid = 0;
                GetWindowThreadProcessId(h, &wpid);
                if (wpid == c->pid && IsWindowVisible(h) &&
                    !GetWindow(h, GW_OWNER)) {
                    c->hwnd = h;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
            if (ctx.hwnd) SetForegroundWindow(ctx.hwnd);
        }
    }, cs2Running_);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 1;
    int result = 1;
    try {
        Application app{exeDirectory()};
        result = app.run(instance);
    } catch (const std::exception& error) {
        MessageBoxA(nullptr, error.what(), "Silenzio", MB_OK | MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}
