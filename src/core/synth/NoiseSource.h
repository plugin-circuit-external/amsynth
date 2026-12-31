// Written anew from a specification for this port.
#pragma once

#include <cstdint>

namespace amsynth_random
{

// Linear congruential generator modulo 2^32 (Knuth, The Art of Computer Programming, volume 2, 3.2.1) with the numbers of
// RFC 6716, section 4.2.7.8.6.
struct NoiseSource
{
    std::uint32_t state = 22222;

    // White noise in [-1, 1].
    float next() noexcept
    {
        state = std::uint32_t { 196314165 } * state + std::uint32_t { 907633515 }; // unsigned overflow is the modulo
        return static_cast<float> (state) * 0x1p-31f - 1.0f;
    }
};

} // namespace amsynth_random
