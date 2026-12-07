#include "Silenzio/Gui/Font.h"
#include "Silenzio/Gui/Gui.h" // или другой заголовок, где полностью определён Renderer
#include "Silenzio/ESP/Chams.h"

namespace Render {
    void LoadFonts(Silenzio::Renderer& renderer) {
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->Clear();
        ImFontConfig baseConfig;
        baseConfig.OversampleH = 3;
        baseConfig.OversampleV = 3;

        renderer.fontBody_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/Roboto-Regular.ttf", 16.0f, &baseConfig, io.Fonts->GetGlyphRangesCyrillic());
        renderer.fontBold_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/Roboto-Bold.ttf", 18.0f, &baseConfig, io.Fonts->GetGlyphRangesCyrillic());

        static const ImWchar iconRanges[] = { 0xf000, 0xf976, 0 };
        ImFontConfig iconConfig;
        iconConfig.MergeMode = true;
        iconConfig.PixelSnapH = true;
        iconConfig.GlyphMinAdvanceX = 16.0f;
        renderer.fontIcons_ = io.Fonts->AddFontFromFileTTF(
            "CS2/Resources/fa-solid-900.ttf", 14.0f, &iconConfig, iconRanges);

        io.Fonts->Build();
        ImGui_ImplDX11_InvalidateDeviceObjects();
        ImGui_ImplDX11_CreateDeviceObjects();
    }
}