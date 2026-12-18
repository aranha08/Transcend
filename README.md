# Transcend — adaptive transient processor

Transcend finds transients at the frequencies you choose and boosts or cuts them, leaving everything else untouched. It is a VST3 plugin for macOS and Windows, built with JUCE 8 (local builds can also make an AU and a standalone app).

![Spectral engine](docs/gui_spectral.png)

## Neutral until you ask

A fresh instance changes nothing: no node is placed, and audio passes through untouched (delayed by the latency only). A new node is neutral too: it sits at 0 dB. Processing happens only inside a node's region, and the rest of the spectrum is never touched.

## Engines

You switch between two engines in the header.

| Engine | How it works | Best for | Latency |
|---|---|---|---|
| **Spectral** (default) | STFT with 8× overlap. Every FFT bin has its own detector, and each node shapes a smooth bell-shaped region of bins. One node is made of many small analysis bands. | Detailed, region-by-region shaping of mixes, drums and busy material | FFT size (256–4096, doubled automatically above 60 kHz) |
| **Nodes** | Up to 8 dynamic bells. Each node listens through a bandpass at its own frequency and Q, and drives a constant-Q bell on the audio. | Zero-latency work, tracking, exact low-frequency nodes (e.g. a kick fundamental) | Lookahead + oversampling |

Each engine keeps its own 8 nodes.

## Nodes

Double-click the display to add a node; double-click a node to remove it.

**Several nodes at once:** Cmd-click (Mac) / Ctrl-click (Windows) a node to add it to the selection or take it out, or drag a rectangle on empty space (with Cmd/Ctrl it adds to the selection). Dragging any selected node moves them all by the same interval and the same dB (the group keeps its shape: it stops when one of its nodes reaches 20 Hz, 20 kHz or ±24 dB), the mouse wheel over a selected node scales the Q of all of them, and the right-click menu (Active, Gain to 0 dB, Remove) acts on all of them. Each such edit is one undo step. The node you clicked last is the main one: its label and the panel below show it. A click on empty space goes back to one node.

Every node has:

| Control | What it does |
|---|---|
| **Frequency**, **Q / Width** | Where the node acts and how wide. Drag the handle left / right; mouse wheel = Q. The node keeps the point you grabbed (no jump), Shift = fine (also mid-drag), and Alt held while dragging moves it along one axis only. Type exact values: `2500`, `2.5k`, `2,5 kHz`, or a note: `A4`, `C#2`, `Bb3+13` (cents). |
| **Gain** (−24 to +24 dB) | The node's height on the analyzer, like an EQ: drag it up to boost the transients in its region, down to cut them. It clicks into 0 dB (untouched). Frequency and gain move in one drag, which is one undo step. Type an exact value in the GAIN box. |
| **Attack Time** | How fast the gain reacts. |
| **Release** | How fast the gain recovers. A long release holds the treatment. |
| **Threshold** (−24 to +24 dB) | How far above its own body a sound must rise to count as a transient. Below 0 dB the threshold reaches into the body, so the body is treated too, more the deeper it goes. Drag the node's threshold band on the analyzer (0.1 dB steps). |
| **LINK TO GLOBAL** | On (default): Attack Time, Release and Threshold follow the global values. Off: the node uses its own, starting from the global values. |
| **ACTIVE** | Bypass the node without losing its settings. Also: the power icon on the node's label, Alt/Option-click on the node, or the right-click menu. Switching fades over 20 ms and never clicks. |

Spectral nodes also have:

| Control | What it does |
|---|---|
| **DETECT: LEVEL / FLUX** | **Flux** (default) is spectral-flux style detection: a bin counts as rising only if it rises above the body of itself *and* its neighbours (a max filter across frequency, as in SuperFlux). Partials that wobble or glide, such as vibrato or pitch bends, don't trigger it. **Level** compares each bin with its own body only. |

The Nodes engine always detects by level, so it stays at zero latency.

**Hidden for now: Adapt and Focus.** The code has two more per-node controls, switched off and hidden until needed (`pid::adaptAndFocus` in `Parameters.h`):

