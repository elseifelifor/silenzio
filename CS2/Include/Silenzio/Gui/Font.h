#pragma once
#include "../../../../imgui/imgui.h"
#include "../../../../imgui/imgui_impl_dx11.h"

namespace Silenzio {
    class Renderer; // Только предварительное объявление

    namespace Render {
        // Только объявление, без тела
        void LoadFonts(Silenzio::Renderer& renderer);
    }
}