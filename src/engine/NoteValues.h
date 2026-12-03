#pragma once

// Musical choice lists shared by the parameters and the engine (plain C++, no JUCE).
// Every length is in quarter-note beats.

#include <array>

namespace notes
{
template <size_t N>
struct ChoiceList
{
    std::array<const char*, N> names;
    std::array<double, N> beats;
    int defaultIndex;

    static constexpr size_t size() { return N; }
};

// Loops are cut into 1/16-note slices; one step of the sequence plays one slice.
inline constexpr double stepBeats = 0.25;

// How often the chain moves on to the next loop.
inline constexpr ChoiceList<6> switchEvery { { "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars" },
                                             { 0.5, 1.0, 2.0, 4.0, 8.0, 16.0 }, 3 };

// Length of one repeat in a stutter.
inline constexpr ChoiceList<6> repeatRate { { "1/16", "1/32", "1/64", "1/128", "1/24", "1/48" },
                                            { 0.25, 0.125, 0.0625, 0.03125, 1.0 / 6.0, 1.0 / 12.0 }, 1 };
} // namespace notes
