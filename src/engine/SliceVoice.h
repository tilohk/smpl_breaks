#pragma once

// Plays one slice of a loop (plain C++, no JUCE): any rate, gate length, click-free
// fades, seamless continuation into the next slice when the audio is contiguous, and
// the per-slice glitches: reverse, repeat (with pitch ramp and decay) and tape stop.

#include "engine/Loop.h"

#include <algorithm>
#include <cmath>

namespace engine
{
class SliceVoice
{
public:
    static constexpr int fadeInSamples = 32;   // ~0.7 ms: hides the cut, keeps the attack
    static constexpr int endFadeSamples = 32;  // when the slice or gate runs out
    static constexpr int chokeFadeSamples = 128;
    static constexpr int repeatEdgeSamples = 24; // fade at each repeat boundary

    struct Start
    {
        const Loop* loop = nullptr;
        double sliceStart = 0.0;  // slice in source samples (reads wrap around the loop)
        double sliceEnd = 0.0;
        double into = 0.0;        // source samples already played (joining mid-slice)
        double rate = 1.0;        // source samples per output sample (> 0)
        bool reverse = false;     // play from the slice end backwards
        double gateSamples = 1e12; // output samples before the voice fades out
        int fadeIn = fadeInSamples;

        double repeatSamples = 0.0; // > 0: restart the slice every this many output samples
        float repeatPitch = 0.0f;   // semitones reached by the last repeat
        float repeatDecay = 0.0f;   // level lost by the last repeat (0..1)
        double tapeStopSamples = 0.0; // > 0: slow down to a halt over this many output samples
        double decaySamples = 0.0;    // > 0: after a short hold the level falls 60 dB over this many output samples
        double decayFrom = 0.0;       // output samples of the slice already gone by (joining mid-slice)
    };

    // The hit itself (attack) plays untouched this long before Decay starts.
    static constexpr double decayHoldSeconds = 0.005;

    bool isActive() const { return loop != nullptr; }
    bool isReleasing() const { return fadeLeft >= 0; }
    // Plain = forward, no glitch: only these can be continued seamlessly.
    bool isPlain() const { return ! reversed && repeatLen <= 0.0 && tapeLen <= 0.0 && decayStep >= 1.0f; }
    unsigned long long age() const { return started; }
    const Loop* currentLoop() const { return loop; }
    double rate() const { return baseRate; }
    double position() const { return pos; }

    void start (const Start& s, unsigned long long stamp)
    {
        loop = s.loop;
        reversed = s.reverse;
        baseRate = curRate = std::max (1e-6, s.rate);
        lowLimit = s.sliceStart - overrunSamples (*s.loop);
        highLimit = s.sliceEnd + overrunSamples (*s.loop);
        startPos = reversed ? s.sliceEnd - 1.0 - s.into : s.sliceStart + s.into;
        pos = startPos;
        gateLeft = s.gateSamples;
        fadeInLen = std::max (1, s.fadeIn);
        fadeInPos = 0;
        fadeLeft = -1;
        started = stamp;

        repeatLen = s.repeatSamples > 1.0 ? s.repeatSamples : 0.0;
        repeatCount = repeatLen > 0.0 ? std::max (1, static_cast<int> (std::ceil (s.gateSamples / repeatLen))) : 0;
        repeatPitch = s.repeatPitch;
        repeatDecay = s.repeatDecay;
        repeatIndex = 0;
        repeatGain = 1.0f;
        tapeLen = s.tapeStopSamples > 1.0 ? s.tapeStopSamples : 0.0;
        elapsed = 0.0;

        decayStep = 1.0f;
        decayGain = 1.0f;
        if (s.decaySamples > 1.0)
        {
            // -60 dB over decaySamples: per-sample factor 10^(-3 / decaySamples)
            decayStep = static_cast<float> (std::pow (10.0, -3.0 / s.decaySamples));
            decayHold = decayHoldSeconds * loop->sampleRate / std::max (1e-6, baseRate);
            decayAge = s.decayFrom;
            decayGain = envelopeAt (decayAge);
        }
    }

    // Carry on into the next slice without a cut (the audio continues where we are).
    void extend (double newSliceEnd, double newGate)
    {
        highLimit = newSliceEnd + overrunSamples (*loop);
        gateLeft = newGate;
    }

    void release (int fadeSamples)
    {
        if (loop == nullptr)
            return;
        const int len = std::max (1, fadeSamples);
        if (fadeLeft < 0 || len < fadeLeft)
        {
            fadeLen = len;
            fadeLeft = len;
        }
    }

    void kill() { loop = nullptr; }

