# smpl_breaks: plan

A breakbeat sampler instrument for the sound of Skee Mask, Djrum, Aphex Twin and Squarepusher. Hold a note and a chain of break loops plays in sync with the host, gets re-sliced, switched and glitched, then runs through a crunchy character chain.

Built like DubSiren: JUCE 8.0.14, CMake, C++20, VST3 / AU / Standalone (LV2 on Linux), plain C++ DSP tests, UI snapshot tool.

---

## 1. Decisions so far

| Topic | Decision |
|---|---|
| Loops | 100 loops synthesised by our own generator (`tools/breakgen`): no rights issues. Plus a user folder for your own breaks. |
| Trigger | Default: hold a note and the chain plays in sync. Option: slice-to-key mode. |
| Chain | Loops switch on the beat. Optional per-slice mixing between slots ("Slice Mix"). |
| Glitch control | Probability knobs only (no step lanes). |
| Extras | None beyond the list below. |

---

## 2. Loop library

**Factory set: 100 loops**
- 5 styles × 20: funk, jungle, broken, halftime, idm.
- Mostly 2 bars, about 20 % 4-bar loops for longer phrases.
- Each loop is a stereo file plus a JSON sidecar: tempo, bars, exact hit positions, which drum each hit is.
- Stored as FLAC (about 45 MB instead of about 75 MB as WAV). The files sit in a content folder next to the plugin, not inside the binary:
  `~/Library/Application Support/smpl_breaks/Factory` (macOS), `%APPDATA%\smpl_breaks\Factory` (Windows) or `~/.config/smpl_breaks/Factory` (Linux). Every release zip carries them; `install-macos.sh` copies them there.
- The same generator command always renders the same set (fixed seed), so the library is reproducible.

**User folder**
- Pick any folder of WAV/AIFF/FLAC breaks. It's rescanned on demand.
- Analysis for files without a sidecar:
  - **Tempo:** assume the loop is 1, 2, 4 or 8 bars long and pick the tempo in the 70–180 BPM range that fits best.
  - **Hits:** spectral-flux onset detection.
  - The result is cached as a sidecar JSON next to the file (or in the app-support folder if the user folder is read-only).

**Memory**
- Only loops that are in use are loaded: the 4 slots plus the next random candidate, which is loaded ahead of the switch point.
- Loading runs on a background thread, never on the audio thread.

---

## 3. How playback works

**Slice-sync (default):** the loop is cut into a grid (1/8, 1/16 or 1/32 steps).
- Each step is triggered at the host's step time and plays at its own speed, like a REX file. So any host tempo works with no time-stretch artifacts.
- Slice start points snap to the real hit within ±1/64, so humanised hits are never cut in half.
- Each slice ends with a short anti-click fade (about 1 ms) when the next one starts. Tails can overlap through a small voice pool.

**Repitch:** the whole loop plays faster or slower to match the host tempo, so pitch follows speed (classic jungle). Glitches still work on the same step grid.

**Transport**
- The host's beat position drives everything: the loop position follows the host bar, so a note pressed mid-bar comes in at the right place. While the host is stopped, the loop runs from the note-on at the host tempo.

**Playing it**
- While any note is held the chain plays, one 1/16 slice per step. Velocity is ignored: every hit plays at full level.
- The note transposes the loop: C3 plays it at its original pitch, C#3 one semitone up, and so on. The Pitch knob adds on top.

---

## 4. Parameters

### Engine
| Param | Range | Default |
|---|---|---|
| Mode | Slice-sync / Repitch | Slice-sync |
| Pitch | −24…+24 st | 0 |
| Swing | 0–75 % | 0 |

### Chain
| Param | Range | Default |
|---|---|---|
| Slot 1–4 | loop from the library, with an on/off per slot | Slot 1 on |
| Switch Every | 1/8, 1/4, 1/2, 1, 2, 4 bars | 1 bar |
| Order | Sequential / Random | Sequential |
| Slice Mix | 0–100 %: chance each slice comes from another active slot | 0 % |

