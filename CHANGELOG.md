# Changelog

All notable changes to smpl_breaks. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
and the project uses [semantic versioning](https://semver.org/).

## [Unreleased]

### Added
- A user-loops-only toggle (person with a padlock, next to *User folder...*): the dice then pick
  only loops from your user folder. It is saved with the project, not with presets.

## [1.0.0] - 2026-12-03

The first release.

### Playback
- Hold a note and the chain plays in host sync, one 1/16 slice per step; the note transposes the
  loop (C3 = original pitch). Without a running host transport it plays on its own clock from the
  note-on.
- **Slice-sync** (every slice keeps its pitch and lines up with the host tempo) or **Repitch**
  (the loop speeds up or slows down, so pitch follows tempo). Pitch, Swing and **Half-time**.
- Slices are cut on the 1/16 grid and moved in front of early hits, so the drummer's feel survives.

### Chain
- Four slots, each with its own loop, an on/off square and a dice button for a random loop.
- Switch Every (1/8 to 4 bars), Sequential or Random order, and Slice Mix, which borrows single
  slices from the other slots.

### Glitch
- Repeat (rate, pitch ramp, decay), Reverse, Scramble, Skip and Tape Stop, each a chance per
  slice. The rolls are tied to the song position, so the same bar always glitches the same way
  and a bounce sounds like what you heard.

### Character
- Transient Attack and per-slice Decay, bit and sample-rate crunch, LP/HP/BP filter, Tape/Tube/Hard
  drive with automatic gain, and **Space**: Room, Plate or a tempo-synced Dub delay.
- Output with an always-on safety limiter (-0.3 dBFS ceiling, 1.5 ms look-ahead, reported to the
  host as latency).

### Library and presets
- 100 synthesised factory loops in five styles (funk, jungle, broken, halftime, idm), no
  third-party samples.
- A user folder for your own WAV, AIFF and FLAC loops, with tempo and hit detection.
- 12 factory presets, level-matched; save your own as `.smplpreset` files.

### Interface
- Slot strip with waveforms, slice grid, playhead and fading glitch marks; peak meters with a
  limiter light. Resizable from 70 to 160 %.

### Build
- CI builds macOS (universal), Windows and Linux, runs the engine tests, checks the audio thread
  for allocations, and runs pluginval (strictness 10) on every format and `auval` on macOS.
