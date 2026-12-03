#pragma once

// Cuts a loop into an even grid and moves each cut back onto a hit that starts
// slightly before it, so no hit loses its attack (plain C++, no JUCE).

#include "engine/Loop.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace engine
{
// Time kept in front of a hit when a cut snaps onto it, so the attack survives the fade-in.
inline constexpr double slicePreRollSeconds = 0.002;

inline std::vector<int> buildSliceStarts (int length, double loopBeats, const std::vector<int>& onsets,
                                          double stepBeats, double sampleRate)
{
    const int numSlices = std::max (1, static_cast<int> (std::lround (loopBeats / stepBeats)));
    const double samplesPerSlice = static_cast<double> (length) / numSlices;
    // Hits up to a 1/64 note before the grid line belong to the slice that starts there.
    const double tolerance = static_cast<double> (length) / loopBeats * 0.0625;
    const int preRoll = static_cast<int> (slicePreRollSeconds * sampleRate);

    std::vector<int> starts (static_cast<size_t> (numSlices) + 1);
    for (int i = 0; i < numSlices; ++i)
    {
        const double grid = i * samplesPerSlice;
        int start = static_cast<int> (std::lround (grid));
        // Latest hit inside [grid - tolerance, grid + preRoll]: a hit just after the grid line is
        // also pulled forward by the pre-roll, so its attack is never inside the fade-in.
        auto it = std::upper_bound (onsets.begin(), onsets.end(), static_cast<int> (grid) + preRoll);
        if (it != onsets.begin())
        {
            const int hit = *std::prev (it);
            if (hit >= grid - tolerance)
                start = std::min (start, hit - preRoll);
        }
        starts[static_cast<size_t> (i)] = std::clamp (start, 0, length - 1);
    }
    starts[0] = 0;
    starts[static_cast<size_t> (numSlices)] = length;
    for (size_t i = 1; i < starts.size(); ++i) // keep strictly increasing
        starts[i] = std::max (starts[i], starts[i - 1] + 1);
    starts.back() = std::max (starts.back(), length);
    return starts;
}

inline void buildSliceMap (Loop& loop)
{
    loop.sliceStarts = buildSliceStarts (loop.length(), loop.beats(), loop.onsets, notes::stepBeats, loop.sampleRate);
}
} // namespace engine
