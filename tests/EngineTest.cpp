// Offline engine checks (no JUCE needed).
#include "dsp/Character.h"
#include "dsp/Limiter.h"
#include "engine/Chain.h"
#include "engine/GlitchDice.h"
#include "engine/LoopAnalysis.h"
#include "engine/NoteValues.h"
#include "engine/Player.h"
#include "engine/Sequencer.h"
#include "engine/SliceMap.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

static int failures = 0;

#define CHECK(cond, msg)                                     \
    do {                                                     \
        if (! (cond)) { std::printf ("FAIL: %s\n", msg); ++failures; } \
        else          { std::printf ("ok:   %s\n", msg); }  \
    } while (0)

static constexpr double sr = 44100.0;
static constexpr double burstDelay = 0.003; // hits sit 3 ms after each grid line

// A loop with a short 1 kHz burst on every 16th (or a constant level when dc > 0).
static engine::Loop makeLoop (double bpm, int bars, double burstHz = 1000.0, float dc = 0.0f)
{
    engine::Loop l;
    l.sampleRate = sr;
    l.bpm = bpm;
    l.bars = bars;
    const double stepSec = 60.0 / bpm / 4.0;
    const int len = static_cast<int> (std::lround (bars * 16 * stepSec * sr));
    l.left.assign (static_cast<size_t> (len), dc);
    if (dc == 0.0f)
        for (int s = 0; s < bars * 16; ++s)
        {
            const int at = static_cast<int> (std::lround ((s * stepSec + burstDelay) * sr));
            l.onsets.push_back (at);
            for (int i = 0; i < static_cast<int> (0.02 * sr) && at + i < len; ++i)
            {
                const double t = i / sr;
                l.left[static_cast<size_t> (at + i)] = static_cast<float> (0.8 * std::sin (2 * M_PI * burstHz * t) * std::exp (-t / 0.004));
            }
        }
    l.right = l.left;
    engine::buildSliceMap (l);
    return l;
}

struct Run
{
    std::vector<float> left;
};

// Plays with the host transport running from `startPpq` at `hostBpm`, a note held from sample 0.
static std::vector<float> play (const engine::Loop& loop, double hostBpm, double startPpq, int samples,
                                engine::PlayerParams p = {}, bool hostPlaying = true, int noteOffAt = -1)
{
    engine::Player player;
    player.prepare (sr);
    player.setLoop (&loop);
    std::vector<float> out (static_cast<size_t> (samples), 0.0f);
    std::vector<float> right (static_cast<size_t> (samples), 0.0f);
    player.noteOn (60);
    constexpr int block = 512;
    for (int pos = 0; pos < samples; pos += block)
    {
        int n = std::min (block, samples - pos);
        if (noteOffAt >= pos && noteOffAt < pos + n)
        {
            engine::Transport t { hostPlaying, startPpq + pos * hostBpm / 60.0 / sr, hostBpm };
            const int a = noteOffAt - pos;
            player.render (out.data() + pos, right.data() + pos, a, t, p);
            player.noteOff (60);
            t.ppq += a * hostBpm / 60.0 / sr;
            player.render (out.data() + pos + a, right.data() + pos + a, n - a, t, p);
            continue;
        }
        engine::Transport t { hostPlaying, startPpq + pos * hostBpm / 60.0 / sr, hostBpm };
        player.render (out.data() + pos, right.data() + pos, n, t, p);
    }
    return out;
}

// Sample positions where a burst starts: |x| first exceeds 0.05 after a stretch that was
// silent until shortly before (slow pitched-down attacks rise over a few dozen samples).
static std::vector<int> burstStarts (const std::vector<float>& x)
{
    std::vector<int> found;
    const int n = static_cast<int> (x.size());
    int lastLoud = -100000;
    for (int i = 0; i < n; ++i)
    {
        if (std::abs (x[static_cast<size_t> (i)]) <= 0.05f)
            continue;
        bool silentBefore = true;
        for (int j = std::max (0, i - 200); j < i - 60 && silentBefore; ++j)
            silentBefore = std::abs (x[static_cast<size_t> (j)]) < 0.002f;
        if (silentBefore && i - lastLoud > 200)
            found.push_back (i);
        lastLoud = i;
    }
    return found;
}

static int zeroCrossings (const std::vector<float>& x, int from, int to)
{
    int z = 0;
    for (int i = from + 1; i < to && i < static_cast<int> (x.size()); ++i)
        if ((x[static_cast<size_t> (i - 1)] < 0.0f) != (x[static_cast<size_t> (i)] < 0.0f) && std::abs (x[static_cast<size_t> (i)]) > 0.01f)
            ++z;
    return z;
}

static bool allFinite (const std::vector<float>& v)
{
    for (float x : v)
        if (! std::isfinite (x))
            return false;
    return true;
}

// ---------------------------------------------------------------------------------------

template <size_t N>
static bool positiveAndValidDefault (const notes::ChoiceList<N>& l)
{
    for (double b : l.beats)
        if (! (b > 0.0))
            return false;
    return l.defaultIndex >= 0 && l.defaultIndex < static_cast<int> (N);
}

static void testNoteValues()
{
    CHECK (positiveAndValidDefault (notes::switchEvery), "switch lengths are positive, default valid");
    CHECK (positiveAndValidDefault (notes::repeatRate), "repeat rates are positive, default valid");
    CHECK (notes::switchEvery.beats[notes::switchEvery.defaultIndex] == 4.0, "default switch is one bar");

    bool onGrid = true;
    for (double sw : notes::switchEvery.beats)
        onGrid = onGrid && std::fmod (sw, notes::stepBeats) == 0.0;
    CHECK (onGrid, "chain switches always land on a slice boundary");
}

static void testSliceMap()
{
    const int len = 88200; // 2 bars at 120 BPM
    auto even = engine::buildSliceStarts (len, 8.0, {}, 0.25, sr);
    CHECK (even.size() == 33 && even[1] == 2756 && even.back() == len, "no hits: even 1/16 grid");

    const int preRoll = static_cast<int> (engine::slicePreRollSeconds * sr);
    // hit 1 ms before grid line 4 (11025): the cut moves in front of it
    auto early = engine::buildSliceStarts (len, 8.0, { 11025 - 44 }, 0.25, sr);
    CHECK (early[4] == 11025 - 44 - preRoll, "hit just before a grid line: cut moves onto it (+ pre-roll)");
    // hit 20 ms after the grid line (laid back): left alone, the feel stays
    auto late = engine::buildSliceStarts (len, 8.0, { 11025 + 882 }, 0.25, sr);
    CHECK (late[4] == 11025, "late hit: cut stays on the grid");
    // hit 1 ms after: pulled forward by the pre-roll so the attack isn't in the fade-in
    auto just = engine::buildSliceStarts (len, 8.0, { 11025 + 44 }, 0.25, sr);
    CHECK (just[4] == 11025 + 44 - preRoll, "hit right after a grid line keeps its pre-roll");

    bool increasing = true;
    for (size_t i = 1; i < early.size(); ++i)
        increasing = increasing && early[i] > early[i - 1];
    CHECK (increasing, "slice starts strictly increase");
}

