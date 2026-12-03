#pragma once

// Presets: a set of parameter values plus the loop in each slot.
//   Factory presets are defined here, in code (values in the parameters' own units;
//   choices as an index). Anything a preset leaves out is set to its default.
//   User presets are files (<name>.smplpreset, the plug-in state as XML) in
//   <app support>/smpl_breaks/Presets.

#include "library/LoopLibrary.h"
#include "params/Parameters.h"

#include <array>
#include <utility>
#include <vector>

namespace presets
{
inline constexpr const char* fileExtension = ".smplpreset";

inline juce::File userDir() { return library::LoopLibrary::appDataDir().getChildFile ("Presets"); }

struct Factory
{
    const char* name;
    std::array<const char*, params::numSlots> loops; // factory loop names; nullptr = empty slot (off)
    std::vector<std::pair<const char*, float>> values;
};

inline const std::vector<Factory>& factory()
{
    using namespace params::id;
    // output: each preset is level-matched to about -16 dB RMS
    // choice indices: switchEvery 0 1/8, 1 1/4, 2 1/2, 3 1 bar, 4 2 bars, 5 4 bars
    //                 repeatRate  0 1/16, 1 1/32, 2 1/64, 3 1/128, 4 1/24, 5 1/48
    //                 driveType 0 tape, 1 tube, 2 hard; filterType 0 LP, 1 HP, 2 BP
    //                 spaceType 0 room, 1 plate, 2 dub; order 0 sequential, 1 random; mode 0 slice-sync, 1 repitch
    static const std::vector<Factory> list {
        { "Init", { "001_funk_98bpm", nullptr, nullptr, nullptr }, {} },

        { "Rolling Jungle", { "002_jungle_174bpm", "007_jungle_178bpm", nullptr, nullptr },
          { { switchEvery, 4 }, { sliceMix, 0.15f }, { repeat, 0.12f }, { repeatRate, 1 }, { reverse, 0.05f },
            { attack, 0.25f }, { drive, 0.25f }, { spaceType, 0 }, { spaceSize, 0.3f }, { spaceMix, 0.12f }, { output, -3.0f } } },

        { "Skippy 2-Step", { "003_broken_130bpm", "008_broken_137bpm", nullptr, nullptr },
          { { swing, 0.3f }, { switchEvery, 3 }, { skip, 0.18f }, { scramble, 0.1f }, { attack, 0.3f },
            { decay, 350.0f }, { spaceType, 1 }, { spaceSize, 0.4f }, { spaceMix, 0.15f }, { output, 2.5f } } },

        { "Drill'n'Bass Mangle", { "005_idm_155bpm", "010_idm_159bpm", "012_jungle_159bpm", nullptr },
          { { order, 1 }, { switchEvery, 1 }, { sliceMix, 0.35f }, { repeat, 0.35f }, { repeatRate, 2 },
            { repeatPitch, 7.0f }, { repeatDecay, 0.3f }, { reverse, 0.2f }, { scramble, 0.35f }, { skip, 0.1f },
            { tapeStop, 0.06f }, { bits, 12.0f }, { drive, 0.3f }, { driveType, 2 } } },

        { "Dusty Halftime", { "001_funk_98bpm", "011_funk_95bpm", nullptr, nullptr },
          { { halfTime, 1 }, { decay, 600.0f }, { bits, 10.0f }, { rate, 16000.0f }, { cutoff, 5000.0f },
            { resonance, 0.15f }, { drive, 0.35f }, { spaceType, 1 }, { spaceSize, 0.5f }, { spaceMix, 0.18f }, { output, 6.0f } } },

        { "Gated Funk", { "006_funk_103bpm", nullptr, nullptr, nullptr },
          { { decay, 120.0f }, { attack, 0.6f }, { drive, 0.2f }, { driveType, 1 }, { swing, 0.12f }, { output, 2.5f } } },

        { "Tape Stop Breaks", { "017_jungle_172bpm", nullptr, nullptr, nullptr },
          { { tapeStop, 0.15f }, { reverse, 0.1f }, { repeat, 0.1f }, { spaceType, 2 }, { spaceSize, 0.5f },
            { spaceMix, 0.2f }, { output, -4.0f } } },

        { "Dub Pressure", { "014_halftime_88bpm", "019_halftime_87bpm", nullptr, nullptr },
          { { switchEvery, 5 }, { repeat, 0.1f }, { repeatRate, 0 }, { repeatDecay, 0.2f }, { drive, 0.3f },
            { filterType, 1 }, { cutoff, 120.0f }, { spaceType, 2 }, { spaceSize, 0.65f }, { spaceMix, 0.3f }, { output, 4.0f } } },

        { "Frankenbreak", { "016_funk_99bpm", "022_jungle_163bpm", "013_broken_126bpm", "015_idm_141bpm" },
          { { order, 1 }, { switchEvery, 2 }, { sliceMix, 0.5f }, { scramble, 0.15f }, { attack, 0.2f }, { output, -2.0f } } },

        { "Lo-Fi Crunch", { "021_funk_104bpm", nullptr, nullptr, nullptr },
          { { bits, 6.0f }, { rate, 8000.0f }, { drive, 0.2f }, { driveType, 2 }, { cutoff, 6000.0f },
            { decay, 400.0f }, { spaceType, 0 }, { spaceSize, 0.2f }, { spaceMix, 0.1f }, { output, 2.5f } } },

        { "Repitch Rave", { "027_jungle_170bpm", nullptr, nullptr, nullptr },
          { { mode, 1 }, { repeat, 0.2f }, { repeatRate, 1 }, { repeatPitch, 12.0f }, { repeatDecay, 0.4f },
            { drive, 0.4f }, { driveType, 1 }, { filterType, 2 }, { cutoff, 2500.0f }, { resonance, 0.25f }, { output, 6.0f } } },

        { "Ghost Plate", { "020_idm_136bpm", "025_idm_148bpm", nullptr, nullptr },
          { { decay, 200.0f }, { attack, -0.3f }, { reverse, 0.15f }, { skip, 0.12f }, { spaceType, 1 },
            { spaceSize, 0.85f }, { spaceMix, 0.35f }, { output, 5.0f } } },

        { "Stutter Chop", { "024_halftime_80bpm", "030_idm_153bpm", nullptr, nullptr },
          { { repeat, 0.45f }, { repeatRate, 4 }, { repeatPitch, -5.0f }, { repeatDecay, 0.5f }, { attack, 0.35f },
            { decay, 300.0f }, { output, 4.0f } } },
    };
    return list;
}
} // namespace presets
