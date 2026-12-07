#pragma once
// Chams.h — D3D11 chams stubs (glow handled via CGlowProperty in ESP.cpp)
// InitDeviceObjects kept for linker compat; actual chams = memory glow write
#include <d3d11.h>
#include <d3dcompiler.h>

namespace Chams {
    inline ID3D11DepthStencilState* g_stencilIgnore = nullptr;
    inline ID3D11DepthStencilState* g_stencilWrite  = nullptr;
    inline ID3D11PixelShader*       g_psFlat         = nullptr;
    inline bool g_enabled = false;

    inline void InitDeviceObjects(ID3D11Device* device) {
        // depth stencil states kept for future use
        D3D11_DEPTH_STENCIL_DESC dsDesc{};
        dsDesc.DepthEnable    = FALSE;
        dsDesc.StencilEnable  = TRUE;
        dsDesc.FrontFace.StencilFunc    = D3D11_COMPARISON_ALWAYS;
        dsDesc.FrontFace.StencilPassOp  = D3D11_STENCIL_OP_REPLACE;
        device->CreateDepthStencilState(&dsDesc, &g_stencilIgnore);
        dsDesc.DepthEnable = TRUE;
        device->CreateDepthStencilState(&dsDesc, &g_stencilWrite);

        // flat pixel shader — solid color fill
        const char* psCode = R"(
            cbuffer CB : register(b0) { float4 color; }
            float4 main() : SV_Target { return color; }
        )";
        ID3DBlob* blob = nullptr;
        if (SUCCEEDED(D3DCompile(psCode, strlen(psCode), nullptr, nullptr,
                                  nullptr, "main", "ps_5_0", 0, 0, &blob, nullptr))) {
            device->CreatePixelShader(blob->GetBufferPointer(),
                                       blob->GetBufferSize(), nullptr, &g_psFlat);
            blob->Release();
        }
    }
}
