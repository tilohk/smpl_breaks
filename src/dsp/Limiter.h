#pragma once

// Subtle always-on safety limiter at the very end of the chain (plain C++, no JUCE).
// Look-ahead peak limiter: it does nothing until a peak would pass the ceiling, then pulls
// the gain down just in time (no clipping) and lets it recover smoothly. The look-ahead
// delays the output by latencySamples(), which the processor reports to the host.
//
// Gain computer: per-sample required gain -> minimum over the look-ahead window ->
// instant-attack / slow-release smoothing -> moving average over the window. Taking the
// window minimum before averaging guarantees the averaged gain has reached the required
// value by the time the delayed sample comes out.

#include <algorithm>
#include <cmath>
#include <vector>

namespace dsp
{
class Limiter
{
public:
    static constexpr float ceilingDb = -0.3f;

    void prepare (double sampleRate)
    {
        window = std::max (1, static_cast<int> (std::round (0.0015 * sampleRate))); // 1.5 ms
        releaseCoeff = static_cast<float> (1.0 - std::exp (-1.0 / (0.12 * sampleRate))); // 120 ms
        ceiling = std::pow (10.0f, ceilingDb / 20.0f);
        delay[0].assign (static_cast<size_t> (window), 0.0f);
        delay[1].assign (static_cast<size_t> (window), 0.0f);
        required.assign (static_cast<size_t> (window) + 1, 1.0f); // one longer than the delay: see process()
        averageBuf.assign (static_cast<size_t> (window), 1.0f);
        reset();
    }

    void reset()
    {
        std::fill (delay[0].begin(), delay[0].end(), 0.0f);
        std::fill (delay[1].begin(), delay[1].end(), 0.0f);
        std::fill (required.begin(), required.end(), 1.0f);
        std::fill (averageBuf.begin(), averageBuf.end(), 1.0f);
        averageSum = static_cast<double> (window);
        smoothed = 1.0f;
        writePos = 0;
        reqPos = 0;
        minGain = 1.0f;
    }

    int latencySamples() const { return window; }

    // Lowest gain applied since the last call (1 = untouched). For a GR display.
    float takeMinGain()
    {
        const float g = minGain;
        minGain = 1.0f;
        return g;
    }

    // right may be null.
    void process (float* left, float* right, int n)
    {
        const auto w = static_cast<size_t> (window);
        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i];
            const float inR = right != nullptr ? right[i] : 0.0f;
            const float peak = std::max (std::abs (inL), std::abs (inR));
            const float need = peak > ceiling ? ceiling / peak : 1.0f;

            const auto wp = static_cast<size_t> (writePos);
            // The output sample leaving now entered `window` samples ago; the average below
            // spans the last `window` gains, each a minimum over window + 1 inputs, so every
            // one of them already saw that sample's peak.
            required[static_cast<size_t> (reqPos)] = need;
            reqPos = reqPos + 1 == static_cast<int> (required.size()) ? 0 : reqPos + 1;
            float windowMin = 1.0f;
            for (float r : required) // window is ~70 samples: a plain scan is cheap enough
                windowMin = std::min (windowMin, r);

            smoothed = windowMin < smoothed ? windowMin : smoothed + releaseCoeff * (windowMin - smoothed);

            averageSum += smoothed - averageBuf[wp];
            averageBuf[wp] = smoothed;
            const float gain = std::min (1.0f, static_cast<float> (averageSum / static_cast<double> (w)));
            minGain = std::min (minGain, gain);

            const float outL = delay[0][wp];
            const float outR = delay[1][wp];
            delay[0][wp] = inL;
            delay[1][wp] = inR;
            left[i] = outL * gain;
            if (right != nullptr)
                right[i] = outR * gain;

            writePos = writePos + 1 == window ? 0 : writePos + 1;
        }
        // re-sum now and then so float error in the running sum can't build up
        if (++blocksSinceResum > 256)
        {
            blocksSinceResum = 0;
            averageSum = 0.0;
            for (float a : averageBuf)
                averageSum += a;
        }
    }

private:
    int window = 64, writePos = 0, reqPos = 0, blocksSinceResum = 0;
    float releaseCoeff = 0.001f, ceiling = 0.966f, smoothed = 1.0f, minGain = 1.0f;
    double averageSum = 64.0;
    std::vector<float> delay[2], required, averageBuf;
};
} // namespace dsp
