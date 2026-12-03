// Dev tool: real-time performance check of the real processor.
//
// Runs processBlock at 48 kHz / 128 samples through several scenarios (idle, plain
// playback, heavy glitch + character, and every parameter changing every block) and
// reports, per scenario, the mean / 99.9th percentile / worst block time as a share of
// the real-time budget, plus any memory allocation made on the audio thread.
//
//   SmplPerfCheck [seconds per scenario]     exit code 1 if a limit is broken
#include "PluginProcessor.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <new>
#include <random>
#include <string>
#include <thread>

// --- allocation counter: counts operator new calls made while `inAudio` is set --------
namespace
{
thread_local bool inAudio = false;
std::atomic<long> audioAllocs { 0 };
} // namespace

void* operator new (std::size_t n)
{
    if (inAudio)
        audioAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

namespace
{
struct FakeHost : juce::AudioPlayHead
{
    double bpm = 172.0, ppq = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (ppq);
        p.setIsPlaying (true);
        return p;
    }
};

void set (SmplBreaksProcessor& proc, const char* id, float value)
{
    if (auto* p = proc.apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
}

void resetParams (SmplBreaksProcessor& proc)
{
    for (auto* p : proc.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            rp->setValueNotifyingHost (rp->getDefaultValue());
}

struct Result
{
    double meanPct, p999Pct, maxPct;
    long allocs;
};
} // namespace

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0); // every line reaches the log, even if a scenario crashes
    juce::ScopedJuceInitialiser_GUI juceInit;
    const double seconds = argc > 1 ? std::atof (argv[1]) : 10.0;
    constexpr double sr = 48000.0;
    constexpr int block = 128;
    const double budgetUs = block / sr * 1e6;

    SmplBreaksProcessor proc;
    proc.setSlotLoop (0, "factory:002_jungle_174bpm");
    proc.setSlotLoop (1, "factory:005_idm_155bpm");
    proc.setSlotLoop (2, "factory:001_funk_98bpm");
    proc.setSlotLoop (3, "factory:003_broken_130bpm");
    for (int i = 0; i < 100; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

    FakeHost host;
    proc.setPlayHead (&host);
    proc.setRateAndBufferSizeDetails (sr, block);
    proc.prepareToPlay (sr, block);
    juce::AudioBuffer<float> buf (2, block);
    std::mt19937 rng (1);

    auto run = [&] (const char* name, std::function<void (int)> tweak) {
        std::vector<double> times;
        const int blocks = static_cast<int> (seconds * sr / block);
        times.reserve (static_cast<size_t> (blocks));
        audioAllocs = 0;
        for (int b = 0; b < blocks; ++b)
        {
            if (tweak)
                tweak (b);
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.9f), 0);
            inAudio = true;
            const auto t0 = std::chrono::steady_clock::now();
            proc.processBlock (buf, midi);
            const auto t1 = std::chrono::steady_clock::now();
            inAudio = false;
            times.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());
            host.ppq += block * host.bpm / 60.0 / sr;
            if (b % 64 == 0) // let the message thread (loads) run now and then
                juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
        }
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        proc.processBlock (buf, off);

        double sum = 0.0;
        for (double t : times)
            sum += t;
        auto sorted = times;
        std::sort (sorted.begin(), sorted.end());
        Result r { 100.0 * sum / times.size() / budgetUs,
                   100.0 * sorted[static_cast<size_t> (sorted.size() * 0.999)] / budgetUs,
                   100.0 * sorted.back() / budgetUs,
                   audioAllocs.load() };
        const auto worstAt = std::max_element (times.begin(), times.end()) - times.begin();
        std::printf ("%-34s mean %5.1f %%  p99.9 %6.1f %%  worst %6.1f %% (block %ld)  audio-thread allocations %ld\n",
                     name, r.meanPct, r.p999Pct, r.maxPct, static_cast<long> (worstAt), r.allocs);
        return r;
    };

    auto heavy = [&] {
        set (proc, params::id::slotOn[1], 1);
        set (proc, params::id::slotOn[2], 1);
        set (proc, params::id::slotOn[3], 1);
        set (proc, params::id::switchEvery, 1);
        set (proc, params::id::order, 2);
        set (proc, params::id::sliceMix, 0.4f);
        set (proc, params::id::repeat, 0.4f);
        set (proc, params::id::repeatRate, 3);
        set (proc, params::id::repeatPitch, 7);
        set (proc, params::id::reverse, 0.3f);
        set (proc, params::id::scramble, 0.4f);
        set (proc, params::id::tapeStop, 0.1f);
        set (proc, params::id::attack, 0.6f);
        set (proc, params::id::decay, 150.0f);
        set (proc, params::id::drive, 0.6f);
        set (proc, params::id::driveType, 1);
        set (proc, params::id::bits, 10);
        set (proc, params::id::rate, 20000);
        set (proc, params::id::filterType, 0);
        set (proc, params::id::cutoff, 3000);
        set (proc, params::id::resonance, 0.5f);
        set (proc, params::id::spaceType, 1);
        set (proc, params::id::spaceSize, 0.8f);
        set (proc, params::id::spaceMix, 0.4f);
    };

    // Warm-up: play every slot for a second first. The very first block touches the loops'
    // memory for the first time (page faults), which says nothing about steady-state cost, so
    // its time is not measured. Allocations still count.
    int warmUpAllocs = 0;
    {
        for (int i = 0; i < params::numSlots; ++i)
            set (proc, params::id::slotOn[i], 1);
        set (proc, params::id::switchEvery, 0);
        audioAllocs = 0;
        for (int b = 0; b < static_cast<int> (sr / block); ++b)
        {
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.9f), 0);
            inAudio = true;
            proc.processBlock (buf, midi);
            inAudio = false;
            host.ppq += block * host.bpm / 60.0 / sr;
        }
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        proc.processBlock (buf, off);
        warmUpAllocs = audioAllocs.load();
        std::printf ("warm-up (1 s, all slots, not timed)  audio-thread allocations %d\n", warmUpAllocs);
    }

    std::vector<Result> results;
    resetParams (proc);
    results.push_back (run ("plain playback", nullptr));
    heavy();
    results.push_back (run ("heavy glitch + character", nullptr));

    // every parameter jumps to a random value every block (worst case automation)
    auto params = proc.getParameters();
    std::uniform_real_distribution<float> uni (0.0f, 1.0f);
    results.push_back (run ("all parameters change every block", [&] (int) {
        for (auto* p : params)
            p->setValueNotifyingHost (uni (rng));
    }));

    // knob sweeps like a user turning things: one parameter moves smoothly at a time
    results.push_back (run ("knob sweeps (one at a time)", [&] (int b) {
        auto* p = params[static_cast<int> ((b / 400) % params.size())];
        p->setValueNotifyingHost (0.5f + 0.5f * std::sin (b * 0.05f));
    }));

    resetParams (proc);
    for (auto* id : params::id::slotOn)
        set (proc, id, 1);
    set (proc, params::id::switchEvery, 0);
    set (proc, params::id::order, 1);
    results.push_back (run ("4 slots, random, switch every 1/8", nullptr));

    // Real-time run: audio on its own thread, paced like a sound card, while the editor
    // is open and "the user" turns knobs on the message thread (as in a DAW).
    {
        resetParams (proc);
        heavy();
        std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditorAndMakeActive());
        std::atomic<bool> running { true };
        std::vector<double> times;
        long late = 0;
        times.reserve (static_cast<size_t> (seconds * sr / block) + 16);
        audioAllocs = 0;
        // a real-time priority thread, like a DAW's audio thread
        struct AudioThread : juce::Thread
        {
            std::function<void()> body;
            AudioThread() : juce::Thread ("perf audio") {}
            void run() override { body(); }
        } audio;
        audio.body = [&] {
            auto next = std::chrono::steady_clock::now();
            const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration> (std::chrono::duration<double> (block / sr));
            bool first = true;
            while (running)
            {
                std::this_thread::sleep_until (next);
                juce::MidiBuffer midi;
                if (first)
                    midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.9f), 0);
                first = false;
                inAudio = true;
                const auto t0 = std::chrono::steady_clock::now();
                proc.processBlock (buf, midi);
                const auto t1 = std::chrono::steady_clock::now();
                inAudio = false;
                times.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());
                if (t1 > next + period)
                    ++late;
                host.ppq += block * host.bpm / 60.0 / sr;
                next += period;
            }
        };
        // Linux CI users may not create real-time threads: then use the highest normal priority.
        if (! audio.startRealtimeThread (juce::Thread::RealtimeOptions {}.withPeriodHz (sr / block).withProcessingTimeMs (block / sr * 1000.0 * 0.5)))
        {
            std::printf ("(no real-time thread allowed here: using a high-priority thread)\n");
            audio.startThread (juce::Thread::Priority::highest);
        }
        const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (seconds * 1000);
        int tick = 0;
        while (juce::Time::getMillisecondCounter() < end)
        {
            // drag a few knobs like a user would (gesture + 60 Hz value updates)
            for (auto* id : { params::id::cutoff, params::id::drive, params::id::repeat, params::id::pitch, params::id::sliceMix, params::id::bits })
                if (auto* prm = proc.apvts.getParameter (id))
                {
                    if (tick % 120 == 0) prm->beginChangeGesture();
                    prm->setValueNotifyingHost (0.5f + 0.45f * std::sin (tick * 0.04f + static_cast<float> (std::strlen (id))));
                    if (tick % 120 == 119) prm->endChangeGesture();
                }
            ++tick;
            juce::MessageManager::getInstance()->runDispatchLoopUntil (16);
        }
        running = false;
        audio.stopThread (2000);
        editor.reset();
        if (times.empty())
        {
            std::printf ("real time, editor open, knobs moving: the audio thread did not run\n");
            return 1;
        }
        double sum = 0.0;
        for (double t : times) sum += t;
        auto sorted = times;
        std::sort (sorted.begin(), sorted.end());
        Result r { 100.0 * sum / times.size() / budgetUs, 100.0 * sorted[static_cast<size_t> (sorted.size() * 0.999)] / budgetUs,
                   100.0 * sorted.back() / budgetUs, audioAllocs.load() };
        std::printf ("%-34s mean %5.1f %%  p99.9 %6.1f %%  worst %6.1f %%  late blocks %ld  audio-thread allocations %ld\n",
                     "real time, editor open, knobs moving", r.meanPct, r.p999Pct, r.maxPct, late, r.allocs);
        results.push_back (r);
    }

    // On shared CI machines block times are noise: SMPL_PERF_TIMING=report checks allocations only.
    const char* timingEnv = std::getenv ("SMPL_PERF_TIMING");
    const bool checkTiming = timingEnv == nullptr || std::string (timingEnv) != "report";
    bool ok = warmUpAllocs == 0;
    for (auto& r : results)
        ok = ok && r.allocs == 0 && (! checkTiming || r.maxPct < 50.0);
    if (! checkTiming)
        std::printf ("\n(block times reported only: SMPL_PERF_TIMING=report)");
    std::printf (ok ? "\nperformance OK (no audio-thread allocations%s)\n" : "\nPERFORMANCE PROBLEM (see above)\n",
                 checkTiming ? ", worst block < 50 % of budget" : "");
    return ok ? 0 : 1;
}