static void testStepGrid()
{
    auto g = engine::StepGrid::make (0.25, 0.5); // odd steps 1/16 * 0.25 late
    CHECK (std::abs (g.stepStart (1) - 0.3125) < 1e-12, "swing delays odd steps");
    CHECK (g.stepAt (0.30) == 0 && g.stepAt (0.32) == 1, "stepAt respects swing");
    CHECK (g.stepAt (-0.1) == -1, "negative beats (pre-roll) map to negative steps");
    int count = 0;
    g.forEachStepIn (0.0, 1.0, [&] (long long, double) { ++count; });
    CHECK (count == 4, "four 1/16 steps per beat");
}

static void testAnalysis()
{
    auto l = makeLoop (170.0, 2);
    std::vector<float> mono (l.left);
    auto on = analysis::detectOnsets (mono.data(), static_cast<int> (mono.size()), sr);
    int matched = 0;
    for (int truth : l.onsets)
        for (int o : on)
            if (o <= truth + static_cast<int> (0.001 * sr) && o >= truth - static_cast<int> (0.006 * sr))
            {
                ++matched;
                break;
            }
    CHECK (matched == static_cast<int> (l.onsets.size()) && on.size() == l.onsets.size(),
           "onset detection finds every hit (0..6 ms early, never late), nothing extra");

    auto tg = analysis::guessTempo (l.length(), sr);
    CHECK (std::abs (tg.bpm - 170.0) < 0.5 && tg.bars == 2, "tempo guess: 2-bar loop at 170 BPM");
    auto tg2 = analysis::guessTempo (static_cast<int> (4 * 60.0 / 95.0 * sr), sr);
    CHECK (std::abs (tg2.bpm - 95.0) < 0.5 && tg2.bars == 1, "tempo guess: 1-bar loop at 95 BPM");
}

static void testPlayerTiming()
{
    const auto loop = makeLoop (120.0, 2);
    const int samples = static_cast<int> (sr * 4.0); // 2 bars
    auto out = play (loop, 120.0, 0.0, samples);
    auto starts = burstStarts (out);
    const double stepSamples = sr * 60.0 / 120.0 / 4.0;
    bool onTime = starts.size() >= 31;
    for (size_t k = 0; k < starts.size() && onTime; ++k)
        onTime = std::abs (starts[k] - (k * stepSamples + burstDelay * sr)) <= 3.0;
    CHECK (onTime, "slice-sync at the loop's tempo: every hit lands on its grid time");
    CHECK (allFinite (out), "output is finite");

    // host at half the loop tempo: hits twice as far apart, pitch unchanged
    auto slow = play (loop, 60.0, 0.0, samples);
    auto s2 = burstStarts (slow);
    bool spaced = s2.size() >= 15;
    for (size_t k = 0; k < s2.size() && spaced; ++k)
        spaced = std::abs (s2[k] - (k * 2 * stepSamples + burstDelay * sr)) <= 3.0;
    CHECK (spaced, "slice-sync at half tempo: hits follow the host grid");
    const int zSrc = zeroCrossings (out, starts[2], starts[2] + 400);
    const int zSlow = zeroCrossings (slow, s2[2], s2[2] + 400);
    CHECK (std::abs (zSrc - zSlow) <= 1, "slice-sync keeps the pitch when the tempo changes");

    // repitch at half tempo: same grid, but everything an octave down
    engine::PlayerParams rp;
    rp.mode = engine::Mode::repitch;
    auto rep = play (loop, 60.0, 0.0, samples, rp);
    auto s3 = burstStarts (rep);
    const int zRep = zeroCrossings (rep, s3[2], s3[2] + 400);
    CHECK (s3.size() >= 15 && std::abs (zRep * 2 - zSrc) <= 2, "repitch at half tempo plays an octave lower");

    // pitch knob: +12 st doubles the frequency, timing stays on the grid
    engine::PlayerParams up;
    up.pitchSemis = 12.0f;
    auto hi = play (loop, 120.0, 0.0, samples, up);
    auto s4 = burstStarts (hi);
    CHECK (s4.size() >= 31 && std::abs (s4[5] - (5 * stepSamples + burstDelay * sr / 2)) <= 3.0
               && std::abs (zeroCrossings (hi, s4[2], s4[2] + 200) - 2 * zeroCrossings (out, starts[2], starts[2] + 200)) <= 2,
           "pitch +12 st: an octave up, still on the grid");

    // swing: odd steps late
    engine::PlayerParams sw;
    sw.swing = 0.5f;
    auto swung = play (loop, 120.0, 0.0, samples, sw);
    auto s5 = burstStarts (swung);
    CHECK (s5.size() >= 31 && std::abs (s5[1] - (stepSamples * 1.25 + burstDelay * sr)) <= 3.0
               && std::abs (s5[2] - (stepSamples * 2 + burstDelay * sr)) <= 3.0,
           "swing moves odd steps late, even steps stay");
}

static void testPlayerContinuity()
{
    const auto dc = makeLoop (120.0, 2, 0.0, 0.5f);
    const int samples = static_cast<int> (sr * 4.0);
    auto out = play (dc, 120.0, 0.0, samples);
    float lo = 1.0f, hi = 0.0f;
    for (int i = 100; i < samples; ++i)
    {
        lo = std::min (lo, out[static_cast<size_t> (i)]);
        hi = std::max (hi, out[static_cast<size_t> (i)]);
    }
    CHECK (lo > 0.49f && hi < 0.51f, "matched tempo: slices join seamlessly (no dips, incl. loop wrap)");

    // faster host: every slice is cut by the next one, but without clicks
    auto fast = play (dc, 157.0, 0.0, samples);
    float maxJump = 0.0f;
    for (int i = 1; i < samples; ++i)
        maxJump = std::max (maxJump, std::abs (fast[static_cast<size_t> (i)] - fast[static_cast<size_t> (i - 1)]));
    CHECK (maxJump < 0.03f, "faster host: slice cuts are click-free");

    // slower host: gaps between slices fade out and in
    auto slow = play (dc, 90.0, 0.0, samples);
    maxJump = 0.0f;
    for (int i = 1; i < samples; ++i)
        maxJump = std::max (maxJump, std::abs (slow[static_cast<size_t> (i)] - slow[static_cast<size_t> (i - 1)]));
    CHECK (maxJump < 0.03f, "slower host: slice ends are click-free");

    // note off: fades out quickly, then silence
    auto off = play (dc, 120.0, 0.0, 20000, {}, true, 10000);
    CHECK (std::abs (off[10000 + engine::Player::noteReleaseFade + 10]) < 1e-6f && off[9990] > 0.49f,
           "note off fades out within the release time");

}

