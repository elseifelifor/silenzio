#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>

namespace Chams {
    inline ID3D11DepthStencilState* g_stencilIgnore = nullptr;
    inline ID3D11DepthStencilState* g_stencilWrite = nullptr;
    inline ID3D11PixelShader* g_psFlat = nullptr;
    inline bool g_enabled = false;

    inline void InitDeviceObjects(ID3D11Device* device) {
        D3D11_DEPTH_STENCIL_DESC dsDesc{};
        dsDesc.DepthEnable = FALSE;
        dsDesc.StencilEnable = TRUE;
        dsDesc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        dsDesc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        device->CreateDepthStencilState(&dsDesc, &g_stencilIgnore);

        dsDesc.DepthEnable = TRUE;
        device->CreateDepthStencilState(&dsDesc, &g_stencilWrite);

        const char* psCode = R"(
            float4 main() : SV_Target { return float4(1.0f, 0.0f, 0.0f, 1.0f); }
        )";
        ID3DBlob* blob = nullptr;
        if (SUCCEEDED(D3DCompile(psCode, strlen(psCode), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &blob, nullptr))) {
            device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &g_psFlat);
            blob->Release();
        }
    }

    inline void Apply(ID3D11DeviceContext* ctx, bool visible) {
        if (!g_enabled || !g_psFlat) return;
        if (visible) {
            ctx->OMSetDepthStencilState(g_stencilWrite, 1);
        } else {
            ctx->OMSetDepthStencilState(g_stencilIgnore, 1);
        }
        ctx->PSSetShader(g_psFlat, nullptr, 0);
    }

    inline void Restore(ID3D11DeviceContext* ctx, ID3D11DepthStencilState* origState, ID3D11PixelShader* origPS) {
        if (!g_enabled) return;
        ctx->OMSetDepthStencilState(origState, 1);
        ctx->PSSetShader(origPS, nullptr, 0);
    }
}