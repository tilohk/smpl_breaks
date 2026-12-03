#pragma once

#include "dsp/Character.h"
#include "dsp/Limiter.h"
#include "engine/Player.h"
#include "library/LoopLibrary.h"
#include "params/Parameters.h"
#include "params/Presets.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <string_view>
#include <unordered_map>
#include <memory>

class SmplBreaksProcessor : public juce::AudioProcessor,
                            public juce::ChangeBroadcaster,
                            private juce::Timer
{
public:
    SmplBreaksProcessor();
    ~SmplBreaksProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- Loops (message thread). Which loop sits in each slot is stored with the plug-in
    // state, not as a host parameter. Loading happens in the background; listeners get a
    // change message when a slot finishes loading.
    juce::String getSlotLoop (int slot) const;
    void setSlotLoop (int slot, const juce::String& loopId);
    juce::String getSlotStatus (int slot) const { return slotStatus[static_cast<size_t> (slot)]; }
    const library::LoopLibrary& getLibrary() const { return library; }
    void rescanLibrary();

    // --- Presets (message thread). The name of the last loaded or saved preset is kept
    // with the plug-in state.
    void loadFactoryPreset (int index);
    bool loadUserPreset (const juce::File& file);
    bool saveUserPreset (const juce::String& name); // overwrites a preset of the same name
    juce::Array<juce::File> getUserPresets() const;
    juce::String getPresetName() const { return apvts.state.getProperty (presetNameId).toString(); }

    // Name of the loop the last step played ("" if none). Message thread.
    juce::String getNowPlaying() const;

    // The loop loaded in a slot (null while loading / empty). Message thread only: the
    // pointer stays valid until the next change message.
    const engine::Loop* getSlotLoopData (int slot) const { return ownedLoops[static_cast<size_t> (slot)].get(); }

    // Puts a random library loop (not the current one) into the slot. With "user loops only"
    // on, it picks only from the user folder (and does nothing if that has no loops).
    void randomiseSlot (int slot);
    bool getDiceUserOnly() const { return static_cast<bool> (apvts.state.getProperty (diceUserOnlyId, false)); }
    void setDiceUserOnly (bool on) { apvts.state.setProperty (diceUserOnlyId, on, nullptr); }

    // Which slot is sounding and where (0..1 of the loop); -1 if none.
    int getPlayheadSlot (float& position) const;

    // Steps played since the last call (editor timer): slot, slice span (0..1 of the
    // loop) and which glitches fired.
    struct StepMark
    {
        enum Fx : unsigned { repeat = 1, reverse = 2, skip = 4, tapeStop = 8, scramble = 16 };
        int slot = -1;
        float from = 0.0f, to = 0.0f;
        unsigned fx = 0;
    };
    int takeStepMarks (StepMark* out, int max);

    // Output peaks and the limiter's lowest gain since the last call (editor timer).
    struct Meters
    {
        float left, right, limiterGain;
    };
    Meters takeMeters();

    juce::AudioProcessorValueTreeState apvts;

private:
    static inline const juce::Identifier presetNameId { "presetName" };
    static inline const juce::Identifier diceUserOnlyId { "diceUserOnly" }; // kept with the project, not in presets
    // Sets every parameter (real units; missing ones go to their default) and the slots.
    void applyPreset (const juce::String& name, const std::unordered_map<juce::String, float>& values,
                      const std::array<juce::String, params::numSlots>& loopIds);
    juce::ValueTree slotsTree();
    void requestLoad (int slot);
    void install (int slot, std::unique_ptr<engine::Loop> loop, const juce::String& status);
    void timerCallback() override;
    void retire (std::unique_ptr<engine::Loop> loop);

    engine::PlayerParams readPlayerParams() const;
    dsp::CharacterParams readCharacterParams() const;
    // Parameter values by id. The ids are the constants in params::id, so the lookup is a
    // pointer hash (no string compares on the audio thread); filled once in the constructor.
    float param (const char* pid) const { return paramValues.at (pid)->load (std::memory_order_relaxed); }
    int choice (const char* pid) const { return juce::roundToInt (param (pid)); }
    bool flag (const char* pid) const { return param (pid) > 0.5f; }

    std::unordered_map<std::string_view, std::atomic<float>*> paramValues; // keyed by content: literal addresses differ between builds

    library::LoopLibrary library;
    juce::ThreadPool loadPool { juce::ThreadPoolOptions {}.withThreadName ("smpl_breaks loader").withNumberOfThreads (1) };
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    // Audio thread reads these; the message thread owns the loops behind them.
    std::array<std::atomic<const engine::Loop*>, params::numSlots> slotLoops {};
    std::array<std::unique_ptr<engine::Loop>, params::numSlots> ownedLoops;
    std::array<std::atomic<unsigned>, params::numSlots> loadGeneration {};
    std::array<juce::String, params::numSlots> slotStatus;

    // Replaced loops stay alive a few seconds so voices still reading them can finish.
    struct Retired
    {
        std::unique_ptr<engine::Loop> loop;
        juce::uint32 since;
    };
    std::vector<Retired> retired;

    std::atomic<const engine::Loop*> nowPlaying { nullptr };
    std::atomic<const engine::Loop*> playheadLoop { nullptr };
    std::atomic<double> playheadPos { -1.0 };
    std::array<std::atomic<float>, 2> meterPeak {};
    juce::AbstractFifo markFifo { 128 };
    std::array<StepMark, 128> marks {};
    std::atomic<float> limiterGain { 1.0f };

    engine::Player player;
    dsp::Character character;
    dsp::Limiter limiter;
    double currentSampleRate = 44100.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplBreaksProcessor)
};
