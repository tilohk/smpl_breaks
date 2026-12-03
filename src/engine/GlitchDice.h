#pragma once

// Per-step glitch decisions (plain C++, no JUCE). Each step rolls its dice once, as a
// hash of the step number: the same position always glitches the same way.

#include "engine/Random.h"

#include <cstdint>

namespace engine
{
struct GlitchParams
{
    float repeat = 0.0f;
    double repeatBeats = 0.125;
    float repeatPitch = 0.0f;  // semitones reached by the last repeat
    float repeatDecay = 0.0f;  // level lost by the last repeat
    float reverse = 0.0f;
    float scramble = 0.0f;
    float skip = 0.0f;
    float tapeStop = 0.0f;
    bool halfTime = false;

    bool any() const
    {
        return repeat > 0.0f || reverse > 0.0f || scramble > 0.0f || skip > 0.0f || tapeStop > 0.0f;
    }
};

struct StepFx
{
    bool scramble = false;
    std::uint64_t scrambleHash = 0; // which slice instead: hash % numSlices
    bool skip = false;
    bool reverse = false;
    bool repeat = false;
    bool tapeStop = false;

    bool changesPlayback() const { return reverse || repeat || tapeStop; }
};

// Order of application: scramble, skip, reverse, then repeat or tape stop.
inline StepFx rollStep (long long step, const GlitchParams& g)
{
    StepFx fx;
    if (! g.any())
        return fx;
    auto chance = [&] (Salt salt, float p) {
        return p > 0.0f && unitOf (hashOf (salt, step)) < static_cast<double> (p);
    };
    if (chance (Salt::scramble, g.scramble))
    {
        fx.scramble = true;
        fx.scrambleHash = hashOf (Salt::scrambleSlice, step);
    }
    fx.skip = chance (Salt::skip, g.skip);
    if (fx.skip)
        return fx;
    fx.reverse = chance (Salt::reverse, g.reverse);
    fx.repeat = chance (Salt::repeat, g.repeat);
    fx.tapeStop = chance (Salt::tapeStop, g.tapeStop);
    if (fx.repeat && fx.tapeStop) // one or the other
        (unitOf (hashOf (Salt::fxTie, step)) < 0.5 ? fx.repeat : fx.tapeStop) = false;
    return fx;
}
} // namespace engine
