#pragma once

// The playback core (plain C++, no JUCE): turns held notes and the host transport
// into sample-accurate slice triggers.
//
// While a note is held, every 1/16 step plays the matching slice of the current loop,
// in sync with the host (or from the note-on while the host is stopped). The note
// transposes the loop: referenceNote (C3) plays it at its original pitch.
//
// Which loop a step plays comes from the chain (engine/Chain.h): the slot loop of the
// step's period, sometimes another one (Slice Mix). Then the glitch dice
// (engine/GlitchDice.h) decide whether the step is scrambled, skipped, reversed,
// repeated or tape-stopped.
//
// Slice-sync plays every slice at its own speed (any tempo, no stretching); Repitch
// scales the speed by host tempo / loop tempo, so pitch follows tempo.

#include "engine/Chain.h"
#include "engine/GlitchDice.h"
#include "engine/Loop.h"
#include "engine/Sequencer.h"
#include "engine/SliceVoice.h"

#include <array>
#include <cmath>

namespace engine
{
enum class Mode { sliceSync = 0, repitch = 1 };

struct PlayerParams
{
    Mode mode = Mode::sliceSync;
    float pitchSemis = 0.0f;
    float swing = 0.0f;         // 0..0.75
    float decayMs = 0.0f;       // per-slice decay to -60 dB; 0 = off
    GlitchParams glitch;
};

struct Transport
{
    bool playing = false;  // host transport running (ppq is meaningful)
    double ppq = 0.0;      // host beat position at the first sample of the render call
    double bpm = 120.0;
};

class Player
{
public:
    static constexpr int numVoices = 16;
    static constexpr int noteReleaseFade = 256;
    static constexpr int referenceNote = 60; // C3 (Ableton naming) plays the loop at its own pitch

    void prepare (double sr)
    {
        sampleRate = sr;
        reset();
    }

    void reset()
    {
        for (auto& v : voices)
            v.kill();
        held.fill (false);
        heldCount = 0;
        gate = false;
        haveBeat = false;
    }

    // Where the loops come from, set before every render. Loops must stay alive while
    // voices still read them; the processor keeps replaced loops around for a while.
    void setChain (const ChainSetup& c) { chain = c; }

    // Shortcut: a single loop, no chain.
    void setLoop (const Loop* l)
    {
        chain = {};
        chain.addSlot (l);
    }

    void noteOn (int note)
    {
        if (note < 0 || note > 127)
            return;
        if (! held[static_cast<size_t> (note)])
        {
            held[static_cast<size_t> (note)] = true;
            ++heldCount;
        }
        lastNote = note;
        if (! gate)
        {
            gate = true;
            haveBeat = false;
            pendingCatchUp = true;
        }
    }

    void noteOff (int note)
    {
        if (note < 0 || note > 127 || ! held[static_cast<size_t> (note)])
            return;
        held[static_cast<size_t> (note)] = false;
        --heldCount;
        if (heldCount == 0)
            stopSequence();
    }

    void allNotesOff()
    {
        held.fill (false);
        heldCount = 0;
        stopSequence();
    }

    // What the steps since the last call played: loop, slice and glitches (for the
    // waveform display). Skipped steps are included. Audio thread; no allocation.
    struct StepEvent
    {
        const Loop* loop = nullptr;
        int slice = 0;
        StepFx fx;
    };
    template <typename Fn>
    void drainSteps (Fn&& fn)
    {
        for (int i = 0; i < numEvents; ++i)
            fn (events[static_cast<size_t> (i)]);
        numEvents = 0;
    }

    bool isRunning() const { return gate; }
    long long currentStep() const { return lastStep; }
    const Loop* lastPlayed() const { return lastPlayedLoop; }

    // The newest voice still sounding (not fading out): its loop and read position in
    // source samples, wrapped into the loop. loop is null when nothing plays.
    struct Playhead
    {
        const Loop* loop = nullptr;
        double position = 0.0;
    };
    Playhead playhead() const
    {
        const SliceVoice* newest = nullptr;
        for (auto& v : voices)
            if (v.isActive() && ! v.isReleasing() && (newest == nullptr || v.age() > newest->age()))
                newest = &v;
        if (newest == nullptr || newest->currentLoop()->length() <= 0)
            return {};
        const double len = newest->currentLoop()->length();
        double pos = std::fmod (newest->position(), len);
        if (pos < 0.0)
            pos += len;
        return { newest->currentLoop(), pos };
    }