- **Adapt** raises the threshold automatically in dense passages, by up to 1.5× the region's average rise over the last second.
- **Focus** (Spectral) goes from every bin deciding for itself (0 %) to the whole node reacting as one (100 %).

While hidden, the processing ignores them, so a value saved earlier can't act unseen.

### How detection works

Each detection point (an FFT bin, or a Nodes-engine band) follows its level two ways, in dB:

- **fast:** the instantaneous level.
- **body:** a 20 ms follower, what the sound has been doing just before.

**Rise** = fast − body is the transient: how far the sound jumps above its own body. Above the threshold it drives the node's gain, with a soft knee. The gain moves away from 0 dB at the Attack Time and back at the Release time, so a long Release holds the treatment. A steady sound has rise = 0, so with the threshold above 0 dB it is never touched.

### Threshold bands

Every node shows its threshold as a translucent band behind its Q shape. The band spans the node's region, fading out at the sides with the node's bell. It hangs from the threshold line down to the region's body level (as drawn on the analyzer), so its height is the threshold. Peaks that poke above its top edge are the transients the node treats.

- Drag anywhere on the band to move the threshold: 0.1 dB steps, Shift = fine. Double-click its top edge to reset.
- With a threshold below 0 dB, the band hangs into the body, and the body is treated as well.
- A linked node's band moves the global threshold; its label says GLOBAL.
- Silence (below about −70 dBFS) is never treated, wherever the band is.

## Global controls

| Control | Purpose |
|---|---|
| Attack Time, Release, Threshold | Used by every linked node. |
| Lookahead (0–5 ms) | Nodes engine: delays the audio so the gain change lands on the first sample of the attack. |
| Mix, Output | Parallel blend, which is always sample-aligned, and output trim. |
| Delta | Listen only to what is being removed or added. |
| Sidechain | Detect from the plugin's sidechain input instead of the main input. |
| OS (Nodes) / FFT (Spectral) | Oversampling 1×/2×/4×/8× of the Nodes engine (detection always runs at the base rate), or the Spectral engine's FFT size. |

### Typing values

Click any value box (under a knob, or the GAIN box) and type. On the analyzer, double-click a value on a node's label (frequency, Q or gain) to type it right there: Enter applies, Esc cancels, Tab / Shift+Tab moves to the next / previous value, and each typed change is one undo step. Every box reads the same way:

- Units are optional: `250`, `250 ms`, `0.25 s` (seconds), `-6`, `-6 dB`, `50 %`, `2.5k`, `2.5 kHz`.
- A decimal comma works: `4,5` = 4.5. A comma followed by exactly three digits groups thousands: `2,500` = 2500.
- The typographic minus sign (`−6`, e.g. pasted from a document) means minus.
- Frequencies also take note names: `A4` = 440 Hz, `C#2`, `Bb3`, with cents: `C#2+13`.
- Out-of-range values are clamped. Text without a number leaves the value as it was.

### Undo / redo

The arrow buttons in the header, or **Cmd+Z / Cmd+Shift+Z** on macOS (**Ctrl+Z / Ctrl+Shift+Z or Ctrl+Y** on Windows) while the plugin window has focus.

- Every edit in the plugin window is one step: a knob drag, a typed value, a button, a display drag. Adding or removing a node with a double-click, and linking or unlinking, are one step each.
- Quick repeated edits of one control, such as turning the mouse wheel, merge into one step.
- Host automation playback is never recorded.
- The history belongs to the plugin instance and survives closing and reopening its window. Hover over an arrow to see what it will undo or redo.

### Skins

Pick a skin from the menu in the header: **Midnight**, **Daylight**, **Ocean**, **Neon**, **Forest** or **High Contrast**.

- The skin is saved with each instance, in your session and presets.
- The last skin you pick becomes the default for new instances. It is stored in `~/Library/Application Support/Transcend/Transcend.settings` on macOS and `%APPDATA%\Transcend\Transcend.settings` on Windows.
- Skins don't change the sound and aren't automatable.

