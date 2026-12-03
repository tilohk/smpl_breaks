#pragma once

// Resonant state-variable filter, LP / HP / BP (plain C++, no JUCE).
// Topology-preserving (trapezoidal) SVF: stable under fast cutoff changes, so the
// cutoff can be swept and automated without zipper noise or blow-ups. All three
// outputs come from the same state, so switching the type crossfades over ~10 ms.

#include <algorithm>
#include <cmath>

namespace dsp
{
enum class FilterType { lowpass = 0, highpass = 1, bandpass = 2 };

class Filter
{
public:
    void prepare (double sr)
    {
        sampleRate = sr;
        smooth = static_cast<float> (1.0 - std::exp (-1.0 / (0.005 * sr))); // ~5 ms
        xfadeLen = std::max (1, static_cast<int> (0.01 * sr));
        reset();
    }

    void reset()
    {
        for (auto& s : state)
            s = { 0.0f, 0.0f };
        logCutoff = -1.0f;
        resNow = -1.0f;
        xfadeLeft = 0;
        typeSet = false;
        previousIsDry = false;
    }

    // Like reset(), but the first ~10 ms fade in from the unfiltered signal, so switching
    // the filter on never clicks.
    void resetFromDry()
    {
        reset();
        fadeFromDry = true;
    }

    // A low-pass wide open with no resonance does nothing; skip it.
    static bool isNeutral (FilterType t, float cutoffHz, float resonance)
    {
        return t == FilterType::lowpass && cutoffHz >= 19900.0f && resonance <= 0.0f;
    }

    // resonance 0..1 (Q 0.5 .. ~20). right may be null.
    void process (float* left, float* right, int n, FilterType type, float cutoffHz, float resonance)
    {
        const float maxHz = static_cast<float> (sampleRate * 0.45);
        const float targetLog = std::log (std::clamp (cutoffHz, 20.0f, maxHz));
        if (logCutoff < 0.0f)
            logCutoff = targetLog;
        if (resNow < 0.0f)
            resNow = resonance;
        if (! typeSet || type != current)
        {
            previousIsDry = ! typeSet && fadeFromDry;
            previous = typeSet ? current : type;
            current = type;
            xfadeLeft = (typeSet || previousIsDry) ? xfadeLen : 0;
            typeSet = true;
            fadeFromDry = false;
        }

        float g = 0.0f, k = 0.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            // glide cutoff (in octaves) and resonance; recompute the coefficients every 8 samples
            if ((i & 7) == 0)
            {
                logCutoff += 8.0f * smooth * (targetLog - logCutoff);
                resNow += 8.0f * smooth * (resonance - resNow);
                const float fc = std::exp (logCutoff);
                g = static_cast<float> (std::tan (3.14159265358979 * fc / sampleRate));
                const float q = 0.5f * std::pow (40.0f, std::clamp (resNow, 0.0f, 1.0f));
                k = 1.0f / q;
                a1 = 1.0f / (1.0f + g * (g + k));
                a2 = g * a1;
                a3 = g * a2;
            }
            const float xf = xfadeLeft > 0 ? static_cast<float> (xfadeLeft--) / static_cast<float> (xfadeLen) : 0.0f;
            left[i] = tick (state[0], left[i], k, a1, a2, a3, xf);
            if (right != nullptr)
                right[i] = tick (state[1], right[i], k, a1, a2, a3, xf);
        }
    }

private:
    struct State
    {
        float ic1, ic2;
    };

    static float select (FilterType type, float v0, float v1, float v2, float k)
    {
        switch (type)
        {
            case FilterType::highpass: return v0 - k * v1 - v2;
            case FilterType::bandpass: return v1 * k; // unity gain at the centre
            case FilterType::lowpass:
            default: return v2;
        }
    }

    float tick (State& s, float v0, float k, float a1, float a2, float a3, float xf) const
    {
        const float v3 = v0 - s.ic2;
        const float v1 = a1 * s.ic1 + a2 * v3;
        const float v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2.0f * v1 - s.ic1;
        s.ic2 = 2.0f * v2 - s.ic2;
        const float y = select (current, v0, v1, v2, k);
        if (xf <= 0.0f)
            return y;
        return y + xf * ((previousIsDry ? v0 : select (previous, v0, v1, v2, k)) - y);
    }

    double sampleRate = 44100.0;
    float smooth = 0.0f;
    float logCutoff = -1.0f, resNow = -1.0f;
    State state[2] { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
    FilterType current = FilterType::lowpass, previous = FilterType::lowpass;
    int xfadeLen = 480, xfadeLeft = 0;
    bool typeSet = false, previousIsDry = false, fadeFromDry = false;
};
} // namespace dsp
