#pragma once
// Silenzio - Gui/LiquidGlass.h : D3D11 Liquid Glass pass.
//
// Captures the desktop behind the menu with DXGI Desktop Duplication (30 FPS,
// only while the menu is open), then runs an HLSL shader that produces a rounded
// glass panel: blur, edge refraction, subtle chromatic dispersion, tint, sheen
// and a highlight rim. If capture is unavailable (exclusive fullscreen, RDP,
// access lost, protected content) the same shader renders a procedural tinted
// gradient/noise fallback so the menu stays readable.

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace Silenzio {

class LiquidGlass {
public:
    LiquidGlass() = default;
    ~LiquidGlass() { Shutdown(); }

    LiquidGlass(const LiquidGlass&) = delete;
    LiquidGlass& operator=(const LiquidGlass&) = delete;

    bool Init(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        Shutdown();
        device_ = device;
        ctx_ = ctx;
        if (!device_ || !ctx_) return false;
        if (!CompileShaders()) { Shutdown(); return false; }
        if (!CreateConstantBuffer()) { Shutdown(); return false; }
        if (!CreateDummyTexture()) { Shutdown(); return false; }
        lastCaptureTick_.QuadPart = 0;
        ready_ = true;
        return true;
    }

    void Shutdown() {
        ReleaseCapture();
        ReleaseTarget();
        if (cb_)       { cb_->Release();       cb_ = nullptr; }
        if (ps_)       { ps_->Release();       ps_ = nullptr; }
        if (vs_)       { vs_->Release();       vs_ = nullptr; }
        if (samp_)     { samp_->Release();     samp_ = nullptr; }
        if (dummySrv_) { dummySrv_->Release(); dummySrv_ = nullptr; }
        if (dummyTex_) { dummyTex_->Release(); dummyTex_ = nullptr; }
        ready_ = false;
        device_ = nullptr;
        ctx_ = nullptr;
    }

    bool Ready() const { return ready_; }
    bool CaptureAvailable() const { return capSrv_ != nullptr; }
    ID3D11ShaderResourceView* Srv() const { return glassSrv_; }
    int Width() const { return glassW_; }
    int Height() const { return glassH_; }

    // Renders the glass panel for the given screen-space menu rectangle.
    // perPixelAlpha = true when the swapchain uses premultiplied DComp alpha.
    bool Render(float menuX, float menuY, float menuW, float menuH,
                int screenW, int screenH, float timeSec, bool darkTheme,
                bool perPixelAlpha) {
        if (!ready_ || menuW < 2.f || menuH < 2.f || screenW <= 0 || screenH <= 0) return false;
        const int tw = static_cast<int>(std::lround(menuW));
        const int th = static_cast<int>(std::lround(menuH));
        if (!EnsureTarget(tw, th)) return false;

        EnsureCapture();
        CaptureFrame();

        struct alignas(16) GlassConstants {
            float menuRect[4];
            float screen[4];
            float params[4];
            float misc[4];
        } cb{};
        cb.menuRect[0] = menuX;
        cb.menuRect[1] = menuY;
        cb.menuRect[2] = menuW;
        cb.menuRect[3] = menuH;
        cb.screen[0] = static_cast<float>(screenW);
        cb.screen[1] = static_cast<float>(screenH);
        cb.screen[2] = (capW_ > 0) ? (static_cast<float>(capW_) / static_cast<float>(screenW)) : 1.f;
        cb.screen[3] = (capH_ > 0) ? (static_cast<float>(capH_) / static_cast<float>(screenH)) : 1.f;
        const float radius = std::clamp(10.f * (menuW / 900.f), 6.f, 18.f);
        cb.params[0] = radius;
        cb.params[1] = 10.f;   // blur radius, px
        cb.params[2] = 22.f;   // refraction radius, px
        cb.params[3] = capSrv_ ? 1.f : 0.f;
        cb.misc[0] = timeSec;
        cb.misc[1] = darkTheme ? 1.f : 0.f;
        cb.misc[2] = perPixelAlpha ? 1.f : 0.f;
        cb.misc[3] = 0.f;

        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx_->Map(cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
        std::memcpy(map.pData, &cb, sizeof(cb));
        ctx_->Unmap(cb_, 0);

        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(tw);
        vp.Height = static_cast<float>(th);
        vp.MaxDepth = 1.f;
        ctx_->RSSetViewports(1, &vp);
        ctx_->OMSetRenderTargets(1, &glassRtv_, nullptr);
        const float clear[4] = { 0.f, 0.f, 0.f, 0.f };
        ctx_->ClearRenderTargetView(glassRtv_, clear);
        ctx_->IASetInputLayout(nullptr);
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->VSSetShader(vs_, nullptr, 0);
        ctx_->PSSetShader(ps_, nullptr, 0);
        ctx_->PSSetSamplers(0, 1, &samp_);
        ctx_->PSSetConstantBuffers(0, 1, &cb_);
        ID3D11ShaderResourceView* srv = capSrv_ ? capSrv_ : dummySrv_;
        ctx_->PSSetShaderResources(0, 1, &srv);
        ctx_->Draw(3, 0);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx_->PSSetShaderResources(0, 1, &nullSrv);
        ctx_->OMSetRenderTargets(0, nullptr, nullptr);
        return glassSrv_ != nullptr;
    }

private:
    bool CompileShaders() {
        static const char* kHLSL = R"(
cbuffer GlassCB : register(b0) {
    float4 gMenuRect;   // x, y, w, h in screen pixels
    float4 gScreen;     // screenW, screenH, capW/screenW, capH/screenH
    float4 gParams;     // radius, blur px, refraction px, hasCapture
    float4 gMisc;       // time, darkTheme, perPixelAlpha, unused
};
Texture2D gBg : register(t0);
SamplerState gSamp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

VSOut vs_main(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = float2((vid << 1) & 2, vid & 2);
    o.uv = p;
    o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    return o;
}

float3 BlurSample(float2 uv, float2 blurUv) {
    // 13-tap Gaussian-like blur.
    float3 c = gBg.Sample(gSamp, uv).rgb * 0.20;
    c += gBg.Sample(gSamp, uv + float2( 0.42, 0.00) * blurUv).rgb * 0.11;
    c += gBg.Sample(gSamp, uv + float2(-0.42, 0.00) * blurUv).rgb * 0.11;
    c += gBg.Sample(gSamp, uv + float2( 0.00, 0.42) * blurUv).rgb * 0.11;
    c += gBg.Sample(gSamp, uv + float2( 0.00,-0.42) * blurUv).rgb * 0.11;
    c += gBg.Sample(gSamp, uv + float2( 0.74, 0.74) * blurUv).rgb * 0.065;
    c += gBg.Sample(gSamp, uv + float2(-0.74, 0.74) * blurUv).rgb * 0.065;
    c += gBg.Sample(gSamp, uv + float2( 0.74,-0.74) * blurUv).rgb * 0.065;
    c += gBg.Sample(gSamp, uv + float2(-0.74,-0.74) * blurUv).rgb * 0.065;
    c += gBg.Sample(gSamp, uv + float2( 1.00, 0.00) * blurUv).rgb * 0.045;
    c += gBg.Sample(gSamp, uv + float2(-1.00, 0.00) * blurUv).rgb * 0.045;
    c += gBg.Sample(gSamp, uv + float2( 0.00, 1.00) * blurUv).rgb * 0.045;
    c += gBg.Sample(gSamp, uv + float2( 0.00,-1.00) * blurUv).rgb * 0.045;
    return c;
}

float4 ps_main(VSOut i) : SV_TARGET {
    float2 size = gMenuRect.zw;
    float2 px = i.uv * size;
    float radius = min(gParams.x, min(size.x, size.y) * 0.5);
    float2 halfSize = size * 0.5;
    float2 center = px - halfSize;
    float2 q = abs(center) - (halfSize - radius);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float alpha = saturate(0.5 - d);
    if (alpha <= 0.001) return float4(0.0, 0.0, 0.0, 0.0);

    // Rounded-box outward normal for edge refraction.
    float2 n = float2(0.0, 0.0);
    if (q.x > 0.0 || q.y > 0.0) {
        float2 dir = sign(center);
        float2 g = float2(q.x > 0.0 ? dir.x : 0.0, q.y > 0.0 ? dir.y : 0.0);
        n = normalize(g + float2(1e-5, 1e-5));
    }
    float edgePx = max(-d, 0.0);
    float edgeMask = saturate(1.0 - edgePx / max(gParams.z, 1.0));
    edgeMask *= edgeMask;

    float dark = gMisc.y;
    float3 col;
    if (gParams.w > 0.5) {
        float2 screenUV = (gMenuRect.xy + px) / gScreen.xy;
        float2 uv0 = screenUV * gScreen.zw;
        float2 blurUv = float2(gParams.y / gScreen.x, gParams.y / gScreen.y);
        float2 refr = n * edgeMask * float2(gParams.z / gScreen.x, gParams.z / gScreen.y);
        col.r = BlurSample(uv0 + refr * 1.12, blurUv).r;
        col.g = BlurSample(uv0 + refr,        blurUv).g;
        col.b = BlurSample(uv0 + refr * 0.88, blurUv).b;
        // Glass tint: cool dark tint for dark theme, bright frosted for light.
        float3 tint = lerp(float3(0.72, 0.77, 0.82), float3(0.07, 0.09, 0.12), dark);
        float mixAmt = lerp(0.34, 0.42, dark);
        col = lerp(col, tint, mixAmt);
        col *= lerp(0.94, 0.88, dark);
    } else {
        // Fallback: opaque-ish tinted gradient + fine noise (works without capture).
        float2 sp = px / size;
        float noise = frac(sin(dot(floor(px * 0.75), float2(12.9898, 78.233))) * 43758.5453) - 0.5;
        float3 top = lerp(float3(0.84, 0.87, 0.91), float3(0.11, 0.14, 0.19), dark);
        float3 bot = lerp(float3(0.67, 0.72, 0.77), float3(0.035, 0.045, 0.065), dark);
        col = lerp(top, bot, sp.y) + noise * 0.035;
        col += float3(0.05, 0.07, 0.09) * edgeMask;
        alpha *= (gMisc.z > 0.5) ? 0.86 : 1.0;
    }

    // Thin bright rim + top sheen, like glass bevel.
    float rim = smoothstep(1.8, 0.0, abs(d + 1.2));
    float3 rimCol = lerp(float3(1.0, 1.0, 1.0), float3(0.85, 0.92, 1.0), dark);
    col += rimCol * rim * 0.22;
    col += float3(1.0, 1.0, 1.0) * (saturate(1.0 - px.y / max(size.y * 0.42, 1.0)) * 0.055);
    return float4(saturate(col), alpha);
}
)";

        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        ID3DBlob* err = nullptr;
        HRESULT hr = D3DCompile(kHLSL, std::strlen(kHLSL), "glass.hlsl", nullptr, nullptr,
                                "vs_main", "vs_4_0", 0, 0, &vsBlob, &err);
        if (err) err->Release();
        if (FAILED(hr) || !vsBlob) return false;
        err = nullptr;
        hr = D3DCompile(kHLSL, std::strlen(kHLSL), "glass.hlsl", nullptr, nullptr,
                        "ps_main", "ps_4_0", 0, 0, &psBlob, &err);
        if (err) err->Release();
        if (FAILED(hr) || !psBlob) { vsBlob->Release(); return false; }
        hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_);
        if (SUCCEEDED(hr))
            hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_);
        vsBlob->Release();
        psBlob->Release();
        if (FAILED(hr) || !vs_ || !ps_) return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device_->CreateSamplerState(&sd, &samp_)) || !samp_) return false;
        return true;
    }

    bool CreateConstantBuffer() {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 64;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(device_->CreateBuffer(&bd, nullptr, &cb_)) && cb_ != nullptr;
    }

    bool CreateDummyTexture() {
        const unsigned char px[4] = { 0, 0, 0, 0 };
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 1; td.Height = 1; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = px;
        init.SysMemPitch = 4;
        if (FAILED(device_->CreateTexture2D(&td, &init, &dummyTex_)) || !dummyTex_) return false;
        if (FAILED(device_->CreateShaderResourceView(dummyTex_, nullptr, &dummySrv_)) || !dummySrv_) return false;
        return true;
    }

    bool EnsureTarget(int w, int h) {
        if (w < 2 || h < 2) return false;
        if (glassTex_ && glassW_ == w && glassH_ == h) return true;
        ReleaseTarget();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w);
        td.Height = static_cast<UINT>(h);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &glassTex_)) || !glassTex_) return false;
        if (FAILED(device_->CreateRenderTargetView(glassTex_, nullptr, &glassRtv_)) || !glassRtv_) return false;
        if (FAILED(device_->CreateShaderResourceView(glassTex_, nullptr, &glassSrv_)) || !glassSrv_) return false;
        glassW_ = w;
        glassH_ = h;
        return true;
    }

    void ReleaseTarget() {
        if (glassSrv_) { glassSrv_->Release(); glassSrv_ = nullptr; }
        if (glassRtv_) { glassRtv_->Release(); glassRtv_ = nullptr; }
        if (glassTex_) { glassTex_->Release(); glassTex_ = nullptr; }
        glassW_ = glassH_ = 0;
    }

    void ReleaseCapture() {
        if (dupl_) { dupl_->Release(); dupl_ = nullptr; }
        if (capSrv_) { capSrv_->Release(); capSrv_ = nullptr; }
        if (capTex_) { capTex_->Release(); capTex_ = nullptr; }
        capW_ = capH_ = 0;
    }

    void EnsureCapture() {
        if (dupl_) return;
        if (captureTried_ && !captureFailedHard_) return;
        captureTried_ = true;
        captureFailedHard_ = false;
        IDXGIDevice* dxgiDev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        if (FAILED(device_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev))) || !dxgiDev) {
            captureFailedHard_ = true;
            return;
        }
        if (FAILED(dxgiDev->GetAdapter(&adapter)) || !adapter) {
            dxgiDev->Release();
            captureFailedHard_ = true;
            return;
        }
        for (UINT i = 0; i < 4; ++i) {
            IDXGIOutput* output = nullptr;
            if (FAILED(adapter->EnumOutputs(i, &output)) || !output) break;
            IDXGIOutput1* out1 = nullptr;
            if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(&out1))) && out1) {
                IDXGIOutputDuplication* dupl = nullptr;
                if (SUCCEEDED(out1->DuplicateOutput(device_, &dupl)) && dupl) {
                    dupl_ = dupl;
                    out1->Release();
                    output->Release();
                    break;
                }
                out1->Release();
            }
            output->Release();
        }
        adapter->Release();
        dxgiDev->Release();
        if (!dupl_) captureFailedHard_ = true;
    }

    void CaptureFrame() {
        if (!dupl_) return;
        LARGE_INTEGER freq{}, now{};
        if (!freq_.QuadPart) QueryPerformanceFrequency(&freq_);
        freq = freq_;
        QueryPerformanceCounter(&now);
        if (lastCaptureTick_.QuadPart != 0) {
            const double elapsed = double(now.QuadPart - lastCaptureTick_.QuadPart) / double(freq.QuadPart);
            if (elapsed < 1.0 / 30.0) return;
        }
        lastCaptureTick_ = now;

        DXGI_OUTDUPL_FRAME_INFO info{};
        IDXGIResource* res = nullptr;
        HRESULT hr = dupl_->AcquireNextFrame(0, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return;
        if (FAILED(hr)) {
            if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
                ReleaseCapture();
                captureTried_ = false;
                captureFailedHard_ = false;
            }
            return;
        }
        if (res) {
            ID3D11Texture2D* srcTex = nullptr;
            if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&srcTex))) && srcTex) {
                D3D11_TEXTURE2D_DESC td{};
                srcTex->GetDesc(&td);
                if (!capTex_ || capW_ != static_cast<int>(td.Width) || capH_ != static_cast<int>(td.Height) ||
                    capFormat_ != td.Format) {
                    if (capSrv_) { capSrv_->Release(); capSrv_ = nullptr; }
                    if (capTex_) { capTex_->Release(); capTex_ = nullptr; }
                    D3D11_TEXTURE2D_DESC d = td;
                    d.MipLevels = 1;
                    d.ArraySize = 1;
                    d.SampleDesc.Count = 1;
                    d.SampleDesc.Quality = 0;
                    d.Usage = D3D11_USAGE_DEFAULT;
                    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    d.CPUAccessFlags = 0;
                    d.MiscFlags = 0;
                    if (SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &capTex_)) && capTex_) {
                        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                        sd.Format = d.Format;
                        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                        sd.Texture2D.MipLevels = 1;
                        if (SUCCEEDED(device_->CreateShaderResourceView(capTex_, &sd, &capSrv_)) && capSrv_) {
                            capW_ = static_cast<int>(td.Width);
                            capH_ = static_cast<int>(td.Height);
                            capFormat_ = td.Format;
                        } else {
                            capTex_->Release();
                            capTex_ = nullptr;
                        }
                    }
                }
                if (capTex_) ctx_->CopyResource(capTex_, srcTex);
                srcTex->Release();
            }
            res->Release();
        }
        dupl_->ReleaseFrame();
    }

    ID3D11Device*              device_ = nullptr;
    ID3D11DeviceContext*       ctx_ = nullptr;
    ID3D11VertexShader*        vs_ = nullptr;
    ID3D11PixelShader*         ps_ = nullptr;
    ID3D11Buffer*              cb_ = nullptr;
    ID3D11SamplerState*        samp_ = nullptr;
    ID3D11Texture2D*           dummyTex_ = nullptr;
    ID3D11ShaderResourceView*  dummySrv_ = nullptr;
    ID3D11Texture2D*           glassTex_ = nullptr;
    ID3D11RenderTargetView*    glassRtv_ = nullptr;
    ID3D11ShaderResourceView*  glassSrv_ = nullptr;
    int                        glassW_ = 0;
    int                        glassH_ = 0;
    IDXGIOutputDuplication*    dupl_ = nullptr;
    ID3D11Texture2D*           capTex_ = nullptr;
    ID3D11ShaderResourceView*  capSrv_ = nullptr;
    int                        capW_ = 0;
    int                        capH_ = 0;
    DXGI_FORMAT                capFormat_ = DXGI_FORMAT_UNKNOWN;
    bool                       ready_ = false;
    bool                       captureTried_ = false;
    bool                       captureFailedHard_ = false;
    LARGE_INTEGER              freq_{};
    LARGE_INTEGER              lastCaptureTick_{};
};

} // namespace Silenzio
