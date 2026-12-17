# Transcend — adaptive transient processor

Transcend finds transients at the frequencies you choose and shapes their attack and their sustain, leaving everything else untouched. It is a VST3 plugin (plus AU on macOS and a standalone app) built with JUCE 8.

![Spectral engine](docs/gui_spectral.png)

## Neutral until you ask

A fresh instance changes nothing: no node is placed, and audio passes through untouched (delayed by the latency only). A new node is neutral too: its Attack and Sustain start at 0 dB. Processing happens only inside a node's region, and the rest of the spectrum is never touched.

## Engines

You switch between two engines in the header.

| Engine | How it works | Best for | Latency |
|---|---|---|---|
| **Spectral** (default) | STFT with 8× overlap. Every FFT bin has its own detector, and each node shapes a smooth bell-shaped region of bins. One node is made of many small analysis bands. | Detailed, region-by-region shaping of mixes, drums and busy material | FFT size (256–4096, doubled automatically above 60 kHz) |
| **Nodes** | Up to 8 dynamic bells. Each node listens through a bandpass at its own frequency and Q, and drives a constant-Q bell on the audio. | Zero-latency work, tracking, exact low-frequency nodes (e.g. a kick fundamental) | Lookahead + oversampling |

Each engine keeps its own 8 nodes.

## Nodes

Double-click the display to add a node; double-click a node to remove it. Every node has:

| Control | What it does |
|---|---|
| **Frequency**, **Q / Width** | Where the node acts and how wide. Drag the handle (Shift = fine); mouse wheel = Q. Type exact values: `2500`, `2.5k`, `2.5 kHz`. |
| **Attack** + **CUT / BOOST** | How much the transient is cut or boosted, 0–24 dB. Clicks into 0 dB. |
| **Sustain** + **CUT / BOOST** | How much the body after the transient is cut or boosted, 0–24 dB. Clicks into 0 dB. Steady sounds are never touched: only a body that is dying away counts as sustain. |
| **Attack Time** | How fast the gain reacts. |
| **Release** | How fast the gain recovers. A long release holds the treatment. |
| **Threshold** (−24 to +24 dB) | How far above its own body a sound must rise to count as a transient. Below 0 dB the threshold reaches into the body, so the body is treated too, more the deeper it goes. Drag the node's bar on the analyzer (0.1 dB steps). |
| **Adapt** | Raises the threshold automatically in dense passages, so busy parts don't trigger constantly. Clicks into 0 %, where the threshold is exactly the line you set. |
| **LINK TO GLOBAL** | On (default): Attack Time, Release, Threshold and Adapt follow the global values. Off: the node uses its own, starting from the global values. |
| **ACTIVE** | Bypass the node without losing its settings. Also: the power icon on the node's label, Alt/Option-click on the node, or the right-click menu. Switching fades over 20 ms and never clicks. |

Spectral nodes also have:

| Control | What it does |
|---|---|
| **DETECT: LEVEL / FLUX** | **Flux** (default) is spectral-flux style detection: a bin counts as rising only if it rises above the body of itself *and* its neighbours (a max filter across frequency, as in SuperFlux). Partials that wobble or glide, such as vibrato or pitch bends, don't trigger it. **Level** compares each bin with its own body only. |
| **Focus** | 0 %: every bin in the node decides for itself, the most detailed. 100 %: the whole node reacts as one, using the energy-weighted rise of its region, which is the cleanest and punchiest. |

The Nodes engine always detects by level, so it stays at zero latency.

### How detection works

Each detection point (an FFT bin, or a Nodes-engine band) follows its level three ways, in dB:

- **fast:** the instantaneous level.
- **body:** a 20 ms follower, what the sound has been doing just before.
- **tail:** follows the body up at once and falls with a 150 ms time constant.

**Rise** = fast − body is the transient: how far the sound jumps above its own body. Above the threshold, it drives the Attack gain. **Decay** = tail − body is the sustain phase: how fast the body is dying away. It drives the Sustain gain, which lets go at attack speed when a new transient arrives, so a sustain cut never dulls the next hit. A steady sound has rise = decay = 0 and is never touched.

### Threshold bars

Every node has a bar on the analyzer, across its region (half-height width). The bar rides on the region's body level, as drawn, and sits threshold dB above it, so the peaks poking out above the bar are the transients the node treats.

- Drag the bar up or down: 0.1 dB steps, Shift = fine, double-click = default.
- Below the body (threshold under 0 dB), the body is treated as well.
- A linked node's bar moves the global threshold; its label says GLOBAL.
- When Adapt is on, a dashed bar shows where the threshold has moved to.
- Silence (below about −70 dBFS) is never treated, wherever the bar is.