![Skins](docs/skins.png)

![Nodes engine](docs/gui_nodes.png)

## Measured quality

`TranscendTests` runs on every CI build and checks:

- **Neutral by default.**
  - With no nodes, Spectral is a pure delay: −141 dB null at every FFT size.
  - A fresh instance in either engine outputs the input delayed by the latency.
  - 8 new nodes (0 dB) change nothing.
- **Only the node's region is processed.**
  - A node at 6 kHz changes 300 Hz by less than −60 dB.
  - A wide node over drum hits leaves the pad outside it within 0.01 dB.
- **Boost and cut.**
  - A node moved down lowers drum-hit peaks; moved up, it raises them.
- **Detection.**
  - Flux ignores vibrato that the Level detector would treat (about 10 dB less treatment).
  - Focus at 100 % makes a whole node react to a transient in part of its region (engine test; Focus is hidden for now).
  - Threshold, Release and (engine test, hidden for now) Adapt each change the amount of treatment as expected.
  - While hidden, Adapt and Focus values are ignored by the plugin (bit-exact).
  - A threshold below 0 dB treats a steady tone's body; at +6 dB the same tone is left untouched (−146 dB).
  - Per-node timing and threshold are independent of the other nodes.
- **Clean switching.** Turning on a node at +24 dB during a steady tone deviates less than −130 dB, with no burst. A bypassed node is bit-identical to no node.
- **Latency is exact** for every engine and oversampling factor. With Mix at 0 % the output equals the dry signal sample for sample, and Delta with neutral nodes is silent.
- **Custom oversampler.** Linear-phase halfband FIR stages, flat to 20 kHz within 0.003 dB at 44.1 kHz.
- **Robustness** (what a host can throw at the plugin):
  - Every sample rate from 44.1 to 192 kHz, and host blocks of 1, 37, 512 and 2048 samples: finite and bounded. With nodes at 0 dB, the output is the input delayed by exactly the reported latency at every rate.
  - Mono; extreme settings (Q 0.2 / 18, 20 Hz / 20 kHz, ±24 dB, threshold −24 dB, FFT 256 / 4096, 8× oversampling).
  - Automation while playing (frequency sweeps, Q jumps, gain ramps) doesn't click.
  - A NaN or infinite input sample is replaced by silence, so the plugin recovers fully: 1.5 s later its output matches a clean run exactly.
  - A slow fade through the −70 dBFS gate doesn't make the gain chatter. Digital silence stays digital silence.
- **Linking, undo / redo, and conversion of 1.0 sessions.**
- **CPU** (stereo, 48 kHz, one core, generic x86-64 build):

| Setting | CPU |
|---|---|
| Spectral, 8 nodes | ~3% |
| Nodes, 8 nodes, 1× | ~1.5% |
| Nodes, 8 nodes, 8× | ~9% |

## Changes in 1.1

- **New detection:** per node, a gain set by the node's height (up = boost, down = cut transients), Attack Time, Release and Threshold (dB).
- **Spectral nodes:** up to 8 nodes shape the Spectral engine region by region, with a Level/Flux detector.
- **Threshold bands** on the analyzer: one translucent band per node behind its Q shape, draggable, reaching into the body below 0 dB (threshold range −24 to +24 dB).
- **Neutral by default:** no nodes at start, and new nodes at 0 dB. Nothing outside a node is processed.
- **Multi-select:** Cmd/Ctrl-click or a rectangle; move, Q, bypass, reset or remove several nodes in one step.
- **Bypass on the node:** power icon, Alt/Option-click, right-click menu or the ACTIVE button. Switching is click-free.
- **Skins** and **undo / redo**.
- **Removed:** the Multiband engine, the Spectral range layer, and the "Both" mode.
- **1.0 sessions are converted:**
  - Each node's mode and amount become its gain: boost +, cut − ("Both" becomes boost).
  - Speed becomes Release (×2), and Sensitivity becomes Threshold.
  - Multiband sessions open in the Nodes engine.
  - The old broadband Spectral settings have no equivalent and are dropped.

