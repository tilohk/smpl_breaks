#pragma once

// A loaded break loop, ready for the audio thread (plain C++, no JUCE).
// Built on a background thread, then handed to the audio thread as a const pointer;
// nothing in it changes after that.

#include "engine/NoteValues.h"

#include <string>
#include <vector>

namespace engine
{
struct Loop
{
    std::string id;           // library id, e.g. "factory:001_funk_97bpm"
    std::string name;
    std::string style;
    double sampleRate = 44100.0;
    double bpm = 120.0;
    int bars = 2;
    std::vector<float> left, right;
    std::vector<int> onsets;  // sample positions of every hit, sorted

    // Start of every 1/16 slice (see engine/SliceMap.h): numSlices + 1 entries, the
    // last being the loop length.
    std::vector<int> sliceStarts;

    int length() const { return static_cast<int> (left.size()); }
    double beats() const { return bars * 4.0; }
    int numSlices() const { return static_cast<int> (sliceStarts.size()) - 1; }
};
} // namespace engine
