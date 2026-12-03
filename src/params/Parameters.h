#pragma once

#include "dsp/Character.h"
#include "engine/NoteValues.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace params
{
namespace id
{
    // Engine
    inline constexpr const char* mode         = "mode";
    inline constexpr const char* pitch        = "pitch";
    inline constexpr const char* swing        = "swing";

    // Chain
    inline constexpr const char* slotOn[]     { "slotOn1", "slotOn2", "slotOn3", "slotOn4" };
    inline constexpr const char* switchEvery  = "switchEvery";
    inline constexpr const char* order        = "order";
    inline constexpr const char* sliceMix     = "sliceMix";

    // Glitch
    inline constexpr const char* repeat       = "repeat";
    inline constexpr const char* repeatRate   = "repeatRate";
    inline constexpr const char* repeatPitch  = "repeatPitch";
    inline constexpr const char* repeatDecay  = "repeatDecay";
    inline constexpr const char* reverse      = "reverse";
    inline constexpr const char* scramble     = "scramble";
    inline constexpr const char* skip         = "skip";
    inline constexpr const char* tapeStop     = "tapeStop";
    inline constexpr const char* halfTime     = "halfTime";

    // Character
    inline constexpr const char* attack       = "attack";
    inline constexpr const char* decay        = "sliceDecay";
    inline constexpr const char* drive        = "drive";
    inline constexpr const char* driveType    = "driveType";
    inline constexpr const char* bits         = "bits";
    inline constexpr const char* rate         = "rate";
    inline constexpr const char* filterType   = "filterType";
    inline constexpr const char* cutoff       = "cutoff";
    inline constexpr const char* resonance    = "resonance";
    inline constexpr const char* spaceType    = "spaceType";
    inline constexpr const char* spaceSize    = "spaceSize";
    inline constexpr const char* spaceMix     = "spaceMix";
    inline constexpr const char* output       = "output";
} // namespace id

inline constexpr int numSlots = 4;

// Slice Decay range in ms; the top value means off.
inline constexpr float decayMinMs = 20.0f, decayOffMs = 2000.0f;

inline const juce::StringArray modeNames { "Slice-sync", "Repitch" };
inline const juce::StringArray orderNames { "Sequential", "Random" };
inline const juce::StringArray driveTypeNames { "Tape", "Tube", "Hard" };
inline const juce::StringArray filterTypeNames { "LP", "HP", "BP" };
inline const juce::StringArray spaceTypeNames { "Room", "Plate", "Dub" };

template <size_t N>
juce::StringArray namesOf (const notes::ChoiceList<N>& list)
{
    juce::StringArray s;
    for (auto* n : list.names)
        s.add (n);
    return s;
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto skewed = [] (float lo, float hi, float centre) {
        NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (centre);
        return r;
    };
    auto hz = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
        return v >= 1000.0f ? String (v / 1000.0f, 2) + " kHz" : String (v, 0) + " Hz";
    });
    auto percent = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
        return String (roundToInt (v * 100.0f)) + " %";
    });
    auto bipolarPercent = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
        const auto p = roundToInt (v * 100.0f);
        return (p > 0 ? "+" : "") + String (p) + " %";
    });
    auto semis = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
        const auto s = roundToInt (v);
        return (s > 0 ? "+" : "") + String (s) + " st";
    });
    auto addFloat = [&] (const char* pid, const String& name, NormalisableRange<float> range, float def,
                         AudioParameterFloatAttributes attr) {
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid, 1 }, name, range, def, attr));
    };
    auto addPercent = [&] (const char* pid, const String& name, float def) {
        addFloat (pid, name, { 0.0f, 1.0f }, def, percent);
    };
    auto addChoice = [&] (const char* pid, const String& name, const StringArray& names, int def) {
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { pid, 1 }, name, names, def));
    };
    auto addBool = [&] (const char* pid, const String& name, bool def) {
        layout.add (std::make_unique<AudioParameterBool> (ParameterID { pid, 1 }, name, def));
    };

    // --- Engine
    addChoice (id::mode, "Mode", modeNames, 0);
    addFloat (id::pitch, "Pitch", { -24.0f, 24.0f, 1.0f }, 0.0f, semis);
    addFloat (id::swing, "Swing", { 0.0f, 0.75f }, 0.0f, percent);

    // --- Chain
    for (int i = 0; i < numSlots; ++i)
        addBool (id::slotOn[i], "Slot " + String (i + 1), i == 0);
    addChoice (id::switchEvery, "Switch Every", namesOf (notes::switchEvery), notes::switchEvery.defaultIndex);
    addChoice (id::order, "Order", orderNames, 0);
    addPercent (id::sliceMix, "Slice Mix", 0.0f);

    // --- Glitch
    addPercent (id::repeat, "Repeat", 0.0f);
    addChoice (id::repeatRate, "Repeat Rate", namesOf (notes::repeatRate), notes::repeatRate.defaultIndex);
    addFloat (id::repeatPitch, "Repeat Pitch", { -12.0f, 12.0f }, 0.0f, semis);
    addPercent (id::repeatDecay, "Repeat Decay", 0.0f);
    addPercent (id::reverse, "Reverse", 0.0f);
    addPercent (id::scramble, "Scramble", 0.0f);
    addPercent (id::skip, "Skip", 0.0f);
    addPercent (id::tapeStop, "Tape Stop", 0.0f);
    addBool (id::halfTime, "Half-time", false);

    // --- Character
    addFloat (id::attack, "Attack", { -1.0f, 1.0f }, 0.0f, bipolarPercent);
    // per-slice decay: time to fall 60 dB after each hit; the top of the range is Off
    addFloat (id::decay, "Slice Decay", skewed (decayMinMs, decayOffMs, 250.0f), decayOffMs,
              AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                  if (v >= decayOffMs - 0.5f)
                      return String ("Off");
                  return v >= 1000.0f ? String (v / 1000.0f, 2) + " s" : String (roundToInt (v)) + " ms";
              }));
    addPercent (id::drive, "Drive", 0.0f);
    addChoice (id::driveType, "Drive Type", driveTypeNames, 0);
    addFloat (id::bits, "Bits", { 4.0f, 16.0f }, 16.0f,
              AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                  return v >= 15.95f ? String ("Off") : String (v, 1) + " bit";
              }));
    addFloat (id::rate, "Rate", skewed (2000.0f, 44100.0f, 12000.0f), 44100.0f,
              AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                  return v >= 44000.0f ? String ("Off") : String (v / 1000.0f, 1) + " kHz";
              }));
    addChoice (id::filterType, "Filter Type", filterTypeNames, 0);
    addFloat (id::cutoff, "Cutoff", skewed (20.0f, 20000.0f, 1000.0f), 20000.0f, hz);
    addPercent (id::resonance, "Resonance", 0.0f);
    addChoice (id::spaceType, "Space Type", spaceTypeNames, 0);
    addPercent (id::spaceSize, "Space Size", 0.5f);
    addPercent (id::spaceMix, "Space Mix", 0.0f);
    // -inf (silent) .. +6 dB; 0 dB sits at about 80 % of the travel
    addFloat (id::output, "Output", skewed (dsp::outputFloorDb, 6.0f, -12.0f), 0.0f,
              AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                  return v <= dsp::outputFloorDb + 0.01f ? String ("-inf dB") : String (v, 1) + " dB";
              }));

    return layout;
}
} // namespace params
