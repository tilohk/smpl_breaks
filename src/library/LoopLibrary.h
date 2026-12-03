#pragma once

// The list of loops the plug-in can use: the factory set from the app-support folder
// plus every audio file in the user folder. Message thread only.

#include <juce_audio_formats/juce_audio_formats.h>

#include <vector>

namespace library
{
struct LoopEntry
{
    juce::String id;      // "factory:<name>" or "user:<path relative to the user folder>"
    juce::String name;    // shown in the UI
    juce::String style;   // funk, jungle, broken, halftime, idm, user
    juce::File audio;
    juce::File sidecar;   // metadata JSON (may not exist yet for user files)
    bool isUser = false;
};

class LoopLibrary
{
public:
    static juce::File appDataDir()
    {
        auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#if JUCE_MAC
        base = base.getChildFile ("Application Support");
#endif
        return base.getChildFile ("smpl_breaks");
    }
    // macOS ~/Library/Application Support/smpl_breaks/Factory, Windows %APPDATA%\smpl_breaks\Factory,
    // Linux ~/.config/smpl_breaks/Factory (packaging/install-macos.sh puts them there on macOS)
    static juce::File factoryDir() { return appDataDir().getChildFile ("Factory"); }
    static juce::File defaultUserDir() { return appDataDir().getChildFile ("User"); }
    static juce::File cacheDir() { return appDataDir().getChildFile ("Cache"); }

    // The user folder is a global setting (same for every project), kept in settings.xml.
    static juce::File userDir()
    {
        auto settings = readSettings();
        const auto path = settings != nullptr ? settings->getStringAttribute ("userDir") : juce::String();
        return path.isNotEmpty() && juce::File::isAbsolutePath (path) ? juce::File (path) : defaultUserDir();
    }

    static void setUserDir (const juce::File& dir)
    {
        auto settings = readSettings();
        if (settings == nullptr)
            settings = std::make_unique<juce::XmlElement> ("smpl_breaks");
        settings->setAttribute ("userDir", dir.getFullPathName());
        appDataDir().createDirectory();
        settings->writeTo (settingsFile());
    }

    void scan()
    {
        entries.clear();
        scanFactory();
        scanUser();
    }

    const std::vector<LoopEntry>& all() const { return entries; }

    const LoopEntry* find (const juce::String& id) const
    {
        for (auto& e : entries)
            if (e.id == id)
                return &e;
        return nullptr;
    }

    int numFactory() const
    {
        int n = 0;
        for (auto& e : entries)
            n += e.isUser ? 0 : 1;
        return n;
    }

    // Where the analysis of a user file is cached: next to the file if that folder is
    // writable, otherwise in the app-support cache.
    static juce::File sidecarFor (const juce::File& audio)
    {
        auto beside = audio.getSiblingFile (audio.getFileName() + ".smpl_breaks.json");
        if (beside.existsAsFile() || audio.getParentDirectory().hasWriteAccess())
            return beside;
        return cacheDir().getChildFile (juce::String::toHexString (audio.getFullPathName().hashCode64()) + ".json");
    }

    static bool isAudioFile (const juce::File& f)
    {
        return f.hasFileExtension ("wav;aif;aiff;flac");
    }

private:
    static juce::File settingsFile() { return appDataDir().getChildFile ("settings.xml"); }
    static std::unique_ptr<juce::XmlElement> readSettings() { return juce::XmlDocument::parse (settingsFile()); }

    void scanFactory()
    {
        const auto dir = factoryDir();
        const auto index = juce::JSON::parse (dir.getChildFile ("index.json"));
        if (auto* loops = index.getProperty ("loops", {}).getArray())
        {
            for (auto& l : *loops)
            {
                LoopEntry e;
                e.name = l.getProperty ("name", {}).toString();
                e.id = "factory:" + e.name;
                e.style = l.getProperty ("style", {}).toString();
                e.audio = dir.getChildFile (l.getProperty ("file", {}).toString());
                e.sidecar = dir.getChildFile (e.name + ".json");
                if (e.name.isNotEmpty() && e.audio.existsAsFile())
                    entries.push_back (e);
            }
        }
    }

    void scanUser()
    {
        const auto dir = userDir();
        if (! dir.isDirectory())
            return;
        std::vector<LoopEntry> found;
        for (const auto& item : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
        {
            const auto f = item.getFile();
            if (! isAudioFile (f) || f.getFileName().startsWithChar ('.'))
                continue;
            LoopEntry e;
            const auto rel = f.getRelativePathFrom (dir);
            e.id = "user:" + rel;
            e.name = rel.upToLastOccurrenceOf (".", false, false);
            e.style = "user";
            e.audio = f;
            e.sidecar = sidecarFor (f);
            e.isUser = true;
            found.push_back (e);
        }
        std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });
        entries.insert (entries.end(), found.begin(), found.end());
    }

    std::vector<LoopEntry> entries;
};
} // namespace library
