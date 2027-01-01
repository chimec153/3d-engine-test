#pragma once

// The render layer on D3D11. While old and new renderers share a frame, a pass leaves the context as it found it:
// what the pass changed goes back in EndPass, so neither the engine's BindCache nor a renderer that relies on
// leftover state notices. Drop that when nothing draws around this layer any more.

#include "RhiApi.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace Engine::Rhi::D3D11
{
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    class Commands;

    struct ShaderObject : Object
    {
        ComPtr<ID3D11VertexShader> pVS;
        ComPtr<ID3D11PixelShader>  pPS;
    };
    struct BufferObject : Object
    {
        ComPtr<ID3D11Buffer>             pBuffer; // null when wrapped
        ComPtr<ID3D11ShaderResourceView> pSrv;
    };
    struct TextureObject : Object
    {
        ComPtr<ID3D11ShaderResourceView> pSrv;
        ComPtr<ID3D11RenderTargetView>   pRtv;
        ComPtr<ID3D11DepthStencilView>   pDsv;
    };
    struct SamplerObject : Object
    {
        ComPtr<ID3D11SamplerState> pState;
    };
    struct PipelineObject : Object
    {
        ComPtr<ID3D11VertexShader>      pVS;
        ComPtr<ID3D11PixelShader>       pPS;
        ComPtr<ID3D11DepthStencilState> pDepth;
        ComPtr<ID3D11RasterizerState>   pRaster;
        ComPtr<ID3D11BlendState>        pBlend; // null: no blending
    };

    // Something made outside this layer. Null gives an empty handle.
    inline Buffer WrapBuffer(ID3D11ShaderResourceView* pSrv) // structured. Only SetBuffer
    {
        if (!pSrv)
            return {};
        auto p = std::make_shared<BufferObject>();
        p->pSrv = pSrv;
        return Buffer(std::move(p));
    }
    inline Texture WrapTexture(ID3D11ShaderResourceView* pSrv, ID3D11RenderTargetView* pRtv = nullptr, ID3D11DepthStencilView* pDsv = nullptr) // leave out what it is not used for
    {
        if (!pSrv && !pRtv && !pDsv)
            return {};
        auto p = std::make_shared<TextureObject>();
        p->pSrv = pSrv;
        p->pRtv = pRtv;
        p->pDsv = pDsv;
        return Texture(std::move(p));
    }

    // For a renderer that still binds it itself. Null for an empty handle.
    inline ID3D11Buffer* Native(const Buffer& t) { return t ? t.As<BufferObject>()->pBuffer.Get() : nullptr; }
    inline ID3D11SamplerState* Native(const Sampler& t) { return t ? t.As<SamplerObject>()->pState.Get() : nullptr; }
    inline ID3D11ShaderResourceView* Srv(const Buffer& t) { return t ? t.As<BufferObject>()->pSrv.Get() : nullptr; }
    inline ID3D11ShaderResourceView* Srv(const Texture& t) { return t ? t.As<TextureObject>()->pSrv.Get() : nullptr; }

    class Device final : public Rhi::Device
    {
    public:
        explicit Device(ID3D11Device* pDevice) : m_pDevice(pDevice) {}

        Api GetApi() const override { return Api::D3D11; }

        Shader CreateShader(Stage eStage, const void* pCode, size_t uBytes) override
        {
            auto pOut = std::make_shared<ShaderObject>();
            if (FAILED(eStage == Stage::Vertex ? m_pDevice->CreateVertexShader(pCode, uBytes, nullptr, &pOut->pVS) : m_pDevice->CreatePixelShader(pCode, uBytes, nullptr, &pOut->pPS)))
                return {};
            return Shader(std::move(pOut));
        }

        Buffer CreateBuffer(BufferUse eUse, const void* pData, size_t uBytes, std::uint32_t uStride) override
        {
            const bool                   bStructured = eUse == BufferUse::Structured;
            const D3D11_SUBRESOURCE_DATA tData = { pData, 0, 0 };
            D3D11_BUFFER_DESC            t = {};
            t.ByteWidth = static_cast<UINT>(uBytes);
            t.Usage = pData ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
            t.BindFlags = bStructured ? D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_INDEX_BUFFER;
            t.MiscFlags = bStructured ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0u;
            t.StructureByteStride = bStructured ? uStride : 0u;
            auto pOut = std::make_shared<BufferObject>();
            if (FAILED(m_pDevice->CreateBuffer(&t, pData ? &tData : nullptr, &pOut->pBuffer))
                || (bStructured && FAILED(m_pDevice->CreateShaderResourceView(pOut->pBuffer.Get(), nullptr, &pOut->pSrv))))
                return {};
            return Buffer(std::move(pOut));
        }

        Texture CreateTexture(const TextureDesc& tDesc, const void* pPixels = nullptr) override
        {
            struct Formats
            {
                DXGI_FORMAT eTexture, eRead, eDepth;
            };
            static constexpr Formats kFormats[] = {
                { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_UNKNOWN },
                { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_UNKNOWN },
                { DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_UNKNOWN },
                { DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT },
                { DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_D32_FLOAT },
                { DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_UNKNOWN },
                { DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_UNKNOWN },
            };
            const Formats&               f = kFormats[static_cast<size_t>(tDesc.eFormat)];
            const bool                   bDepth = IsDepth(tDesc.eFormat);
            std::vector<D3D11_SUBRESOURCE_DATA> vecData;
            const std::uint8_t*                 pMip = static_cast<const std::uint8_t*>(pPixels);
            for (int i = 0; pPixels && i < tDesc.iMips; ++i)
            {
                const UINT uRow = static_cast<UINT>((std::max)(tDesc.iWidth >> i, 1)) * PixelBytes(tDesc.eFormat);
                vecData.push_back({ pMip, uRow, 0 });
                pMip += static_cast<size_t>(uRow) * static_cast<size_t>((std::max)(tDesc.iHeight >> i, 1));
            }
            D3D11_TEXTURE2D_DESC t = {};
            t.Width = static_cast<UINT>(tDesc.iWidth);
            t.Height = static_cast<UINT>(tDesc.iHeight);
            t.MipLevels = static_cast<UINT>(tDesc.iMips);
            t.ArraySize = 1;
            t.Format = f.eTexture;
            t.SampleDesc.Count = 1;
            t.Usage = D3D11_USAGE_DEFAULT;
            t.BindFlags = (tDesc.bTarget ? bDepth ? D3D11_BIND_DEPTH_STENCIL : D3D11_BIND_RENDER_TARGET : 0u) | (tDesc.bSampled ? D3D11_BIND_SHADER_RESOURCE : 0u);
            const CD3D11_SHADER_RESOURCE_VIEW_DESC tSrv(D3D11_SRV_DIMENSION_TEXTURE2D, f.eRead, 0, t.MipLevels);
            const CD3D11_DEPTH_STENCIL_VIEW_DESC   tDsv(D3D11_DSV_DIMENSION_TEXTURE2D, f.eDepth);
            ComPtr<ID3D11Texture2D>                p;
            auto                                   pOut = std::make_shared<TextureObject>();
            if (FAILED(m_pDevice->CreateTexture2D(&t, pPixels ? vecData.data() : nullptr, &p))
                || (tDesc.bSampled && FAILED(m_pDevice->CreateShaderResourceView(p.Get(), &tSrv, &pOut->pSrv)))
                || (tDesc.bTarget && !bDepth && FAILED(m_pDevice->CreateRenderTargetView(p.Get(), nullptr, &pOut->pRtv)))
                || (tDesc.bTarget && bDepth && FAILED(m_pDevice->CreateDepthStencilView(p.Get(), &tDsv, &pOut->pDsv))))
                return {};
            return Texture(std::move(pOut));
        }

        Sampler CreateSampler(const SamplerDesc& tDesc) override
        {
            CD3D11_SAMPLER_DESC t(D3D11_DEFAULT); // clamped
            const bool          bLinear = tDesc.eFilter == Filter::Linear;
            t.Filter = bLinear ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT;
            if (tDesc.bWrap)
                t.AddressU = t.AddressV = t.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            if (tDesc.bCompare)
            {
                t.Filter = bLinear ? D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
                t.AddressU = t.AddressV = t.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
                std::fill(t.BorderColor, t.BorderColor + 4, 0.f);
                t.BorderColor[0] = 1.f;
                t.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
            }
            auto pOut = std::make_shared<SamplerObject>();
            if (FAILED(m_pDevice->CreateSamplerState(&t, &pOut->pState)))
                return {};
            return Sampler(std::move(pOut));
        }

        Pipeline CreatePipeline(const PipelineDesc& tDesc) override
        {
            CD3D11_DEPTH_STENCIL_DESC tDepth(D3D11_DEFAULT);
            tDepth.DepthFunc = tDesc.eTest == DepthTest::Equal ? D3D11_COMPARISON_EQUAL : tDesc.eTest == DepthTest::Less ? D3D11_COMPARISON_LESS : D3D11_COMPARISON_LESS_EQUAL;
            tDepth.DepthEnable = tDesc.eTest != DepthTest::None;
            tDepth.DepthWriteMask = tDesc.eTest == DepthTest::Equal ? D3D11_DEPTH_WRITE_MASK_ZERO : D3D11_DEPTH_WRITE_MASK_ALL;
            CD3D11_RASTERIZER_DESC tRaster(D3D11_DEFAULT);
            tRaster.CullMode = D3D11_CULL_NONE;
            auto pOut = std::make_shared<PipelineObject>();
            pOut->pVS = tDesc.pVS && *tDesc.pVS ? tDesc.pVS->As<ShaderObject>()->pVS : nullptr;
            pOut->pPS = tDesc.pPS && *tDesc.pPS ? tDesc.pPS->As<ShaderObject>()->pPS : nullptr;
            if (!pOut->pVS || (!pOut->pPS && tDesc.bColor) || FAILED(m_pDevice->CreateDepthStencilState(&tDepth, &pOut->pDepth)) || FAILED(m_pDevice->CreateRasterizerState(&tRaster, &pOut->pRaster)))
                return {};
            CD3D11_BLEND_DESC tBlend(D3D11_DEFAULT);
            tBlend.RenderTarget[0].BlendEnable = TRUE;
            tBlend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
            tBlend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            if (tDesc.bBlend && FAILED(m_pDevice->CreateBlendState(&tBlend, &pOut->pBlend)))
                return {};
            return Pipeline(std::move(pOut));
        }

        std::unique_ptr<Rhi::Commands> CreateCommands() override; // on the immediate context

    private:
        friend class Commands;
        ID3D11Buffer* Constants(std::uint32_t uSlot, size_t uBytes)
        {
            ComPtr<ID3D11Buffer>& p = m_mapConstants[{ uSlot, uBytes }];
            if (!p)
            {
                const CD3D11_BUFFER_DESC t(static_cast<UINT>(uBytes), D3D11_BIND_CONSTANT_BUFFER);
                m_pDevice->CreateBuffer(&t, nullptr, &p);
            }
            return p.Get();
        }
        // Grows by doubling, so a slot settles on one buffer.
        const BufferObject& Data(std::uint32_t uSlot, size_t uBytes, std::uint32_t uStride)
        {
            auto& [tBuffer, uHas] = m_mapData[{ uSlot, uStride }];
            if (uHas < uBytes)
            {
                size_t uCount = 1;
                while (uCount * uStride < uBytes)
                    uCount *= 2;
                uHas = uCount * uStride;
                const CD3D11_BUFFER_DESC t(static_cast<UINT>(uHas), D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, uStride);
                tBuffer.pBuffer.Reset();
                tBuffer.pSrv.Reset();
                if (FAILED(m_pDevice->CreateBuffer(&t, nullptr, &tBuffer.pBuffer)) || FAILED(m_pDevice->CreateShaderResourceView(tBuffer.pBuffer.Get(), nullptr, &tBuffer.pSrv)))
                    tBuffer.pBuffer.Reset();
            }
            return tBuffer;
        }

        ComPtr<ID3D11Device>                                            m_pDevice;
        std::map<std::pair<std::uint32_t, size_t>, ComPtr<ID3D11Buffer>> m_mapConstants; // by slot and size, so two slots never share one
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<BufferObject, size_t>> m_mapData; // by slot and stride
    };

    // Made where the drawing happens and not kept: with the RHI thread on, the engine's context changes.
    class Commands final : public Rhi::Commands
    {
    public:
        Commands(Device& tDevice, ID3D11DeviceContext* pContext) : m_tDevice(tDevice), m_pContext(pContext) {}
        ~Commands() override { assert(!m_bPass); }

        void Write(const Buffer& tBuffer, const void* pData, [[maybe_unused]] size_t uBytes) override
        {
            assert(!m_bPass);
            m_pContext->UpdateSubresource(Native(tBuffer), 0, nullptr, pData, 0, 0);
        }

        // Until SetPipeline a pass changes only the targets and the viewport, so an old renderer can draw inside it.
        void BeginPass(const PassDesc& tDesc) override
        {
            assert(!m_bPass);
            m_bPass = true;
            m_tOldTargets = {};
            ID3D11RenderTargetView* apOld[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
            m_pContext->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, apOld, &m_tOldTargets.pDepth);
            for (size_t i = 0; i < std::size(apOld); ++i)
                m_tOldTargets.apColor[i].Attach(apOld[i]);
            m_tOldTargets.uViewports = static_cast<UINT>(std::size(m_tOldTargets.atViewports));
            m_pContext->RSGetViewports(&m_tOldTargets.uViewports, m_tOldTargets.atViewports);

            ID3D11RenderTargetView* const pColor = tDesc.pColor && *tDesc.pColor ? tDesc.pColor->As<TextureObject>()->pRtv.Get() : nullptr;
            ID3D11RenderTargetView* const apColor[2] = { pColor, tDesc.pColor2 && *tDesc.pColor2 ? tDesc.pColor2->As<TextureObject>()->pRtv.Get() : nullptr };
            ID3D11DepthStencilView* const pDepth = tDesc.pDepth && *tDesc.pDepth ? tDesc.pDepth->As<TextureObject>()->pDsv.Get() : nullptr;
            const D3D11_VIEWPORT          tView = { tDesc.tViewport.fX, tDesc.tViewport.fY, tDesc.tViewport.fWidth, tDesc.tViewport.fHeight, 0.f, 1.f };
            m_pContext->OMSetRenderTargets(apColor[1] ? 2u : pColor ? 1u : 0u, apColor, pDepth);
            m_pContext->RSSetViewports(1, &tView);
            if (pColor && tDesc.oClearColor)
                m_pContext->ClearRenderTargetView(pColor, tDesc.oClearColor->data());
            if (apColor[1] && tDesc.oClearColor2)
                m_pContext->ClearRenderTargetView(apColor[1], tDesc.oClearColor2->data());
            if (pDepth && tDesc.oClearDepth)
                m_pContext->ClearDepthStencilView(pDepth, D3D11_CLEAR_DEPTH, *tDesc.oClearDepth, 0);
        }

        void SetPipeline(const Pipeline& tPipeline) override
        {
            SaveState();
            const PipelineObject* const p = tPipeline.As<PipelineObject>();
            assert(p);
            m_pContext->IASetInputLayout(nullptr);
            m_pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_pContext->VSSetShader(p->pVS.Get(), nullptr, 0);
            m_pContext->PSSetShader(p->pPS.Get(), nullptr, 0);
            m_pContext->OMSetBlendState(p->pBlend.Get(), nullptr, 0xFFFFFFFFu);
            m_pContext->OMSetDepthStencilState(p->pDepth.Get(), 0);
            m_pContext->RSSetState(p->pRaster.Get());
        }

        void SetConstants(std::uint32_t uSlot, const void* pData, size_t uBytes) override
        {
            assert(m_bPass);
            ID3D11Buffer* const p = m_tDevice.Constants(uSlot, uBytes);
            if (const auto [it, bNew] = m_mapOldConstants.try_emplace(uSlot); bNew)
            {
                m_pContext->VSGetConstantBuffers(uSlot, 1, &it->second.first);
                m_pContext->PSGetConstantBuffers(uSlot, 1, &it->second.second);
            }
            m_pContext->UpdateSubresource(p, 0, nullptr, pData, 0, 0);
            m_pContext->VSSetConstantBuffers(uSlot, 1, &p);
            m_pContext->PSSetConstantBuffers(uSlot, 1, &p);
        }
        void SetData(std::uint32_t uSlot, const void* pData, size_t uBytes, std::uint32_t uStride) override
        {
            assert(uBytes <= 65536);
            const BufferObject&      t = m_tDevice.Data(uSlot, uBytes, uStride);
            D3D11_MAPPED_SUBRESOURCE m = {};
            if (t.pBuffer && SUCCEEDED(m_pContext->Map(t.pBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            {
                std::memcpy(m.pData, pData, uBytes);
                m_pContext->Unmap(t.pBuffer.Get(), 0);
            }
            SetView(uSlot, t.pSrv.Get());
        }
        void SetBuffer(std::uint32_t uSlot, const Buffer& tBuffer) override { SetView(uSlot, Srv(tBuffer)); }
        void SetTexture(std::uint32_t uSlot, const Texture& tTexture) override { SetView(uSlot, Srv(tTexture)); }
        void SetSampler(std::uint32_t uSlot, const Sampler& tSampler) override
        {
            assert(m_bPass);
            ID3D11SamplerState* const p = Native(tSampler);
            if (const auto [it, bNew] = m_mapOldSamplers.try_emplace(uSlot); bNew)
            {
                m_pContext->VSGetSamplers(uSlot, 1, &it->second.first);
                m_pContext->PSGetSamplers(uSlot, 1, &it->second.second);
            }
            m_pContext->VSSetSamplers(uSlot, 1, &p);
            m_pContext->PSSetSamplers(uSlot, 1, &p);
        }
        void SetIndexBuffer(const Buffer& tBuffer) override
        {
            SaveState();
            m_pContext->IASetIndexBuffer(Native(tBuffer), DXGI_FORMAT_R32_UINT, 0);
        }
        void Draw(std::uint32_t uVertices, std::uint32_t uInstances) override { m_pContext->DrawInstanced(uVertices, uInstances, 0, 0); }

        void EndPass() override
        {
            assert(m_bPass);
            m_bPass = false;
            // Our views off, the old targets back, then the old views: D3D11 drops a view of a bound target.
            ID3D11ShaderResourceView* const pNone = nullptr;
            for (const auto& [uSlot, t] : m_mapOldViews)
            {
                m_pContext->VSSetShaderResources(uSlot, 1, &pNone);
                m_pContext->PSSetShaderResources(uSlot, 1, &pNone);
            }
            ID3D11RenderTargetView* apColor[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
            for (size_t i = 0; i < std::size(apColor); ++i)
                apColor[i] = m_tOldTargets.apColor[i].Get();
            m_pContext->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, apColor, m_tOldTargets.pDepth.Get());
            m_pContext->RSSetViewports(m_tOldTargets.uViewports, m_tOldTargets.atViewports);
            m_tOldTargets = {};
            for (const auto& [uSlot, t] : m_mapOldConstants)
            {
                m_pContext->VSSetConstantBuffers(uSlot, 1, t.first.GetAddressOf());
                m_pContext->PSSetConstantBuffers(uSlot, 1, t.second.GetAddressOf());
            }
            for (const auto& [uSlot, t] : m_mapOldViews)
            {
                m_pContext->VSSetShaderResources(uSlot, 1, t.first.GetAddressOf());
                m_pContext->PSSetShaderResources(uSlot, 1, t.second.GetAddressOf());
            }
            for (const auto& [uSlot, t] : m_mapOldSamplers)
            {
                m_pContext->VSSetSamplers(uSlot, 1, t.first.GetAddressOf());
                m_pContext->PSSetSamplers(uSlot, 1, t.second.GetAddressOf());
            }
            m_mapOldConstants.clear();
            m_mapOldViews.clear();
            m_mapOldSamplers.clear();
            if (!m_oOldState)
                return;
            const State& t = *m_oOldState;
            m_pContext->IASetInputLayout(t.pLayout.Get());
            m_pContext->IASetPrimitiveTopology(t.eTopology);
            m_pContext->IASetIndexBuffer(t.pIndices.Get(), t.eIndices, t.uIndices);
            m_pContext->VSSetShader(t.pVS.Get(), nullptr, 0);
            m_pContext->PSSetShader(t.pPS.Get(), nullptr, 0);
            m_pContext->OMSetBlendState(t.pBlend.Get(), t.afFactor, t.uMask);
            m_pContext->OMSetDepthStencilState(t.pDepth.Get(), t.uStencil);
            m_pContext->RSSetState(t.pRaster.Get());
            m_oOldState.reset();
        }

        // The immediate context only.
        void Read(const Texture& tTexture, const std::function<void(std::vector<std::uint8_t>)>& fnDone) override
        {
            assert(!m_bPass);
            ComPtr<ID3D11Resource>  pResource;
            ComPtr<ID3D11Texture2D> pTexture, pStage;
            const TextureObject* const p = tTexture.As<TextureObject>();
            if (p && p->pRtv)
                p->pRtv->GetResource(&pResource);
            else if (p && p->pDsv)
                p->pDsv->GetResource(&pResource);
            else if (p && p->pSrv)
                p->pSrv->GetResource(&pResource);
            D3D11_TEXTURE2D_DESC     t = {};
            D3D11_MAPPED_SUBRESOURCE m = {};
            if (pResource && SUCCEEDED(pResource.As(&pTexture)))
                pTexture->GetDesc(&t);
            t.Usage = D3D11_USAGE_STAGING;
            t.BindFlags = t.MiscFlags = 0;
            t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (!pTexture || FAILED(m_tDevice.m_pDevice->CreateTexture2D(&t, nullptr, &pStage)))
                return fnDone({});
            m_pContext->CopyResource(pStage.Get(), pTexture.Get());
            if (FAILED(m_pContext->Map(pStage.Get(), 0, D3D11_MAP_READ, 0, &m)))
                return fnDone({});
            const size_t uRow = t.Width * static_cast<size_t>(t.Format == DXGI_FORMAT_R32G32B32A32_FLOAT ? 16 : t.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4);
            std::vector<std::uint8_t> vecOut(uRow * t.Height);
            for (UINT y = 0; y < t.Height; ++y)
                std::memcpy(&vecOut[y * uRow], static_cast<const std::uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, uRow);
            m_pContext->Unmap(pStage.Get(), 0);
            fnDone(std::move(vecOut));
        }

    private:
        void DrawIndexedInstanced(std::uint32_t uCount, std::uint32_t uFirst, std::uint32_t uInstances) override { m_pContext->DrawIndexedInstanced(uCount, uInstances, uFirst, 0, 0); }

        struct Targets
        {
            ComPtr<ID3D11RenderTargetView> apColor[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
            ComPtr<ID3D11DepthStencilView> pDepth;
            UINT                           uViewports = 0;
            D3D11_VIEWPORT                 atViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
        };
        struct State
        {
            ComPtr<ID3D11InputLayout>       pLayout;
            D3D11_PRIMITIVE_TOPOLOGY        eTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
            ComPtr<ID3D11Buffer>            pIndices;
            DXGI_FORMAT                     eIndices = DXGI_FORMAT_UNKNOWN;
            UINT                            uIndices = 0;
            ComPtr<ID3D11VertexShader>      pVS;
            ComPtr<ID3D11PixelShader>       pPS;
            ComPtr<ID3D11BlendState>        pBlend;
            float                           afFactor[4] = {};
            UINT                            uMask = 0xFFFFFFFFu;
            ComPtr<ID3D11DepthStencilState> pDepth;
            UINT                            uStencil = 0;
            ComPtr<ID3D11RasterizerState>   pRaster;
        };
        template <typename T>
        using OldSlots = std::map<std::uint32_t, std::pair<ComPtr<T>, ComPtr<T>>>; // what the vertex and the pixel stage had

        void SaveState()
        {
            assert(m_bPass);
            if (m_oOldState)
                return;
            State& t = m_oOldState.emplace();
            m_pContext->IAGetInputLayout(&t.pLayout);
            m_pContext->IAGetPrimitiveTopology(&t.eTopology);
            m_pContext->IAGetIndexBuffer(&t.pIndices, &t.eIndices, &t.uIndices);
            m_pContext->VSGetShader(&t.pVS, nullptr, nullptr);
            m_pContext->PSGetShader(&t.pPS, nullptr, nullptr);
            m_pContext->OMGetBlendState(&t.pBlend, t.afFactor, &t.uMask);
            m_pContext->OMGetDepthStencilState(&t.pDepth, &t.uStencil);
            m_pContext->RSGetState(&t.pRaster);
        }
        void SetView(std::uint32_t uSlot, ID3D11ShaderResourceView* p)
        {
            assert(m_bPass);
            if (const auto [it, bNew] = m_mapOldViews.try_emplace(uSlot); bNew)
            {
                m_pContext->VSGetShaderResources(uSlot, 1, &it->second.first);
                m_pContext->PSGetShaderResources(uSlot, 1, &it->second.second);
            }
            m_pContext->VSSetShaderResources(uSlot, 1, &p);
            m_pContext->PSSetShaderResources(uSlot, 1, &p);
        }

        Device&                            m_tDevice;
        ID3D11DeviceContext*               m_pContext;
        bool                               m_bPass = false;
        Targets                            m_tOldTargets;
        std::optional<State>               m_oOldState;
        OldSlots<ID3D11Buffer>             m_mapOldConstants;
        OldSlots<ID3D11ShaderResourceView> m_mapOldViews;
        OldSlots<ID3D11SamplerState>       m_mapOldSamplers;
    };

    inline std::unique_ptr<Rhi::Commands> Device::CreateCommands()
    {
        ComPtr<ID3D11DeviceContext> pContext;
        m_pDevice->GetImmediateContext(&pContext);
        return std::make_unique<Commands>(*this, pContext.Get()); // the device keeps it alive
    }
}