    // How far past the slice end the voice may keep reading before fading, so a
    // slice that runs out a hair before the next step doesn't dip. Stays inside
    // the 2 ms pre-roll a cut keeps in front of the next hit.
    static double overrunSamples (const Loop& l) { return 0.001 * l.sampleRate; }

    void render (float* left, float* right, int numSamples)
    {
        if (loop == nullptr)
            return;
        const int len = loop->length();
        for (int i = 0; i < numSamples; ++i)
        {
            if (fadeLeft < 0 && gateLeft <= 0.0)
                beginFade (endFadeSamples);

            if (repeatLen > 0.0)
            {
                const auto idx = static_cast<int> (elapsed / repeatLen);
                if (idx != repeatIndex)
                {
                    repeatIndex = idx;
                    pos = startPos;
                    const double f = repeatCount > 1 ? std::min (1.0, static_cast<double> (idx) / (repeatCount - 1)) : 0.0;
                    curRate = baseRate * std::pow (2.0, repeatPitch * f / 12.0);
                    repeatGain = static_cast<float> (1.0 - repeatDecay * f);
                    fadeInLen = repeatEdgeSamples;
                    fadeInPos = 0;
                    decayAge = 0.0; // every repeat is a new hit
                    decayGain = 1.0f;
                }
            }

            double speed = curRate;
            float g = repeatGain;
            if (decayStep < 1.0f)
            {
                g *= decayGain;
                if (decayAge >= decayHold)
                    decayGain *= decayStep;
                decayAge += 1.0;
                if (decayGain < 1e-3f && repeatLen <= 0.0 && fadeLeft < 0) // -60 dB: the slice is over
                    beginFade (endFadeSamples);
            }
            if (tapeLen > 0.0)
            {
                const double x = elapsed / tapeLen;
                speed *= std::max (0.0, 1.0 - x);
                g *= static_cast<float> (std::sqrt (std::max (0.0, 1.0 - x)));
                if (x >= 1.0 && fadeLeft < 0)
                    beginFade (endFadeSamples);
            }

            // room left before the slice boundary (in source samples)
            const double room = reversed ? pos - lowLimit : highLimit - pos;
            if (repeatLen > 0.0)
            {
                // a repeat longer than the slice is silent after the slice, until it restarts
                const double toEdge = room / curRate;
                const double toNext = repeatLen - std::fmod (elapsed, repeatLen);
                g *= static_cast<float> (std::clamp (std::min (toEdge, toNext) / repeatEdgeSamples, 0.0, 1.0));
            }
            else if (room <= 0.0 && fadeLeft < 0)
            {
                beginFade (endFadeSamples);
            }

            if (fadeInPos < fadeInLen)
                g *= static_cast<float> (++fadeInPos) / static_cast<float> (fadeInLen);
            if (fadeLeft >= 0)
            {
                if (fadeLeft == 0)
                {
                    loop = nullptr;
                    return;
                }
                g *= static_cast<float> (fadeLeft) / static_cast<float> (fadeLen);
                --fadeLeft;
            }
            if (g != 0.0f)
            {
                left[i] += g * read (loop->left, len);
                if (right != nullptr)
                    right[i] += g * read (loop->right, len);
            }
            pos += reversed ? -speed : speed;
            elapsed += 1.0;
            gateLeft -= 1.0;
        }
    }

private:
    float envelopeAt (double age) const
    {
        const double past = std::max (0.0, age - decayHold);
        return static_cast<float> (std::pow (static_cast<double> (decayStep), past));
    }

    void beginFade (int samples)
    {
        fadeLen = samples;
        fadeLeft = samples;
    }

    float read (const std::vector<float>& d, int len) const
    {
        const double fl = std::floor (pos);
        const auto i = static_cast<long long> (fl);
        const auto t = static_cast<float> (pos - fl);
        auto at = [&] (long long k) {
            k %= len;
            if (k < 0)
                k += len;
            return d[static_cast<size_t> (k)];
        };
        const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }

    const Loop* loop = nullptr;
    bool reversed = false;
    double pos = 0.0, startPos = 0.0, lowLimit = 0.0, highLimit = 0.0;
    double baseRate = 1.0, curRate = 1.0, gateLeft = 0.0, elapsed = 0.0;
    int fadeInLen = fadeInSamples, fadeInPos = 0;
    int fadeLen = endFadeSamples, fadeLeft = -1;
    unsigned long long started = 0;

    double repeatLen = 0.0;
    int repeatCount = 0, repeatIndex = 0;
    float repeatPitch = 0.0f, repeatDecay = 0.0f, repeatGain = 1.0f;
    double tapeLen = 0.0;

    float decayStep = 1.0f, decayGain = 1.0f; // 1 = Decay off
    double decayHold = 0.0, decayAge = 0.0;
};
} // namespace engine
