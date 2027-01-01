#pragma once

// The render layer on Windows: one interface, and D3D11 (RhiD3D11.h) and D3D12 (RhiD3D12.h) each implement it.
// A renderer that draws takes Device& and Commands& and knows neither; who makes the device picks the API.
// The web keeps its own classes of the same names (RhiWebGpu.h), picked at compile time, so the same renderer builds there.
//
// Handles are values and share what they point at. A handle only works with the device that made it: debug builds check.

#include "RhiTypes.h"

#include <cassert>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace Engine::Rhi
{
    enum class Api
    {
        D3D11,
        D3D12
    };
    enum class Stage
    {
        Vertex,
        Pixel
    };

    struct Object // what a backend keeps behind a handle
    {
        Object() = default;
        virtual ~Object() = default;
        Object(const Object&) = delete;
        Object& operator=(const Object&) = delete;
    };
    class Handle
    {
    public:
        Handle() = default;
        explicit Handle(std::shared_ptr<Object> p) : m_p(std::move(p)) {}
        explicit operator bool() const { return m_p != nullptr; }
        // For the backends.
        template <typename T>
        T* As() const
        {
            assert(!m_p || dynamic_cast<T*>(m_p.get())); // made by the other API
            return static_cast<T*>(m_p.get());
        }
        const std::shared_ptr<Object>& Shared() const { return m_p; }

    private:
        std::shared_ptr<Object> m_p;
    };
    class Shader : public Handle
    {
        using Handle::Handle;
    };
    class Buffer : public Handle
    {
        using Handle::Handle;
    };
    class Texture : public Handle
    {
        using Handle::Handle;
    };
    class Sampler : public Handle
    {
        using Handle::Handle;
    };
    class Pipeline : public Handle
    {
        using Handle::Handle;
    };

    // Triangles, no culling.
    struct PipelineDesc
    {
        const Shader* pVS = nullptr;
        const Shader* pPS = nullptr; // may be null when bColor is false
        Format        eColor = Format::RGBA16F; // of the targets it draws to - D3D11 does not look, D3D12 does
        Format        eDepth = Format::D32F;
        bool          bColor = true; // false: depth only
        DepthTest     eTest = DepthTest::LessEqual;
        std::optional<Format> oColor2; // of the second target, when there is one
        bool          bBlend = false; // over what is there by the alpha, which is then stored as it is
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

    // One thread, and one of them at a time per device.
    class Commands
    {
    public:
        Commands() = default;
        virtual ~Commands() = default; // hands over what was recorded
        Commands(const Commands&) = delete;
        Commands& operator=(const Commands&) = delete;

        virtual void Write(const Buffer& tBuffer, const void* pData, size_t uBytes) = 0; // all of the buffer, outside a pass

        // What a pass sets ends with it.
        virtual void BeginPass(const PassDesc& tDesc) = 0;
        virtual void SetPipeline(const Pipeline& tPipeline) = 0;
        // Every slot reaches both shader stages. SetConstants copies: a second call in the same pass or frame does
        // not change what was drawn before it.
        virtual void SetConstants(std::uint32_t uSlot, const void* pData, size_t uBytes) = 0;
        // The same for a structured buffer. Up to 64 KB, what the web backend takes.
        virtual void SetData(std::uint32_t uSlot, const void* pData, size_t uBytes, std::uint32_t uStride) = 0;
        virtual void SetBuffer(std::uint32_t uSlot, const Buffer& tBuffer) = 0;
        virtual void SetTexture(std::uint32_t uSlot, const Texture& tTexture) = 0; // empty: nothing bound, reads 0
        virtual void SetSampler(std::uint32_t uSlot, const Sampler& tSampler) = 0;
        virtual void SetIndexBuffer(const Buffer& tBuffer) = 0;
        void DrawIndexed(std::uint32_t uCount, std::uint32_t uFirst, std::uint32_t uInstances = 1) { DrawIndexedInstanced(uCount, uFirst, uInstances); }
        virtual void Draw(std::uint32_t uVertices, std::uint32_t uInstances) = 0;
        virtual void EndPass() = 0;

        // Rows without gaps. Outside a pass. Here fnDone runs before this returns; on the web, later. Empty: it failed.
        virtual void Read(const Texture& tTexture, const std::function<void(std::vector<std::uint8_t>)>& fnDone) = 0;

    protected:
        virtual void DrawIndexedInstanced(std::uint32_t uCount, std::uint32_t uFirst, std::uint32_t uInstances) = 0; // a virtual function must not have a default argument
    };

    // Create* works from any thread. An empty result means it failed.
    class Device
    {
    public:
        Device() = default;
        virtual ~Device() = default;
        Device(const Device&) = delete; // a copy would make its own constant buffers
        Device& operator=(const Device&) = delete;

        virtual Api GetApi() const = 0;
        virtual Shader CreateShader(Stage eStage, const void* pCode, size_t uBytes) = 0; // what D3DCompile makes (DXBC)
        // pData null: filled later with Commands::Write.
        virtual Buffer CreateBuffer(BufferUse eUse, const void* pData, size_t uBytes, std::uint32_t uStride) = 0;
        virtual Texture CreateTexture(const TextureDesc& tDesc, const void* pPixels = nullptr) = 0;
        virtual Sampler CreateSampler(const SamplerDesc& tDesc) = 0;
        virtual Pipeline CreatePipeline(const PipelineDesc& tDesc) = 0;
        virtual std::unique_ptr<Commands> CreateCommands() = 0;
    };
}
