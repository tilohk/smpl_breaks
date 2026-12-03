# smpl_breaks

A breakbeat sampler instrument: hold a note and a chain of break loops plays in sync with the host,
gets re-sliced, switched and glitched, then runs through a crunchy character chain. See
[docs/PLAN.md](docs/PLAN.md) for the full design and milestones.

Status: **0.1.0, milestones 0–7.** Hold a note and the chain plays in host sync (Slice-sync or Repitch); the note transposes the loop (C3 = original pitch). The chain switches between up to 4 slots on the beat, with Slice Mix. Glitch (repeat, reverse, scramble, skip, tape stop, half-time) and character (attack, per-slice decay, drive, crunch, filter) work, followed by an always-on safety limiter (-0.3 dBFS ceiling, 1.5 ms look-ahead, reported as latency). The real UI is in: slot strip with waveforms and playhead, the four control sections, output meters. Presets (milestone 8) are still to come.

## Build (macOS)

Two build folders: `build-release` is the one that installs the VST3 and AU into
`~/Library/Audio/Plug-Ins` (use it for playing in a DAW); `build` is a Debug build for
development and does not install (Debug code is several times heavier on the CPU).

```bash
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DSMPL_JUCE_DIR=../AudioDevResources/Libraries/JUCE
cmake --build build-release
ctest --test-dir build-release --output-on-failure
```

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSMPL_JUCE_DIR=../AudioDevResources/Libraries/JUCE -DSMPL_COPY_PLUGIN=OFF
cmake --build build
```

`ctest` runs two tests: `EngineTest` (engine and DSP checks) and `PerfCheck`, which runs the real
processor at 48 kHz / 128 samples through several scenarios (heavy settings, every parameter
changing every block, 4-slot switching every 1/8, and a real-time run with the editor open while knobs move)
and fails on any memory allocation on the audio thread or any block that takes more than half
its time budget. Run it on its own for the full report:

```bash
build-release/SmplPerfCheck_artefacts/Release/SmplPerfCheck 10
```

To check the UI without a host, `SmplRenderCheck` (built with `-DSMPL_BUILD_RENDER_CHECK=ON`) can save a picture of the editor: add `snapshot=ui.png` to its arguments.

## Factory loops

The 100 factory loops are synthesised (no samples, no third-party rights) by
[tools/breakgen/breakgen.py](tools/breakgen/breakgen.py). The same seed always renders the same set.

```bash
python3 -m venv tools/.venv
tools/.venv/bin/pip install -r tools/breakgen/requirements.txt
tools/.venv/bin/python -I tools/breakgen/breakgen.py --count 100 --seed 1 --format flac --out assets/factory
cmake --build build --target install_factory_loops
```

The last step copies them to `~/Library/Application Support/smpl_breaks/Factory`, where the plug-in
reads them. Each loop has a JSON sidecar (tempo, bars, every hit's position and drum), and
`index.json` lists the whole set.
