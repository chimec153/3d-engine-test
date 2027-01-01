#pragma once

// The render layer on D3D12 alone - no D3D11On12. What the D3D11 driver did for us is done here and nowhere else:
//
//   memory     a Commands records one Submission: its command list, what it uploaded and the descriptors it used. All
//              of it is used again only after the GPU passed the submission's fence value.
//   lifetime   a submission holds every object it touched, so a handle may be dropped right after the draw.
//   states     a texture's state is tracked as a whole, all mips together. Buffers start every submission in COMMON
//              (D3D12 puts them back there), so only those that Write can change are tracked.
//   binding    each pipeline's root signature comes from what its shaders read. A slot nothing was set to reads 0.
//
// Create* only queues its upload; the next submission runs it first.

#include "RhiApi.h"

#include <d3d12.h>
#include <d3d12shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace Engine::Rhi::D3D12
{
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    class Commands;

    inline constexpr D3D12_RESOURCE_STATES kReadState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

    // Descriptors the shaders do not see: they are copied from here when something is drawn.
    class CpuHeap
    {
    public:
        CpuHeap(ID3D12Device* pDevice, D3D12_DESCRIPTOR_HEAP_TYPE eType) : m_pDevice(pDevice), m_eType(eType) {}
        D3D12_CPU_DESCRIPTOR_HANDLE Take() // ptr 0: none left
        {
            const std::lock_guard tGuard(m_tLock);
            if (m_vecFree.empty())
            {
                constexpr UINT             kCount = 256;
                D3D12_DESCRIPTOR_HEAP_DESC t = { m_eType, kCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                ComPtr<ID3D12DescriptorHeap> p;
                if (FAILED(m_pDevice->CreateDescriptorHeap(&t, IID_PPV_ARGS(&p))))
                    return {};
                const SIZE_T uStart = p->GetCPUDescriptorHandleForHeapStart().ptr, uStep = m_pDevice->GetDescriptorHandleIncrementSize(m_eType);
                for (UINT i = kCount; i-- > 0;)
                    m_vecFree.push_back({ uStart + i * uStep });
                m_vecHeaps.push_back(std::move(p));
            }
            const D3D12_CPU_DESCRIPTOR_HANDLE t = m_vecFree.back();
            m_vecFree.pop_back();
            return t;
        }
        void Give(D3D12_CPU_DESCRIPTOR_HANDLE t)
        {
            const std::lock_guard tGuard(m_tLock);
            m_vecFree.push_back(t);
        }

    private:
        ComPtr<ID3D12Device>                      m_pDevice;
        D3D12_DESCRIPTOR_HEAP_TYPE                m_eType;
        std::mutex                                m_tLock;
        std::vector<ComPtr<ID3D12DescriptorHeap>> m_vecHeaps;
        std::vector<D3D12_CPU_DESCRIPTOR_HANDLE>  m_vecFree;
    };
    class CpuDescriptor // one of them, for as long as its object lives
    {
    public:
        CpuDescriptor() = default;
        ~CpuDescriptor()
        {
            if (m_t.ptr)
                m_pHeap->Give(m_t);
        }
        CpuDescriptor(const CpuDescriptor&) = delete;
        CpuDescriptor& operator=(const CpuDescriptor&) = delete;
        bool Take(const std::shared_ptr<CpuHeap>& pHeap)
        {
            m_pHeap = pHeap;
            m_t = pHeap->Take();
            return m_t.ptr != 0;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE Get() const { return m_t; }

    private:
        std::shared_ptr<CpuHeap>    m_pHeap;
        D3D12_CPU_DESCRIPTOR_HANDLE m_t = {};
    };

    struct Used : Object
    {
        std::uint64_t uSeen = 0; // the last submission that holds it
    };
    struct BufferObject : Used
    {
        ComPtr<ID3D12Resource> pResource;
        CpuDescriptor          tSrv;
        UINT                   uBytes = 0;
        bool                   bWritten = false; // Write may change it
        D3D12_RESOURCE_STATES  eState = D3D12_RESOURCE_STATE_COMMON; // in submission uState. Only when bWritten
        std::uint64_t          uState = 0;
    };
    struct TextureObject : Used
    {
        ComPtr<ID3D12Resource> pResource;
        CpuDescriptor          tSrv, tRtv, tDsv;
        D3D12_RESOURCE_STATES  eState = D3D12_RESOURCE_STATE_COMMON;
    };
    struct SamplerObject : Object
    {
        std::uint32_t uId = 0; // in Device::m_vecSamplers
    };
    struct Slot // one thing a shader reads
    {
        std::uint32_t                   uRegister = 0;
        D3D12_SHADER_RESOURCE_VIEW_DESC tNothing = {}; // the view that reads 0. Not for constants and samplers
        bool IsBuffer() const { return tNothing.ViewDimension == D3D12_SRV_DIMENSION_BUFFER; }
    };
    struct Reads
    {
        std::vector<Slot> vecConstants, vecViews, vecSamplers;
    };
    struct ShaderObject : Object
    {
        std::vector<char> vecCode;
        Reads             tReads;
    };
    struct PipelineObject : Used
    {
        struct StageTables
        {
            Reads tReads;
            UINT  uConstants = 0, uViews = 0, uSamplers = 0; // root parameters
        };
        ComPtr<ID3D12PipelineState> pState;
        ComPtr<ID3D12RootSignature> pRoot;
        StageTables                 atStages[2];
    };

    struct Formats
    {
        DXGI_FORMAT eTexture, eRead, eTarget;
    };
    inline const Formats& FormatsOf(Format eFormat)
    {
        static constexpr Formats kFormats[] = {
            { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM },
            { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT },
            { DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT },
            { DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT },
            { DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_D32_FLOAT },
            { DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT },
            { DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM },
        };
        return kFormats[static_cast<size_t>(eFormat)];
    }

    inline D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* p, D3D12_RESOURCE_STATES eFrom, D3D12_RESOURCE_STATES eTo)
    {
        D3D12_RESOURCE_BARRIER t = {};
        t.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        t.Transition = { p, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, eFrom, eTo };
        return t;
    }

    inline D3D12_SHADER_RESOURCE_VIEW_DESC StructuredView(UINT64 uFirst, UINT uCount, UINT uStride)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC t = {};
        t.Format = DXGI_FORMAT_UNKNOWN;
        t.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        t.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        t.Buffer = { uFirst, uCount, uStride, D3D12_BUFFER_SRV_FLAG_NONE };
        return t;
    }

    class Device final : public Rhi::Device
    {
    public:
        // pQueue: a direct queue. Both are kept.
        Device(ID3D12Device* pDevice, ID3D12CommandQueue* pQueue)
            : m_pDevice(pDevice), m_pQueue(pQueue), m_pViewHeap(std::make_shared<CpuHeap>(pDevice, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)),
              m_pTargetHeap(std::make_shared<CpuHeap>(pDevice, D3D12_DESCRIPTOR_HEAP_TYPE_RTV)), m_pDepthHeap(std::make_shared<CpuHeap>(pDevice, D3D12_DESCRIPTOR_HEAP_TYPE_DSV))
        {
            Check(pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pFence)));
            const D3D12_DESCRIPTOR_HEAP_DESC t = { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerHeap, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
            Check(pDevice->CreateDescriptorHeap(&t, IID_PPV_ARGS(&m_pSamplerHeap)));
            (void)SamplerId(SamplerOf({ Filter::Linear })); // 0: what D3D11 uses for a slot with no sampler
        }
        ~Device() override
        {
            assert(!m_bRecording);
            WaitFor(m_uFence);
        }

        // The first call that failed, S_OK when none did. Nothing is drawn right after it, so look at it when a picture stays empty.
        HRESULT FirstError() const { return m_hrFirst; }

        Api GetApi() const override { return Api::D3D12; }

        Shader CreateShader(Stage, const void* pCode, size_t uBytes) override
        {
            ComPtr<ID3D12ShaderReflection> p;
            D3D12_SHADER_DESC              t = {};
            if (!Check(D3DReflect(pCode, uBytes, IID_PPV_ARGS(&p))) || !Check(p->GetDesc(&t)))
                return {};
            auto pOut = std::make_shared<ShaderObject>();
            pOut->vecCode.assign(static_cast<const char*>(pCode), static_cast<const char*>(pCode) + uBytes);
            for (UINT i = 0; i < t.BoundResources; ++i)
            {
                D3D12_SHADER_INPUT_BIND_DESC b = {};
                p->GetResourceBindingDesc(i, &b);
                Slot tSlot;
                for (UINT k = 0; k < b.BindCount; ++k)
                {
                    tSlot.uRegister = b.BindPoint + k;
                    if (b.Type == D3D_SIT_CBUFFER)
                        pOut->tReads.vecConstants.push_back(tSlot);
                    else if (b.Type == D3D_SIT_SAMPLER)
                        pOut->tReads.vecSamplers.push_back(tSlot);
                    else if (NothingView(b, tSlot.tNothing))
                        pOut->tReads.vecViews.push_back(tSlot);
                    else
                    {
                        Check(E_NOTIMPL); // writes from a shader, and the kinds of view nobody uses yet
                        return {};
                    }
                }
            }
            return Shader(std::move(pOut));
        }

        Buffer CreateBuffer(BufferUse eUse, const void* pData, size_t uBytes, std::uint32_t uStride) override
        {
            auto pOut = std::make_shared<BufferObject>();
            pOut->uBytes = static_cast<UINT>(uBytes);
            pOut->bWritten = !pData;
            pOut->pResource = MakeBuffer(D3D12_HEAP_TYPE_DEFAULT, uBytes);
            if (!pOut->pResource)
                return {};
            if (eUse == BufferUse::Structured)
            {
                if (!pOut->tSrv.Take(m_pViewHeap))
                    return {};
                const D3D12_SHADER_RESOURCE_VIEW_DESC t = StructuredView(0, static_cast<UINT>(uBytes / uStride), uStride);
                m_pDevice->CreateShaderResourceView(pOut->pResource.Get(), &t, pOut->tSrv.Get());
            }
            if (pData)
            {
                // ponytail: an upload buffer per call. Share pages if streaming chunks shows up in a profile.
                Pending tPending;
                char*   pTo = nullptr;
                tPending.pFrom = MakeUpload(uBytes, pTo);
                if (!tPending.pFrom)
                    return {};
                std::memcpy(pTo, pData, uBytes);
                tPending.pTo = pOut->pResource;
                Queue(std::move(tPending));
            }
            return Buffer(std::move(pOut));
        }

        Texture CreateTexture(const TextureDesc& tDesc, const void* pPixels = nullptr) override
        {
            const Formats&      f = FormatsOf(tDesc.eFormat);
            const bool          bDepth = IsDepth(tDesc.eFormat);
            D3D12_RESOURCE_DESC t = {};
            t.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            t.Width = static_cast<UINT64>(tDesc.iWidth);
            t.Height = static_cast<UINT>(tDesc.iHeight);
            t.DepthOrArraySize = 1;
            t.MipLevels = static_cast<UINT16>(tDesc.iMips);
            t.Format = f.eTexture;
            t.SampleDesc.Count = 1;
            if (tDesc.bTarget)
                t.Flags = bDepth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            if (bDepth && tDesc.bTarget && !tDesc.bSampled)
                t.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
            D3D12_CLEAR_VALUE tClear = {}; // the clear that is fast
            tClear.Format = f.eTarget;
            if (bDepth)
                tClear.DepthStencil.Depth = 1.f;
            auto pOut = std::make_shared<TextureObject>();
            pOut->eState = pPixels ? D3D12_RESOURCE_STATE_COPY_DEST : tDesc.bTarget ? bDepth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET : kReadState;
            const D3D12_HEAP_PROPERTIES tHeap = { D3D12_HEAP_TYPE_DEFAULT };
            if (!Check(m_pDevice->CreateCommittedResource(&tHeap, D3D12_HEAP_FLAG_NONE, &t, pOut->eState, tDesc.bTarget ? &tClear : nullptr, IID_PPV_ARGS(&pOut->pResource))))
                return {};
            if (tDesc.bSampled)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC s = {};
                s.Format = f.eRead;
                s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                s.Texture2D.MipLevels = t.MipLevels;
                if (!pOut->tSrv.Take(m_pViewHeap))
                    return {};
                m_pDevice->CreateShaderResourceView(pOut->pResource.Get(), &s, pOut->tSrv.Get());
            }
            if (tDesc.bTarget && !bDepth)
            {
                if (!pOut->tRtv.Take(m_pTargetHeap))
                    return {};
                m_pDevice->CreateRenderTargetView(pOut->pResource.Get(), nullptr, pOut->tRtv.Get());
            }
            if (tDesc.bTarget && bDepth)
            {
                D3D12_DEPTH_STENCIL_VIEW_DESC d = {};
                d.Format = f.eTarget;
                d.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                if (!pOut->tDsv.Take(m_pDepthHeap))
                    return {};
                m_pDevice->CreateDepthStencilView(pOut->pResource.Get(), &d, pOut->tDsv.Get());
            }
            if (pPixels)
            {
                Pending tPending;
                tPending.vecMips.resize(t.MipLevels);
                std::vector<UINT>   vecRows(t.MipLevels);
                std::vector<UINT64> vecRowBytes(t.MipLevels);
                UINT64              uBytes = 0;
                m_pDevice->GetCopyableFootprints(&t, 0, t.MipLevels, 0, tPending.vecMips.data(), vecRows.data(), vecRowBytes.data(), &uBytes);
                char* pTo = nullptr;
                tPending.pFrom = MakeUpload(uBytes, pTo);
                if (!tPending.pFrom)
                    return {};
                const char* pFrom = static_cast<const char*>(pPixels);
                for (size_t i = 0; i < t.MipLevels; ++i)
                    for (UINT y = 0; y < vecRows[i]; ++y, pFrom += vecRowBytes[i])
                        std::memcpy(pTo + tPending.vecMips[i].Offset + static_cast<UINT64>(y) * tPending.vecMips[i].Footprint.RowPitch, pFrom, static_cast<size_t>(vecRowBytes[i]));
                tPending.pTo = pOut->pResource;
                pOut->eState = kReadState; // the upload leaves it there, and runs before anything that reads this
                Queue(std::move(tPending));
            }
            return Texture(std::move(pOut));
        }

        Sampler CreateSampler(const SamplerDesc& tDesc) override
        {
            auto pOut = std::make_shared<SamplerObject>();
            pOut->uId = SamplerId(SamplerOf(tDesc));
            return Sampler(std::move(pOut));
        }

        Pipeline CreatePipeline(const PipelineDesc& tDesc) override
        {
            const ShaderObject* const apShaders[2] = { tDesc.pVS ? tDesc.pVS->As<ShaderObject>() : nullptr, tDesc.pPS ? tDesc.pPS->As<ShaderObject>() : nullptr };
            if (!apShaders[0] || (!apShaders[1] && tDesc.bColor))
                return {};
            auto pOut = std::make_shared<PipelineObject>();
            pOut->pRoot = MakeRoot(apShaders, *pOut);
            if (!pOut->pRoot)
                return {};
            D3D12_GRAPHICS_PIPELINE_STATE_DESC t = {};
            t.pRootSignature = pOut->pRoot.Get();
            t.VS = { apShaders[0]->vecCode.data(), apShaders[0]->vecCode.size() };
            if (apShaders[1])
                t.PS = { apShaders[1]->vecCode.data(), apShaders[1]->vecCode.size() };
            for (D3D12_RENDER_TARGET_BLEND_DESC& b : t.BlendState.RenderTarget)
                b = { FALSE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL };
            if (tDesc.bBlend)
            {
                D3D12_RENDER_TARGET_BLEND_DESC& b = t.BlendState.RenderTarget[0];
                b.BlendEnable = TRUE;
                b.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            }
            t.SampleMask = 0xFFFFFFFFu;
            t.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            t.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            t.RasterizerState.DepthClipEnable = TRUE;
            t.DepthStencilState.DepthEnable = tDesc.eTest != DepthTest::None;
            t.DepthStencilState.DepthWriteMask = tDesc.eTest == DepthTest::Equal ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL;
            t.DepthStencilState.DepthFunc = tDesc.eTest == DepthTest::Equal ? D3D12_COMPARISON_FUNC_EQUAL : tDesc.eTest == DepthTest::Less ? D3D12_COMPARISON_FUNC_LESS : D3D12_COMPARISON_FUNC_LESS_EQUAL;
            t.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            if (tDesc.bColor)
            {
                t.RTVFormats[t.NumRenderTargets++] = FormatsOf(tDesc.eColor).eTarget;
                if (tDesc.oColor2)
                    t.RTVFormats[t.NumRenderTargets++] = FormatsOf(*tDesc.oColor2).eTarget;
            }
            if (tDesc.eTest != DepthTest::None)
                t.DSVFormat = FormatsOf(tDesc.eDepth).eTarget;
            t.SampleDesc.Count = 1;
            if (!Check(m_pDevice->CreateGraphicsPipelineState(&t, IID_PPV_ARGS(&pOut->pState))))
                return {};
            return Pipeline(std::move(pOut));
        }

        std::unique_ptr<Rhi::Commands> CreateCommands() override;

    private:
        friend class Commands;
        static constexpr UINT kSamplerHeap = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;

        struct Pending // an upload that has not run
        {
            ComPtr<ID3D12Resource>                          pFrom, pTo;
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> vecMips; // empty: a buffer
        };
        struct Page // upload memory
        {
            ComPtr<ID3D12Resource> p;
            char*                  pMapped = nullptr;
            UINT64                 uBytes = 0;
        };
        struct Submission
        {
            ComPtr<ID3D12CommandAllocator>         pAllocator, pUploadAllocator;
            ComPtr<ID3D12GraphicsCommandList>      pList, pUploadList;
            std::vector<Page>                      vecPages; // the last is the one in use
            UINT64                                 uPageUsed = 0;
            ComPtr<ID3D12DescriptorHeap>           pViews;
            UINT                                   uViews = 0, uViewsUsed = 0;
            std::vector<std::shared_ptr<Object>>   vecHeld;
            std::vector<ComPtr<ID3D12Pageable>>    vecOld;
            std::uint64_t                          uSerial = 0;
            UINT64                                 uDone = 0; // the fence value that ends it
        };

        bool Check(HRESULT hr)
        {
            if (FAILED(hr) && SUCCEEDED(m_hrFirst.load()))
                m_hrFirst = hr;
            return SUCCEEDED(hr);
        }
        void WaitFor(UINT64 uValue)
        {
            if (m_pFence && m_pFence->GetCompletedValue() < uValue)
                Check(m_pFence->SetEventOnCompletion(uValue, nullptr)); // no event: waits here
        }

        static bool NothingView(const D3D12_SHADER_INPUT_BIND_DESC& b, D3D12_SHADER_RESOURCE_VIEW_DESC& out)
        {
            if (b.Type == D3D_SIT_STRUCTURED)
            {
                out = StructuredView(0, 1, b.NumSamples); // for a structured buffer that is the stride
                return true;
            }
            if (b.Type != D3D_SIT_TEXTURE)
                return false;
            out = {};
            out.Format = b.ReturnType == D3D_RETURN_TYPE_UINT ? DXGI_FORMAT_R32_UINT : b.ReturnType == D3D_RETURN_TYPE_SINT ? DXGI_FORMAT_R32_SINT : DXGI_FORMAT_R8G8B8A8_UNORM;
            out.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            switch (b.Dimension)
            {
            case D3D_SRV_DIMENSION_BUFFER:
                out.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                out.Buffer.NumElements = 1;
                return true;
            case D3D_SRV_DIMENSION_TEXTURE2D:
                out.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                out.Texture2D.MipLevels = 1;
                return true;
            case D3D_SRV_DIMENSION_TEXTURE2DARRAY:
                out.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                out.Texture2DArray.MipLevels = out.Texture2DArray.ArraySize = 1;
                return true;
            case D3D_SRV_DIMENSION_TEXTURE3D:
                out.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                out.Texture3D.MipLevels = 1;
                return true;
            case D3D_SRV_DIMENSION_TEXTURECUBE:
                out.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                out.TextureCube.MipLevels = 1;
                return true;
            case D3D_SRV_DIMENSION_TEXTURECUBEARRAY:
                out.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                out.TextureCubeArray.MipLevels = out.TextureCubeArray.NumCubes = 1;
                return true;
            default:
                return false;
            }
        }

        ComPtr<ID3D12Resource> MakeBuffer(D3D12_HEAP_TYPE eHeap, UINT64 uBytes)
        {
            const D3D12_HEAP_PROPERTIES tHeap = { eHeap };
            D3D12_RESOURCE_DESC         t = {};
            t.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            t.Width = uBytes;
            t.Height = t.DepthOrArraySize = t.MipLevels = 1;
            t.SampleDesc.Count = 1;
            t.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            const D3D12_RESOURCE_STATES eState = eHeap == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : eHeap == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COMMON;
            ComPtr<ID3D12Resource>      p;
            Check(m_pDevice->CreateCommittedResource(&tHeap, D3D12_HEAP_FLAG_NONE, &t, eState, nullptr, IID_PPV_ARGS(&p)));
            return p;
        }
        ComPtr<ID3D12Resource> MakeUpload(UINT64 uBytes, char*& outMapped)
        {
            ComPtr<ID3D12Resource> p = MakeBuffer(D3D12_HEAP_TYPE_UPLOAD, uBytes);
            const D3D12_RANGE      tNoRead = {};
            void*                  pMapped = nullptr;
            if (!p || !Check(p->Map(0, &tNoRead, &pMapped))) // stays mapped
                return nullptr;
            outMapped = static_cast<char*>(pMapped);
            return p;
        }
        void Queue(Pending&& t)
        {
            const std::lock_guard tGuard(m_tLock);
            m_vecPending.push_back(std::move(t));
        }

        static D3D12_SAMPLER_DESC SamplerOf(const SamplerDesc& tDesc) // the same as the D3D11 backend
        {
            const bool         bLinear = tDesc.eFilter == Filter::Linear;
            D3D12_SAMPLER_DESC t = {};
            t.Filter = bLinear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
            t.AddressU = t.AddressV = t.AddressW = tDesc.bWrap ? D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            t.MaxAnisotropy = 1;
            t.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            t.MinLOD = -D3D12_FLOAT32_MAX;
            t.MaxLOD = D3D12_FLOAT32_MAX;
            if (tDesc.bCompare)
            {
                t.Filter = bLinear ? D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
                t.AddressU = t.AddressV = t.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
                t.BorderColor[0] = 1.f;
                t.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            }
            return t;
        }
        std::uint32_t SamplerId(const D3D12_SAMPLER_DESC& t)
        {
            const std::lock_guard tGuard(m_tLock);
            for (size_t i = 0; i < m_vecSamplers.size(); ++i)
                if (std::memcmp(&m_vecSamplers[i], &t, sizeof(t)) == 0)
                    return static_cast<std::uint32_t>(i);
            m_vecSamplers.push_back(t);
            return static_cast<std::uint32_t>(m_vecSamplers.size() - 1);
        }
        // A table per set of samplers, made once: there are few sets and the heap is small.
        D3D12_GPU_DESCRIPTOR_HANDLE SamplerTable(const std::vector<std::uint32_t>& vecIds)
        {
            const std::lock_guard tGuard(m_tLock);
            const auto [it, bNew] = m_mapSamplerTables.try_emplace(vecIds);
            if (bNew)
            {
                if (m_uSamplersUsed + vecIds.size() > kSamplerHeap)
                {
                    Check(E_OUTOFMEMORY);
                    return m_pSamplerHeap->GetGPUDescriptorHandleForHeapStart();
                }
                const UINT uStep = m_pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
                it->second = { m_pSamplerHeap->GetGPUDescriptorHandleForHeapStart().ptr + static_cast<UINT64>(m_uSamplersUsed) * uStep };
                for (const std::uint32_t uId : vecIds)
                    m_pDevice->CreateSampler(&m_vecSamplers[uId], { m_pSamplerHeap->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(m_uSamplersUsed++) * uStep });
            }
            return it->second;
        }

        // Per stage: a root descriptor for each constant buffer, a table of views, a table of samplers. The two stages
        // do not share tables, so one register may be a buffer to one and a texture to the other.
        ComPtr<ID3D12RootSignature> MakeRoot(const ShaderObject* const (&apShaders)[2], PipelineObject& out)
        {
            std::vector<D3D12_ROOT_PARAMETER>   vecParameters;
            std::vector<D3D12_DESCRIPTOR_RANGE> avecRanges[2][2]; // stage, views or samplers. The parameters point at them
            for (size_t s = 0; s < 2; ++s)
            {
                if (!apShaders[s])
                    continue;
                PipelineObject::StageTables& tStage = out.atStages[s];
                tStage.tReads = apShaders[s]->tReads;
                D3D12_ROOT_PARAMETER tParameter = {};
                tParameter.ShaderVisibility = s == 0 ? D3D12_SHADER_VISIBILITY_VERTEX : D3D12_SHADER_VISIBILITY_PIXEL;
                tStage.uConstants = static_cast<UINT>(vecParameters.size());
                tParameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                for (const Slot& t : tStage.tReads.vecConstants)
                {
                    tParameter.Descriptor = { t.uRegister, 0 };
                    vecParameters.push_back(tParameter);
                }
                tParameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                const auto fnTable = [&](const std::vector<Slot>& vecSlots, D3D12_DESCRIPTOR_RANGE_TYPE eType, std::vector<D3D12_DESCRIPTOR_RANGE>& vecRanges, UINT& outAt) {
                    outAt = static_cast<UINT>(vecParameters.size());
                    if (vecSlots.empty())
                        return;
                    for (const Slot& t : vecSlots)
                        vecRanges.push_back({ eType, 1, t.uRegister, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND });
                    tParameter.DescriptorTable = { static_cast<UINT>(vecRanges.size()), vecRanges.data() };
                    vecParameters.push_back(tParameter);
                };
                fnTable(tStage.tReads.vecViews, D3D12_DESCRIPTOR_RANGE_TYPE_SRV, avecRanges[s][0], tStage.uViews);
                fnTable(tStage.tReads.vecSamplers, D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, avecRanges[s][1], tStage.uSamplers);
            }
            const D3D12_ROOT_SIGNATURE_DESC t = { static_cast<UINT>(vecParameters.size()), vecParameters.data(), 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
            ComPtr<ID3DBlob>                pBlob, pErrors;
            ComPtr<ID3D12RootSignature>     p;
            if (Check(D3D12SerializeRootSignature(&t, D3D_ROOT_SIGNATURE_VERSION_1, &pBlob, &pErrors)))
                Check(m_pDevice->CreateRootSignature(0, pBlob->GetBufferPointer(), pBlob->GetBufferSize(), IID_PPV_ARGS(&p)));
            return p;
        }

        // A submission to record into, its memory empty again. Null when the device is gone.
        std::unique_ptr<Submission> Open()
        {
            constexpr size_t            kMost = 16; // in flight. More only means the GPU is that far behind
            std::unique_ptr<Submission> p;
            if (!m_vecDone.empty() && (m_vecDone.size() >= kMost || m_pFence->GetCompletedValue() >= m_vecDone.front()->uDone)) // oldest first
            {
                p = std::move(m_vecDone.front());
                m_vecDone.erase(m_vecDone.begin());
                WaitFor(p->uDone);
                p->vecHeld.clear();
                p->vecOld.clear();
                if (p->vecPages.size() > 1)
                    p->vecPages.erase(p->vecPages.begin(), p->vecPages.end() - 1); // the last is the biggest
                p->uPageUsed = 0;
                p->uViewsUsed = 0;
                if (!Check(p->pAllocator->Reset()) || !Check(p->pUploadAllocator->Reset()) || !Check(p->pList->Reset(p->pAllocator.Get(), nullptr)))
                    return nullptr;
            }
            else
            {
                p = std::make_unique<Submission>();
                constexpr auto kDirect = D3D12_COMMAND_LIST_TYPE_DIRECT;
                if (!Check(m_pDevice->CreateCommandAllocator(kDirect, IID_PPV_ARGS(&p->pAllocator))) || !Check(m_pDevice->CreateCommandAllocator(kDirect, IID_PPV_ARGS(&p->pUploadAllocator)))
                    || !Check(m_pDevice->CreateCommandList(0, kDirect, p->pAllocator.Get(), nullptr, IID_PPV_ARGS(&p->pList)))
                    || !Check(m_pDevice->CreateCommandList(0, kDirect, p->pUploadAllocator.Get(), nullptr, IID_PPV_ARGS(&p->pUploadList))) || !Check(p->pUploadList->Close()))
                    return nullptr;
            }
            p->uSerial = ++m_uSerial;
            return p;
        }

        void Run(std::unique_ptr<Submission> p)
        {
            std::vector<Pending> vecPending;
            {
                const std::lock_guard tGuard(m_tLock);
                vecPending.swap(m_vecPending);
            }
            // On its own, so that the buffers are back in COMMON before the draws.
            if (!vecPending.empty() && Check(p->pUploadList->Reset(p->pUploadAllocator.Get(), nullptr)))
            {
                std::vector<D3D12_RESOURCE_BARRIER> vecBarriers;
                for (Pending& t : vecPending)
                {
                    if (t.vecMips.empty())
                        p->pUploadList->CopyBufferRegion(t.pTo.Get(), 0, t.pFrom.Get(), 0, t.pFrom->GetDesc().Width);
                    for (UINT i = 0; i < t.vecMips.size(); ++i)
                    {
                        D3D12_TEXTURE_COPY_LOCATION tTo = { t.pTo.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, tFrom = { t.pFrom.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
                        tTo.SubresourceIndex = i;
                        tFrom.PlacedFootprint = t.vecMips[i];
                        p->pUploadList->CopyTextureRegion(&tTo, 0, 0, 0, &tFrom, nullptr);
                    }
                    if (!t.vecMips.empty())
                        vecBarriers.push_back(Transition(t.pTo.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kReadState));
                    p->vecOld.push_back(std::move(t.pFrom));
                    p->vecOld.push_back(std::move(t.pTo));
                }
                if (!vecBarriers.empty())
                    p->pUploadList->ResourceBarrier(static_cast<UINT>(vecBarriers.size()), vecBarriers.data());
                Execute(p->pUploadList.Get());
            }
            Execute(p->pList.Get());
            Check(m_pQueue->Signal(m_pFence.Get(), ++m_uFence));
            p->uDone = m_uFence;
            m_vecDone.push_back(std::move(p));
        }
        void Execute(ID3D12GraphicsCommandList* p)
        {
            if (!Check(p->Close()))
                return;
            ID3D12CommandList* const apLists[] = { p };
            m_pQueue->ExecuteCommandLists(1, apLists);
        }

        ComPtr<ID3D12Device>         m_pDevice;
        ComPtr<ID3D12CommandQueue>   m_pQueue;
        ComPtr<ID3D12Fence>          m_pFence;
        std::shared_ptr<CpuHeap>     m_pViewHeap, m_pTargetHeap, m_pDepthHeap; // the objects hold them too
        ComPtr<ID3D12DescriptorHeap> m_pSamplerHeap;
        std::atomic<HRESULT>         m_hrFirst = S_OK;

        std::mutex                                                         m_tLock; // the next four
        std::vector<Pending>                                               m_vecPending;
        std::vector<D3D12_SAMPLER_DESC>                                    m_vecSamplers;
        std::map<std::vector<std::uint32_t>, D3D12_GPU_DESCRIPTOR_HANDLE>  m_mapSamplerTables;
        UINT                                                               m_uSamplersUsed = 0;

        // The drawing thread's.
        std::vector<std::unique_ptr<Submission>> m_vecDone; // handed over, oldest first
        UINT64                                   m_uFence = 0;
        std::uint64_t                            m_uSerial = 0;
        bool                                     m_bRecording = false;
    };

    class Commands final : public Rhi::Commands
    {
    public:
        explicit Commands(Device& tDevice) : m_tDevice(tDevice)
        {
            assert(!tDevice.m_bRecording); // one at a time
            tDevice.m_bRecording = true;
            Open();
        }
        ~Commands() override
        {
            assert(!m_bPass);
            if (m_p)
                m_tDevice.Run(std::move(m_p));
            m_tDevice.m_bRecording = false;
        }

        void Write(const Buffer& tBuffer, const void* pData, size_t uBytes) override
        {
            assert(!m_bPass);
            BufferObject* const p = tBuffer.As<BufferObject>();
            if (!p || !m_p)
                return;
            assert(p->bWritten && uBytes <= p->uBytes);
            const Copied t = Copy(pData, uBytes, 16);
            if (!t.pResource)
                return;
            Hold(tBuffer, *p);
            Move(*p, D3D12_RESOURCE_STATE_COPY_DEST);
            m_p->pList->CopyBufferRegion(p->pResource.Get(), 0, t.pResource, t.uOffset, uBytes);
        }

        void BeginPass(const PassDesc& tDesc) override
        {
            assert(!m_bPass);
            m_bPass = true;
            m_pPipeline = nullptr;
            m_mapConstants.clear();
            m_mapViews.clear();
            m_mapSamplers.clear();
            m_bIndices = false;
            m_apTargets = {};
            if (!m_p)
                return;
            D3D12_CPU_DESCRIPTOR_HANDLE atColor[2] = {}, tDepth = {};
            UINT                        uColors = 0;
            for (const Texture* const pTexture : { tDesc.pColor, tDesc.pColor2 })
                if (TextureObject* const p = pTexture ? pTexture->As<TextureObject>() : nullptr)
                {
                    Hold(*pTexture, *p);
                    Move(*p, D3D12_RESOURCE_STATE_RENDER_TARGET);
                    m_apTargets[uColors] = p;
                    atColor[uColors++] = p->tRtv.Get();
                }
            if (TextureObject* const p = tDesc.pDepth ? tDesc.pDepth->As<TextureObject>() : nullptr)
            {
                Hold(*tDesc.pDepth, *p);
                Move(*p, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                m_apTargets[2] = p;
                tDepth = p->tDsv.Get();
            }
            Flush();
            ID3D12GraphicsCommandList* const pList = m_p->pList.Get();
            pList->OMSetRenderTargets(uColors, atColor, FALSE, tDepth.ptr ? &tDepth : nullptr);
            const D3D12_VIEWPORT tView = { tDesc.tViewport.fX, tDesc.tViewport.fY, tDesc.tViewport.fWidth, tDesc.tViewport.fHeight, 0.f, 1.f };
            const D3D12_RECT     tAll = { 0, 0, D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION, D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION };
            pList->RSSetViewports(1, &tView);
            pList->RSSetScissorRects(1, &tAll);
            if (uColors > 0 && tDesc.oClearColor)
                pList->ClearRenderTargetView(atColor[0], tDesc.oClearColor->data(), 0, nullptr);
            if (uColors > 1 && tDesc.oClearColor2)
                pList->ClearRenderTargetView(atColor[1], tDesc.oClearColor2->data(), 0, nullptr);
            if (tDepth.ptr && tDesc.oClearDepth)
                pList->ClearDepthStencilView(tDepth, D3D12_CLEAR_FLAG_DEPTH, *tDesc.oClearDepth, 0, 0, nullptr);
        }

        void SetPipeline(const Pipeline& tPipeline) override
        {
            assert(m_bPass);
            PipelineObject* const p = tPipeline.As<PipelineObject>();
            assert(p);
            if (!m_p || p == m_pPipeline)
                return;
            Hold(tPipeline, *p);
            m_pPipeline = p;
            m_p->pList->SetPipelineState(p->pState.Get());
            m_p->pList->SetGraphicsRootSignature(p->pRoot.Get()); // forgets what was bound
            m_bConstants = m_bViews = m_bSamplers = true;
        }
        void SetConstants(std::uint32_t uSlot, const void* pData, size_t uBytes) override
        {
            assert(m_bPass);
            if (const Copied t = Copy(pData, uBytes, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT); t.pResource)
                m_mapConstants[uSlot] = t.uAddress;
            m_bConstants = true;
        }
        void SetData(std::uint32_t uSlot, const void* pData, size_t uBytes, std::uint32_t uStride) override
        {
            assert(m_bPass && uBytes <= 65536);
            const Copied t = Copy(pData, uBytes, uStride); // a view starts at a whole element
            View         tView;
            tView.pRaw = t.pResource;
            tView.tRaw = StructuredView(t.uOffset / uStride, static_cast<UINT>(uBytes / uStride), uStride);
            m_mapViews[uSlot] = tView;
            m_bViews = true;
        }
        void SetBuffer(std::uint32_t uSlot, const Buffer& tBuffer) override
        {
            assert(m_bPass);
            View tView;
            tView.pBuffer = tBuffer.As<BufferObject>();
            if (tView.pBuffer)
                Hold(tBuffer, *tView.pBuffer);
            m_mapViews[uSlot] = tView;
            m_bViews = true;
        }
        void SetTexture(std::uint32_t uSlot, const Texture& tTexture) override
        {
            assert(m_bPass);
            View tView;
            tView.pTexture = tTexture.As<TextureObject>();
            if (tView.pTexture)
                Hold(tTexture, *tView.pTexture);
            m_mapViews[uSlot] = tView;
            m_bViews = true;
        }
        void SetSampler(std::uint32_t uSlot, const Sampler& tSampler) override
        {
            assert(m_bPass);
            m_mapSamplers[uSlot] = tSampler ? tSampler.As<SamplerObject>()->uId : 0;
            m_bSamplers = true;
        }
        void SetIndexBuffer(const Buffer& tBuffer) override
        {
            assert(m_bPass);
            BufferObject* const p = tBuffer.As<BufferObject>();
            m_bIndices = p != nullptr;
            if (!p || !m_p)
                return;
            Hold(tBuffer, *p);
            Move(*p, kReadState | D3D12_RESOURCE_STATE_INDEX_BUFFER);
            const D3D12_INDEX_BUFFER_VIEW t = { p->pResource->GetGPUVirtualAddress(), p->uBytes, DXGI_FORMAT_R32_UINT };
            m_p->pList->IASetIndexBuffer(&t);
        }
        void Draw(std::uint32_t uVertices, std::uint32_t uInstances) override
        {
            if (Bind())
                m_p->pList->DrawInstanced(uVertices, uInstances, 0, 0);
        }
        void EndPass() override
        {
            assert(m_bPass);
            m_bPass = false;
        }

        // Hands over what was recorded so far and waits for the GPU.
        void Read(const Texture& tTexture, const std::function<void(std::vector<std::uint8_t>)>& fnDone) override
        {
            assert(!m_bPass);
            TextureObject* const p = tTexture.As<TextureObject>();
            if (!p || !m_p)
                return fnDone({});
            D3D12_RESOURCE_DESC t = p->pResource->GetDesc();
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT tPlace = {};
            UINT                               uRows = 0;
            UINT64                             uRow = 0, uBytes = 0;
            m_tDevice.m_pDevice->GetCopyableFootprints(&t, 0, 1, 0, &tPlace, &uRows, &uRow, &uBytes);
            const ComPtr<ID3D12Resource> pStage = m_tDevice.MakeBuffer(D3D12_HEAP_TYPE_READBACK, uBytes);
            if (!pStage)
                return fnDone({});
            Hold(tTexture, *p);
            Move(*p, D3D12_RESOURCE_STATE_COPY_SOURCE);
            Flush();
            D3D12_TEXTURE_COPY_LOCATION tTo = { pStage.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, tFrom = { p->pResource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
            tTo.PlacedFootprint = tPlace;
            m_p->pList->CopyTextureRegion(&tTo, 0, 0, 0, &tFrom, nullptr);
            m_p->vecOld.push_back(pStage);
            m_tDevice.Run(std::move(m_p));
            m_tDevice.WaitFor(m_tDevice.m_uFence);
            Open();
            void* pMapped = nullptr;
            if (FAILED(m_tDevice.m_hrFirst.load()) || FAILED(pStage->Map(0, nullptr, &pMapped)))
                return fnDone({});
            std::vector<std::uint8_t> vecOut(static_cast<size_t>(uRow) * uRows);
            for (UINT y = 0; y < uRows; ++y)
                std::memcpy(&vecOut[static_cast<size_t>(y * uRow)], static_cast<const char*>(pMapped) + static_cast<size_t>(y) * tPlace.Footprint.RowPitch, static_cast<size_t>(uRow));
            const D3D12_RANGE tNoWrite = {};
            pStage->Unmap(0, &tNoWrite);
            fnDone(std::move(vecOut));
        }

    private:
        void DrawIndexedInstanced(std::uint32_t uCount, std::uint32_t uFirst, std::uint32_t uInstances) override
        {
            assert(m_bIndices);
            if (m_bIndices && Bind())
                m_p->pList->DrawIndexedInstanced(uCount, uInstances, uFirst, 0, 0);
        }

        struct Copied
        {
            ID3D12Resource*           pResource = nullptr; // null: no memory
            UINT64                    uOffset = 0;
            D3D12_GPU_VIRTUAL_ADDRESS uAddress = 0;
        };
        struct View // what a slot was set to: one of the three, or nothing
        {
            BufferObject*                   pBuffer = nullptr;
            TextureObject*                  pTexture = nullptr;
            ID3D12Resource*                 pRaw = nullptr;
            D3D12_SHADER_RESOURCE_VIEW_DESC tRaw = {};
        };

        void Open()
        {
            m_p = m_tDevice.Open();
            m_uZero = 0;
            if (!m_p)
                return;
            m_p->pList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            SetHeaps();
        }
        void SetHeaps()
        {
            ID3D12DescriptorHeap* const apHeaps[] = { m_tDevice.m_pSamplerHeap.Get(), m_p->pViews.Get() };
            m_p->pList->SetDescriptorHeaps(m_p->pViews ? 2u : 1u, apHeaps);
        }

        void Hold(const Handle& tHandle, Used& t)
        {
            if (!m_p || t.uSeen == m_p->uSerial)
                return;
            t.uSeen = m_p->uSerial;
            m_p->vecHeld.push_back(tHandle.Shared());
        }
        void Move(TextureObject& t, D3D12_RESOURCE_STATES eTo)
        {
            if (t.eState == eTo)
                return;
            m_vecBarriers.push_back(Transition(t.pResource.Get(), t.eState, eTo));
            t.eState = eTo;
        }
        void Move(BufferObject& t, D3D12_RESOURCE_STATES eTo)
        {
            if (!t.bWritten)
                return; // only ever read after its upload: COMMON turns into what the draw needs
            if (t.uState != m_p->uSerial)
            {
                t.uState = m_p->uSerial;
                t.eState = D3D12_RESOURCE_STATE_COMMON;
            }
            if (t.eState != eTo)
            {
                m_vecBarriers.push_back(Transition(t.pResource.Get(), t.eState, eTo));
                t.eState = eTo;
            }
            Flush();
        }
        void Flush()
        {
            if (!m_vecBarriers.empty())
                m_p->pList->ResourceBarrier(static_cast<UINT>(m_vecBarriers.size()), m_vecBarriers.data());
            m_vecBarriers.clear();
        }

        Copied Copy(const void* pData, size_t uBytes, UINT64 uAlign)
        {
            constexpr UINT64 kPage = 1024 * 1024;
            if (!m_p)
                return {};
            UINT64 uAt = (m_p->uPageUsed + uAlign - 1) / uAlign * uAlign;
            if (m_p->vecPages.empty() || uAt + uBytes > m_p->vecPages.back().uBytes)
            {
                Device::Page tPage;
                tPage.uBytes = (std::max)({ kPage, static_cast<UINT64>(uBytes), m_p->vecPages.empty() ? 0 : m_p->vecPages.back().uBytes * 2 });
                tPage.p = m_tDevice.MakeUpload(tPage.uBytes, tPage.pMapped);
                if (!tPage.p)
                    return {};
                m_p->vecPages.push_back(std::move(tPage));
                uAt = 0;
            }
            const Device::Page& tPage = m_p->vecPages.back();
            std::memcpy(tPage.pMapped + uAt, pData, uBytes);
            m_p->uPageUsed = uAt + uBytes;
            return { tPage.p.Get(), uAt, tPage.p->GetGPUVirtualAddress() + uAt };
        }
        D3D12_GPU_VIRTUAL_ADDRESS Zero() // for a constant buffer nothing was set to
        {
            static constexpr std::array<char, 65536> kZero = {}; // as big as one can be
            if (!m_uZero)
                m_uZero = Copy(kZero.data(), kZero.size(), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT).uAddress;
            return m_uZero;
        }

        bool Bind()
        {
            assert(m_bPass && m_pPipeline);
            if (!m_p || !m_pPipeline)
                return false;
            ID3D12GraphicsCommandList* const pList = m_p->pList.Get();
            if (m_bViews)
            {
                UINT uNeed = 0;
                for (const PipelineObject::StageTables& t : m_pPipeline->atStages)
                    uNeed += static_cast<UINT>(t.tReads.vecViews.size());
                if (!RoomForViews(uNeed))
                    return false;
            }
            for (const PipelineObject::StageTables& t : m_pPipeline->atStages)
            {
                if (m_bConstants)
                    for (UINT i = 0; i < t.tReads.vecConstants.size(); ++i)
                    {
                        const auto it = m_mapConstants.find(t.tReads.vecConstants[i].uRegister);
                        pList->SetGraphicsRootConstantBufferView(t.uConstants + i, it == m_mapConstants.end() ? Zero() : it->second);
                    }
                if (m_bViews && !t.tReads.vecViews.empty())
                    BindViews(t);
                if (m_bSamplers && !t.tReads.vecSamplers.empty())
                {
                    m_vecIds.clear();
                    for (const Slot& tSlot : t.tReads.vecSamplers)
                    {
                        const auto it = m_mapSamplers.find(tSlot.uRegister);
                        m_vecIds.push_back(it == m_mapSamplers.end() ? 0 : it->second);
                    }
                    pList->SetGraphicsRootDescriptorTable(t.uSamplers, m_tDevice.SamplerTable(m_vecIds));
                }
            }
            m_bConstants = m_bViews = m_bSamplers = false;
            Flush();
            return true;
        }
        void BindViews(const PipelineObject::StageTables& t)
        {
            ID3D12Device* const pDevice = m_tDevice.m_pDevice.Get();
            const UINT          uStep = pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const UINT64        uAt = static_cast<UINT64>(m_p->uViewsUsed) * uStep;
            D3D12_CPU_DESCRIPTOR_HANDLE tTo = { m_p->pViews->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(uAt) };
            for (const Slot& tSlot : t.tReads.vecViews)
            {
                const auto                  it = m_mapViews.find(tSlot.uRegister);
                const View                  v = it == m_mapViews.end() ? View{} : it->second;
                D3D12_CPU_DESCRIPTOR_HANDLE tFrom = {};
                if (v.pBuffer && tSlot.IsBuffer())
                {
                    Move(*v.pBuffer, kReadState | D3D12_RESOURCE_STATE_INDEX_BUFFER);
                    tFrom = v.pBuffer->tSrv.Get();
                }
                else if (v.pTexture && !tSlot.IsBuffer() && std::ranges::find(m_apTargets, v.pTexture) == m_apTargets.end()) // D3D11 takes off a view of a bound target too
                {
                    Move(*v.pTexture, kReadState);
                    tFrom = v.pTexture->tSrv.Get();
                }
                if (tFrom.ptr)
                    pDevice->CopyDescriptorsSimple(1, tTo, tFrom, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                else if (v.pRaw && tSlot.IsBuffer())
                    pDevice->CreateShaderResourceView(v.pRaw, &v.tRaw, tTo);
                else
                    pDevice->CreateShaderResourceView(nullptr, &tSlot.tNothing, tTo);
                tTo.ptr += uStep;
            }
            m_p->uViewsUsed += static_cast<UINT>(t.tReads.vecViews.size());
            m_p->pList->SetGraphicsRootDescriptorTable(t.uViews, { m_p->pViews->GetGPUDescriptorHandleForHeapStart().ptr + uAt });
        }
        bool RoomForViews(UINT uCount)
        {
            if (m_p->uViewsUsed + uCount <= m_p->uViews)
                return true;
            const D3D12_DESCRIPTOR_HEAP_DESC t = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, (std::max)({ 4096u, m_p->uViews * 2, uCount }), D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
            ComPtr<ID3D12DescriptorHeap>     pNew;
            if (!m_tDevice.Check(m_tDevice.m_pDevice->CreateDescriptorHeap(&t, IID_PPV_ARGS(&pNew))))
                return false;
            if (m_p->pViews)
                m_p->vecOld.push_back(m_p->pViews); // the draws before this one read it
            m_p->pViews = std::move(pNew);
            m_p->uViews = t.NumDescriptors;
            m_p->uViewsUsed = 0;
            SetHeaps();
            m_bSamplers = true; // another heap forgets the tables
            return true;
        }

        Device&                                          m_tDevice;
        std::unique_ptr<Device::Submission>              m_p; // null: the device is gone, and nothing happens any more
        std::vector<D3D12_RESOURCE_BARRIER>              m_vecBarriers;
        D3D12_GPU_VIRTUAL_ADDRESS                        m_uZero = 0;
        bool                                             m_bPass = false;
        // Of the pass. The submission holds what these point at.
        PipelineObject*                                    m_pPipeline = nullptr;
        std::array<const TextureObject*, 3>                m_apTargets = {};
        std::map<std::uint32_t, D3D12_GPU_VIRTUAL_ADDRESS> m_mapConstants;
        std::map<std::uint32_t, View>                      m_mapViews;
        std::map<std::uint32_t, std::uint32_t>             m_mapSamplers;
        std::vector<std::uint32_t>                         m_vecIds;
        bool                                               m_bIndices = false;
        bool                                               m_bConstants = false, m_bViews = false, m_bSamplers = false; // changed since the last draw
    };

    inline std::unique_ptr<Rhi::Commands> Device::CreateCommands()
    {
        return std::make_unique<Commands>(*this);
    }
}