    // Renders n samples, adding into left/right (right may be null for mono).
    void render (float* left, float* right, int n, const Transport& t, const PlayerParams& p)
    {
        bpm = t.bpm > 1.0 ? t.bpm : 120.0;
        if (! gate)
        {
            renderVoices (left, right, 0, n);
            return;
        }

        const double bps = bpm / 60.0 / sampleRate; // beats per sample
        const bool hostMode = t.playing;
        double b0;
        if (hostMode)
        {
            b0 = t.ppq;
            if (! haveBeat || ! usingHost || std::abs (b0 - beat) > 2.0 * bps)
                pendingCatchUp = true; // started, switched to host, or the host jumped
        }
        else
        {
            if (! haveBeat)
                beat = 0.0; // run from the note-on
            b0 = beat;      // (if the host just stopped, carry on from where it was)
        }
        usingHost = hostMode;
        haveBeat = true;

        // Half-time: the pattern moves at half speed, every slice keeps its own speed.
        const auto grid = StepGrid::make (hostStepBeats (p), p.swing);
        const double b1 = b0 + n * bps;

        // Each slice starts where its audio sits in the loop: on the grid, or a little
        // earlier when the cut moved in front of an early hit. So the drummer's feel
        // survives and, at the loop's own tempo, slices join seamlessly.
        auto startOf = [&] (long long k) { return grid.stepStart (k) + sliceOffsetBeats (k, p); };

        if (pendingCatchUp)
        {
            pendingCatchUp = false;
            auto k = grid.stepAt (b0);
            if (b0 >= startOf (k + 1))
                ++k;
            const double into = b0 - startOf (k);
            if (into > 1e-9) // mid-step: join the step already in progress
                triggerStep (k, into, startOf (k + 1) - startOf (k), bps, p);
        }

        int cursor = 0;
        for (auto k = grid.stepAt (b0), last = grid.stepAt (b1) + 1; k <= last; ++k)
        {
            const double startBeat = startOf (k);
            if (startBeat < b0 || startBeat >= b1)
                continue;
            const int at = std::clamp (static_cast<int> (std::lround ((startBeat - b0) / bps)), cursor, n);
            renderVoices (left, right, cursor, at - cursor);
            cursor = at;
            triggerStep (k, 0.0, startOf (k + 1) - startBeat, bps, p);
        }
        renderVoices (left, right, cursor, n - cursor);
        beat = b1;
    }

private:
    double rateFor (const Loop& l, const PlayerParams& p) const
    {
        const double semis = static_cast<double> (p.pitchSemis) + (lastNote - referenceNote);
        double r = std::pow (2.0, semis / 12.0) * l.sampleRate / sampleRate;
        if (p.mode == Mode::repitch && l.bpm > 1.0)
            r *= bpm / l.bpm;
        return r;
    }

    static double patternScale (const PlayerParams& p) { return p.glitch.halfTime ? 2.0 : 1.0; }

    // Length of one step in host beats.
    static double hostStepBeats (const PlayerParams& p)
    {
        return notes::stepBeats * patternScale (p);
    }

    long long stepsPerPeriod (const PlayerParams& p) const
    {
        return std::max (1LL, static_cast<long long> (std::llround (chain.switchBeats / hostStepBeats (p))));
    }

    struct Resolved
    {
        const Loop* loop = nullptr;
        int slice = 0;
        StepFx fx;
    };

    // The loop, slice and glitches of step k. Deterministic, so the start-time lookup
    // and the trigger itself always agree.
    Resolved resolve (long long k, const PlayerParams& p) const
    {
        const auto spp = stepsPerPeriod (p);
        const auto period = floorDiv (k, spp);
        const Loop* l = chain.loopForPeriod (period);
        if (chain.sliceMix > 0.0f && unitOf (hashOf (Salt::sliceMix, k)) < chain.sliceMix)
            if (auto* other = chain.otherLoop (k, l))
                l = other;
        if (l == nullptr || l->length() < 4 || l->numSlices() < 1)
            return {};
        // every loop keeps its place in the bar when the chain switches
        const int numSlices = l->numSlices();
        Resolved r { l, static_cast<int> (floorMod (k, numSlices)), rollStep (k, p.glitch) };
        if (r.fx.scramble)
            r.slice = static_cast<int> (r.fx.scrambleHash % static_cast<std::uint64_t> (numSlices));
        return r;
    }

    // How far (in host beats, <= 0) the slice played at step k starts before its grid line.
    double sliceOffsetBeats (long long k, const PlayerParams& p) const
    {
        const auto r = resolve (k, p);
        if (r.loop == nullptr || r.fx.skip || r.fx.reverse)
            return 0.0;
        const auto& starts = r.loop->sliceStarts;
        const double len = r.loop->length();
        const double grid = r.slice * len / r.loop->numSlices();
        return std::min (0.0, (starts[static_cast<size_t> (r.slice)] - grid) / len * r.loop->beats()) * patternScale (p);
    }