static void testPlayerFeel()
{
    // hits pushed early and laid back like a real drummer; at the loop's tempo the
    // output must be the loop itself (no quantising, no gaps, no doubled attacks)
    auto loop = makeLoop (120.0, 2);
    std::vector<int> shifts { -13, 6, -4, 9, -20, 0, -8, 3 }; // ms
    std::fill (loop.left.begin(), loop.left.end(), 0.0f);
    loop.onsets.clear();
    const double stepSec = 0.125;
    for (int s = 0; s < 32; ++s)
    {
        const int at = static_cast<int> (std::lround ((s * stepSec + shifts[static_cast<size_t> (s % 8)] / 1000.0 + 0.025) * sr));
        loop.onsets.push_back (at);
        for (int i = 0; i < 800; ++i)
            loop.left[static_cast<size_t> (at + i)] = static_cast<float> (0.8 * std::sin (2 * M_PI * 1000.0 * i / sr) * std::exp (-i / sr / 0.004));
    }
    loop.right = loop.left;
    engine::buildSliceMap (loop);

    const int samples = loop.length() * 2;
    auto out = play (loop, 120.0, 0.0, samples);
    float maxErr = 0.0f;
    for (int i = 200; i < samples; ++i)
        maxErr = std::max (maxErr, std::abs (out[static_cast<size_t> (i)] - loop.left[static_cast<size_t> (i % loop.length())]));
    CHECK (maxErr < 1e-3f, "loop's own tempo: output equals the loop, early and late hits keep their timing");
}

static void testPlayerTransport()
{
    const auto loop = makeLoop (120.0, 2);
    const double stepSamples = sr * 60.0 / 120.0 / 4.0;

    // host starts mid-step: the slice in progress joins immediately, in sync
    const auto dc = makeLoop (120.0, 2, 0.0, 0.5f);
    auto mid = play (dc, 120.0, 0.125, 4000);
    CHECK (mid[200] > 0.49f, "note pressed mid-step: sound starts right away");
    auto midBursts = play (loop, 120.0, 0.125, static_cast<int> (stepSamples * 3));
    auto mb = burstStarts (midBursts);
    CHECK (! mb.empty() && std::abs (mb[0] - (stepSamples * 0.5 + burstDelay * sr)) <= 3.0,
           "mid-step start stays on the host grid");

    // host stopped: runs from the note-on at the host tempo
    auto free = play (loop, 120.0, 37.3, static_cast<int> (sr), {}, false);
    auto fb = burstStarts (free);
    CHECK (fb.size() >= 7 && std::abs (fb[0] - burstDelay * sr) <= 3.0 && std::abs (fb[3] - (3 * stepSamples + burstDelay * sr)) <= 3.0,
           "host stopped: plays from the note-on");


    // host loop jump (beat 2 -> 0) lands on the right slice
    engine::Player player;
    player.prepare (sr);
    player.setLoop (&loop);
    engine::PlayerParams p;
    player.noteOn (60);
    std::vector<float> out (static_cast<size_t> (stepSamples * 12), 0.0f), r (out.size(), 0.0f);
    const int jumpAt = static_cast<int> (stepSamples * 8); // beat 2
    double ppq = 0.0;
    for (int pos = 0; pos < static_cast<int> (out.size()); pos += 256)
    {
        if (pos >= jumpAt && ppq >= 2.0)
            ppq -= 2.0;
        const int n = std::min (256, static_cast<int> (out.size()) - pos);
        player.render (out.data() + pos, r.data() + pos, n, { true, ppq, 120.0 }, p);
        ppq += n * 120.0 / 60.0 / sr;
    }
    CHECK (allFinite (out) && player.currentStep() < 8, "host loop jump: sequence follows the host back");
}

// A loop whose bursts change frequency per bar (to tell loops and bars apart by ear... and by test).
static engine::Loop makeToneLoop (double bpm, std::vector<double> hzPerBar)
{
    engine::Loop l;
    l.sampleRate = sr;
    l.bpm = bpm;
    l.bars = static_cast<int> (hzPerBar.size());
    const double stepSec = 60.0 / bpm / 4.0;
    const int len = static_cast<int> (std::lround (l.bars * 16 * stepSec * sr));
    l.left.assign (static_cast<size_t> (len), 0.0f);
    for (int s = 0; s < l.bars * 16; ++s)
    {
        const int at = static_cast<int> (std::lround ((s * stepSec + burstDelay) * sr));
        l.onsets.push_back (at);
        for (int i = 0; i < static_cast<int> (0.02 * sr) && at + i < len; ++i)
        {
            const double t = i / sr;
            l.left[static_cast<size_t> (at + i)] = static_cast<float> (0.8 * std::sin (2 * M_PI * hzPerBar[static_cast<size_t> (s / 16)] * t) * std::exp (-t / 0.006));
        }
    }
    l.right = l.left;
    engine::buildSliceMap (l);
    return l;
}

// Plays a chain (host running from beat 0, note held) and returns the frequency class
// (crossings in 200 samples / 9, so 1 kHz -> 1, 2 kHz -> 2, ...) of every step's burst.
static std::vector<int> playChain (const engine::ChainSetup& chain, int steps, engine::PlayerParams p = {})
{
    engine::Player player;
    player.prepare (sr);
    player.setChain (chain);
    const int samples = static_cast<int> (steps * sr * 0.125) + 2000;
    std::vector<float> out (static_cast<size_t> (samples), 0.0f), r (out.size(), 0.0f);
    player.noteOn (60);
    for (int pos = 0; pos < samples; pos += 512)
    {
        const int n = std::min (512, samples - pos);
        player.render (out.data() + pos, r.data() + pos, n, { true, pos * 2.0 / sr, 120.0 }, p);
    }
    std::vector<int> classes;
    for (int k = 0; k < steps; ++k)
    {
        const int at = static_cast<int> (std::lround ((k * 0.125 + burstDelay) * sr));
        const int z = zeroCrossings (out, at + 5, at + 205);
        classes.push_back (static_cast<int> (std::lround (z / 9.0)));
    }
    return classes;
}