### Glitch (knobs only; every slice rolls the dice once when it is triggered)
| Param | Range | Default |
|---|---|---|
| Repeat | 0–100 % probability | 0 |
| Repeat Rate | 1/16, 1/32, 1/64, 1/128, 1/24, 1/48 | 1/32 |
| Repeat Pitch | −12…+12 st, ramped across the repeat | 0 |
| Repeat Decay | 0–100 % | 0 |
| Reverse | 0–100 % | 0 |
| Scramble | 0–100 %: chance the slice is swapped for another slice of the same loop | 0 |
| Skip | 0–100 %: slice is muted | 0 |
| Tape Stop | 0–100 %: slice slows down to a halt | 0 |
| Half-time | off / on: the pattern moves at half speed, slices keep their own speed | off |

Effects stack in this order: Scramble, then Skip, then Reverse, then Repeat or Tape Stop.

Each dice roll is a hash of the step's position, so the same arrangement always glitches the same way and a bounce matches what you heard.

After a chain switch the new loop continues at the same step (it keeps its place in the bar).

### Character (signal order as listed)
| Param | Range | Default |
|---|---|---|
| Attack (transients) | −100…+100 % | 0 |
| Decay (per slice) | 20 ms–2 s to −60 dB after each hit (top = off) | off |
| Drive | 0–100 % | 0 |
| Drive Type | Tape / Tube / Hard | Tape |
| Bits | 4–16 (16 = off) | 16 |
| Rate | 2 kHz–44.1 kHz (top = off) | off |
| Filter Type | LP / HP / BP | LP |
| Cutoff | 20 Hz–20 kHz | 20 kHz |
| Resonance | 0–100 % | 0 |
| Space Type | Room / Plate / Dub (tempo-synced dotted-1/8 ping-pong delay, filtered + saturated repeats) | Room |
| Space Size | 0–100 %: decay 0.25–2.5 s (Room), 0.6–6 s (Plate), feedback 20–92 % (Dub) | 50 % |
| Space Mix | 0–100 % (dry stays full up to 50 %; 0 = exact bypass) | 0 % |
| Output | −inf…+6 dB | 0 dB |

An always-on safety limiter follows Output (−0.3 dBFS ceiling, 1.5 ms look-ahead reported as latency).

Drive auto-compensates its gain so turning it up doesn't just make things louder. The decimator in *Rate* has no anti-aliasing on purpose, for the SP-1200/S950 grit.

---

## 5. UI (one window, 1100 × 740, scales 70–160 %)

See [ui-snapshot.png](ui-snapshot.png).

- **Top bar:** preset menu, User folder…, rescan, title.
- **Slot strip:** 4 slots, each with an on/off square, a dice button (random loop) and a loop picker grouped by style; under each, its waveform with beat lines and the playhead. Disabled slots are tinted.
- **Controls:** one box without section titles: playback (as wide as one slot; Pitch and Swing, then Slice-sync/Repitch, the Half-time pill and Sequential/Random stacked alike, then the chain knobs Switch and Slice Mix) and the character controls in two columns, split by thin gray lines: rows of four knobs (transients + crunch, repeat, mangle) and a narrow column (filter, distortion, space). Output sits on the slot-header colour (black knob, slim L/R peak meters, limiter light). Every knob row has a group line with its name centred over the controls. Knob arcs show the distance from the neutral setting (Decay Off, Bits 16, Cutoff open for LP: no arc). Orange is kept for what is on or changed. There is no Glitch Amount, Character Mix or Velocity: the first two are always 100 %, velocity is ignored (use host macros to automate).
- **Waveforms:** slice cuts as ticks, beat and bar lines; the slice playing now is highlighted and slices hit by a glitch flash with a tag (rep, rev, skip, tape, scr) that fades in about a second. The playing slot gets a light tint; empty slots stay neutral (dashed outline and a hint).
- Same look as audible_spec (Avenir Next title, arc knobs) in the smpl_breaks palette: F2F0EA, 111111, FF4F1F, B9B5AA.
- 12 factory presets, level-matched to about −16 dB RMS (Rolling Jungle, Skippy 2-Step, Drill'n'Bass Mangle, Dusty Halftime, Gated Funk, Tape Stop Breaks, Dub Pressure, Frankenbreak, Lo-Fi Crunch, Repitch Rave, Ghost Plate, Stutter Chop), plus Init. User presets are `.smplpreset` files in the app-support Presets folder.

