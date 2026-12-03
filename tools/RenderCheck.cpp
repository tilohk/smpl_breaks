// Dev tool: runs the real processor offline (loads factory loops in the background,
// holds a note against a fake host transport) and writes the result to a WAV file.
//
//   SmplRenderCheck <out.wav> [hostBpm] [mode 0|1] [seconds] [slot1 loop id] [param=value ...]
//   (a loop id of "-" keeps slot 1 as it is; values are in the parameter's own units)
#include "PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

namespace
{
struct FakeHost : juce::AudioPlayHead
{
    double bpm = 120.0, ppq = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (ppq);
        p.setIsPlaying (true);
        return p;
    }
};
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    if (argc < 2)
    {
        std::printf ("usage: SmplRenderCheck <out.wav> [hostBpm] [mode 0|1, -1 = keep] [seconds] [loop id|-] [param=value ... preset=N dice=N diceuseronly=1 snapshot=ui.png]\n");
        return 2;
    }
    const juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
    const double bpm = argc > 2 ? std::atof (argv[2]) : 120.0;
    const int mode = argc > 3 ? std::atoi (argv[3]) : 0;
    const double seconds = argc > 4 ? std::atof (argv[4]) : 6.0;

    SmplBreaksProcessor proc;
    juce::File snapshot; // snapshot=ui.png: also save a picture of the editor at the end
    if (argc > 5 && juce::String (argv[5]) != "-")
        proc.setSlotLoop (0, argv[5]);
    for (int a = 6; a < argc; ++a)
    {
        const juce::String kv (argv[a]);
        const auto key = kv.upToFirstOccurrenceOf ("=", false, false);
        const auto value = kv.fromFirstOccurrenceOf ("=", false, false);
        if (key == "preset") // preset=3: load factory preset 3 (0 = Init) before the other settings
            proc.loadFactoryPreset (value.getIntValue());
        else if (key == "userpreset") // userpreset=/path/x.smplpreset: load a user preset file
            std::printf ("user preset %s\n", proc.loadUserPreset (juce::File (value)) ? "loaded" : "NOT loaded");
        else if (key == "savepreset") // savepreset=name: save the settings so far as a user preset
            std::printf ("saved preset %s: %s\n", value.toRawUTF8(), proc.saveUserPreset (value) ? "ok" : "FAILED");
        else if (key == "diceuseronly") // diceuseronly=1: the dice pick only user-folder loops
            proc.setDiceUserOnly (value.getIntValue() != 0);
        else if (key == "dice") // dice=2: roll the dice of slot 2
        {
            proc.randomiseSlot (value.getIntValue() - 1);
            std::printf ("dice slot %d: %s\n", value.getIntValue(), proc.getSlotLoop (value.getIntValue() - 1).toRawUTF8());
        }
        else if (key == "snapshot")
            snapshot = juce::File::getCurrentWorkingDirectory().getChildFile (value);
        else if (key.startsWith ("slot") && key.length() == 5) // slot2=factory:... fills another slot
            proc.setSlotLoop (key.getLastCharacters (1).getIntValue() - 1, value);
        else if (auto* prm = proc.apvts.getParameter (key))
            prm->setValueNotifyingHost (prm->convertTo0to1 (value.getFloatValue()));
        else
            std::printf ("unknown parameter %s\n", key.toRawUTF8());
    }
    if (auto* p = proc.apvts.getParameter (params::id::mode); p != nullptr && mode >= 0) // mode -1: keep the preset's
        p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (mode)));

    // let the background load finish (its result is delivered on the message thread)
    for (int i = 0; i < 100; ++i) // let every slot load
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    std::printf ("slot 1: %s\n", proc.getSlotStatus (0).toRawUTF8());
    if (! proc.getSlotStatus (0).contains ("BPM"))
        return 1;

    constexpr double sr = 48000.0;
    constexpr int block = 480;
    FakeHost host;
    host.bpm = bpm;
    proc.setPlayHead (&host);
    proc.setRateAndBufferSizeDetails (sr, block);
    proc.prepareToPlay (sr, block);

    std::unique_ptr<juce::AudioProcessorEditor> editor;
    if (snapshot != juce::File())
        editor.reset (proc.createEditorAndMakeActive());

    const int total = static_cast<int> (seconds * sr);
    juce::AudioBuffer<float> result (2, total);
    juce::AudioBuffer<float> buf (2, block);
    float peak = 0.0f;
    bool finite = true;
    juce::String lastPlaying;
    for (int pos = 0; pos < total; pos += block)
    {
        juce::MidiBuffer midi;
        if (pos == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.9f), 0);
        const int n = std::min (block, total - pos);
        buf.setSize (2, n, false, false, true);
        proc.processBlock (buf, midi);
        for (int c = 0; c < 2; ++c)
        {
            result.copyFrom (c, pos, buf, c, 0, n);
            for (int i = 0; i < n; ++i)
                finite = finite && std::isfinite (buf.getSample (c, i));
        }
        peak = std::max (peak, buf.getMagnitude (0, n));
        host.ppq += n * bpm / 60.0 / sr;

        // keep the message thread going (loads, editor timer), at roughly real time
        juce::MessageManager::getInstance()->runDispatchLoopUntil (static_cast<int> (n / sr * 1000.0));
        const auto playing = proc.getNowPlaying();
        if (playing != lastPlaying)
        {
            std::printf ("  %6.2f s (beat %6.2f): %s\n", pos / sr, host.ppq, playing.toRawUTF8());
            lastPlaying = playing;
        }
    }
    if (editor != nullptr)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        snapshot.deleteFile();
        juce::FileOutputStream os (snapshot);
        juce::PNGImageFormat().writeImageToStream (image, os);
        std::printf ("wrote %s\n", snapshot.getFullPathName().toRawUTF8());
        editor.reset();
    }
    proc.releaseResources();

    out.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (out.createOutputStream());
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr)
        return 1;
    writer->writeFromAudioSampleBuffer (result, 0, total);
    std::printf ("wrote %s  (%.1f s at %.1f BPM, %s, peak %.2f, %s)\n", out.getFullPathName().toRawUTF8(), seconds, bpm,
                 juce::roundToInt (proc.apvts.getRawParameterValue (params::id::mode)->load()) == 0 ? "slice-sync" : "repitch", peak, finite ? "finite" : "NaN!");
    return finite && peak > 0.05f ? 0 : 1;
}
