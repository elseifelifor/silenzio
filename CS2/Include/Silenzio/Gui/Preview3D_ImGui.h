#pragma once

// Мост между p3d::CharacterPreview и Dear ImGui / Direct3D 11.
// Header-only: положить рядом с Preview3D.h/.cpp.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>

#include <d3d11.h>

#include "imgui.h"
#include "Preview3D.h"

namespace p3d {

class D3D11PreviewTexture
{
public:
    D3D11PreviewTexture() = default;
    ~D3D11PreviewTexture() { destroy(); }

    D3D11PreviewTexture(const D3D11PreviewTexture&) = delete;
    D3D11PreviewTexture& operator=(const D3D11PreviewTexture&) = delete;

    void destroy()
    {
        if (m_srv) { m_srv->Release(); m_srv = nullptr; }
        if (m_tex) { m_tex->Release(); m_tex = nullptr; }
        m_width = 0;
        m_height = 0;
    }

    bool ensure(ID3D11Device* device, int width, int height)
    {
        if (!device || width <= 0 || height <= 0) return false;
        if (m_tex && width == m_width && height == m_height) return true;

        destroy();

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width  = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        if (FAILED(device->CreateTexture2D(&desc, nullptr, &m_tex))) return false;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = desc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;

        if (FAILED(device->CreateShaderResourceView(m_tex, &srvDesc, &m_srv))) {
            destroy();
            return false;
        }

        m_width  = width;
        m_height = height;
        return true;
    }

    // hardAlpha: полупрозрачные пиксели обрезаются в 0/255.
    // Нужно для окон с LWA_COLORKEY (магента-ключ): иначе сглаженные края
    // модели смешиваются с ключевым цветом и дают кайму.
    bool upload(ID3D11DeviceContext* context, const CharacterPreview& preview, bool hardAlpha = true)
    {
        if (!m_tex || !context) return false;
        if (preview.width() != m_width || preview.height() != m_height) return false;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED(context->Map(m_tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;

        const std::uint8_t* src = preview.pixels();
        const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;

        for (int y = 0; y < m_height; ++y) {
            std::uint8_t* dst = static_cast<std::uint8_t*>(mapped.pData)
                              + static_cast<std::size_t>(y) * mapped.RowPitch;
            const std::uint8_t* s = src + static_cast<std::size_t>(y) * rowBytes;

            if (!hardAlpha) {
                std::memcpy(dst, s, rowBytes);
                continue;
            }
            for (int x = 0; x < m_width; ++x) {
                const std::uint8_t a = s[x * 4 + 3];
                if (a < 128) {
                    dst[x * 4 + 0] = 0;
                    dst[x * 4 + 1] = 0;
                    dst[x * 4 + 2] = 0;
                    dst[x * 4 + 3] = 0;
                } else {
                    dst[x * 4 + 0] = s[x * 4 + 0];
                    dst[x * 4 + 1] = s[x * 4 + 1];
                    dst[x * 4 + 2] = s[x * 4 + 2];
                    dst[x * 4 + 3] = 255;
                }
            }
        }

        context->Unmap(m_tex, 0);
        return true;
    }

    // Same as upload() but for a p3d::Stage (feature studio diorama).
    // hardAlpha defaults to false: the studio composites over a dark card.
    bool uploadStage(ID3D11DeviceContext* context, const Stage& stage, bool hardAlpha = false)
    {
        if (!m_tex || !context) return false;
        if (stage.width() != m_width || stage.height() != m_height) return false;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED(context->Map(m_tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;

        const std::uint8_t* src = stage.pixels();
        const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;

        for (int y = 0; y < m_height; ++y) {
            std::uint8_t* dst = static_cast<std::uint8_t*>(mapped.pData)
                              + static_cast<std::size_t>(y) * mapped.RowPitch;
            const std::uint8_t* s = src + static_cast<std::size_t>(y) * rowBytes;
            if (!hardAlpha) {
                std::memcpy(dst, s, rowBytes);
                continue;
            }
            for (int x = 0; x < m_width; ++x) {
                const std::uint8_t a = s[x * 4 + 3];
                if (a < 128) {
                    dst[x * 4 + 0] = 0;
                    dst[x * 4 + 1] = 0;
                    dst[x * 4 + 2] = 0;
                    dst[x * 4 + 3] = 0;
                } else {
                    dst[x * 4 + 0] = s[x * 4 + 0];
                    dst[x * 4 + 1] = s[x * 4 + 1];
                    dst[x * 4 + 2] = s[x * 4 + 2];
                    dst[x * 4 + 3] = 255;
                }
            }
        }

        context->Unmap(m_tex, 0);
        return true;
    }

    ID3D11ShaderResourceView* srv() const { return m_srv; }
    int width()  const { return m_width; }
    int height() const { return m_height; }

private:
    ID3D11Texture2D*          m_tex = nullptr;
    ID3D11ShaderResourceView* m_srv = nullptr;
    int m_width  = 0;
    int m_height = 0;
};

// Рисует вращающуюся модель в текущем окне ImGui.
// ЛКМ-перетаскивание — вращение, колесо — зум.
inline ImVec2 drawCharacterPreview(const char* id,
                                   CharacterPreview& preview,
                                   D3D11PreviewTexture& texture,
                                   ID3D11Device* device,
                                   ID3D11DeviceContext* context,
                                   const ImVec2& size = ImVec2(260.0f, 320.0f),
                                   float maxRenderSide = 640.0f,
                                   bool  hardAlpha = false,
                                   bool  blockCameraInput = false)
{
    ImGuiIO& io = ImGui::GetIO();

    const float w = std::max(64.0f, size.x);
    const float h = std::max(64.0f, size.y);

    ImGui::PushID(id);

    ImGui::InvisibleButton("##character-canvas", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool active  = ImGui::IsItemActive();

    Input input;
    if (active && !blockCameraInput) {
        input.dragX = io.MouseDelta.x;
        input.dragY = io.MouseDelta.y;
    }
    if (hovered && !blockCameraInput && io.MouseWheel != 0.0f)
        input.wheel = io.MouseWheel;

    // Output resolution follows the actual panel size (DPI / guiScale aware).
    // maxRenderSide is only a safety cap; 0 selects the 640 px default.
    const float longest = std::max(w, h);
    const float cap = (maxRenderSide > 0.0f) ? maxRenderSide : 640.0f;
    const float scale = (longest > cap) ? cap / longest : 1.0f;
    const int rw = static_cast<int>(std::max(64.0f, std::round(w * scale)));
    const int rh = static_cast<int>(std::max(64.0f, std::round(h * scale)));

    preview.resize(rw, rh);
    // CPU raster only when the view/size/tint/skeleton changed (or while
    // rotating/zooming); idle frames reuse the existing texture for free.
    const bool refreshed = preview.update(io.DeltaTime, input);
    if (refreshed) {
        if (texture.ensure(device, rw, rh))
            texture.upload(context, preview, hardAlpha);
    }

    const ImVec2 topLeft = ImGui::GetItemRectMin();
    const ImVec2 bottomRight(topLeft.x + w, topLeft.y + h);

    if (texture.srv() && texture.width() > 0) {
        ImGui::GetWindowDrawList()->AddImage(
            reinterpret_cast<ImTextureID>(texture.srv()),
            topLeft, bottomRight,
            ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
            IM_COL32_WHITE);
    }

    if (hovered || active)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

    ImGui::PopID();
    return ImVec2(w, h);
}

} // namespace p3d
