#pragma once

// Transient shaper (plain C++, no JUCE): Attack boosts or softens the start of each
// hit. Level-independent: it compares a fast and a slow envelope instead of using a
// threshold. (The tail is shortened per slice by Decay, in the voice.)

#include <algorithm>
#include <cmath>

namespace dsp
{
class TransientShaper
{
public:
    static constexpr float maxDb = 15.0f;

    void prepare (double sampleRate)
    {
        auto coeff = [sampleRate] (double ms) { return static_cast<float> (1.0 - std::exp (-1.0 / (0.001 * ms * sampleRate))); };
        fastAtt = coeff (0.5);
        slowAtt = coeff (20.0);
        rel = coeff (40.0);
        smooth = coeff (2.0);
        reset();
    }

    void reset()
    {
        envFast = envSlow = 0.0f;
        gain = 1.0f;
    }

    // attack in -1..1. right may be null.
    void process (float* left, float* right, int n, float attack)
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = std::max (std::abs (left[i]), right != nullptr ? std::abs (right[i]) : 0.0f);
            follow (envFast, x, fastAtt, rel);
            follow (envSlow, x, slowAtt, rel);

            // 0..1: how much of the current level is the attack
            const float transient = envFast > 1e-6f ? std::clamp ((envFast - envSlow) / envFast, 0.0f, 1.0f) : 0.0f;
            const float db = maxDb * attack * transient;
            const float target = std::exp (db * 0.11512925f); // 10^(db/20)
            gain += smooth * (target - gain);

            left[i] *= gain;
            if (right != nullptr)
                right[i] *= gain;
        }
    }

private:
    static void follow (float& env, float x, float att, float rel)
    {
        env += (x > env ? att : rel) * (x - env);
    }

    float fastAtt = 0.0f, slowAtt = 0.0f, rel = 0.0f, smooth = 0.0f;
    float envFast = 0.0f, envSlow = 0.0f;
    float gain = 1.0f;
};
} // namespace dsp
