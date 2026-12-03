#pragma once

// The character chain (plain C++, no JUCE):
//   Transients -> Drive -> Crunch -> Filter -> Space -> Output
// Every stage is an exact bypass at its neutral setting, so the default patch is clean.

#include "dsp/Crunch.h"
#include "dsp/Drive.h"
#include "dsp/Filter.h"
#include "dsp/Space.h"
#include "dsp/TransientShaper.h"

#include <algorithm>
#include <cmath>

namespace dsp
{
// The bottom of the Output range means silence (-inf dB).
inline constexpr float outputFloorDb = -60.0f;

struct CharacterParams
{
    float attack = 0.0f;                  // -1..1
    float drive = 0.0f;                   // 0..1
    DriveType driveType = DriveType::tape;
    float bits = 16.0f;
    float rateHz = 44100.0f;
    FilterType filterType = FilterType::lowpass;
    float cutoffHz = 20000.0f;
    float resonance = 0.0f;
    SpaceParams space;
    float outputDb = 0.0f;
};

class Character
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        transients.prepare (sampleRate);
        drive.prepare (sampleRate);
        crunch.prepare (sampleRate);
        filter.prepare (sampleRate);
        space.prepare (sampleRate);
        blockSize = std::max (1, maxBlock);
        rampCoeff = static_cast<float> (1.0 - std::exp (-1.0 / (0.01 * sampleRate))); // ~10 ms
        gainNow = -1.0f;
        filterWasOn = false;
        filterTail = 0;
        filterTailLen = static_cast<int> (0.1 * sampleRate);
    }

    void process (float* left, float* right, int n, const CharacterParams& p)
    {
        for (int done = 0; done < n; done += blockSize) // hosts may exceed the prepared block size
            processChunk (left + done, right != nullptr ? right + done : nullptr, std::min (blockSize, n - done), p);
    }

private:
    void processChunk (float* left, float* right, int n, const CharacterParams& p)
    {
        const float outGain = p.outputDb <= outputFloorDb + 0.01f ? 0.0f : std::pow (10.0f, p.outputDb / 20.0f);
        if (gainNow < 0.0f)
            gainNow = outGain;

        if (p.attack != 0.0f || transientsOn)
        {
            transientsOn = p.attack != 0.0f;
            transients.process (left, right, n, p.attack);
        }
        drive.process (left, right, n, p.drive, p.driveType);
        crunch.process (left, right, n, p.bits, p.rateHz);
        // The filter keeps running ~100 ms after it becomes neutral, so the way back to
        // "off" glides (e.g. HP -> LP at 20 kHz crossfades) instead of jumping.
        const bool neutralNow = Filter::isNeutral (p.filterType, p.cutoffHz, p.resonance);
        if (! neutralNow)
            filterTail = filterTailLen;
        if (! neutralNow || filterTail > 0)
        {
            if (! filterWasOn)
                filter.resetFromDry();
            filter.process (left, right, n, p.filterType, p.cutoffHz, p.resonance);
            filterWasOn = true;
            if (neutralNow)
                filterTail -= n;
        }
        else
        {
            filterWasOn = false;
        }
        space.process (left, right, n, p.space);

        for (int i = 0; i < n; ++i)
        {
            gainNow += rampCoeff * (outGain - gainNow);
            left[i] *= gainNow;
            if (right != nullptr)
                right[i] *= gainNow;
        }
    }

    TransientShaper transients;
    Drive drive;
    Crunch crunch;
    Filter filter;
    Space space;
    int blockSize = 512;
    float rampCoeff = 0.01f, gainNow = -1.0f;
    bool filterWasOn = false, transientsOn = false;
    int filterTail = 0, filterTailLen = 4800;
};
} // namespace dsp
