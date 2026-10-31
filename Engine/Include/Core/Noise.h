#pragma once

#include <cmath>

namespace Engine
{
    // Lattice value noise. Shared by everything that has to turn a seed into
    // a repeatable scalar field: the procedural texture generator
    // (Texture.cpp) and the game's terrain height map / hazard fields.
    //
    // Header-only and inline on purpose. Each of these is a handful of
    // arithmetic ops, so a DLL call would cost more than the work, and
    // nothing here touches D3D or global state - a caller in another module
    // gets its own copy and identical results.
    //
    // The contract is exactly that: same seed + same coords = same value, in
    // every module and every run. Terrain and the quake-belt field are grown
    // from one seed and have to agree about where the hills are, so they must
    // not drift apart by using two "almost the same" noises.
    namespace Noise
    {
        // Cell coord -> [0, 1). The lattice corner values that ValueNoise
        // interpolates between.
        inline float CornerValue(int x, int z, unsigned int uSeed)
        {
            unsigned int h = static_cast<unsigned int>(x) * 374761393u
                           + static_cast<unsigned int>(z) * 668265263u
                           + uSeed * 2246822519u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= (h >> 16);
            return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
        }

        inline float SmoothStep(float t)
        {
            return t * t * (3.f - 2.f * t);
        }

        // One octave with lattice spacing iPeriod (in the caller's units).
        inline float ValueNoise(float fx, float fz, int iPeriod, unsigned int uSeed)
        {
            const float gx = fx / iPeriod;
            const float gz = fz / iPeriod;
            const int   x0 = static_cast<int>(std::floor(gx));
            const int   z0 = static_cast<int>(std::floor(gz));
            const float tx = SmoothStep(gx - x0);
            const float tz = SmoothStep(gz - z0);

            const float v00 = CornerValue(x0,     z0,     uSeed);
            const float v10 = CornerValue(x0 + 1, z0,     uSeed);
            const float v01 = CornerValue(x0,     z0 + 1, uSeed);
            const float v11 = CornerValue(x0 + 1, z0 + 1, uSeed);

            const float a = v00 + (v10 - v00) * tx;
            const float b = v01 + (v11 - v01) * tx;
            return a + (b - a) * tz;
        }

        // Octave sum on the unit lattice: each octave twice the frequency and
        // half the amplitude of the one before. Result is ~[0, 1).
        inline float Fbm(float fx, float fz, unsigned int uSeed, int iOctaves = 4)
        {
            float fSum  = 0.f;
            float fAmp  = 0.5f;
            float fFreq = 1.f;

            for (int o = 0; o < iOctaves; ++o)
            {
                fSum += fAmp * ValueNoise(fx * fFreq, fz * fFreq, 1,
                                          uSeed + static_cast<unsigned int>(o) * 101u);
                fFreq *= 2.f;
                fAmp  *= 0.5f;
            }

            return fSum;
        }
    }
}
