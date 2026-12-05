#pragma once
#include "../../../../imgui/imgui.h"
#include "../../../../imgui/imgui_impl_dx11.h"
#include <d3d11.h>

namespace Silenzio {
    class Renderer; // forward declaration
}

namespace Render {
    inline void LoadFonts(Silenzio::Renderer& renderer) {
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->Clear();

        ImFontConfig baseConfig;
        baseConfig.OversampleH = 3;
        baseConfig.OversampleV = 3;
        
        // Пишем кириллицу прямо в твой fontBody_
        renderer.fontBody_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/Roboto-Regular.ttf", 16.0f, &baseConfig, 
            io.Fonts->GetGlyphRangesCyrillic());

        renderer.fontBold_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/Roboto-Bold.ttf", 18.0f, &baseConfig,
            io.Fonts->GetGlyphRangesCyrillic());

        static const ImWchar iconRanges[] = { 0xf000, 0xf976, 0 };
        ImFontConfig iconConfig;
        iconConfig.MergeMode = true;
        iconConfig.PixelSnapH = true;
        iconConfig.GlyphMinAdvanceX = 16.0f;
        
        // Иконки мерджатся в body
        renderer.fontIcons_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/fa-solid-900.ttf", 14.0f, &iconConfig, iconRanges);

        io.Fonts->Build();
        ImGui_ImplDX11_InvalidateDeviceObjects();
        ImGui_ImplDX11_CreateDeviceObjects();
    }
}