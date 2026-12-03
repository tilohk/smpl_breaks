#pragma once

// The step grid in beats (plain C++, no JUCE). Stateless: any beat position maps to a
// step, so host loops and jumps land on the right step without extra bookkeeping.

#include <cmath>

namespace engine
{
struct StepGrid
{
    double stepBeats = 0.25;
    double swingBeats = 0.0; // delay of every odd step

    // Swing 0..0.75 delays odd steps by up to 3/8 of a step (2/3 ≈ triplet feel).
    static StepGrid make (double stepBeats, double swing)
    {
        return { stepBeats, swing * 0.5 * stepBeats };
    }

    double stepStart (long long k) const
    {
        return static_cast<double> (k) * stepBeats + ((k & 1) != 0 ? swingBeats : 0.0);
    }

    double stepLength (long long k) const { return stepStart (k + 1) - stepStart (k); }

    // The step that is sounding at `beat`.
    long long stepAt (double beat) const
    {
        auto k = static_cast<long long> (std::floor (beat / stepBeats));
        if (stepStart (k) > beat)
            --k;
        return k;
    }

    // Calls f (k, startBeat) for every step that starts in [b0, b1).
    template <typename F>
    void forEachStepIn (double b0, double b1, F&& f) const
    {
        for (auto k = stepAt (b0); stepStart (k) < b1; ++k)
            if (stepStart (k) >= b0)
                f (k, stepStart (k));
    }
};
} // namespace engine