static void testSliceDecay()
{
    // a steady level, so the envelope is all we see
    const auto dc = makeLoop (120.0, 2, 0.0, 0.5f);
    const int step = static_cast<int> (sr * 60.0 / 120.0 / 4.0);
    const int samples = step * 8;
    engine::PlayerParams p;
    p.decayMs = 50.0f;
    auto out = play (dc, 120.0, 0.0, samples, p);
    const auto at = [&] (int k, double ms) { return std::abs (out[static_cast<size_t> (k * step + static_cast<int> (ms * 0.001 * sr))]); };
    const double hold = engine::SliceVoice::decayHoldSeconds * 1000.0;
    CHECK (at (2, 3.0) > 0.45f, "decay: the hit itself plays untouched");
    CHECK (std::abs (20.0 * std::log10 (at (2, hold + 25.0) / 0.5f) + 30.0) < 1.5, "decay 50 ms: -30 dB halfway");
    CHECK (at (2, hold + 60.0) < 1e-4f, "decay 50 ms: silent after the decay time");
    CHECK (at (3, 3.0) > 0.45f, "decay: every slice starts its own envelope");

    float maxJump = 0.0f;
    for (size_t i = 1; i < out.size(); ++i)
        maxJump = std::max (maxJump, std::abs (out[i] - out[i - 1]));
    CHECK (allFinite (out) && maxJump < 0.05f, "decay: no clicks");

    // with repeats every repeat is a new hit
    p.glitch.repeat = 1.0f;
    p.glitch.repeatBeats = 0.0625; // 1/64: two repeats per step
    auto rep = play (dc, 120.0, 0.0, samples, p);
    CHECK (std::abs (rep[static_cast<size_t> (2 * step + step / 2 + static_cast<int> (0.003 * sr))]) > 0.45f,
           "decay with repeats: each repeat restarts the envelope");
}

static void testChainOrder()
{
    bool seqOk = true;
    for (long long q = -5; q < 10; ++q)
        seqOk = seqOk && engine::chainIndex (engine::Order::sequential, q, 3) == engine::floorMod (q, 3);
    CHECK (seqOk, "sequential order cycles through the slots");


    int counts[4] {};
    for (long long q = 0; q < 4000; ++q)
        ++counts[engine::chainIndex (engine::Order::random, q, 4)];
    CHECK (counts[0] > 850 && counts[1] > 850 && counts[2] > 850 && counts[3] > 850, "random order picks every slot about equally");
    CHECK (engine::chainIndex (engine::Order::random, 17, 4) == engine::chainIndex (engine::Order::random, 17, 4),
           "random order is repeatable for the same position");
}

static void testChainPlayback()
{
    const auto a = makeToneLoop (120.0, { 1000.0, 1000.0 });
    const auto b = makeToneLoop (120.0, { 2000.0, 3000.0 });

    engine::ChainSetup chain;
    chain.addSlot (&a);
    chain.addSlot (&b);
    chain.switchBeats = 4.0;
    auto c = playChain (chain, 64);
    CHECK (c[0] == 1 && c[15] == 1 && c[16] == 3 && c[31] == 3 && c[32] == 1 && c[48] == 3,
           "sequential, 1 bar: A, B, A, B; switches exactly on the bar; B keeps its place (plays its 2nd bar)");

    chain.switchBeats = 1.0; // 1/4
    c = playChain (chain, 16);
    CHECK (c[0] == 1 && c[3] == 1 && c[4] == 2 && c[8] == 1 && c[12] == 2, "switch every 1/4: changes every beat");
    chain.switchBeats = 4.0;

    chain.sliceMix = 1.0f;
    c = playChain (chain, 32);
    CHECK (c[0] == 2 && c[15] == 2 && c[16] == 1, "Slice Mix 100 %: every slice comes from the other slot");

    chain.sliceMix = 0.5f;
    c = playChain (chain, 64);
    int fromOther = 0;
    for (int k = 0; k < 64; ++k)
    {
        const bool inA = (k / 16) % 2 == 0;
        fromOther += inA ? (c[static_cast<size_t> (k)] != 1) : (c[static_cast<size_t> (k)] == 1);
    }
    CHECK (fromOther > 18 && fromOther < 46, "Slice Mix 50 %: about half the slices come from the other slot");
    CHECK (playChain (chain, 64) == c, "Slice Mix is repeatable (same position, same slices)");
}

// ------------------------------------------------------------------------- glitch

static void testGlitchDice()
{
    engine::GlitchParams g;
    g.repeat = 0.5f;
    g.tapeStop = 0.5f;
    int rep = 0, tape = 0, both = 0;
    for (long long k = 0; k < 4000; ++k)
    {
        auto fx = engine::rollStep (k, g);
        rep += fx.repeat;
        tape += fx.tapeStop;
        both += fx.repeat && fx.tapeStop;
    }
    CHECK (both == 0, "repeat and tape stop never hit the same step");
    CHECK (rep > 1300 && rep < 1700 && tape > 1300 && tape < 1700, "probabilities hold (50 % each, ties split)");

    g = {};
    g.reverse = 0.5f;
    int rev = 0;
    for (long long k = 0; k < 4000; ++k)
        rev += engine::rollStep (k, g).reverse;
    CHECK (rev > 1850 && rev < 2150, "a 50 % glitch hits about half the steps");
    g.reverse = 0.0f;
    CHECK (! engine::rollStep (3, g).reverse, "0 % never glitches");


}

// Plays a single loop with the given glitch settings, host from beat 0, note held.
static std::vector<float> playGlitch (const engine::Loop& loop, engine::PlayerParams p, int samples)
{
    engine::Player player;
    player.prepare (sr);
    engine::ChainSetup chain;
    chain.addSlot (&loop);
    player.setChain (chain);
    std::vector<float> out (static_cast<size_t> (samples), 0.0f), r (out.size(), 0.0f);
    player.noteOn (60);
    for (int pos = 0; pos < samples; pos += 512)
    {
        const int n = std::min (512, samples - pos);
        player.render (out.data() + pos, r.data() + pos, n, { true, pos * 2.0 / sr, 120.0 }, p);
    }
    return out;
}

static double energy (const std::vector<float>& x, int from, int to)
{
    double e = 0.0;
    for (int i = from; i < to; ++i)
        e += static_cast<double> (x[static_cast<size_t> (i)]) * x[static_cast<size_t> (i)];
    return e;
}

