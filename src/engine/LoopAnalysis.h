#pragma once

// Analysis for user loops that come without a sidecar: where the hits are, and
// which tempo / bar count the loop most likely has (plain C++, no JUCE).

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace analysis
{
// Hit positions in samples. Splits the signal into low / mid / high bands, tracks each
// band's short-time level and sums the rises (so a kick under a busy hat is still seen),
// picks peaks against a local adaptive threshold, then refines each to the attack start.
inline std::vector<int> detectOnsets (const float* mono, int n, double sampleRate)
{
    std::vector<int> onsets;
    constexpr int hop = 128;
    constexpr int win = 256;
    if (n < win * 4)
        return onsets;

    // one-pole band split: low < 200 Hz, mid 200..2k, high > 2k
    auto coeff = [sampleRate] (double hz) { return 1.0 - std::exp (-2.0 * 3.141592653589793 * hz / sampleRate); };
    const double a200 = coeff (200.0), a2k = coeff (2000.0);
    std::vector<float> lo (static_cast<size_t> (n)), mid (static_cast<size_t> (n)), hi (static_cast<size_t> (n));
    double s200 = 0.0, s2k = 0.0;
    for (int i = 0; i < n; ++i)
    {
        s200 += a200 * (mono[i] - s200);
        s2k += a2k * (mono[i] - s2k);
        lo[static_cast<size_t> (i)] = static_cast<float> (s200);
        mid[static_cast<size_t> (i)] = static_cast<float> (s2k - s200);
        hi[static_cast<size_t> (i)] = static_cast<float> (mono[i] - s2k);
    }

    const int frames = (n - win) / hop + 1;
    constexpr int lag = 2;
    std::vector<double> odf (static_cast<size_t> (frames), 0.0), level (static_cast<size_t> (frames), -100.0);
    for (const auto* band : { &lo, &mid, &hi })
    {
        std::vector<double> e (static_cast<size_t> (frames));
        double maxE = 1e-12;
        for (int f = 0; f < frames; ++f)
        {
            double sum = 0.0;
            for (int i = f * hop; i < f * hop + win; ++i)
                sum += static_cast<double> ((*band)[static_cast<size_t> (i)]) * (*band)[static_cast<size_t> (i)];
            e[static_cast<size_t> (f)] = sum;
            maxE = std::max (maxE, sum);
        }
        for (int f = 0; f < frames; ++f)
        {
            const double db = 10.0 * std::log10 (e[static_cast<size_t> (f)] / maxE + 1e-7);
            const double before = f >= lag ? 10.0 * std::log10 (e[static_cast<size_t> (f - lag)] / maxE + 1e-7) : -70.0;
            if (db > -50.0) // ignore rises in a band that is near silent
                odf[static_cast<size_t> (f)] += std::max (0.0, db - before);
            level[static_cast<size_t> (f)] = std::max (level[static_cast<size_t> (f)], db);
        }
    }

    const int minGap = std::max (1, static_cast<int> (0.03 * sampleRate / hop));
    const int local = static_cast<int> (0.15 * sampleRate / hop);
    int lastPeak = -minGap - 1;
    for (int f = 0; f < frames; ++f)
    {
        const double r = odf[static_cast<size_t> (f)];
        if (r < 4.0 || level[static_cast<size_t> (f)] < -40.0)
            continue;
        bool isPeak = true;
        double sum = 0.0;
        int cnt = 0;
        for (int g = std::max (0, f - local); g <= std::min (frames - 1, f + local); ++g)
        {
            sum += odf[static_cast<size_t> (g)];
            ++cnt;
            if (std::abs (g - f) <= lag && (g < f ? odf[static_cast<size_t> (g)] >= r : odf[static_cast<size_t> (g)] > r))
                isPeak = false;
        }
        if (! isPeak || r < 2.0 * sum / cnt + 2.0 || f - lastPeak < minGap)
            continue;
        lastPeak = f;

        // refine: find the envelope peak of this rise, then walk back down the attack to
        // where the envelope stops falling - that is where the hit starts.
        const int a = std::max (0, (f - lag) * hop);
        const int b = std::min (n, f * hop + win);
        constexpr int env = 24; // ~0.5 ms peak-hold envelope
        auto envAt = [&] (int i) {
            float m = 0.0f;
            for (int j = std::max (0, i - env); j <= i; ++j)
                m = std::max (m, std::abs (mono[j]));
            return m;
        };
        int peakAt = a;
        float peak = 0.0f;
        for (int i = a; i < b; ++i)
            if (std::abs (mono[i]) > peak) { peak = std::abs (mono[i]); peakAt = i; }
        int at = peakAt;
        float cur = envAt (at);
        const int floor = std::max (0, a - hop);
        while (at - 8 >= floor)
        {
            const float prev = envAt (at - 8);
            if (prev > cur * 0.97f || prev < 0.08f * peak)
                break;
            cur = prev;
            at -= 8;
        }
        // Err on the early side: a cut a little before a hit is harmless, one inside its
        // attack is not (measured on the factory loops: this lands ~0-3 ms early).
        at = std::max (0, at - env - static_cast<int> (0.0025 * sampleRate));
        if (onsets.empty() || at > onsets.back())
            onsets.push_back (at);
    }
    return onsets;
}

struct TempoGuess
{
    double bpm;
    int bars;
};

// A loop of known length holds a whole number of 4/4 bars; pick the bar count whose
// tempo is most plausible for breaks (70..180 BPM, closest to ~125 on a log scale).
inline TempoGuess guessTempo (int lengthSamples, double sampleRate)
{
    const double seconds = lengthSamples / sampleRate;
    TempoGuess best { 120.0, 1 };
    double bestScore = 1e9;
    for (int bars : { 1, 2, 4, 8, 16 })
    {
        const double bpm = bars * 4.0 * 60.0 / seconds;
        const double outside = bpm < 70.0 ? 70.0 / bpm : (bpm > 180.0 ? bpm / 180.0 : 1.0);
        const double score = std::abs (std::log (bpm / 125.0)) + 10.0 * std::log (outside);
        if (score < bestScore)
        {
            bestScore = score;
            best = { bpm, bars };
        }
    }
    return best;
}
} // namespace analysis
