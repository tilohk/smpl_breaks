#pragma once

// Reads a loop from disk into an engine::Loop (background thread). Factory loops
// bring their metadata in a sidecar; user loops are analysed once and the result is
// cached as a sidecar next to the file (or in the app-support cache).

#include "engine/Loop.h"
#include "engine/LoopAnalysis.h"
#include "engine/SliceMap.h"
#include "library/LoopLibrary.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>

namespace library
{
inline constexpr double maxLoopSeconds = 60.0;

inline std::unique_ptr<engine::Loop> loadLoop (const LoopEntry& entry)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (entry.audio));
    if (reader == nullptr || reader->lengthInSamples < 64 || reader->sampleRate <= 0.0)
        return nullptr;

    const auto length = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples,
                                                                  static_cast<juce::int64> (maxLoopSeconds * reader->sampleRate)));
    juce::AudioBuffer<float> buffer (2, length);
    reader->read (&buffer, 0, length, 0, true, true); // mono files fill both channels

    auto loop = std::make_unique<engine::Loop>();
    loop->id = entry.id.toStdString();
    loop->name = entry.name.toStdString();
    loop->style = entry.style.toStdString();
    loop->sampleRate = reader->sampleRate;
    loop->left.assign (buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
    loop->right.assign (buffer.getReadPointer (1), buffer.getReadPointer (1) + length);

    // Metadata: sidecar if present and matching, otherwise analyse (and cache it).
    bool haveMeta = false;
    const auto meta = juce::JSON::parse (entry.sidecar);
    if (meta.isObject() && static_cast<int> (meta.getProperty ("length_samples", -1)) == length)
    {
        loop->bpm = static_cast<double> (meta.getProperty ("bpm", 120.0));
        loop->bars = juce::jmax (1, static_cast<int> (meta.getProperty ("bars", 2)));
        if (auto* onsets = meta.getProperty ("onsets", {}).getArray())
            for (auto& o : *onsets)
                loop->onsets.push_back (o.isObject() ? static_cast<int> (o.getProperty ("sample", 0))
                                                     : static_cast<int> (o));
        std::sort (loop->onsets.begin(), loop->onsets.end());
        haveMeta = loop->bpm > 1.0;
    }

    if (! haveMeta)
    {
        std::vector<float> mono (static_cast<size_t> (length));
        for (int i = 0; i < length; ++i)
            mono[static_cast<size_t> (i)] = 0.5f * (loop->left[static_cast<size_t> (i)] + loop->right[static_cast<size_t> (i)]);
        loop->onsets = analysis::detectOnsets (mono.data(), length, loop->sampleRate);
        const auto tempo = analysis::guessTempo (length, loop->sampleRate);
        loop->bpm = tempo.bpm;
        loop->bars = tempo.bars;

        if (entry.isUser)
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("bpm", loop->bpm);
            obj->setProperty ("bars", loop->bars);
            obj->setProperty ("length_samples", length);
            obj->setProperty ("sample_rate", loop->sampleRate);
            obj->setProperty ("analysed", true);
            juce::Array<juce::var> on;
            for (int o : loop->onsets)
                on.add (o);
            obj->setProperty ("onsets", on);
            entry.sidecar.getParentDirectory().createDirectory();
            entry.sidecar.replaceWithText (juce::JSON::toString (juce::var (obj)));
        }
    }

    engine::buildSliceMap (*loop);
    return loop;
}
} // namespace library
