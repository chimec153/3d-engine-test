#pragma once

// The render layer on WebGPU (Emscripten, --use-port=emdawnwebgpu). Shaders are WGSL made from the game's HLSL by
// its Tools/web/shaders.py: b, t and s registers become bindings 0, 100 and 400 up, all in group 0. That tool also
// lists the bindings each shader reads; one that nobody set gets zeros, as on D3D11.
//
// Mistakes do not come back as empty results here: they reach the device's uncaptured error callback.

#include "RhiTypes.h"

#include <webgpu/webgpu_cpp.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Engine::Rhi
{
    struct Slot
    {
        std::string                strKind; // uniform, storage, float, load (read only with textureLoad), depth, sampler, compare
        wgpu::TextureViewDimension eShape = wgpu::TextureViewDimension::e2D;
        wgpu::ShaderStage          eStages = wgpu::ShaderStage::None;
    };
    using Slots = std::map<std::uint32_t, Slot>;

    class Shader
    {
    public:
        Shader() = default;
        // strWgsl holds one entry point. strSlots is the tool's list: "number kind shape" a line.
        Shader(const wgpu::Device& tDevice, std::string_view strWgsl, const std::string& strSlots)
        {
            wgpu::ShaderSourceWGSL tSource;
            tSource.code = strWgsl;
            wgpu::ShaderModuleDescriptor t;
            t.nextInChain = &tSource;
            m_tModule = tDevice.CreateShaderModule(&t);
            std::istringstream ss(strSlots);
            std::uint32_t      uBinding = 0;
            std::string        strKind, strShape;
            while (ss >> uBinding >> strKind >> strShape)
                m_mapSlots[uBinding] = { strKind, strShape == "2d-array" ? wgpu::TextureViewDimension::e2DArray : strShape == "cube" ? wgpu::TextureViewDimension::Cube
                                                  : strShape == "cube-array" ? wgpu::TextureViewDimension::CubeArray : wgpu::TextureViewDimension::e2D };
        }
        explicit operator bool() const { return m_tModule != nullptr; }

    private:
        friend class Device;
        wgpu::ShaderModule m_tModule;
        Slots              m_mapSlots;
    };

    class Buffer
    {
    public:
        explicit operator bool() const { return m_tBuffer != nullptr; }

    private:
        friend class Device;
        friend class Commands;
        wgpu::Buffer m_tBuffer;
    };

    class Texture
    {
    public:
        // Something made outside this layer that a pass draws to, such as the canvas.
        static Texture Wrap(const wgpu::Texture& tTexture, Format eFormat)
        {
            Texture t;
            t.m_tTexture = tTexture;
            t.m_tTarget = tTexture.CreateView();
            t.m_eFormat = eFormat;
            return t;
        }
        explicit operator bool() const { return m_tTexture != nullptr; }

    private:
        friend class Device;
        friend class Commands;
        wgpu::Texture     m_tTexture;
        wgpu::TextureView m_tRead, m_tTarget;
        Format            m_eFormat = Format::RGBA8;
    };

    class Sampler
    {
    public:
        explicit operator bool() const { return m_tState != nullptr; }

    private:
        friend class Device;
        friend class Commands;
        wgpu::Sampler m_tState;
    };

    // Triangles, no culling.
    struct PipelineDesc
    {
        const Shader* pVS = nullptr;
        const Shader* pPS = nullptr; // may be null when bColor is false
        Format        eColor = Format::RGBA16F; // of the targets it draws to
        Format        eDepth = Format::D32F;
        bool          bColor = true; // false: depth only
        DepthTest     eTest = DepthTest::LessEqual;
        std::optional<Format> oColor2; // of the second target, when there is one
        bool          bBlend = false; // over what is there by the alpha, which is then stored as it is
    };
    class Pipeline
    {
    public:
        explicit operator bool() const { return m_pPipeline != nullptr; }

    private:
        friend class Device;
        friend class Commands;
        std::shared_ptr<wgpu::RenderPipeline> m_pPipeline; // empty inside: still being made (Device::fnPipelineFailed)
        wgpu::BindGroupLayout m_tLayout;
        Slots                 m_mapSlots;
    };

    struct PassDesc
    {
        const Texture*                      pColor = nullptr;
        const Texture*                      pDepth = nullptr;
        std::optional<std::array<float, 4>> oClearColor; // empty: draw over what is there
        std::optional<float>                oClearDepth;
        Viewport                            tViewport;
        const Texture*                      pColor2 = nullptr; // a second target, next to pColor
        std::optional<std::array<float, 4>> oClearColor2;
    };

    class Device
    {
    public:
        explicit Device(const wgpu::Device& tDevice) : m_tDevice(tDevice)
        {
            // What unset bindings read. 1024 bytes hold one element of any structure the shaders use.
            wgpu::BufferDescriptor tBuffer;
            tBuffer.size = 1024;
            tBuffer.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::Storage;
            m_tZeroBuffer = m_tDevice.CreateBuffer(&tBuffer);
            wgpu::TextureDescriptor tTexture;
            tTexture.size = { 1, 1, 6 };
            tTexture.usage = wgpu::TextureUsage::TextureBinding;
            tTexture.format = wgpu::TextureFormat::RGBA8Unorm;
            m_tZeroColor = m_tDevice.CreateTexture(&tTexture);
            tTexture.format = wgpu::TextureFormat::Depth32Float;
            m_tZeroDepth = m_tDevice.CreateTexture(&tTexture);
            m_tAnySampler = CreateSampler({ Filter::Linear, false });
            m_tAnyCompare = CreateSampler({ Filter::Linear, true });
        }

        Device(const Device&) = delete; // a copy would hand out the same places for constants
        Device& operator=(const Device&) = delete;

        // pData null: filled later with Commands::Write.
        Buffer CreateBuffer(BufferUse eUse, const void* pData, size_t uBytes, std::uint32_t)
        {
            wgpu::BufferDescriptor t;
            t.size = (uBytes + 3) / 4 * 4;
            t.usage = wgpu::BufferUsage::CopyDst | (eUse == BufferUse::Structured ? wgpu::BufferUsage::Storage : wgpu::BufferUsage::Index);
            Buffer tOut;
            tOut.m_tBuffer = m_tDevice.CreateBuffer(&t);
            if (pData)
                m_tDevice.GetQueue().WriteBuffer(tOut.m_tBuffer, 0, pData, uBytes);
            return tOut;
        }

        Texture CreateTexture(const TextureDesc& tDesc, const void* pPixels = nullptr)
        {
            const std::uint32_t     uWidth = static_cast<std::uint32_t>(tDesc.iWidth), uHeight = static_cast<std::uint32_t>(tDesc.iHeight);
            wgpu::TextureDescriptor t;
            t.size = { uWidth, uHeight, 1 };
            t.mipLevelCount = static_cast<std::uint32_t>(tDesc.iMips);
            t.format = Native(tDesc.eFormat);
            t.usage = wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst | (tDesc.bTarget ? wgpu::TextureUsage::RenderAttachment : wgpu::TextureUsage::None)
                | (tDesc.bSampled ? wgpu::TextureUsage::TextureBinding : wgpu::TextureUsage::None);
            Texture tOut;
            tOut.m_eFormat = tDesc.eFormat;
            tOut.m_tTexture = m_tDevice.CreateTexture(&t);
            if (tDesc.bTarget)
                tOut.m_tTarget = tOut.m_tTexture.CreateView();
            if (tDesc.bSampled)
            {
                wgpu::TextureViewDescriptor tView;
                tView.aspect = IsDepth(tDesc.eFormat) ? wgpu::TextureAspect::DepthOnly : wgpu::TextureAspect::All;
                tOut.m_tRead = tOut.m_tTexture.CreateView(&tView);
            }
            const std::uint8_t* pMip = static_cast<const std::uint8_t*>(pPixels);
            for (std::uint32_t i = 0; pPixels && i < t.mipLevelCount; ++i)
            {
                const wgpu::Extent3D       tSize = { std::max(uWidth >> i, 1u), std::max(uHeight >> i, 1u), 1 };
                wgpu::TexelCopyTextureInfo tTo;
                tTo.texture = tOut.m_tTexture;
                tTo.mipLevel = i;
                wgpu::TexelCopyBufferLayout tRows;
                tRows.bytesPerRow = tSize.width * PixelBytes(tDesc.eFormat);
                tRows.rowsPerImage = tSize.height;
                const size_t uBytes = static_cast<size_t>(tRows.bytesPerRow) * tSize.height;
                m_tDevice.GetQueue().WriteTexture(&tTo, pMip, uBytes, &tRows, &tSize);
                pMip += uBytes;
            }
            return tOut;
        }

        Sampler CreateSampler(const SamplerDesc& tDesc)
        {
            wgpu::SamplerDescriptor t; // clamped
            t.magFilter = t.minFilter = tDesc.eFilter == Filter::Linear ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
            t.mipmapFilter = tDesc.eFilter == Filter::Linear && !tDesc.bCompare ? wgpu::MipmapFilterMode::Linear : wgpu::MipmapFilterMode::Nearest;
            if (tDesc.bWrap)
                t.addressModeU = t.addressModeV = t.addressModeW = wgpu::AddressMode::Repeat;
            if (tDesc.bCompare)
                t.compare = wgpu::CompareFunction::LessEqual;
            Sampler tOut;
            tOut.m_tState = m_tDevice.CreateSampler(&t);
            return tOut;
        }

        // Set: pipelines are made at the same time in the background, which starts a page seconds sooner, and this hears of one that could not be made.
        // Draws with a pipeline that is not there yet are left out - Busy() says whether there is one.
        std::function<void(const std::string&)> fnPipelineFailed;
        bool Busy() const { return *m_pMaking > 0; }

        Pipeline CreatePipeline(const PipelineDesc& tDesc)
        {
            Pipeline tOut;
            if (!tDesc.pVS || !*tDesc.pVS || (tDesc.pPS ? !*tDesc.pPS : tDesc.bColor))
                return tOut;
            for (const auto& [pShader, eStage] : { std::pair(tDesc.pVS, wgpu::ShaderStage::Vertex), std::pair(tDesc.pPS, wgpu::ShaderStage::Fragment) })
                for (const auto& [uBinding, tSlot] : pShader ? pShader->m_mapSlots : Slots{})
                {
                    Slot& t = tOut.m_mapSlots.try_emplace(uBinding, tSlot).first->second;
                    assert(t.strKind == tSlot.strKind && t.eShape == tSlot.eShape);
                    t.eStages |= eStage;
                }
            std::vector<wgpu::BindGroupLayoutEntry> vecEntries;
            for (const auto& [uBinding, tSlot] : tOut.m_mapSlots)
            {
                wgpu::BindGroupLayoutEntry& t = vecEntries.emplace_back();
                t.binding = uBinding;
                t.visibility = tSlot.eStages;
                if (tSlot.strKind == "uniform")
                    t.buffer.type = wgpu::BufferBindingType::Uniform;
                else if (tSlot.strKind == "storage")
                    t.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
                else if (tSlot.strKind == "sampler" || tSlot.strKind == "compare")
                    t.sampler.type = tSlot.strKind == "compare" ? wgpu::SamplerBindingType::Comparison : wgpu::SamplerBindingType::Filtering;
                else
                {
                    t.texture.sampleType = tSlot.strKind == "depth" ? wgpu::TextureSampleType::Depth
                        : tSlot.strKind == "load" ? wgpu::TextureSampleType::UnfilterableFloat : wgpu::TextureSampleType::Float;
                    t.texture.viewDimension = tSlot.eShape;
                }
            }
            wgpu::BindGroupLayoutDescriptor tGroup;
            tGroup.entryCount = vecEntries.size();
            tGroup.entries = vecEntries.data();
            tOut.m_tLayout = m_tDevice.CreateBindGroupLayout(&tGroup);
            wgpu::PipelineLayoutDescriptor tLayout;
            tLayout.bindGroupLayoutCount = 1;
            tLayout.bindGroupLayouts = &tOut.m_tLayout;

            wgpu::DepthStencilState tDepth;
            tDepth.format = Native(tDesc.eDepth);
            tDepth.depthWriteEnabled = tDesc.eTest != DepthTest::Equal;
            tDepth.depthCompare = tDesc.eTest == DepthTest::Equal ? wgpu::CompareFunction::Equal : tDesc.eTest == DepthTest::Less ? wgpu::CompareFunction::Less : wgpu::CompareFunction::LessEqual;
            wgpu::ColorTargetState atColor[2];
            atColor[0].format = Native(tDesc.eColor);
            atColor[1].format = Native(tDesc.oColor2.value_or(tDesc.eColor));
            wgpu::BlendState tBlend;
            tBlend.color = { wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha };
            atColor[0].blend = tDesc.bBlend ? &tBlend : nullptr;
            wgpu::FragmentState tFragment;
            tFragment.module = tDesc.pPS ? tDesc.pPS->m_tModule : nullptr;
            tFragment.targetCount = !tDesc.bColor ? 0 : tDesc.oColor2 ? 2 : 1;
            tFragment.targets = tDesc.bColor ? atColor : nullptr;
            wgpu::RenderPipelineDescriptor t;
            t.layout = m_tDevice.CreatePipelineLayout(&tLayout);
            t.vertex.module = tDesc.pVS->m_tModule;
            t.fragment = tDesc.pPS ? &tFragment : nullptr;
            t.depthStencil = tDesc.eTest == DepthTest::None ? nullptr : &tDepth;
            tOut.m_pPipeline = std::make_shared<wgpu::RenderPipeline>();
            if (!fnPipelineFailed)
            {
                *tOut.m_pPipeline = m_tDevice.CreateRenderPipeline(&t);
                return tOut;
            }
            ++*m_pMaking;
            m_tDevice.CreateRenderPipelineAsync(&t, wgpu::CallbackMode::AllowSpontaneous,
                                                [pMade = tOut.m_pPipeline, pMaking = m_pMaking, fnFailed = fnPipelineFailed](wgpu::CreatePipelineAsyncStatus eStatus, wgpu::RenderPipeline tPipeline, wgpu::StringView strWhy) {
                                                    --*pMaking;
                                                    *pMade = std::move(tPipeline);
                                                    if (eStatus != wgpu::CreatePipelineAsyncStatus::Success && eStatus != wgpu::CreatePipelineAsyncStatus::CallbackCancelled)
                                                        fnFailed(std::string(strWhy.data, strWhy.length));
                                                });
            return tOut;
        }

    private:
        friend class Commands;
        std::shared_ptr<int> m_pMaking = std::make_shared<int>(0);
        static constexpr std::uint64_t kConstantBytes = 65536, kConstantAlign = 256;

        static wgpu::TextureFormat Native(Format eFormat)
        {
            static constexpr wgpu::TextureFormat kFormats[] = { wgpu::TextureFormat::RGBA8Unorm, wgpu::TextureFormat::RGBA16Float, wgpu::TextureFormat::RGBA32Float,
                                                                wgpu::TextureFormat::Depth24PlusStencil8, wgpu::TextureFormat::Depth32Float, wgpu::TextureFormat::R32Float, wgpu::TextureFormat::R8Unorm };
            return kFormats[static_cast<size_t>(eFormat)];
        }

        // Every call gets its own place, because all queue writes land before the submitted draws. A full buffer is
        // swapped for a new one; the draws that use the old one keep it alive.
        wgpu::BindGroupEntry Constants(const void* pData, size_t uBytes)
        {
            assert(uBytes <= kConstantBytes);
            if (!m_tConstants || m_uConstants + uBytes > kConstantBytes)
            {
                wgpu::BufferDescriptor t;
                t.size = kConstantBytes;
                t.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst; // SetData too
                m_tConstants = m_tDevice.CreateBuffer(&t);
                m_uConstants = 0;
            }
            m_tDevice.GetQueue().WriteBuffer(m_tConstants, m_uConstants, pData, uBytes);
            wgpu::BindGroupEntry tOut;
            tOut.buffer = m_tConstants;
            tOut.offset = m_uConstants;
            tOut.size = uBytes;
            m_uConstants += (uBytes + kConstantAlign - 1) / kConstantAlign * kConstantAlign;
            return tOut;
        }

        wgpu::BindGroupEntry Zero(const Slot& tSlot) const
        {
            wgpu::BindGroupEntry t;
            if (tSlot.strKind == "uniform" || tSlot.strKind == "storage")
                t.buffer = m_tZeroBuffer;
            else if (tSlot.strKind == "sampler" || tSlot.strKind == "compare")
                t.sampler = (tSlot.strKind == "compare" ? m_tAnyCompare : m_tAnySampler).m_tState;
            else
            {
                wgpu::TextureViewDescriptor tView;
                tView.dimension = tSlot.eShape;
                tView.arrayLayerCount = tSlot.eShape == wgpu::TextureViewDimension::e2D ? 1 : 6;
                t.textureView = (tSlot.strKind == "depth" ? m_tZeroDepth : m_tZeroColor).CreateView(&tView);
            }
            return t;
        }

        wgpu::Device  m_tDevice;
        wgpu::Buffer  m_tZeroBuffer, m_tConstants;
        std::uint64_t m_uConstants = 0;
        wgpu::Texture m_tZeroColor, m_tZeroDepth;
        Sampler       m_tAnySampler, m_tAnyCompare;
    };

    // What is recorded goes to the GPU in Submit, at the latest when this is destroyed. One at a time per device.
    class Commands
    {
    public:
        explicit Commands(Device& tDevice) : m_tDevice(tDevice) {}
        ~Commands() { Submit(); }
        Commands(const Commands&) = delete;
        Commands& operator=(const Commands&) = delete;

        void Write(const Buffer& tBuffer, const void* pData, size_t uBytes) // all of the buffer, outside a pass
        {
            Submit(); // a queue write would reach the draws recorded before it too
            m_tDevice.m_tDevice.GetQueue().WriteBuffer(tBuffer.m_tBuffer, 0, pData, uBytes);
        }

        // All of it, outside a pass. The same size and format.
        void Copy(const Texture& tFrom, const Texture& tTo)
        {
            assert(!m_tPass);
            wgpu::TexelCopyTextureInfo tSource, tTarget;
            tSource.texture = tFrom.m_tTexture;
            tTarget.texture = tTo.m_tTexture;
            const wgpu::Extent3D tSize = { tFrom.m_tTexture.GetWidth(), tFrom.m_tTexture.GetHeight(), 1 };
            Encoder().CopyTextureToTexture(&tSource, &tTarget, &tSize);
        }

        void BeginPass(const PassDesc& tDesc)
        {
            assert(!m_tPass);
            wgpu::RenderPassColorAttachment atColor[2];
            size_t                          uColors = 0;
            for (const auto& [pTarget, oClear] : { std::pair(tDesc.pColor, tDesc.oClearColor), std::pair(tDesc.pColor2, tDesc.oClearColor2) })
            {
                if (!pTarget)
                    break;
                wgpu::RenderPassColorAttachment& tColor = atColor[uColors++];
                tColor.view = pTarget->m_tTarget;
                tColor.loadOp = oClear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
                tColor.storeOp = wgpu::StoreOp::Store;
                if (oClear)
                    tColor.clearValue = { (*oClear)[0], (*oClear)[1], (*oClear)[2], (*oClear)[3] };
            }
            wgpu::RenderPassDepthStencilAttachment tDepth;
            if (tDesc.pDepth)
            {
                tDepth.view = tDesc.pDepth->m_tTarget;
                tDepth.depthLoadOp = tDesc.oClearDepth ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
                tDepth.depthStoreOp = wgpu::StoreOp::Store;
                tDepth.depthClearValue = tDesc.oClearDepth.value_or(1.f);
                if (tDesc.pDepth->m_eFormat == Format::D24S8)
                {
                    tDepth.stencilLoadOp = wgpu::LoadOp::Load;
                    tDepth.stencilStoreOp = wgpu::StoreOp::Store;
                }
            }
            wgpu::RenderPassDescriptor t;
            t.colorAttachmentCount = uColors;
            t.colorAttachments = uColors ? atColor : nullptr;
            t.depthStencilAttachment = tDesc.pDepth ? &tDepth : nullptr;
            m_tPass = Encoder().BeginRenderPass(&t);
            m_tPass.SetViewport(tDesc.tViewport.fX, tDesc.tViewport.fY, tDesc.tViewport.fWidth, tDesc.tViewport.fHeight, 0.f, 1.f);
        }

        void SetPipeline(const Pipeline& tPipeline)
        {
            assert(m_tPass);
            m_tPipeline = tPipeline;
            if (tPipeline && *tPipeline.m_pPipeline)
                m_tPass.SetPipeline(*tPipeline.m_pPipeline);
        }

        // SetConstants copies: a second call in the same pass or frame does not change what was drawn before it.
        void SetConstants(std::uint32_t uSlot, const void* pData, size_t uBytes) { m_mapBound[uSlot] = m_tDevice.Constants(pData, uBytes); }
        // The same for a structured buffer. Up to 64 KB.
        void SetData(std::uint32_t uSlot, const void* pData, size_t uBytes, std::uint32_t) { m_mapBound[kTextures + uSlot] = m_tDevice.Constants(pData, uBytes); }
        void SetBuffer(std::uint32_t uSlot, const Buffer& tBuffer)
        {
            wgpu::BindGroupEntry t;
            t.buffer = tBuffer.m_tBuffer;
            Bind(kTextures + uSlot, t, static_cast<bool>(tBuffer));
        }
        void SetTexture(std::uint32_t uSlot, const Texture& tTexture) // empty: nothing bound, reads 0
        {
            wgpu::BindGroupEntry t;
            t.textureView = tTexture.m_tRead;
            Bind(kTextures + uSlot, t, tTexture.m_tRead != nullptr);
        }
        void SetSampler(std::uint32_t uSlot, const Sampler& tSampler)
        {
            wgpu::BindGroupEntry t;
            t.sampler = tSampler.m_tState;
            Bind(kSamplers + uSlot, t, static_cast<bool>(tSampler));
        }
        void SetIndexBuffer(const Buffer& tBuffer) { m_tPass.SetIndexBuffer(tBuffer.m_tBuffer, wgpu::IndexFormat::Uint32); }

        void DrawIndexed(std::uint32_t uCount, std::uint32_t uFirst, std::uint32_t uInstances = 1)
        {
            if (BindGroup())
                m_tPass.DrawIndexed(uCount, uInstances, uFirst);
        }
        void Draw(std::uint32_t uVertices, std::uint32_t uInstances)
        {
            if (BindGroup())
                m_tPass.Draw(uVertices, uInstances);
        }

        void EndPass()
        {
            assert(m_tPass);
            m_tPass.End();
            m_tPass = nullptr;
            m_tPipeline = {};
            m_mapBound.clear();
        }

        void Submit()
        {
            assert(!m_tPass);
            if (!m_tEncoder)
                return;
            const wgpu::CommandBuffer t = m_tEncoder.Finish();
            m_tDevice.m_tDevice.GetQueue().Submit(1, &t);
            m_tEncoder = nullptr;
            m_tDevice.m_uConstants = 0; // later writes come after these draws
        }

        // Rows without gaps, later: from the browser's event loop. Empty if it failed. Not for D24S8.
        void Read(const Texture& tTexture, std::function<void(std::vector<std::uint8_t>)> fnDone)
        {
            if (tTexture.m_eFormat == Format::D24S8)
                return fnDone({});
            const std::uint32_t    uWidth = tTexture.m_tTexture.GetWidth(), uHeight = tTexture.m_tTexture.GetHeight();
            const size_t           uRow = static_cast<size_t>(uWidth) * PixelBytes(tTexture.m_eFormat), uPitch = (uRow + 255) / 256 * 256;
            wgpu::BufferDescriptor tBuffer;
            tBuffer.size = uPitch * uHeight;
            tBuffer.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
            const wgpu::Buffer         tStage = m_tDevice.m_tDevice.CreateBuffer(&tBuffer);
            wgpu::TexelCopyTextureInfo tFrom;
            tFrom.texture = tTexture.m_tTexture;
            wgpu::TexelCopyBufferInfo tTo;
            tTo.buffer = tStage;
            tTo.layout.bytesPerRow = static_cast<std::uint32_t>(uPitch);
            tTo.layout.rowsPerImage = uHeight;
            const wgpu::Extent3D tSize = { uWidth, uHeight, 1 };
            Encoder().CopyTextureToBuffer(&tFrom, &tTo, &tSize);
            Submit();
            tStage.MapAsync(wgpu::MapMode::Read, 0, tBuffer.size, wgpu::CallbackMode::AllowSpontaneous,
                            [tStage, uRow, uPitch, uHeight, fnDone = std::move(fnDone)](wgpu::MapAsyncStatus eStatus, wgpu::StringView) {
                                const auto* p = eStatus == wgpu::MapAsyncStatus::Success ? static_cast<const std::uint8_t*>(tStage.GetConstMappedRange()) : nullptr;
                                std::vector<std::uint8_t> vecOut(p ? uRow * uHeight : 0);
                                for (size_t y = 0; p && y < uHeight; ++y)
                                    std::memcpy(&vecOut[y * uRow], p + y * uPitch, uRow);
                                fnDone(std::move(vecOut));
                            });
        }

    private:
        static constexpr std::uint32_t kTextures = 100, kSamplers = 400; // Tools/web/shaders.py SHIFT

        wgpu::CommandEncoder& Encoder()
        {
            if (!m_tEncoder)
                m_tEncoder = m_tDevice.m_tDevice.CreateCommandEncoder();
            return m_tEncoder;
        }
        // ponytail: a new bind group for every draw. Keep them by contents when a renderer draws hundreds of times.
        bool BindGroup() // false: the pipeline is still being made
        {
            assert(m_tPass && m_tPipeline);
            if (!*m_tPipeline.m_pPipeline)
                return false;
            std::vector<wgpu::BindGroupEntry> vecEntries;
            for (const auto& [uBinding, tSlot] : m_tPipeline.m_mapSlots)
            {
                const auto it = m_mapBound.find(uBinding);
                vecEntries.push_back(it == m_mapBound.end() ? m_tDevice.Zero(tSlot) : it->second);
                vecEntries.back().binding = uBinding;
            }
            wgpu::BindGroupDescriptor t;
            t.layout = m_tPipeline.m_tLayout;
            t.entryCount = vecEntries.size();
            t.entries = vecEntries.data();
            m_tPass.SetBindGroup(0, m_tDevice.m_tDevice.CreateBindGroup(&t));
            return true;
        }
        void Bind(std::uint32_t uBinding, const wgpu::BindGroupEntry& t, bool bAny)
        {
            assert(m_tPass);
            if (bAny)
                m_mapBound[uBinding] = t;
            else
                m_mapBound.erase(uBinding);
        }

        Device&                                       m_tDevice;
        wgpu::CommandEncoder                          m_tEncoder;
        wgpu::RenderPassEncoder                       m_tPass;
        Pipeline                                      m_tPipeline;
        std::map<std::uint32_t, wgpu::BindGroupEntry> m_mapBound;
    };
}