static void testGlitchPlayback()
{
    const auto loop = makeLoop (120.0, 2);
    const int step = static_cast<int> (sr * 0.125);
    const int bar = 88200; // exactly one bar at 120 BPM (16 * 5512.5 samples)

    engine::PlayerParams p;
    p.glitch.reverse = 1.0f;
    auto rev = playGlitch (loop, p, bar);
    bool tailFirst = true;
    for (int k = 1; k < 15; ++k)
        tailFirst = tailFirst && energy (rev, k * step + step / 2, (k + 1) * step) > 10.0 * energy (rev, k * step, k * step + step / 2);
    CHECK (tailFirst, "reverse: every slice plays backwards (its hit lands at the end)");

    p = {};
    p.glitch.skip = 1.0f;
    auto skip = playGlitch (loop, p, bar);
    CHECK (energy (skip, 0, bar) < 1e-9, "skip 100 %: silence");

    p = {};
    p.glitch.repeat = 1.0f;
    p.glitch.repeatBeats = 0.0625; // 1/64: four repeats per 1/16
    auto rep = playGlitch (loop, p, step * 2);
    auto rb = burstStarts (std::vector<float> (rep.begin(), rep.begin() + step));
    const int repLen = step / 4;
    CHECK (rb.size() == 4 && std::abs (rb[1] - rb[0] - repLen) <= 3 && std::abs (rb[3] - rb[0] - 3 * repLen) <= 3,
           "repeat 1/64: the slice restarts four times per 1/16 step");

    p.glitch.repeatPitch = 12.0f;
    auto up = playGlitch (loop, p, step);
    auto ub = burstStarts (std::vector<float> (up.begin(), up.begin() + step));
    const int z0 = ub.size() == 4 ? zeroCrossings (up, ub[0] + 5, ub[0] + 105) : 0;
    const int z3 = ub.size() == 4 ? zeroCrossings (up, ub[3] + 5, ub[3] + 105) : 0;
    CHECK (std::abs (z3 - 2 * z0) <= 2, "repeat pitch +12: the last repeat is an octave up");

    p.glitch.repeatPitch = 0.0f;
    p.glitch.repeatDecay = 0.75f;
    auto dec = playGlitch (loop, p, step);
    const double e0 = energy (dec, 0, repLen), e3 = energy (dec, 3 * repLen, 4 * repLen);
    CHECK (e3 < e0 * 0.1 && e3 > e0 * 0.03, "repeat decay 75 %: the last repeat is at a quarter level");

    // tape stop on a steady 1 kHz tone: the pitch falls and it ends silent
    engine::Loop tone = makeLoop (120.0, 1, 0.0, 0.0f);
    for (int i = 0; i < tone.length(); ++i)
        tone.left[static_cast<size_t> (i)] = static_cast<float> (0.5 * std::sin (2 * M_PI * 1000.0 * i / sr));
    tone.right = tone.left;
    engine::buildSliceMap (tone);
    p = {};
    p.glitch.tapeStop = 1.0f;
    auto tape = playGlitch (tone, p, step * 2);
    const int zFirst = zeroCrossings (tape, step + 50, step + 50 + step / 4);
    const int zLate = zeroCrossings (tape, step + step / 2, step + step / 2 + step / 4);
    CHECK (zLate < zFirst * 0.75 && std::abs (tape[static_cast<size_t> (2 * step - 10)]) < 0.01f,
           "tape stop: slows down over the step and ends silent");

    auto normal = playGlitch (loop, {}, bar);

    // scramble: a loop whose every 1/16 has its own tone, so we can tell slices apart
    engine::Loop steps = makeLoop (120.0, 1, 0.0, 0.0f);
    steps.onsets.clear();
    for (int k = 0; k < 16; ++k)
        for (int i = 0; i < step; ++i)
            steps.left[static_cast<size_t> (k * step + i)] = static_cast<float> (0.5 * std::sin (2 * M_PI * (400.0 + 150.0 * k) * i / sr));
    steps.right = steps.left;
    engine::buildSliceMap (steps);
    p = {};
    p.glitch.scramble = 1.0f;
    auto scr = playGlitch (steps, p, bar);
    int moved = 0;
    for (int k = 0; k < 16; ++k)
    {
        const int z = zeroCrossings (scr, k * step + 200, k * step + 1200);
        const int expect = zeroCrossings (steps.left, k * step + 200, k * step + 1200);
        moved += std::abs (z - expect) > 1;
    }
    CHECK (moved >= 11, "scramble 100 %: slices are swapped for others of the same loop");
    CHECK (playGlitch (steps, p, bar) == scr, "scramble is repeatable");


    // half-time: hits twice as far apart, at their own pitch
    p = {};
    p.glitch.halfTime = true;
    auto half = playGlitch (loop, p, bar);
    auto hb = burstStarts (half);
    CHECK (hb.size() == 8 && std::abs (hb[1] - hb[0] - 2 * step) <= 3
               && std::abs (zeroCrossings (half, hb[1] + 5, hb[1] + 205) - zeroCrossings (normal, step + 137, step + 337)) <= 1,
           "half-time: the pattern moves at half speed, slices keep their pitch");

    // everything at once on a steady signal: no clicks
    const auto dc = makeLoop (120.0, 2, 0.0, 0.5f);
    p = {};
    p.glitch.repeat = 0.4f;
    p.glitch.repeatBeats = 0.03125;
    p.glitch.repeatPitch = 7.0f;
    p.glitch.reverse = 0.4f;
    p.glitch.tapeStop = 0.3f;
    p.glitch.skip = 0.2f;
    p.glitch.scramble = 0.4f;
    auto busy = playGlitch (dc, p, bar * 2);
    float maxJump = 0.0f;
    for (size_t i = 1; i < busy.size(); ++i)
        maxJump = std::max (maxJump, std::abs (busy[i] - busy[i - 1]));
    CHECK (allFinite (busy) && maxJump < 0.05f, "all glitches at once: no clicks, no NaNs");
}

// ------------------------------------------------------------------------- character

