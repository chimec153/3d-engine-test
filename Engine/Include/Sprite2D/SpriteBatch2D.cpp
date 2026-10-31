#include "SpriteBatch2D.h"

#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler.lib")

namespace Engine
{
    namespace
    {
        // 내장 셰이더. 파일 경로 문제로 렌더가 안 되는 상황을 만들지 않으려고
        // 기본값은 여기 둔다. Init 에 경로를 주면 그쪽을 쓴다.
        const char* kSpriteHlsl = R"HLSL(
cbuffer CB : register(b0)
{
    row_major float4x4 gViewProj;
};

struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };

VSOut VS_Main(VSIn i)
{
    VSOut o;
    o.pos = mul(float4(i.pos, 0.0f, 1.0f), gViewProj);
    o.uv  = i.uv;
    o.col = i.col;
    return o;
}

Texture2D    gTex : register(t0);
Texture2D    gPal : register(t1);
SamplerState gSmp : register(s0);

float4 PS_Rgba8(VSOut i) : SV_TARGET
{
    float4 c = gTex.Sample(gSmp, i.uv);
    clip(c.a - (0.5f / 255.0f));
    return c * i.col;
}

float4 PS_Indexed8(VSOut i) : SV_TARGET
{
    // R8_UNORM 이라 0..255 가 0..1 로 온다. 인덱스 0 은 투명이라 잘라낸다.
    float idx = gTex.Sample(gSmp, i.uv).r;
    clip(idx - (0.5f / 255.0f));
    // 256칸 팔레트 텍스처에서 해당 텍셀 중앙을 찍는다.
    float u = (idx * 255.0f + 0.5f) / 256.0f;
    float4 c = gPal.Sample(gSmp, float2(u, 0.5f));
    return c * i.col;
}
)HLSL";

        bool CompileOne(const char* pSource, size_t iLen, const std::wstring& strPath,
                        const char* pEntry, const char* pTarget, ID3DBlob** ppOut)
        {
            ID3DBlob* pErr = nullptr;
            HRESULT hr;
            const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
            if (!strPath.empty())
                hr = D3DCompileFromFile(strPath.c_str(), nullptr,
                                        D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                        pEntry, pTarget, flags, 0, ppOut, &pErr);
            else
                hr = D3DCompile(pSource, iLen, "Sprite2D", nullptr, nullptr,
                                pEntry, pTarget, flags, 0, ppOut, &pErr);
            if (pErr) pErr->Release();
            return SUCCEEDED(hr);
        }
    }

    bool SpriteBatch2D::Init(ID3D11Device* pDevice, ID3D11DeviceContext* pContext,
                             const std::wstring& strHlslPath, size_t maxQuads)
    {
        if (!pDevice || !pContext) return false;
        m_pDevice = pDevice;
        m_pContext = pContext;
        m_iMaxQuads = maxQuads;

        const size_t iLen = strlen(kSpriteHlsl);
        ID3DBlob* pVSBlob = nullptr;
        ID3DBlob* pPSIdx = nullptr;
        ID3DBlob* pPSRgba = nullptr;
        if (!CompileOne(kSpriteHlsl, iLen, strHlslPath, "VS_Main", "vs_5_0", &pVSBlob)) return false;
        if (!CompileOne(kSpriteHlsl, iLen, strHlslPath, "PS_Indexed8", "ps_5_0", &pPSIdx)) return false;
        if (!CompileOne(kSpriteHlsl, iLen, strHlslPath, "PS_Rgba8", "ps_5_0", &pPSRgba)) return false;

        bool bOk =
            SUCCEEDED(pDevice->CreateVertexShader(pVSBlob->GetBufferPointer(), pVSBlob->GetBufferSize(), nullptr, &m_pVS)) &&
            SUCCEEDED(pDevice->CreatePixelShader(pPSIdx->GetBufferPointer(), pPSIdx->GetBufferSize(), nullptr, &m_pPSIndexed)) &&
            SUCCEEDED(pDevice->CreatePixelShader(pPSRgba->GetBufferPointer(), pPSRgba->GetBufferSize(), nullptr, &m_pPSRgba));

        if (bOk)
        {
            const D3D11_INPUT_ELEMENT_DESC layout[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            };
            bOk = SUCCEEDED(pDevice->CreateInputLayout(layout, 3, pVSBlob->GetBufferPointer(),
                                                       pVSBlob->GetBufferSize(), &m_pLayout));
        }
        pVSBlob->Release(); pPSIdx->Release(); pPSRgba->Release();
        if (!bOk) return false;

        D3D11_BUFFER_DESC vb = {};
        vb.ByteWidth = (UINT)(sizeof(Vertex) * 4 * m_iMaxQuads);
        vb.Usage = D3D11_USAGE_DYNAMIC;
        vb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(pDevice->CreateBuffer(&vb, nullptr, &m_pVB))) return false;

        // 쿼드마다 0,1,2 / 0,2,3 인 고정 인덱스 버퍼.
        std::vector<uint32_t> vecIdx(m_iMaxQuads * 6);
        for (size_t q = 0; q < m_iMaxQuads; ++q)
        {
            const uint32_t base = (uint32_t)(q * 4);
            vecIdx[q * 6 + 0] = base + 0; vecIdx[q * 6 + 1] = base + 1; vecIdx[q * 6 + 2] = base + 2;
            vecIdx[q * 6 + 3] = base + 0; vecIdx[q * 6 + 4] = base + 2; vecIdx[q * 6 + 5] = base + 3;
        }
        D3D11_BUFFER_DESC ib = {};
        ib.ByteWidth = (UINT)(sizeof(uint32_t) * vecIdx.size());
        ib.Usage = D3D11_USAGE_IMMUTABLE;
        ib.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA ibData = { vecIdx.data(), 0, 0 };
        if (FAILED(pDevice->CreateBuffer(&ib, &ibData, &m_pIB))) return false;

        D3D11_BUFFER_DESC cb = {};
        cb.ByteWidth = sizeof(float) * 16;
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(pDevice->CreateBuffer(&cb, nullptr, &m_pCB))) return false;

        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(pDevice->CreateBlendState(&bd, &m_pBlend))) return false;

        // 화가 알고리즘이라 깊이 판정을 쓰지 않는다.
        D3D11_DEPTH_STENCIL_DESC ds = {};
        ds.DepthEnable = FALSE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.StencilEnable = FALSE;
        if (FAILED(pDevice->CreateDepthStencilState(&ds, &m_pDepth))) return false;

        D3D11_RASTERIZER_DESC rs = {};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.DepthClipEnable = TRUE;
        if (FAILED(pDevice->CreateRasterizerState(&rs, &m_pRaster))) return false;

        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;   // 픽셀아트
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(pDevice->CreateSamplerState(&sd, &m_pSampler))) return false;

        m_vecVertices.reserve(m_iMaxQuads * 4);
        return true;
    }

    void SpriteBatch2D::Release()
    {
#define REL(p) if (p) { p->Release(); p = nullptr; }
        REL(m_pSampler) REL(m_pRaster) REL(m_pDepth) REL(m_pBlend)
        REL(m_pCB) REL(m_pIB) REL(m_pVB) REL(m_pLayout)
        REL(m_pPSRgba) REL(m_pPSIndexed) REL(m_pVS)
#undef REL
        m_pDevice = nullptr;
        m_pContext = nullptr;
    }

    void SpriteBatch2D::FlushBatch(size_t first, size_t count, const SpriteDraw& state)
    {
        if (!count) return;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED(m_pContext->Map(m_pVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        memcpy(mapped.pData, m_vecVertices.data() + first * 4, sizeof(Vertex) * 4 * count);
        m_pContext->Unmap(m_pVB, 0);

        m_pContext->PSSetShader(state.bIndexed ? m_pPSIndexed : m_pPSRgba, nullptr, 0);
        ID3D11ShaderResourceView* srvs[2] = { state.pTexture, state.pPalette };
        m_pContext->PSSetShaderResources(0, 2, srvs);
        m_pContext->DrawIndexed((UINT)(count * 6), 0, 0);
        ++m_iLastBatches;
    }

    void SpriteBatch2D::Draw(const SpriteDrawList& list, const OrthoCamera2D& camera)
    {
        m_iLastBatches = 0;
        m_iLastQuads = 0;
        if (!m_pContext || list.Draws().empty()) return;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED(m_pContext->Map(m_pCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        memcpy(mapped.pData, camera.ViewProjRowMajor(), sizeof(float) * 16);
        m_pContext->Unmap(m_pCB, 0);

        const UINT stride = sizeof(Vertex), offset = 0;
        const float blendFactor[4] = { 0.f, 0.f, 0.f, 0.f };
        m_pContext->IASetInputLayout(m_pLayout);
        m_pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_pContext->IASetVertexBuffers(0, 1, &m_pVB, &stride, &offset);
        m_pContext->IASetIndexBuffer(m_pIB, DXGI_FORMAT_R32_UINT, 0);
        m_pContext->VSSetShader(m_pVS, nullptr, 0);
        m_pContext->VSSetConstantBuffers(0, 1, &m_pCB);
        m_pContext->PSSetSamplers(0, 1, &m_pSampler);
        m_pContext->OMSetBlendState(m_pBlend, blendFactor, 0xFFFFFFFF);
        m_pContext->OMSetDepthStencilState(m_pDepth, 0);
        m_pContext->RSSetState(m_pRaster);

        const std::vector<SpriteDraw>& draws = list.Draws();
        size_t i = 0;
        while (i < draws.size())
        {
            // 상태가 같고 버퍼에 들어가는 만큼만 연속으로 묶는다.
            const SpriteDraw& head = draws[i];
            size_t run = 0;
            m_vecVertices.clear();
            while (i + run < draws.size() && run < m_iMaxQuads)
            {
                const SpriteDraw& d = draws[i + run];
                if (d.pTexture != head.pTexture || d.pPalette != head.pPalette
                    || d.bIndexed != head.bIndexed)
                    break;
                const float x0 = d.dstX, y0 = d.dstY;
                const float x1 = d.dstX + d.dstW, y1 = d.dstY + d.dstH;
                m_vecVertices.push_back({ x0, y0, d.u0, d.v0, d.r, d.g, d.b, d.a });
                m_vecVertices.push_back({ x1, y0, d.u1, d.v0, d.r, d.g, d.b, d.a });
                m_vecVertices.push_back({ x1, y1, d.u1, d.v1, d.r, d.g, d.b, d.a });
                m_vecVertices.push_back({ x0, y1, d.u0, d.v1, d.r, d.g, d.b, d.a });
                ++run;
            }
            FlushBatch(0, run, head);
            m_iLastQuads += run;
            i += run;
        }
    }
}
