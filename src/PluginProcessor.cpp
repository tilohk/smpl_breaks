#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "library/LoopLoader.h"

namespace
{
const juce::Identifier slotsId { "Slots" };

juce::Identifier slotKey (int slot)
{
    return juce::Identifier ("slot" + juce::String (slot + 1));
}

constexpr juce::uint32 retireMs = 10000;
} // namespace

SmplBreaksProcessor::SmplBreaksProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SmplBreaks", params::createLayout())
{
    using namespace params::id;
    for (const char* pid : { mode, pitch, swing,
                             slotOn[0], slotOn[1], slotOn[2], slotOn[3], switchEvery, order, sliceMix,
                             repeat, repeatRate, repeatPitch, repeatDecay, reverse, scramble,
                             skip, tapeStop, halfTime,
                             attack, decay, drive, driveType, bits, rate, filterType, cutoff, resonance, spaceType, spaceSize, spaceMix, output })
    {
        auto* value = apvts.getRawParameterValue (pid);
        jassert (value != nullptr);
        paramValues[pid] = value;
    }

    slotsTree();
    library.scan();
    if (getSlotLoop (0).isEmpty() && ! library.all().empty())
        slotsTree().setProperty (slotKey (0), library.all().front().id, nullptr);
    for (int i = 0; i < params::numSlots; ++i)
        requestLoad (i);
    startTimer (1000); // frees replaced loops once no voice can still read them
}

SmplBreaksProcessor::~SmplBreaksProcessor()
{
    stopTimer();
    *alive = false;
    loadPool.removeAllJobs (true, 10000);
}

bool SmplBreaksProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void SmplBreaksProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    player.prepare (sampleRate);
    character.prepare (sampleRate, juce::jmax (64, samplesPerBlock));
    limiter.prepare (sampleRate);
    setLatencySamples (limiter.latencySamples());
}

dsp::CharacterParams SmplBreaksProcessor::readCharacterParams() const
{
    using namespace params;
    dsp::CharacterParams c;
    c.attack = param (id::attack);
    c.drive = param (id::drive);
    c.driveType = static_cast<dsp::DriveType> (choice (id::driveType));
    c.bits = param (id::bits);
    c.rateHz = param (id::rate);
    c.filterType = static_cast<dsp::FilterType> (choice (id::filterType));
    c.cutoffHz = param (id::cutoff);
    c.resonance = param (id::resonance);
    c.space.type = static_cast<dsp::SpaceType> (choice (id::spaceType));
    c.space.size = param (id::spaceSize);
    c.space.mix = param (id::spaceMix);
    c.outputDb = param (id::output);
    return c;
}

engine::PlayerParams SmplBreaksProcessor::readPlayerParams() const
{
    using namespace params;
    engine::PlayerParams p;
    p.mode = static_cast<engine::Mode> (choice (id::mode));
    p.pitchSemis = param (id::pitch);
    p.swing = param (id::swing);
    const float decay = param (id::decay);
    p.decayMs = decay >= decayOffMs - 0.5f ? 0.0f : decay;

    auto& g = p.glitch;
    g.repeat = param (id::repeat);
    g.repeatBeats = notes::repeatRate.beats[static_cast<size_t> (juce::jlimit (0, static_cast<int> (notes::repeatRate.size()) - 1, choice (id::repeatRate)))];
    g.repeatPitch = param (id::repeatPitch);
    g.repeatDecay = param (id::repeatDecay);
    g.reverse = param (id::reverse);
    g.scramble = param (id::scramble);
    g.skip = param (id::skip);
    g.tapeStop = param (id::tapeStop);
    g.halfTime = flag (id::halfTime);
    return p;
}

void SmplBreaksProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int n = buffer.getNumSamples();
    if (n == 0)
        return;

    const auto p = readPlayerParams();
    engine::Transport t;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
                t.bpm = *bpm;
            if (auto ppq = pos->getPpqPosition())
            {
                t.ppq = *ppq;
                t.playing = pos->getIsPlaying();
            }
        }
    const double beatsPerSample = t.bpm / 60.0 / currentSampleRate;

    // --- chain
    using namespace params;
    engine::ChainSetup chain;
    for (int i = 0; i < numSlots; ++i)
        if (flag (id::slotOn[i]))
            chain.addSlot (slotLoops[static_cast<size_t> (i)].load (std::memory_order_acquire));
    chain.order = static_cast<engine::Order> (choice (id::order));
    chain.switchBeats = notes::switchEvery.beats[static_cast<size_t> (juce::jlimit (0, static_cast<int> (notes::switchEvery.size()) - 1, choice (id::switchEvery)))];
    chain.sliceMix = param (id::sliceMix);
    player.setChain (chain);

    float* left = buffer.getWritePointer (0);
    float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    int cursor = 0;
    auto renderTo = [&] (int end) {
        if (end <= cursor)
            return;
        auto seg = t;
        seg.ppq = t.ppq + cursor * beatsPerSample;
        player.render (left + cursor, right != nullptr ? right + cursor : nullptr, end - cursor, seg, p);
        cursor = end;
    };

    for (const auto meta : midi)
    {
        renderTo (juce::jlimit (0, n, meta.samplePosition));
        const auto m = meta.getMessage();
        if (m.isNoteOn())
            player.noteOn (m.getNoteNumber());
        else if (m.isNoteOff())
            player.noteOff (m.getNoteNumber());
        else if (m.isAllNotesOff() || m.isAllSoundOff())
            player.allNotesOff();
    }
    renderTo (n);
    midi.clear();

    player.drainSteps ([this] (const engine::Player::StepEvent& e) {
        int slot = -1;
        for (int i = 0; i < params::numSlots; ++i)
            if (slotLoops[static_cast<size_t> (i)].load (std::memory_order_relaxed) == e.loop)
                slot = i;
        const auto& starts = e.loop->sliceStarts;
        const auto len = static_cast<double> (e.loop->length());
        if (slot < 0 || len <= 0.0 || e.slice + 1 >= static_cast<int> (starts.size()))
            return;
        StepMark m;
        m.slot = slot;
        m.from = static_cast<float> (starts[static_cast<size_t> (e.slice)] / len);
        m.to = static_cast<float> (starts[static_cast<size_t> (e.slice) + 1] / len);
        m.fx = (e.fx.repeat ? StepMark::repeat : 0u) | (e.fx.reverse ? StepMark::reverse : 0u)
             | (e.fx.skip ? StepMark::skip : 0u) | (e.fx.tapeStop ? StepMark::tapeStop : 0u)
             | (e.fx.scramble ? StepMark::scramble : 0u);
        const auto w = markFifo.write (1);
        if (w.blockSize1 > 0)
            marks[static_cast<size_t> (w.startIndex1)] = m;
    });
    nowPlaying.store (player.lastPlayed());
    const auto head = player.playhead();
    playheadLoop.store (head.loop);
    playheadPos.store (head.loop != nullptr ? head.position / head.loop->length() : -1.0);

    auto cp = readCharacterParams();
    cp.space.bpm = t.bpm;
    character.process (left, right, n, cp);
    limiter.process (left, right, n);

    // meters: block peaks, held until the editor takes them
    auto peakOf = [n] (const float* x) {
        float m = 0.0f;
        for (int i = 0; i < n; ++i)
            m = std::max (m, std::abs (x[i]));
        return m;
    };
    const float pl = peakOf (left);
    const float pr = right != nullptr ? peakOf (right) : pl;
    auto raise = [] (std::atomic<float>& a, float v) {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    };
    raise (meterPeak[0], pl);
    raise (meterPeak[1], pr);
    const float gr = limiter.takeMinGain();
    float curGr = limiterGain.load (std::memory_order_relaxed);
    while (gr < curGr && ! limiterGain.compare_exchange_weak (curGr, gr, std::memory_order_relaxed)) {}
}

SmplBreaksProcessor::Meters SmplBreaksProcessor::takeMeters()
{
    return { meterPeak[0].exchange (0.0f), meterPeak[1].exchange (0.0f), limiterGain.exchange (1.0f) };
}

int SmplBreaksProcessor::takeStepMarks (StepMark* out, int max)
{
    const auto r = markFifo.read (juce::jmin (max, markFifo.getNumReady()));
    int k = 0;
    for (int i = 0; i < r.blockSize1; ++i)
        out[k++] = marks[static_cast<size_t> (r.startIndex1 + i)];
    for (int i = 0; i < r.blockSize2; ++i)
        out[k++] = marks[static_cast<size_t> (r.startIndex2 + i)];
    return k;
}