static std::vector<float> sine (double hz, double amp, int n, double rate = 48000.0)
{
    std::vector<float> v (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        v[static_cast<size_t> (i)] = static_cast<float> (amp * std::sin (2 * M_PI * hz * i / rate));
    return v;
}

static double rmsDb (const std::vector<float>& x, int from, int to)
{
    return 10.0 * std::log10 (energy (x, from, to) / (to - from) + 1e-20);
}

// Level (dB) of one frequency in x, by correlating with a sine/cosine pair.
static double toneDb (const std::vector<float>& x, double hz, int from, int to, double rate = 48000.0)
{
    double c = 0.0, s = 0.0;
    for (int i = from; i < to; ++i)
    {
        c += x[static_cast<size_t> (i)] * std::cos (2 * M_PI * hz * i / rate);
        s += x[static_cast<size_t> (i)] * std::sin (2 * M_PI * hz * i / rate);
    }
    const double amp = 2.0 * std::sqrt (c * c + s * s) / (to - from);
    return 20.0 * std::log10 (amp + 1e-12);
}

static std::vector<float> runCharacter (std::vector<float> x, const dsp::CharacterParams& p, int block = 256)
{
    dsp::Character ch;
    ch.prepare (48000.0, block);
    std::vector<float> r = x;
    for (size_t pos = 0; pos < x.size(); pos += static_cast<size_t> (block))
    {
        const int n = static_cast<int> (std::min<size_t> (static_cast<size_t> (block), x.size() - pos));
        ch.process (x.data() + pos, r.data() + pos, n, p);
    }
    return x;
}

// A drum-like hit every 250 ms: sharp attack, long decaying body.
static std::vector<float> drumHits (int n)
{
    std::vector<float> v (static_cast<size_t> (n), 0.0f);
    for (int at = 0; at < n; at += 12000)
        for (int i = 0; i < 11000 && at + i < n; ++i)
        {
            const double t = i / 48000.0;
            v[static_cast<size_t> (at + i)] = static_cast<float> (0.5 * std::sin (2 * M_PI * 180.0 * t) * std::exp (-t / 0.06));
        }
    return v;
}

static void testCharacter()
{
    const int n = 48000;
    dsp::CharacterParams neutral;
    const auto music = drumHits (n);
    CHECK (runCharacter (music, neutral) == music, "neutral settings: the character chain is an exact bypass");

    // transients
    dsp::CharacterParams p;
    p.attack = 1.0f;
    auto punchy = runCharacter (music, p);
    p.attack = -1.0f;
    auto soft = runCharacter (music, p);
    const int hit = 24000;
    auto peakIn = [&] (const std::vector<float>& v, int a, int b) { float m = 0; for (int i = a; i < b; ++i) m = std::max (m, std::abs (v[static_cast<size_t> (i)])); return m; };
    CHECK (peakIn (punchy, hit, hit + 300) > 1.5f * peakIn (music, hit, hit + 300)
               && std::abs (rmsDb (punchy, hit + 4000, hit + 8000) - rmsDb (music, hit + 4000, hit + 8000)) < 3.0,
           "attack +100 %: hits get sharper, the body stays (within 3 dB)");
    CHECK (peakIn (soft, hit, hit + 300) < 0.7f * peakIn (music, hit, hit + 300), "attack -100 %: hits get softer");

    // drive
    const auto tone = sine (220.0, 0.3, n);
    p = {};
    p.drive = 1.0f;
    auto tape = runCharacter (tone, p);
    const int a = 24000, b = 48000;
    CHECK (std::abs (rmsDb (tape, a, b) - rmsDb (tone, a, b)) < 1.5, "drive 100 %: auto gain keeps the level (within 1.5 dB)");
    CHECK (toneDb (tape, 660.0, a, b) - toneDb (tape, 220.0, a, b) > -20.0, "drive (tape): strong odd harmonics");
    CHECK (toneDb (tape, 440.0, a, b) - toneDb (tape, 220.0, a, b) < -50.0, "drive (tape): symmetric, no even harmonics");
    p.driveType = dsp::DriveType::tube;
    p.drive = 0.5f; // (fully driven, any curve turns a sine into a near-square: odd harmonics only)
    auto tube = runCharacter (tone, p);
    CHECK (toneDb (tube, 440.0, a, b) - toneDb (tube, 220.0, a, b) > -25.0, "drive (tube): adds even harmonics");
    p.drive = 1.0f;
    float mean = 0.0f;
    for (int i = a; i < b; ++i)
        mean += tube[static_cast<size_t> (i)];
    CHECK (std::abs (mean / (b - a)) < 1e-3f, "drive (tube): no DC offset");
    p.driveType = dsp::DriveType::hard;
    auto hard = runCharacter (tone, p);
    CHECK (allFinite (hard) && toneDb (hard, 660.0, a, b) - toneDb (hard, 220.0, a, b) > -15.0, "drive (hard): clipped, finite");
    p = {};
    p.drive = 0.3f;
    auto mild = runCharacter (tone, p);
    CHECK (toneDb (mild, 660.0, a, b) < toneDb (tape, 660.0, a, b) - 3.0, "more drive, more harmonics");

    // crunch
    p = {};
    p.bits = 4.0f;
    auto bits = runCharacter (tone, p);
    bool onGrid = true;
    for (int i = 0; i < n; ++i)
    {
        const float v = bits[static_cast<size_t> (i)] * 8.0f;
        onGrid = onGrid && std::abs (v - std::round (v)) < 1e-4f;
    }
    CHECK (onGrid, "4 bits: every sample sits on one of 16 levels");
    p = {};
    p.rateHz = 6000.0f;
    auto dec = runCharacter (tone, p);
    int changes = 0;
    for (int i = 1; i < n; ++i)
        changes += dec[static_cast<size_t> (i)] != dec[static_cast<size_t> (i - 1)];
    CHECK (changes > 5800 && changes < 6200, "rate 6 kHz: the signal holds each value for 8 samples");
    auto high = runCharacter (sine (5000.0, 0.3, n), p);
    CHECK (toneDb (high, 1000.0, a, b) > -30.0, "rate reduction aliases on purpose (5 kHz folds to 1 kHz)");

    // filter
    p = {};
    p.cutoffHz = 1000.0f;
    const auto lo = sine (200.0, 0.3, n), hi = sine (8000.0, 0.3, n), mid = sine (1000.0, 0.3, n);
    CHECK (std::abs (rmsDb (runCharacter (lo, p), a, b) - rmsDb (lo, a, b)) < 1.0
               && rmsDb (runCharacter (hi, p), a, b) < rmsDb (hi, a, b) - 30.0,
           "low-pass 1 kHz: passes 200 Hz, cuts 8 kHz by > 30 dB");
    p.filterType = dsp::FilterType::highpass;
    CHECK (rmsDb (runCharacter (lo, p), a, b) < rmsDb (lo, a, b) - 20.0
               && std::abs (rmsDb (runCharacter (hi, p), a, b) - rmsDb (hi, a, b)) < 1.0,
           "high-pass 1 kHz: cuts 200 Hz, passes 8 kHz");
    p.filterType = dsp::FilterType::bandpass;
    p.resonance = 0.4f;
    CHECK (std::abs (rmsDb (runCharacter (mid, p), a, b) - rmsDb (mid, a, b)) < 1.0
               && rmsDb (runCharacter (lo, p), a, b) < rmsDb (lo, a, b) - 15.0,
           "band-pass 1 kHz (resonance 40 %): passes 1 kHz, cuts 200 Hz");
    p.resonance = 0.0f;
    p.filterType = dsp::FilterType::lowpass;
    p.resonance = 0.9f;
    CHECK (rmsDb (runCharacter (mid, p), a, b) > rmsDb (mid, a, b) + 15.0, "resonance 90 %: strong peak at the cutoff");

    // cutoff jump 20 kHz -> 200 Hz mid-signal: glides, no click
    dsp::Character ch;
    ch.prepare (48000.0, 256);
    auto sw = sine (100.0, 0.5, n);
    dsp::CharacterParams open;
    open.cutoffHz = 19000.0f;
    dsp::CharacterParams closed = open;
    closed.cutoffHz = 200.0f;
    closed.resonance = 0.5f;
    for (int pos = 0; pos < n; pos += 256)
        ch.process (sw.data() + pos, nullptr, std::min (256, n - pos), pos < n / 2 ? open : closed);
    float maxJump = 0.0f;
    for (int i = 1; i < n; ++i)
        maxJump = std::max (maxJump, std::abs (sw[static_cast<size_t> (i)] - sw[static_cast<size_t> (i - 1)]));
    CHECK (maxJump < 0.05f && allFinite (sw), "cutoff jumps glide without clicks");

    // switching curves / filter types / the filter on and off mid-signal: crossfades, no clicks
    {
        auto steady = sine (100.0, 0.5, n);
        auto maxStep = [] (const std::vector<float>& v) {
            float m = 0.0f;
            for (size_t i = 1; i < v.size(); ++i)
                m = std::max (m, std::abs (v[i] - v[i - 1]));
            return m;
        };
        // reference: the steepest step any of these settings produces when NOT switching
        float smooth = 0.0f;
        for (int dt = 0; dt < 3; ++dt)
            for (int ft = 0; ft < 3; ++ft)
                for (float fc : { 20000.0f, 400.0f })
                {
                    dsp::CharacterParams r;
                    r.drive = 0.8f;
                    r.driveType = static_cast<dsp::DriveType> (dt);
                    r.filterType = static_cast<dsp::FilterType> (ft);
                    r.cutoffHz = fc;
                    auto ref = runCharacter (steady, r);
                    smooth = std::max (smooth, maxStep (std::vector<float> (ref.begin() + 4800, ref.end())));
                }
        dsp::Character chs;
        chs.prepare (48000.0, 256);
        auto x = steady;
        dsp::CharacterParams q;
        q.drive = 0.8f;
        for (int pos = 0; pos < n; pos += 256)
        {
            const int seg = pos / 4800; // a new setting every 100 ms
            q.driveType = static_cast<dsp::DriveType> (seg % 3);
            q.filterType = static_cast<dsp::FilterType> ((seg / 3) % 3);
            q.cutoffHz = (seg % 2 == 0) ? 20000.0f : 400.0f; // also drops in and out of bypass
            chs.process (x.data() + pos, nullptr, std::min (256, n - pos), q);
        }
        CHECK (allFinite (x) && maxStep (std::vector<float> (x.begin() + 4800, x.end())) < 1.25f * smooth,
               "switching drive curves, filter types and filter on/off: no clicks (no step steeper than the settings themselves make)");
    }

    // output
    p = {};
    p.outputDb = -6.0f;
    CHECK (std::abs (rmsDb (runCharacter (tone, p), a, b) - rmsDb (tone, a, b) + 6.0) < 0.05, "output -6 dB");

    // everything at the extremes, odd block sizes: stays finite and bounded
    p = {};
    p.attack = 1.0f;
    p.drive = 1.0f;
    p.driveType = dsp::DriveType::hard;
    p.bits = 4.0f;
    p.rateHz = 2000.0f;
    p.resonance = 1.0f;
    p.cutoffHz = 60.0f;
    p.outputDb = 6.0f;
    auto wild = runCharacter (music, p, 97);
    float pk = 0.0f;
    for (float v : wild)
        pk = std::max (pk, std::abs (v));
    CHECK (allFinite (wild) && pk < 40.0f, "extreme settings stay finite");
}

// ------------------------------------------------------------------------- limiter

static void testSpace()
{
    using dsp::Space;
    using dsp::SpaceParams;
    using dsp::SpaceType;
    const int n = static_cast<int> (sr * 3.0);
    std::vector<float> noise (static_cast<size_t> (n));
    unsigned seed = 1;
    for (auto& v : noise)
        v = 0.3f * (static_cast<float> ((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.0f - 0.5f);

    auto run = [&] (const std::vector<float>& inL, SpaceParams p, std::vector<float>* outR = nullptr,
                    std::function<void (int, SpaceParams&)> change = {}) {
        Space space;
        space.prepare (sr);
        auto l = inL, r = inL;
        for (int pos = 0; pos < n; pos += 256)
        {
            if (change)
                change (pos, p);
            const int m = std::min (256, n - pos);
            space.process (l.data() + pos, r.data() + pos, m, p);
        }
        if (outR != nullptr)
            *outR = r;
        return l;
    };

    // Mix 0: an exact bypass
    SpaceParams p;
    p.type = SpaceType::plate;
    p.mix = 0.0f;
    CHECK (run (noise, p) == noise, "space mix 0 %: output is the input, bit for bit");

    // an impulse: Room at Size 0 dies away fast, Plate at full Size rings for seconds
    std::vector<float> click (static_cast<size_t> (n), 0.0f);
    click[100] = 1.0f;
    auto energy = [&] (const std::vector<float>& x, double from, double to) {
        double e = 0.0;
        for (int i = static_cast<int> (from * sr); i < static_cast<int> (to * sr); ++i)
            e += static_cast<double> (x[static_cast<size_t> (i)]) * x[static_cast<size_t> (i)];
        return 10.0 * std::log10 (e + 1e-30);
    };
    p = {};
    p.type = SpaceType::room;
    p.size = 0.0f;
    p.mix = 1.0f;
    auto room = run (click, p);
    CHECK (allFinite (room) && energy (room, 0.0, 0.1) > -20.0, "room: a tail follows the impulse");
    CHECK (energy (room, 0.5, 1.0) < energy (room, 0.0, 0.1) - 60.0, "room, size 0: gone 60 dB down within half a second");
    p.type = SpaceType::plate;
    p.size = 1.0f;
    auto plate = run (click, p);
    CHECK (allFinite (plate) && energy (plate, 1.0, 1.5) > energy (plate, 0.0, 0.5) - 25.0, "plate, full size: still ringing after a second");

    // Dub at 120 BPM: dotted 1/8 = 0.375 s, left first, then right (ping-pong)
    p = {};
    p.type = SpaceType::dub;
    p.size = 0.5f;
    p.mix = 1.0f;
    p.bpm = 120.0;
    std::vector<float> right;
    auto dubL = run (click, p, &right);
    auto peakAt = [&] (const std::vector<float>& x) {
        int best = static_cast<int> (0.05 * sr); // after the dry click (Mix ramps in)
        for (int i = best; i < static_cast<int> (0.6 * sr); ++i)
            if (std::abs (x[static_cast<size_t> (i)]) > std::abs (x[static_cast<size_t> (best)]))
                best = i;
        return (best - 100) / sr;
    };
    CHECK (std::abs (peakAt (dubL) - 0.375) < 0.003, "dub: first echo on the left after a dotted 1/8 (0.375 s at 120 BPM)");
    CHECK (energy (right, 0.05, 0.7) < energy (right, 0.7, 0.8) - 20.0, "dub: the next echo answers on the right");
    p.size = 1.0f;
    CHECK (allFinite (run (noise, p)), "dub at full feedback stays finite");

    // switching types and sizes while it plays: no clicks, bounded
    std::vector<float> tone (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        tone[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * 3.14159265358979 * 220.0 * i / sr));
    p = {};
    p.mix = 0.5f;
    auto switched = run (tone, p, nullptr, [&] (int pos, SpaceParams& q) {
        const int seg = pos / static_cast<int> (0.25 * sr);
        q.type = static_cast<SpaceType> (seg % 3);
        q.size = (seg % 2 == 0) ? 0.2f : 0.9f;
        q.bpm = (seg % 4 == 0) ? 90.0 : 140.0;
    });
    float steepest = 0.0f, loudest = 0.0f;
    for (size_t i = 1; i < switched.size(); ++i)
    {
        steepest = std::max (steepest, std::abs (switched[i] - switched[i - 1]));
        loudest = std::max (loudest, std::abs (switched[i]));
    }
    CHECK (allFinite (switched) && loudest < 2.0f && steepest < 0.2f,
           "switching type, size and tempo while playing: bounded, no clicks");

    // back to Mix 0: an exact bypass again once the ramp is done
    p = {};
    p.type = SpaceType::room;
    p.mix = 0.6f;
    auto back = run (noise, p, nullptr, [&] (int pos, SpaceParams& q) { q.mix = pos < n / 2 ? 0.6f : 0.0f; });
    bool exact = true;
    for (int i = n / 2 + static_cast<int> (0.1 * sr); i < n; ++i)
        exact = exact && back[static_cast<size_t> (i)] == noise[static_cast<size_t> (i)];
    CHECK (exact, "space mix back to 0: exact bypass again");
}

static void testLimiter()
{
    dsp::Limiter lim;
    lim.prepare (48000.0);
    const int lat = lim.latencySamples();
    const float ceiling = std::pow (10.0f, dsp::Limiter::ceilingDb / 20.0f);

    // quiet signal: passes untouched, just delayed
    auto quiet = sine (440.0, 0.5, 4800);
    auto l = quiet, r = quiet;
    lim.process (l.data(), r.data(), static_cast<int> (l.size()));
    float err = 0.0f;
    for (size_t i = static_cast<size_t> (lat); i < l.size(); ++i)
        err = std::max (err, std::abs (l[i] - quiet[i - static_cast<size_t> (lat)]));
    CHECK (err < 1e-6f && lim.takeMinGain() == 1.0f, "limiter: below the ceiling the signal is only delayed");

    // hot transients over a quiet bed: never above the ceiling, bed recovers afterwards
    lim.reset();
    std::vector<float> hot (48000, 0.0f);
    for (size_t i = 0; i < hot.size(); ++i)
        hot[i] = static_cast<float> (0.3 * std::sin (2 * M_PI * 220.0 * static_cast<double> (i) / 48000.0));
    for (int at : { 4800, 12000, 12010 })
        for (int i = 0; i < 300; ++i)
            hot[static_cast<size_t> (at + i)] += (i % 2 == 0 ? 1.0f : -1.0f) * 1.8f * std::exp (-i / 80.0f);
    l = hot;
    r = hot;
    for (size_t pos = 0; pos < l.size(); pos += 128)
        lim.process (l.data() + pos, r.data() + pos, static_cast<int> (std::min<size_t> (128, l.size() - pos)));
    float pk = 0.0f;
    for (float v : l)
        pk = std::max (pk, std::abs (v));
    CHECK (pk <= ceiling + 1e-4f, "limiter: peaks never pass the ceiling");
    CHECK (lim.takeMinGain() < 0.6f, "limiter: reports its gain reduction");
    const double before = rmsDb (hot, 40000 - lat, 47000 - lat), after = rmsDb (l, 40000, 47000);
    CHECK (std::abs (after - before) < 0.1, "limiter: the gain recovers after the peaks");
}

// ------------------------------------------------------------------------- playhead

static void testPlayhead()
{
    const auto loop = makeLoop (120.0, 2);
    engine::Player player;
    player.prepare (sr);
    player.setLoop (&loop);
    engine::PlayerParams p;
    CHECK (player.playhead().loop == nullptr, "playhead: nothing before a note");
    player.noteOn (60);
    std::vector<float> out (22050, 0.0f), r (out.size(), 0.0f);
    player.render (out.data(), r.data(), static_cast<int> (out.size()), { true, 0.0, 120.0 }, p);
    const auto head = player.playhead();
    CHECK (head.loop == &loop && std::abs (head.position - 22050.0) < 300.0, "playhead: follows the slice being played");
}

int main()
{
    testNoteValues();
    testSliceMap();
    testStepGrid();
    testAnalysis();
    testPlayerTiming();
    testPlayerContinuity();
    testPlayerFeel();
    testPlayerTransport();
    testSliceDecay();
    testChainOrder();
    testChainPlayback();
    testGlitchDice();
    testGlitchPlayback();
    testCharacter();
    testSpace();
    testLimiter();
    testPlayhead();
    std::printf (failures == 0 ? "\nall tests passed\n" : "\n%d test(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