    void chokeSequence()
    {
        for (auto& v : voices)
            if (v.isActive())
                v.release (SliceVoice::chokeFadeSamples);
    }

    void triggerStep (long long k, double intoBeats, double stepBeats, double bps, const PlayerParams& p)
    {
        lastStep = k;
        const auto r = resolve (k, p);
        if (r.loop != nullptr && numEvents < static_cast<int> (events.size()))
            events[static_cast<size_t> (numEvents++)] = { r.loop, r.slice, r.fx };
        if (r.loop == nullptr || r.fx.skip)
        {
            chokeSequence();
            return;
        }
        const Loop* loop = r.loop;
        lastPlayedLoop = loop;
        const auto& starts = loop->sliceStarts;
        const int slice = r.slice;

        const double rate = rateFor (*loop, p);
        const double stepSamples = stepBeats / bps;
        const double intoSamples = intoBeats / bps;
        const double gateSamples = stepSamples - intoSamples;
        const double sliceStart = starts[static_cast<size_t> (slice)];
        const double sliceEnd = starts[static_cast<size_t> (slice) + 1];
        const double src = sliceStart + intoSamples * rate;

        // Contiguous with what is already playing? Then just keep going (no fade, no dip).
        // (Not with Decay: every slice needs its own envelope.)
        if (intoBeats <= 0.0 && ! r.fx.changesPlayback() && p.decayMs <= 0.0f)
            for (auto& v : voices)
                if (v.isActive() && ! v.isReleasing() && v.isPlain() && v.currentLoop() == loop
                    && std::abs (v.rate() - rate) < 1e-9)
                {
                    const double len = loop->length();
                    double delta = std::fmod (v.position() - src, len);
                    if (delta > len * 0.5) delta -= len;
                    if (delta < -len * 0.5) delta += len;
                    if (std::abs (delta) <= SliceVoice::overrunSamples (*loop) + 2.0 * rate)
                    {
                        v.extend (v.position() - delta + (sliceEnd - src), gateSamples);
                        return;
                    }
                }

        chokeSequence();
        if (gateSamples < 1.0 || src >= sliceEnd - 1.0)
            return;

        SliceVoice::Start s;
        s.loop = loop;
        s.sliceStart = sliceStart;
        s.sliceEnd = sliceEnd;
        s.into = intoSamples * rate;
        s.rate = rate;
        s.gateSamples = gateSamples;
        s.fadeIn = intoBeats > 0.0 ? 64 : SliceVoice::fadeInSamples;
        if (p.decayMs > 0.0f)
        {
            s.decaySamples = p.decayMs * 0.001 * sampleRate;
            s.decayFrom = intoSamples;
        }
        applyFx (s, r.fx, bps, gateSamples, p);
        allocVoice().start (s, ++stamp);
    }

    static void applyFx (SliceVoice::Start& s, const StepFx& fx, double bps, double lengthSamples, const PlayerParams& p)
    {
        s.reverse = fx.reverse;
        if (s.reverse)
            s.into = 0.0;
        if (fx.repeat)
        {
            s.repeatSamples = p.glitch.repeatBeats / bps;
            s.repeatPitch = p.glitch.repeatPitch;
            s.repeatDecay = p.glitch.repeatDecay;
        }
        if (fx.tapeStop)
            s.tapeStopSamples = lengthSamples;
    }

    void stopSequence()
    {
        gate = false;
        haveBeat = false;
        for (auto& v : voices)
            if (v.isActive())
                v.release (noteReleaseFade);
    }

    SliceVoice& allocVoice()
    {
        SliceVoice* oldest = &voices[0];
        for (auto& v : voices)
        {
            if (! v.isActive())
                return v;
            if (v.age() < oldest->age())
                oldest = &v;
        }
        return *oldest;
    }

    void renderVoices (float* left, float* right, int from, int count)
    {
        if (count <= 0)
            return;
        for (auto& v : voices)
            v.render (left + from, right != nullptr ? right + from : nullptr, count);
    }

    std::array<SliceVoice, numVoices> voices;
    ChainSetup chain;
    const Loop* lastPlayedLoop = nullptr;
    double sampleRate = 44100.0;
    double bpm = 120.0;

    std::array<bool, 128> held {};
    int heldCount = 0;
    int lastNote = 60;

    bool gate = false;           // sequence running (Hold mode)
    bool pendingCatchUp = false; // join the step in progress on the next render
    bool haveBeat = false;
    bool usingHost = false;
    double beat = 0.0;           // beat position at the start of the next render
    long long lastStep = 0;
    unsigned long long stamp = 0;
    std::array<StepEvent, 32> events {};
    int numEvents = 0;
};
} // namespace engine
