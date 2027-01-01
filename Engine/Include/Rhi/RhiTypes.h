#pragma once

// The render layer: one small drawing interface with D3D11 or WebGPU under it, picked at compile time (Rhi.h).
// It follows what the stricter API can do, so there is no way to ask what is bound, and a pass says up front what
// it draws to. Slots are the HLSL register numbers (b, t, s). Only what a moved renderer needs is here; add to
// both backends when the next one needs more.
//
// Nothing here includes d3d11.h, webgpu.h or Core/Macro.h, and the backends are headers only: the engine DLL does
// not know about them, and tests build them without the engine.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Engine::Rhi
{
    enum class Format
    {
        RGBA8,
        RGBA16F,
        RGBA32F,
        D24S8,
        D32F,
        R32F, // WebGPU: only textureLoad reads it (kind "load")
        R8    // not for Commands::Read
    };
    constexpr bool IsDepth(Format eFormat) { return eFormat == Format::D24S8 || eFormat == Format::D32F; }
    constexpr std::uint32_t PixelBytes(Format eFormat) { return eFormat == Format::RGBA32F ? 16u : eFormat == Format::RGBA16F ? 8u : eFormat == Format::R8 ? 1u : 4u; }

    enum class BufferUse
    {
        Structured, // StructuredBuffer, SetBuffer
        Index       // 32 bit, SetIndexBuffer
    };
    enum class DepthTest
    {
        LessEqual, // and writes
        Equal,     // no writes: colors only what an earlier pass left in front
        Less,      // and writes
        None       // the pass has no depth target
    };
    enum class Filter
    {
        Point,
        Linear
    };

    struct TextureDesc
    {
        int    iWidth = 0, iHeight = 0;
        Format eFormat = Format::RGBA8;
        bool   bTarget = false;  // a pass draws to it
        bool   bSampled = true;  // a shader reads it
        int    iMips = 1;        // the pixels hold every mip, the largest first and no gaps
    };
    // Clamped unless bWrap. bCompare: LESS_EQUAL for SampleCmp. D3D11 answers 1 outside the texture; WebGPU has no border, so
    // there the shader has to check (the game's Tools/web/shaders.py adds it).
    struct SamplerDesc
    {
        Filter eFilter = Filter::Point;
        bool   bCompare = false;
        bool   bWrap = false;
    };
    struct Viewport
    {
        float fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;
    };
}
