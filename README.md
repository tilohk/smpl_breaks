# smpl_breaks

A breakbeat sampler instrument. Hold a note and a chain of up to
four break loops plays in sync with the host, gets re-sliced, switched and glitched, then runs
through a crunchy character chain. It comes with 100 synthesised factory loops (no third-party
samples) and 12 factory presets. Your own loops work too.

![smpl_breaks](docs/ui-snapshot.png)

Version **1.0.0**. See [CHANGELOG.md](CHANGELOG.md) for what is in it and
[docs/PLAN.md](docs/PLAN.md) for the full design and every parameter's range.

Formats: **VST3** (macOS, Windows, Linux), **AU** (macOS), **LV2** (Linux) and a **standalone app**
on every platform.

## Download and install

Download the zip for your system from the [latest release](https://github.com/tilohk/smpl_breaks/releases/latest).
The repository is private, so you need to be signed in to GitHub with access to it. Each zip
contains `INSTALL.txt` with the exact steps, and the `Factory` folder with the 100 factory loops
(about 45 MB), which the presets and loop menus need.

**macOS:** unpack the zip, open Terminal, type `bash ` (with a space), drag `install-macos.sh` from
the unpacked folder into the window and press Enter. It copies the VST3 and the AU into your user
plug-in folders and the loops into `~/Library/Application Support/smpl_breaks/Factory`, unblocks
them and puts the app into Applications. No administrator password is needed. With the
[GitHub CLI](https://cli.github.com) signed in, the script also works on its own and downloads the
latest release first:

```bash
bash packaging/install-macos.sh
```

Then rescan plug-ins in your DAW. In Ableton Live: **Settings → Plug-Ins**, hold **Option (⌥)** and
click **Rescan**.

By hand:

| System  | Copy | To |
|---|---|---|
| macOS   | `smpl_breaks.vst3` / `smpl_breaks.component` | `~/Library/Audio/Plug-Ins/VST3/` / `~/Library/Audio/Plug-Ins/Components/` |
|         | `Factory` | `~/Library/Application Support/smpl_breaks/` |
| Windows | `smpl_breaks.vst3` | `C:\Program Files\Common Files\VST3\` |
|         | `Factory` | `%APPDATA%\smpl_breaks\` |
| Linux   | `smpl_breaks.vst3` / `smpl_breaks.lv2` | `~/.vst3/` / `~/.lv2/` |
|         | `Factory` | `~/.config/smpl_breaks/` |

You will find it as **smpl_breaks** by **Tilo Hauk** (category: instrument).

`~/Library` is the Library folder inside your home folder, not the system-wide `/Library`. The macOS
build is not notarised by Apple: after copying by hand, run this once, otherwise macOS blocks the
plug-in and your DAW may hang while scanning:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/smpl_breaks.vst3 ~/Library/Audio/Plug-Ins/Components/smpl_breaks.component
```

**Requirements:** macOS 10.13 or later (Apple silicon and Intel), Windows 10 or later (64-bit),
Linux x86_64 (glibc 2.35 or newer) with ALSA or JACK for the standalone app.

Your own presets and settings live next to the loops (`~/Library/Application Support/smpl_breaks`
on macOS); installing a new version replaces only the `Factory` folder.

## Playing it

1. Put smpl_breaks on a MIDI track and hold a note: the loop in slot 1 plays in time with the host.
   C3 plays it at its original pitch; other notes transpose it. Velocity is ignored.
2. Pick loops with the slot menus (grouped by style) or roll the dice. Switch slots on with their
   square; the chain moves to the next active slot every *Switch* length (in order or at random),
   and *Slice Mix* borrows single slices from the other slots.
3. Turn up the glitch knobs (repeat, reverse, scramble, skip, tape stop). Each is the chance per
   slice. The rolls are tied to the song position, so the same bar always glitches the same way
   and a bounce sounds like what you heard. The waveform flashes the slices that got hit.
4. Shape the sound: transient Attack and per-slice Decay, crunch (bits, rate), filter,
   distortion and Space (Room, Plate, or a tempo-synced Dub delay).

*Slice-sync* keeps every slice at its original pitch and lines the slices up with the host tempo;
*Repitch* plays the loop faster or slower instead, so pitch follows tempo (classic jungle).
*Half-time* runs the pattern at half speed while each slice keeps its own speed.

There are no master Amount or Mix knobs: map the knobs you need to your DAW's macros instead.

### Presets

The preset menu at the top left lists the 12 factory presets and your own. *Save preset...*
stores the current settings, slot loops included, as `<name>.smplpreset` in
`~/Library/Application Support/smpl_breaks/Presets` (*Show preset folder* opens it). Preset
files can be copied between machines; loops from your user folder have to be there too.

### Your own loops

*User folder...* picks a folder of WAV, AIFF or FLAC loops (subfolders included); the rescan
button next to it reads it again. The person-with-padlock toggle between them makes the dice
pick only loops from the user folder (saved with the project). Tempo and hits are detected when a loop is first used, and the
result is cached next to the file (or in the app-support folder if the folder is read-only).

## Build

Two build folders: `build-release` installs the VST3 and AU into `~/Library/Audio/Plug-Ins` (use
it for playing in a DAW); `build` is a Debug build for development and does not install (Debug
code is several times heavier on the CPU). Both are built for this Mac's CPU only.

```bash
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DSMPL_JUCE_DIR=../AudioDevResources/Libraries/JUCE
cmake --build build-release
ctest --test-dir build-release --output-on-failure
```

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSMPL_JUCE_DIR=../AudioDevResources/Libraries/JUCE -DSMPL_COPY_PLUGIN=OFF -DSMPL_BUILD_RENDER_CHECK=ON
cmake --build build
```

Without `SMPL_JUCE_DIR`, CMake downloads JUCE 8.0.14.

`ctest` runs two tests: `EngineTest` (engine and DSP checks) and `PerfCheck`, which runs the real
processor at 48 kHz / 128 samples through several scenarios (heavy settings, every parameter
changing every block, 4-slot switching every 1/8, and a real-time run with the editor open while
knobs move). It fails on any memory allocation on the audio thread or any block that takes more
than half its time budget (with `SMPL_PERF_TIMING=report`, as in CI, block times are only reported). Run it on its own for the full report:

```bash
build-release/SmplPerfCheck_artefacts/Release/SmplPerfCheck 10
```

`SmplRenderCheck` (built with `-DSMPL_BUILD_RENDER_CHECK=ON`) renders the real processor offline
to a WAV without a host. Its arguments are `out.wav bpm mode seconds loop-id|-`, then any
`param=value`, `preset=N` (a factory preset) or `snapshot=ui.png` (a picture of the editor):

```bash
build/SmplRenderCheck_artefacts/Debug/SmplRenderCheck preset3.wav 155 -1 10 - preset=3
```

## Factory loops

The 100 factory loops are synthesised by [tools/breakgen/breakgen.py](tools/breakgen/breakgen.py).
The same seed always renders the same set, so the loops are not kept in git.

```bash
python3 -m venv tools/.venv
tools/.venv/bin/pip install -r tools/breakgen/requirements.txt
tools/.venv/bin/python -I tools/breakgen/breakgen.py --count 100 --seed 1 --format flac --out assets/factory
cmake --build build --target install_factory_loops
```

The last step copies them to `~/Library/Application Support/smpl_breaks/Factory`, where the
plug-in reads them (release builds render the same set in CI and ship it in every zip). Each loop has a JSON sidecar (tempo, bars, every hit's position and drum),
and `index.json` lists the whole set.

## Releases

The version lives in one place: `project(SmplBreaks VERSION ...)` in `CMakeLists.txt`. To release:

1. Set the version in `CMakeLists.txt` and move the changes in `CHANGELOG.md` from **Unreleased**
   to a new section `## [X.Y.Z] - date`.
2. Commit, then tag and push:

   ```bash
   git tag vX.Y.Z && git push origin main vX.Y.Z
   ```

3. GitHub Actions renders the factory loops, builds the three zips and creates a **draft**
   release with the changelog section as its notes. Check it and publish it on GitHub.

Every push to `main` and every pull request runs the same build and tests (engine tests, the
audio-thread allocation check, pluginval at strictness 10 on every format, `auval` on macOS) and
keeps the zips as workflow artifacts.

## License

smpl_breaks is free software: you can redistribute it and/or modify it under the terms of the
[GNU Affero General Public License v3.0](LICENSE) as published by the Free Software Foundation.
It is distributed in the hope that it will be useful, but without any warranty; see the license for details.

Copyright © 2026 Tilo Hauk.

Built with [JUCE](https://juce.com), used under its AGPLv3 license. VST is a trademark of Steinberg
Media Technologies GmbH.
