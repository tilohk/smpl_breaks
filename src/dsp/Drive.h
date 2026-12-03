#pragma once

// Saturation with three curves and automatic gain matching (plain C++, no JUCE).
//   Tape: smooth, symmetric (odd harmonics)
//   Tube: asymmetric (adds even harmonics)
//   Hard: clipper with a small knee
// The output level follows the input level (slow RMS match), so turning Drive up
// changes the colour, not the loudness. Switching the curve crossfades over ~10 ms.

#include <algorithm>
#include <cmath>

namespace dsp
{
enum class DriveType { tape = 0, tube = 1, hard = 2 };

class Drive
{
public:
    static constexpr float maxDriveDb = 30.0f;

    void prepare (double sampleRate)
    {
        const auto c = [sampleRate] (double ms) { return static_cast<float> (1.0 - std::exp (-1.0 / (0.001 * ms * sampleRate))); };
        rmsCoeff = c (300.0);
        gainSmooth = c (50.0);
        dcCoeff = static_cast<float> (std::exp (-2.0 * 3.14159265358979 * 10.0 / sampleRate));
        xfadeLen = std::max (1, static_cast<int> (0.01 * sampleRate));
        blockSmooth = c (50.0);
        reset();
    }

    void reset()
    {
        inPow = outPow = 1e-6f;
        makeup = 1.0f;
        amountNow = 0.0f;
        xfadeLeft = 0;
        for (auto& d : dc)
            d = { 0.0f, 0.0f };
    }

    static float shape (float x, DriveType t)
    {
        switch (t)
        {
            case DriveType::tube:
                // negative half saturates earlier and softer than the positive half
                return x >= 0.0f ? std::tanh (x) : std::tanh (1.6f * x) / 1.6f;
            case DriveType::hard:
            {
                const float a = std::abs (x);
                const float knee = 0.9f;
                const float y = a <= knee ? a : std::min (1.0f, knee + (a - knee) / (1.0f + (a - knee) * 10.0f));
                return std::copysign (y, x);
            }
            case DriveType::tape:
            default:
                return std::tanh (x);
        }
    }

    // amount 0..1. right may be null.
    void process (float* left, float* right, int n, float amount, DriveType type)
    {
        if (amount <= 0.0f && amountNow <= 1e-4f)
        {
            amountNow = 0.0f;
            current = type;
            xfadeLeft = 0;
            return; // exact bypass
        }
        if (type != current)
        {
            previous = current;
            current = type;
            xfadeLeft = xfadeLen;
        }

        // Smooth the amount per block (one pow per block, not per sample) and ramp the
        // pre-gain linearly across the block.
        const float startAmount = amountNow;
        const float blockCoeff = 1.0f - std::pow (1.0f - blockSmooth, static_cast<float> (n));
        amountNow += blockCoeff * (amount - amountNow);
        if (amount <= 0.0f && amountNow < 1e-4f)
            amountNow = 0.0f;
        const float preA = std::pow (10.0f, maxDriveDb * startAmount / 20.0f);
        const float preB = std::pow (10.0f, maxDriveDb * amountNow / 20.0f);
        const float wetA = std::min (1.0f, startAmount * 8.0f); // fade the shaper in over the first bit of the knob
        const float wetB = std::min (1.0f, amountNow * 8.0f);
        const float invN = 1.0f / static_cast<float> (std::max (1, n));

        for (int i = 0; i < n; ++i)
        {
            const float t = static_cast<float> (i + 1) * invN;
            const float pre = preA + t * (preB - preA);
            const float wet = wetA + t * (wetB - wetA);
            const float xf = xfadeLeft > 0 ? static_cast<float> (xfadeLeft--) / static_cast<float> (xfadeLen) : 0.0f;

            float* ch[2] = { left, right };
            float powIn = 0.0f, powOut = 0.0f;
            for (int c = 0; c < 2; ++c)
            {
                if (ch[c] == nullptr)
                    continue;
                const float x = ch[c][i];
                float y = shape (x * pre, current);
                if (xf > 0.0f)
                    y += xf * (shape (x * pre, previous) - y);
                // remove DC (the tube curve's asymmetry creates some; harmless otherwise)
                auto& s = dc[static_cast<size_t> (c)];
                const float hp = y - s.x + dcCoeff * s.y;
                s.x = y;
                s.y = hp;
                y = x + wet * (hp - x);
                powIn += x * x;
                powOut += y * y;
                ch[c][i] = y;
            }
            inPow += rmsCoeff * (powIn - inPow);
            outPow += rmsCoeff * (powOut - outPow);
            const float target = std::clamp (std::sqrt ((inPow + 1e-9f) / (outPow + 1e-9f)), 0.05f, 2.0f);
            makeup += gainSmooth * (target - makeup);
            const float g = 1.0f + wet * (makeup - 1.0f);
            left[i] *= g;
            if (right != nullptr)
                right[i] *= g;
        }
    }

private:
    struct DcState
    {
        float x, y;
    };
    float rmsCoeff = 0.0f, gainSmooth = 0.0f, dcCoeff = 0.0f, blockSmooth = 0.0f;
    float inPow = 1e-6f, outPow = 1e-6f, makeup = 1.0f, amountNow = 0.0f;
    DriveType current = DriveType::tape, previous = DriveType::tape;
    int xfadeLen = 480, xfadeLeft = 0;
    DcState dc[2] { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
};
} // namespace dsp