int SmplBreaksProcessor::getPlayheadSlot (float& position) const
{
    const auto* l = playheadLoop.load();
    position = static_cast<float> (playheadPos.load());
    if (l == nullptr || position < 0.0f)
        return -1;
    for (int i = 0; i < params::numSlots; ++i)
        if (slotLoops[static_cast<size_t> (i)].load() == l)
            return i;
    return -1;
}

void SmplBreaksProcessor::randomiseSlot (int slot)
{
    const bool userOnly = getDiceUserOnly();
    const auto current = getSlotLoop (slot);
    std::vector<const juce::String*> pool;
    for (const auto& e : library.all())
        if ((! userOnly || e.isUser) && e.id != current)
            pool.push_back (&e.id);
    if (pool.empty()) // nothing else to pick: keep the current loop
        return;
    setSlotLoop (slot, *pool[static_cast<size_t> (juce::Random::getSystemRandom().nextInt (static_cast<int> (pool.size())))]);
}

juce::AudioProcessorEditor* SmplBreaksProcessor::createEditor()
{
    return new SmplBreaksEditor (*this);
}

// --- loops ------------------------------------------------------------------------------

juce::ValueTree SmplBreaksProcessor::slotsTree()
{
    return apvts.state.getOrCreateChildWithName (slotsId, nullptr);
}

juce::String SmplBreaksProcessor::getSlotLoop (int slot) const
{
    return apvts.state.getChildWithName (slotsId).getProperty (slotKey (slot)).toString();
}

void SmplBreaksProcessor::setSlotLoop (int slot, const juce::String& loopId)
{
    slotsTree().setProperty (slotKey (slot), loopId, nullptr);
    requestLoad (slot);
}

void SmplBreaksProcessor::rescanLibrary()
{
    library.scan();
    for (int i = 0; i < params::numSlots; ++i)
        if (slotLoops[static_cast<size_t> (i)].load() == nullptr)
            requestLoad (i);
    sendChangeMessage();
}

void SmplBreaksProcessor::requestLoad (int slot)
{
    const auto s = static_cast<size_t> (slot);
    const auto gen = ++loadGeneration[s];
    const auto id = getSlotLoop (slot);
    if (id.isEmpty())
    {
        install (slot, nullptr, "empty");
        return;
    }
    const auto* entry = library.find (id);
    if (entry == nullptr)
    {
        install (slot, nullptr, "missing: " + id.fromFirstOccurrenceOf (":", false, false));
        return;
    }
    slotStatus[s] = "loading " + entry->name;
    sendChangeMessage();

    loadPool.addJob ([this, slot, gen, entryCopy = *entry, token = alive] {
        std::shared_ptr<engine::Loop> loaded (library::loadLoop (entryCopy).release());
        juce::MessageManager::callAsync ([this, slot, gen, loaded, token, name = entryCopy.name] {
            if (! token->load() || loadGeneration[static_cast<size_t> (slot)].load() != gen)
                return; // processor gone, or a newer load for this slot was requested
            auto copy = loaded != nullptr ? std::make_unique<engine::Loop> (std::move (*loaded)) : nullptr;
            juce::String status = copy != nullptr ? name + " (" + juce::String (copy->bpm, 1) + " BPM, "
                                                        + juce::String (copy->bars) + " bars)"
                                                  : "could not read " + name;
            install (slot, std::move (copy), status);
        });
    });
}

void SmplBreaksProcessor::install (int slot, std::unique_ptr<engine::Loop> loop, const juce::String& status)
{
    const auto s = static_cast<size_t> (slot);
    slotLoops[s].store (loop.get(), std::memory_order_release);
    retire (std::move (ownedLoops[s]));
    ownedLoops[s] = std::move (loop);
    slotStatus[s] = status;
    sendChangeMessage();
}

void SmplBreaksProcessor::retire (std::unique_ptr<engine::Loop> loop)
{
    if (loop != nullptr)
        retired.push_back ({ std::move (loop), juce::Time::getMillisecondCounter() });
}

