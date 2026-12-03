#pragma once

// Stateless randomness (plain C++, no JUCE). Every decision is a hash of the musical
// position (and a salt per kind of decision), so the same position always gives the
// same result - bounces match playback.

#include <cstdint>

namespace engine
{
inline std::uint64_t mix64 (std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

// Salts keep independent decisions (chain order, slice mix, each glitch...) uncorrelated.
// (The numbers are fixed so the patterns never change.)
enum class Salt : std::uint64_t
{
    chainRandom = 1,
    sliceMix = 3,
    sliceMixPick = 4,
    scramble = 5,
    scrambleSlice = 6,
    skip = 7,
    reverse = 8,
    repeat = 11,
    tapeStop = 12,
    fxTie = 13,
};

inline std::uint64_t hashOf (Salt salt, long long a, long long b = 0)
{
    auto h = mix64 (static_cast<std::uint64_t> (salt));
    h = mix64 (h ^ static_cast<std::uint64_t> (a));
    return mix64 (h ^ static_cast<std::uint64_t> (b) * 0x9e3779b97f4a7c15ull);
}

// Uniform in [0, 1).
inline double unitOf (std::uint64_t h)
{
    return static_cast<double> (h >> 11) * (1.0 / 9007199254740992.0);
}

inline long long floorDiv (long long a, long long b)
{
    const long long q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

inline long long floorMod (long long a, long long b)
{
    return a - floorDiv (a, b) * b;
}
} // namespace engine