## Global controls

| Control | Purpose |
|---|---|
| Attack Time, Release, Threshold, Adapt | Used by every linked node. |
| Lookahead (0–5 ms) | Nodes engine: delays the audio so the gain change lands on the first sample of the attack. |
| Mix, Output | Parallel blend, which is always sample-aligned, and output trim. |
| Delta | Listen only to what is being removed or added. |
| Sidechain | Detect from the plugin's sidechain input instead of the main input. |
| OS (Nodes) / FFT (Spectral) | Oversampling 1×/2×/4×/8× of the Nodes engine (detection always runs at the base rate), or the Spectral engine's FFT size. |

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
- **Attack and sustain.**
  - Attack cut lowers drum-hit peaks and attack boost raises them.
  - Sustain never touches a steady tone (−148 dB).
  - On decaying hits, sustain shortens the tail without touching the next attack.
- **Detection.**
  - Flux ignores vibrato that the Level detector would treat (about 10 dB less treatment).
  - Focus at 100 % makes a whole node react to a transient in part of its region.
  - Threshold, Adapt and Release each change the amount of treatment as expected.
  - A threshold below 0 dB treats a steady tone's body; at +6 dB the same tone is left untouched (−146 dB).
  - Per-node timing and threshold are independent of the other nodes.
- **Clean switching.** Turning on a node with +24 dB attack and sustain during a steady tone deviates less than −130 dB, with no burst. A bypassed node is bit-identical to no node.
- **Latency is exact** for every engine and oversampling factor. With Mix at 0 % the output equals the dry signal sample for sample, and Delta with neutral nodes is silent.
- **Custom oversampler.** Linear-phase halfband FIR stages, flat to 20 kHz within 0.003 dB at 44.1 kHz.
- **Linking, undo / redo, and conversion of 1.0 sessions.**
- **CPU** (stereo, 48 kHz, one core, generic x86-64 build):

| Setting | CPU |
|---|---|
| Spectral, 8 nodes | ~3% |
| Nodes, 8 nodes, 1× | ~1.5% |
| Nodes, 8 nodes, 8× | ~9% |

## Changes in 1.1

- **New detection:** transient and sustain per node, with Attack/Sustain gains (each CUT/BOOST), Attack Time, Release, Threshold (dB) and Adapt.
- **Spectral nodes:** up to 8 nodes shape the Spectral engine region by region, with a Level/Flux detector and Focus.
- **Threshold bars** on the analyzer: one per node, draggable, reaching into the body below 0 dB (threshold range −24 to +24 dB).
- **Neutral by default:** no nodes at start, and new nodes at 0 dB. Nothing outside a node is processed.
- **Bypass on the node:** power icon, Alt/Option-click, right-click menu or the ACTIVE button. Switching is click-free.
- **Skins** and **undo / redo**.
- **Removed:** the Multiband engine, the Spectral range layer, and the "Both" mode.
- **1.0 sessions are converted:**
  - Each node's mode and amount become its Attack mode and gain ("Both" becomes Boost).
  - Speed becomes Release (×2), and Sensitivity becomes Threshold.
  - Multiband sessions open in the Nodes engine.
  - The old broadband Spectral settings have no equivalent and are dropped.

## Building

The easiest route is GitHub Actions: push to `main`, and `.github/workflows/build.yml` builds Windows, macOS (universal, VST3 + AU) and Linux, runs the tests, and uploads the plugins as artifacts. Pushing a tag such as `v1.0.0` also attaches zips to a GitHub Release.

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
- `-DTRANSCEND_STANDALONE=OFF` skips the standalone app.
- `-DTRANSCEND_SNAPSHOT=ON` builds a dev tool that renders the GUI to PNG.

### VST2

Steinberg stopped licensing VST2 in 2018, and JUCE no longer ships its headers. If you hold a VST2 license and have the SDK, you can build it:

```bash
cmake -S . -B build -DTRANSCEND_VST2=ON -DTRANSCEND_VST2_SDK=/path/to/VST2_SDK
```

Without a license, don't distribute VST2 builds.

### macOS note

CI builds are signed ad-hoc, not with an Apple Developer ID, so macOS blocks a downloaded copy and may call it "damaged". The macOS artifact holds `Transcend-VST3-macOS.zip` and `Transcend-AU-macOS.zip`. Unzip them by double-clicking, copy the plugins to `~/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/Components`, then remove the quarantine flag:

```bash
xattr -cr ~/Library/Audio/Plug-Ins/VST3/Transcend.vst3 ~/Library/Audio/Plug-Ins/Components/Transcend.component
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