void SmplBreaksProcessor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    retired.erase (std::remove_if (retired.begin(), retired.end(),
                                   [now] (const Retired& r) { return now - r.since > retireMs; }),
                   retired.end());
}

juce::String SmplBreaksProcessor::getNowPlaying() const
{
    // only dereference pointers we own right now (anything else may be gone)
    const auto* l = nowPlaying.load();
    if (l == nullptr)
        return {};
    for (auto& o : ownedLoops)
        if (o.get() == l)
            return juce::String (o->name);
    for (auto& r : retired)
        if (r.loop.get() == l)
            return juce::String (r.loop->name);
    return {};
}

// --- state ------------------------------------------------------------------------------

void SmplBreaksProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("version", JucePlugin_VersionString, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SmplBreaksProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
    slotsTree();
    juce::MessageManager::callAsync ([this, token = alive] {
        if (! token->load())
            return;
        for (int i = 0; i < params::numSlots; ++i)
            requestLoad (i);
    });
}

// --- presets ----------------------------------------------------------------------------

void SmplBreaksProcessor::applyPreset (const juce::String& name, const std::unordered_map<juce::String, float>& values,
                                       const std::array<juce::String, params::numSlots>& loopIds)
{
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const auto it = values.find (rp->getParameterID());
            const float normalised = it != values.end() ? rp->convertTo0to1 (it->second) : rp->getDefaultValue();
            rp->setValueNotifyingHost (normalised);
        }
    for (int i = 0; i < params::numSlots; ++i)
        setSlotLoop (i, loopIds[static_cast<size_t> (i)]);
    apvts.state.setProperty (presetNameId, name, nullptr);
    sendChangeMessage();
}

void SmplBreaksProcessor::loadFactoryPreset (int index)
{
    const auto& list = presets::factory();
    if (index < 0 || index >= static_cast<int> (list.size()))
        return;
    const auto& preset = list[static_cast<size_t> (index)];
    std::unordered_map<juce::String, float> values;
    for (auto& [pid, v] : preset.values)
        values[pid] = v;
    std::array<juce::String, params::numSlots> loops;
    for (int i = 0; i < params::numSlots; ++i)
    {
        const char* loop = preset.loops[static_cast<size_t> (i)];
        loops[static_cast<size_t> (i)] = loop != nullptr ? "factory:" + juce::String (loop) : juce::String();
        if (! values.count (params::id::slotOn[i]))
            values[params::id::slotOn[i]] = loop != nullptr ? 1.0f : 0.0f;
    }
    applyPreset (preset.name, values, loops);
}

bool SmplBreaksProcessor::loadUserPreset (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return false;
    const auto tree = juce::ValueTree::fromXml (*xml);
    std::unordered_map<juce::String, float> values;
    for (const auto& child : tree)
        if (child.hasProperty ("id") && child.hasProperty ("value"))
            values[child["id"].toString()] = static_cast<float> (child["value"]);
    std::array<juce::String, params::numSlots> loops;
    const auto slots = tree.getChildWithName (slotsId);
    for (int i = 0; i < params::numSlots; ++i)
        loops[static_cast<size_t> (i)] = slots.getProperty (slotKey (i)).toString();
    applyPreset (file.getFileNameWithoutExtension(), values, loops);
    return true;
}

bool SmplBreaksProcessor::saveUserPreset (const juce::String& name)
{
    const auto clean = juce::File::createLegalFileName (name.trim());
    if (clean.isEmpty() || ! presets::userDir().createDirectory())
        return false;
    apvts.state.setProperty (presetNameId, clean, nullptr);
    auto state = apvts.copyState();
    state.setProperty ("version", JucePlugin_VersionString, nullptr);
    const auto xml = state.createXml();
    const auto file = presets::userDir().getChildFile (clean + presets::fileExtension);
    const bool ok = xml != nullptr && xml->writeTo (file);
    sendChangeMessage();
    return ok;
}

juce::Array<juce::File> SmplBreaksProcessor::getUserPresets() const
{
    auto files = presets::userDir().findChildFiles (juce::File::findFiles, false, juce::String ("*") + presets::fileExtension);
    files.sort();
    return files;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SmplBreaksProcessor();
}