## Building

The easiest route is GitHub Actions: push to `main` (or start the workflow by hand), and `.github/workflows/build.yml` builds the VST3 for Windows and macOS (universal: Apple Silicon + Intel), runs the tests, and uploads the plugins as artifacts. Pushing a tag such as `v1.0.0` also attaches zips to a GitHub Release.

To build locally you need CMake ≥ 3.22 and a C++20 compiler. JUCE 8.0.4 is downloaded automatically.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build --config Release
```

The VST3 ends up in `build/Transcend_artefacts/Release/VST3/`. Copy it to your plugin folder:

- Windows: `C:\Program Files\Common Files\VST3`
- macOS: `~/Library/Audio/Plug-Ins/VST3`

### With VS Code (macOS or Windows)

1. Install the compiler:
   - macOS: Xcode, or just the command line tools: `xcode-select --install`.
   - Windows: Visual Studio 2022 or its Build Tools, with the "Desktop development with C++" workload.
2. Install CMake (macOS: `brew install cmake`; Windows: it comes with Visual Studio).
3. In VS Code, install the **CMake Tools** and **C/C++** extensions, then open the `Transcend` folder.
4. When asked for a kit, pick **Clang** on macOS or **Visual Studio 2022 – amd64** on Windows. Set the build variant to **Release** in the status bar.
5. Click **Build** in the status bar. The first configure downloads JUCE, which takes a minute.
6. Copy `build/Transcend_artefacts/Release/VST3/Transcend.vst3` to your plugin folder (see above), then rescan plugins in your DAW. To run the tests, choose the `TranscendTests` target in the status bar and run it.

Options:

- `-DJUCE_PATH=/path/to/JUCE` uses a local JUCE checkout.
- `-DTRANSCEND_JCC_MITIGATION=OFF` turns off branch alignment for the Intel "JCC erratum". It is on by default for x86 Windows/Linux builds: on affected Intel CPUs (Skylake family, 2015–2020) it keeps the oversampled engines from running up to ~50% slower depending on code layout. macOS universal builds skip it; Apple Silicon isn't affected.
- `-DTRANSCEND_STANDALONE=OFF` skips the standalone app; `-DTRANSCEND_AU=OFF` skips the Audio Unit on macOS (the CI builds use both).
- `-DTRANSCEND_SNAPSHOT=ON` builds a dev tool that renders the GUI to PNG.

### VST2

Steinberg stopped licensing VST2 in 2018, and JUCE no longer ships its headers. If you hold a VST2 license and have the SDK, you can build it:

```bash
cmake -S . -B build -DTRANSCEND_VST2=ON -DTRANSCEND_VST2_SDK=/path/to/VST2_SDK
```

Without a license, don't distribute VST2 builds.

### macOS note

CI builds are signed ad-hoc, not with an Apple Developer ID, so macOS blocks a downloaded copy and may call it "damaged". The macOS artifact holds `Transcend-<version>-VST3-macOS.zip`. Unzip it by double-clicking, copy `Transcend.vst3` to `~/Library/Audio/Plug-Ins/VST3`, then remove the quarantine flag:

```bash
xattr -cr ~/Library/Audio/Plug-Ins/VST3/Transcend.vst3
```

If a host still reports the plugin as damaged, re-sign it locally:

```bash
codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/VST3/Transcend.vst3
```

Distributing to other people without these steps needs an Apple Developer ID certificate and notarization.

## Licensing

- **JUCE** is dual-licensed: AGPLv3 or a commercial JUCE license. Selling a closed-source plugin requires a JUCE commercial license; the free "Starter" tier applies below its revenue limit. See juce.com.
- **Fonts:** Inter (SIL Open Font License 1.1) and DejaVu Sans Mono (Bitstream Vera license) are embedded. Their licenses are in `Resources/fonts/`.
- Transcend is an original design. It is not affiliated with or derived from any other company's product.
