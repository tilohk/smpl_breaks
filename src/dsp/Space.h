#pragma once

// Space: the last stage of the character chain (plain C++, no JUCE).
//   Room   short, darker feedback-delay network
//   Plate  diffused, brighter and longer
//   Dub    tempo-synced ping-pong delay (dotted 1/8), its repeats filtered and saturated
// Size sets the decay time (Room / Plate) or the feedback (Dub). Mix keeps the dry signal
// at full level up to 50 % and fades it out above (100 % = wet only). At Mix 0 the stage
// is bypassed exactly and costs nothing. Changing the type fades the old tail out first,
// so switching never clicks.

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace dsp
{
enum class SpaceType { room = 0, plate = 1, dub = 2 };

struct SpaceParams
{
    SpaceType type = SpaceType::room;
    float size = 0.5f;  // 0..1
    float mix = 0.0f;   // 0..1
    double bpm = 120.0; // for Dub
};

class Space
{
public:
    static constexpr double dubBeats = 0.75;    // dotted 1/8
    static constexpr double maxDubSeconds = 2.5; // dotted 1/8 down to 18 BPM

    // Decay time (to -60 dB) for Room / Plate, feedback for Dub, at a given Size.
    static double roomSeconds (float size) { return 0.25 * std::pow (10.0, static_cast<double> (size)); }       // 0.25..2.5 s
    static double plateSeconds (float size) { return 0.6 * std::pow (10.0, static_cast<double> (size)); }       // 0.6..6 s
    static float dubFeedback (float size) { return 0.2f + 0.72f * size; }                                       // 0.2..0.92

    void prepare (double sr)
    {
        sampleRate = sr;
        for (size_t i = 0; i < numLines; ++i)
            lines[i].assign (static_cast<size_t> (std::ceil (0.1 * sr)) + 2, 0.0f);
        for (size_t i = 0; i < numDiffusers; ++i)
            diffusers[i].assign (static_cast<size_t> (std::ceil (0.01 * sr)) + 2, 0.0f);
        for (auto& d : dub)
            d.assign (static_cast<size_t> (std::ceil (maxDubSeconds * sr)) + 4, 0.0f);
        ramp = static_cast<float> (1.0 - std::exp (-1.0 / (0.01 * sr)));   // ~10 ms
        timeSlew = 1.0 - std::exp (-1.0 / (0.08 * sr));                    // ~80 ms
        typeFadeStep = static_cast<float> (1.0 / (0.02 * sr));             // 20 ms
        hp = static_cast<float> (1.0 - std::exp (-2.0 * 3.14159265358979 * 180.0 / sr));
        lp = static_cast<float> (1.0 - std::exp (-2.0 * 3.14159265358979 * 2800.0 / sr));
        mixNow = 0.0f;
        active = false;
        typeSet = false;
        clear();
    }

    bool isIdle() const { return ! active; }

    // right may be null (mono)
    void process (float* left, float* right, int n, const SpaceParams& p)
    {
        if (n <= 0)
            return;
        if (! active)
        {
            if (p.mix <= 0.0f)
                return;
            active = true;
            clear();
            setType (p.type);
            typeSet = true;
            mixNow = 0.0f;
        }
        if (! typeSet)
        {
            setType (p.type);
            typeSet = true;
        }
        const bool switching = p.type != current;
        const double rt = current == SpaceType::room ? roomSeconds (p.size) : plateSeconds (p.size);
        for (size_t i = 0; i < numLines; ++i)
            gainTarget[i] = static_cast<float> (std::pow (10.0, -3.0 * static_cast<double> (length[i]) / (rt * sampleRate)));
        const float fbTarget = dubFeedback (p.size);
        const double dubTarget = std::clamp (dubBeats * 60.0 / std::max (1.0, p.bpm) * sampleRate, 1.0,
                                             static_cast<double> (dub[0].size()) - 3.0);
        if (dubTime <= 0.0)
            dubTime = dubTarget;

        for (int i = 0; i < n; ++i)
        {
            mixNow += ramp * (p.mix - mixNow);
            const float dryL = left[i], dryR = right != nullptr ? right[i] : dryL;
            const float in = 0.5f * (dryL + dryR);

            float wl = 0.0f, wr = 0.0f;
            if (current == SpaceType::dub)
            {
                dubTime += timeSlew * (dubTarget - dubTime);
                feedback += ramp * (fbTarget - feedback);
                const float outL = readDub (0), outR = readDub (1);
                // ping-pong: the input enters left, each side feeds the other
                writeDub (0, in + feedback * colour (outR, 0));
                writeDub (1, feedback * colour (outL, 1));
                dubPos = dubPos + 1 >= dub[0].size() ? 0 : dubPos + 1;
                wl = outL;
                wr = outR;
            }
            else
            {
                float x = in;
                for (size_t d = 0; d < diffuserCount; ++d)
                    x = diffuse (d, x);
                std::array<float, numLines> out;
                for (size_t k = 0; k < numLines; ++k)
                {
                    gain[k] += ramp * (gainTarget[k] - gain[k]);
                    auto& buf = lines[k];
                    size_t r = pos[k] + buf.size() - static_cast<size_t> (length[k]);
                    if (r >= buf.size())
                        r -= buf.size();
                    float y = buf[r];
                    damp[k] += damping * (y - damp[k]);
                    out[k] = damp[k] * gain[k];
                }
                hadamard (out);
                for (size_t k = 0; k < numLines; ++k)
                {
                    auto& buf = lines[k];
                    buf[pos[k]] = out[k] + x * inputSign (k);
                    pos[k] = pos[k] + 1 >= buf.size() ? 0 : pos[k] + 1;
                }
                for (size_t k = 0; k < numLines; ++k)
                {
                    wl += out[k] * ((k & 1) ? -1.0f : 1.0f);
                    wr += out[k] * ((k & 2) ? -1.0f : 1.0f);
                }
                wl *= outScale;
                wr *= outScale;
            }

            // fade the old type out before switching
            if (switching)
                typeFade = std::max (0.0f, typeFade - typeFadeStep);
            else
                typeFade = std::min (1.0f, typeFade + typeFadeStep);

            const float wet = std::min (1.0f, 2.0f * mixNow) * typeFade;
            const float dry = std::min (1.0f, 2.0f * (1.0f - mixNow));
            if (right != nullptr)
            {
                left[i] = dryL * dry + wl * wet;
                right[i] = dryR * dry + wr * wet;
            }
            else
            {
                left[i] = dryL * dry + 0.5f * (wl + wr) * wet;
            }
        }

        if (switching && typeFade <= 0.0f)
        {
            clear();
            setType (p.type);
        }
        if (p.mix <= 0.0f && mixNow < 1e-4f)
            active = false; // back to an exact bypass
    }

private:
    static constexpr size_t numLines = 8, numDiffusers = 4;

    void setType (SpaceType t)
    {
        current = t;
        // delay lengths in ms: mutually prime-ish, longer for the plate
        static constexpr double roomMs[numLines] { 11.3, 13.7, 17.9, 19.3, 23.1, 27.7, 29.3, 31.9 };
        static constexpr double plateMs[numLines] { 37.1, 41.3, 47.9, 53.3, 59.1, 67.7, 71.3, 79.9 };
        for (size_t i = 0; i < numLines; ++i)
            length[i] = std::max (2, static_cast<int> ((t == SpaceType::plate ? plateMs[i] : roomMs[i]) * 0.001 * sampleRate));
        static constexpr double diffMs[numDiffusers] { 1.53, 3.71, 5.29, 7.93 };
        for (size_t i = 0; i < numDiffusers; ++i)
            diffLength[i] = std::max (1, static_cast<int> (diffMs[i] * 0.001 * sampleRate));
        diffuserCount = t == SpaceType::plate ? numDiffusers : 1;
        const double dampHz = t == SpaceType::plate ? 7000.0 : 3500.0;
        damping = static_cast<float> (1.0 - std::exp (-2.0 * 3.14159265358979 * dampHz / sampleRate));
        outScale = t == SpaceType::plate ? 0.32f : 0.42f;
        const double rt = t == SpaceType::room ? roomSeconds (0.5f) : plateSeconds (0.5f);
        for (size_t i = 0; i < numLines; ++i)
            gain[i] = static_cast<float> (std::pow (10.0, -3.0 * length[i] / (rt * sampleRate)));
    }

    void clear()
    {
        for (auto& l : lines)
            std::fill (l.begin(), l.end(), 0.0f);
        for (auto& d : diffusers)
            std::fill (d.begin(), d.end(), 0.0f);
        for (auto& d : dub)
            std::fill (d.begin(), d.end(), 0.0f);
        pos.fill (0);
        diffPos.fill (0);
        damp.fill (0.0f);
        dubPos = 0;
        dubTime = 0.0;
        feedback = 0.2f;
        hpState.fill (0.0f);
        lpState.fill (0.0f);
        typeFade = 1.0f;
    }

    static float inputSign (size_t k) { return (k * 5 + 1) % 3 == 0 ? -0.5f : 0.5f; }

    // 8-point fast Walsh-Hadamard transform, energy preserving
    static void hadamard (std::array<float, numLines>& x)
    {
        for (size_t h = 1; h < numLines; h *= 2)
            for (size_t i = 0; i < numLines; i += 2 * h)
                for (size_t j = i; j < i + h; ++j)
                {
                    const float a = x[j], b = x[j + h];
                    x[j] = a + b;
                    x[j + h] = a - b;
                }
        for (auto& v : x)
            v *= 0.35355339f; // 1/sqrt(8)
    }

    float diffuse (size_t d, float x)
    {
        constexpr float g = 0.62f;
        auto& buf = diffusers[d];
        size_t r = diffPos[d] + buf.size() - static_cast<size_t> (diffLength[d]);
        if (r >= buf.size())
            r -= buf.size();
        const float delayed = buf[r];
        const float v = x + g * delayed;
        buf[diffPos[d]] = v;
        diffPos[d] = diffPos[d] + 1 >= buf.size() ? 0 : diffPos[d] + 1;
        return delayed - g * v;
    }

    float readDub (size_t c) const
    {
        const auto& buf = dub[c];
        double r = static_cast<double> (dubPos) - dubTime;
        while (r < 0.0)
            r += static_cast<double> (buf.size());
        const auto i0 = static_cast<size_t> (r);
        const auto i1 = i0 + 1 >= buf.size() ? 0 : i0 + 1;
        const float f = static_cast<float> (r - static_cast<double> (i0));
        return buf[i0] + f * (buf[i1] - buf[i0]);
    }

    void writeDub (size_t c, float v) { dub[c][dubPos] = v; }

    // the dub repeats: band-limited (180 Hz..2.8 kHz) and gently saturated
    float colour (float x, size_t c)
    {
        hpState[c] += hp * (x - hpState[c]);
        lpState[c] += lp * ((x - hpState[c]) - lpState[c]);
        return std::tanh (lpState[c]);
    }

    double sampleRate = 44100.0;
    std::array<std::vector<float>, numLines> lines;
    std::array<int, numLines> length {};
    std::array<size_t, numLines> pos {};
    std::array<float, numLines> damp {}, gain {}, gainTarget {};
    std::array<std::vector<float>, numDiffusers> diffusers;
    std::array<int, numDiffusers> diffLength {};
    std::array<size_t, numDiffusers> diffPos {};
    size_t diffuserCount = 1;
    float damping = 0.5f, outScale = 0.4f;

    std::array<std::vector<float>, 2> dub;
    size_t dubPos = 0;
    double dubTime = 0.0, timeSlew = 0.001;
    float feedback = 0.2f, hp = 0.02f, lp = 0.3f;
    std::array<float, 2> hpState {}, lpState {};

    SpaceType current = SpaceType::room;
    float ramp = 0.01f, mixNow = 0.0f, typeFade = 1.0f, typeFadeStep = 0.001f;
    bool active = false, typeSet = false;
};
} // namespace dsp
