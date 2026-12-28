#pragma once
// Silenzio - Gui/UiIcons.h : PNG icon loader (WIC -> D3D11 texture) with a small
// cache keyed by asset slug. Used for real CS2 weapon/C4 icons in the GUI.
// The icons are white silhouettes with alpha; the caller tints them per state.

#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <objbase.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Silenzio {
namespace UiIcons {

struct Texture {
    ID3D11Texture2D*          tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    int w = 0;
    int h = 0;
    float aspect() const { return (h > 0) ? static_cast<float>(w) / static_cast<float>(h) : 1.f; }
};

inline bool LoadPngWic(ID3D11Device* device, const wchar_t* path, Texture& out) {
    if (!device || !path) return false;
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IWICImagingFactory, reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory) return false;

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    do {
        hr = factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                                WICDecodeMetadataCacheOnLoad, &decoder);
        if (FAILED(hr) || !decoder) break;
        hr = decoder->GetFrame(0, &frame);
        if (FAILED(hr) || !frame) break;
        hr = factory->CreateFormatConverter(&conv);
        if (FAILED(hr) || !conv) break;
        hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
                              WICBitmapDitherTypeNone, nullptr, 0.0,
                              WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) break;
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        if (w == 0 || h == 0 || w > 2048 || h > 2048) break;
        std::vector<BYTE> pixels(static_cast<std::size_t>(w) * h * 4u);
        hr = conv->CopyPixels(nullptr, w * 4u, static_cast<UINT>(pixels.size()), pixels.data());
        if (FAILED(hr)) break;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = pixels.data();
        init.SysMemPitch = w * 4u;
        if (FAILED(device->CreateTexture2D(&desc, &init, &out.tex))) break;
        if (FAILED(device->CreateShaderResourceView(out.tex, nullptr, &out.srv))) {
            out.tex->Release();
            out.tex = nullptr;
            break;
        }
        out.w = static_cast<int>(w);
        out.h = static_cast<int>(h);
        ok = true;
    } while (false);

    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok;
}

inline std::unordered_map<std::string, Texture>& Cache() {
    static std::unordered_map<std::string, Texture> cache;
    return cache;
}

inline Texture* Get(ID3D11Device* device, const std::string& key, const wchar_t* path) {
    auto& cache = Cache();
    auto it = cache.find(key);
    if (it != cache.end()) return (it->second.srv ? &it->second : nullptr);
    Texture t{};
    if (LoadPngWic(device, path, t)) {
        auto res = cache.emplace(key, t);
        return &res.first->second;
    }
    cache.emplace(key, Texture{});
    return nullptr;
}

inline void Shutdown() {
    for (auto& kv : Cache()) {
        if (kv.second.srv) { kv.second.srv->Release(); kv.second.srv = nullptr; }
        if (kv.second.tex) { kv.second.tex->Release(); kv.second.tex = nullptr; }
    }
    Cache().clear();
}

} // namespace UiIcons
} // namespace Silenzio