---

## 6. Code layout

```
src/
  PluginProcessor.*        transport, MIDI, voice/sequencer glue
  PluginEditor.*
  params/Parameters.h      APVTS layout (all params above)
  params/Presets.h         factory presets (in code), user preset folder
  library/LoopLibrary.h    scan factory + user folders, metadata index
  library/LoopLoader.h     background FLAC/WAV loading, prefetch
  library/LoopAnalysis.h   tempo guess + onset detection for user loops
  engine/SliceMap.h        grid + onset-snapped slice points
  engine/Sequencer.h       host-synced step clock, chain switching, slice mix
  engine/GlitchDice.h      position-hashed probability decisions per step
  engine/SliceVoice.h      slice playback: pitch, reverse, repeat, tape stop, fades
  dsp/TransientShaper.h  dsp/Drive.h  dsp/Crunch.h  dsp/Filter.h  dsp/Space.h  dsp/Limiter.h
  ui/Theme.h  ui/Controls.h  ui/SlotView.h   look-and-feel, knobs/switches/meters, slot strip
tests/EngineTest.cpp       plain C++ tests (no JUCE)
tools/breakgen/            loop generator (Python)
tools/RenderCheck.cpp      offline render (and editor snapshot)
tools/PerfCheck.cpp        real-time performance check
packaging/                 install-macos.sh and INSTALL.txt for the release zips
.github/workflows/build.yml  CI: macOS/Windows/Linux builds, tests, pluginval, auval; draft releases from v* tags
```

The audio thread never allocates or locks. Loops reach it as reference-counted buffers swapped in atomically.

---

## 7. Build order

| # | Milestone | Done when |
|---|---|---|
| 0 | **Loop library:** extend the generator (4-bar share, FLAC output) and render the 100 loops | 100 FLAC + JSON files, measured for level and stereo; a few spot-check renders for you to listen to |
| 1 | **Skeleton:** CMake, JUCE, all parameters, empty editor | Builds VST3/AU/Standalone, loads in a host |
| 2 | **Library + loading:** factory/user scan, background loader, user-loop analysis | Unit tests for tempo guess and onsets; loads with no audio dropouts |
| 3 | **Playback core:** transport sync, slice-sync + repitch, hold-note trigger | Sample-accurate steps against the host position (tested); playable in the DAW |
| 4 | **Chain:** slots, switch rate/order, slice mix | Switches exactly on the grid; tested |
| 5 | **Glitch:** dice, repeat / reverse / scramble / skip / tape stop / half-time | Same position gives identical output (tested) |
| 6 | **Character:** transients, drive, crunch, filter | DSP tests (no NaNs or denormals, gain compensation) |
| 7 | **UI:** slot strip with waveforms, one control box plus output, meters, safety limiter | Snapshot PNGs reviewed by you |
| 8 | **Presets, packaging, docs:** release zips with the factory loops and an install script (like dub_siren), README, CHANGELOG | Install-and-play test on macOS |

You'll get something playable in your DAW after milestone 3, and each later milestone adds to it.

---

## 8. Assumptions (tell me if any are wrong)

- macOS first. Windows builds come from CI later, like DubSiren.
- Factory loops live outside the plugin binary, in the user's app-support folder; every release zip carries them and `install-macos.sh` copies them there.
- Main test host: please tell me which DAW you use most, so I can test sync there first.
