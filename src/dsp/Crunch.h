#pragma once

// Sampler-style degradation (plain C++, no JUCE): bit-depth reduction and
// sample-and-hold rate reduction. No anti-aliasing on purpose - the aliasing is the
// SP-1200 / S950 grit.

#include <cmath>

namespace dsp
{
class Crunch
{
public:
    static constexpr float bitsOff = 15.95f;     // at or above: no bit reduction
    static constexpr float rateOff = 44000.0f;   // at or above: no rate reduction

    void prepare (double sr)
    {
        sampleRate = sr;
        reset();
    }

    void reset()
    {
        phase = 1.0;
        held[0] = held[1] = 0.0f;
    }

    // bits 4..16, rateHz 2000..44100. right may be null.
    void process (float* left, float* right, int n, float bits, float rateHz)
    {
        const bool doBits = bits < bitsOff;
        const bool doRate = rateHz < rateOff && rateHz < sampleRate;
        if (! doBits && ! doRate)
            return;
        // levels per unit: 2^(bits-1), continuous so the knob moves smoothly
        const float levels = std::pow (2.0f, bits - 1.0f);
        const double step = rateHz / sampleRate;
        for (int i = 0; i < n; ++i)
        {
            if (doRate)
            {
                phase += step;
                if (phase >= 1.0)
                {
                    phase -= std::floor (phase);
                    held[0] = left[i];
                    held[1] = right != nullptr ? right[i] : 0.0f;
                }
                left[i] = held[0];
                if (right != nullptr)
                    right[i] = held[1];
            }
            if (doBits)
            {
                left[i] = std::round (left[i] * levels) / levels;
                if (right != nullptr)
                    right[i] = std::round (right[i] * levels) / levels;
            }
        }
    }

private:
    double sampleRate = 44100.0;
    double phase = 1.0;
    float held[2] { 0.0f, 0.0f };
};
} // namespace dsp
