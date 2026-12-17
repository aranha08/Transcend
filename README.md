# Transcend — adaptive transient processor

Transcend finds transients and cuts or boosts them, either across the whole spectrum or at frequencies you place exactly. It is a VST3 plugin (plus AU on macOS and a standalone app) built with JUCE 8.

![Nodes engine](docs/gui_nodes.png)

## Engines

You switch between three engines in the header.

| Engine | How it works | Best for | Latency |
|---|---|---|---|
| **Spectral** | STFT with 8× overlap. Every FFT bin has its own transient detector. Excess is smoothed across neighbouring bins to avoid "musical noise". A range layer with soft 1/3-octave edges, plus up to 8 nodes that shape the processing region by region (see below). | Broadband or region-by-region shaping of busy material, in fine detail | FFT size (256–4096; doubled automatically above 60 kHz) |
| **Nodes** | Up to 8 dynamic bells. Each node listens through a bandpass at its own frequency and Q, and drives a constant-Q bell on the audio. The frequency is continuous and exact: type `2500`, `2.5k` or `2.5 kHz`. | Surgical work on one element (kick click, snare crack, pick attack) | Lookahead + oversampling |
| **Multiband** | 2–6 bands split by phase-compensated Linkwitz-Riley 24 dB/oct crossovers at exact frequencies, with one detector per band. | Classic band-wise transient control | Lookahead + oversampling |

Every node and every band has its own **Cut** or **Boost** mode and its own amount (0–24 dB):

- **Cut:** transients are attenuated.
- **Boost:** transients are emphasised.

The panel shows one amount knob, labelled for the selected mode. Each mode remembers its own amount, so switching between Cut and Boost never loses a setting.

### Spectral nodes

In the Spectral engine you can place up to 8 nodes over the spectrum. A node is not a filter. It sets how the FFT bins in its region behave: Cut or Boost, amount, Speed and Sensitivity, over a smooth bell-shaped region whose centre is the frequency and whose width is the Q.

- **Many small bands per node.** Every bin inside a node keeps its own detector, so a node at Q 1 around 3 kHz covers dozens of independent analysis bands, and each of them reacts only to its own transients.
- **Smooth everywhere.** Where nodes overlap, their settings blend by weight. Where a node's weight fades out, the **range layer** takes over (or nothing, if the range is bypassed). There are no hard edges in frequency, so no ringing.
- **The range layer** is the 1.0 Spectral behaviour: one amount between a low and a high limit. Select it with the **RANGE** button or by clicking a range edge. Bypass it with **ACTIVE** to process only where nodes are.
- **The ghost shape is exact.** The DSP and the display use the same weighting function, so what you see is what is applied.
- **Resolution.** Each bin is one FFT bin wide, about 47 Hz at FFT 1024 / 48 kHz and 12 Hz at FFT 4096. Narrow nodes and low frequencies need a larger FFT (more latency). The Nodes engine is exact at any frequency with no latency, and is the better tool for a tight node on a kick fundamental.
- New instances start with no spectral nodes, so the Spectral engine sounds exactly like 1.0 until you add one.

### Activating and bypassing nodes

Every node (Nodes engine and Spectral engine) can be **bypassed** without losing its settings:

- **On the node:** click the power icon on the node's label (the label appears when the node is selected or hovered), or **Alt/Option-click** the node.
- **Right-click a node** for a menu: Active, Cut, Boost, Remove.
- **In the panel:** the **ACTIVE** button. For a node that isn't placed yet it reads **ADD**.
- A bypassed node keeps its handle on the display, drawn with a dashed ring. Its button number is dimmed.
- Double-click empty space to add a node; double-click a node to remove it.

Switching never clicks. A bypassed node's detector keeps running, so turning it back on never mistakes the current sound for a fresh transient. The node also fades in or out over 20 ms. A bypassed node is bit-identical to no node.

### Speed and sensitivity: global or per node / band

Every node and every band has its own **Speed** and **Sensitivity**, next to its other controls, plus a **LINK TO GLOBAL** switch:

- **Linked** (the default): the node or band follows the global Speed and Sensitivity. Its knobs are greyed out and show the global values.
- **Unlinked:** it uses its own values, so a kick node can react slowly while a hi-hat node reacts fast. Unlinking starts from the current global values, so the sound doesn't jump.

Spectral nodes have the same controls. The Spectral range layer always uses the global values.

### Global controls

| Control | Purpose |
|---|---|
| Speed (1–300 ms) | How long each transient is treated. The detector's slow envelope works in dB, so the treated window scales directly with this value. Applies to Spectral and to every linked node / band. |
| Sensitivity | How readily onsets are detected. The threshold runs from 12 dB down to 1 dB above the body of the sound. Applies to Spectral and to every linked node / band. |
| Lookahead (0–5 ms) | Delays the audio so the gain change lands on the first sample of the attack. Not available in Spectral, which looks ahead by design. |
| Mix, Output | Parallel blend, which is always sample-aligned, and output trim. |
| Delta | Listen only to what is being removed or added. |
| Sidechain | Detect from the plugin's sidechain input instead of the main input. |
| Oversampling 1×/2×/4×/8× | Used by Nodes and Multiband. Detection always runs at the base rate; only the audio path is oversampled. |

### Undo / redo

The arrow buttons in the header, or **Cmd+Z / Cmd+Shift+Z** on macOS (**Ctrl+Z / Ctrl+Shift+Z or Ctrl+Y** on Windows) while the plugin window has focus.

- Every edit in the plugin window is one step: a knob drag, a typed value, a button, a display drag. Adding or removing a node with a double-click, and linking or unlinking, are one step each.
- Quick repeated edits of one control, such as turning the mouse wheel, merge into one step.
- Host automation playback is never recorded.
- The history belongs to the plugin instance and survives closing and reopening its window. Hover over an arrow to see what it will undo or redo.

### Skins

Pick a skin from the menu in the header: **Midnight** (the original look), **Daylight**, **Ocean**, **Neon**, **Forest** or **High Contrast**.

- The skin is saved with each instance, in your session and presets.
- The last skin you pick becomes the default for new instances. It is stored in `~/Library/Application Support/Transcend/Transcend.settings` on macOS and `%APPDATA%\Transcend\Transcend.settings` on Windows.
- Skins don't change the sound and aren't automatable.

![Skins](docs/skins.png)

### Display

- **Nodes:**
  - Drag a handle to set its frequency. Hold Shift to drag at 1/10 speed.
  - Use the mouse wheel to change Q.
  - Double-click empty space to add a node; double-click a node to remove it.
  - Power icon on the label or Alt/Option-click: bypass / activate. Right-click: menu.
  - Ghosted shapes show each node's possible range. The bright curve and stems show the gain being applied right now.
- **Multiband:** drag the crossover lines and click a band to select it. Bars show live gain per band.
- **Spectral:** nodes work as above. Drag the low/high range edges; they are dashed while the range is bypassed. The fill shows live per-frequency gain (orange is cut, yellow is boost), and the outlined shapes show each node's region.

![Multiband](docs/gui_multiband.png)
![Spectral](docs/gui_spectral.png)

## Measured quality

`TranscendTests` runs on every CI build and checks the following:

- **Transparency at zero amount.**
  - Spectral: the null against the reported latency is below −135 dB (−141 dB at engine level).
  - Nodes at 1×: the null is bit-exact.
  - Multiband: the magnitude response is flat within 0.0001 dB for 2, 4 and 6 bands.
- **Latency is exact for every engine and oversampling factor.** With Mix at 0%, the output equals the dry signal sample for sample. With Delta on and zero amounts, the output nulls to below −97 dB.
- **Custom oversampler.** It uses linear-phase halfband FIR stages of 191, 65 and 33 taps. The filter lengths are chosen so the round-trip latency is a whole number of samples. It is flat to 20 kHz within 0.003 dB at 44.1 kHz. JUCE's built-in integer-latency mode only reached about −34 to −46 dB nulls at 4×/8×, which would comb-filter parallel mixes.
- **Behaviour.**
  - Spectral: a 12 dB cut lowers drum-hit peaks by about 11 dB, and a 6 dB boost raises them by about 6 dB.
  - In both cases the sustained pad stays within ±0.01 dB.
  - A node at 3 kHz changes 3 kHz about 23 dB more than 300 Hz.
- **Per node / band dynamics.**
  - Two nodes in one engine with different speeds or sensitivities each behave as set, and changing one leaves the other unchanged.
  - Unlinked with the global values is bit-identical to linked.
  - Linked ignores the node's or band's own values; unlinked ignores the global ones.
- **Spectral nodes.**
  - 8 nodes placed at zero amount are transparent (−141 dB null).
  - With the range bypassed, a node at 6 kHz changes 6 kHz by about 10 dB and 300 Hz by less than −60 dB.
  - A cut node and a boost node side by side each do their own job.
- **Switching nodes on.** Activating a node during a steady tone changes nothing: deviation below −130 dB in both engines, with no burst.
- **Bypass.** A bypassed node is bit-identical to no node, and a bypassed range is bit-identical to a range at 0 dB.
- **Undo / redo.** Single steps, groups, merged quick repeats, and automation not being recorded are all checked.
- **Old sessions.** A session saved with the removed "Both" mode still loads.
- **CPU** (stereo, 48 kHz, one core, generic x86-64 build):

| Setting | CPU |
|---|---|
| Spectral (with or without 8 nodes) | ~3% |
| Nodes, 1× | ~1.5% |
| Multiband, 1× | ~2.5% |
| Nodes, 8× (8 nodes) | ~13% |
| Multiband, 8× (6 bands) | ~18% |

## Changes in 1.1

- **Skins:** six built-in colour schemes, chosen in the header.
- **Undo / redo:** header buttons and keyboard shortcuts.
- **Speed and Sensitivity per node and per band**, in addition to the global ones (see above).
- **Spectral nodes:** up to 8 nodes shape the Spectral engine region by region, each with its own Cut/Boost, amount, width, speed and sensitivity. The range layer can be bypassed.
- **Bypass on the node:** power icon, Alt/Option-click, right-click menu or the panel's ACTIVE button, in the Nodes and Spectral engines. Switching is click-free.
- **"Both" mode removed.** Nodes, bands and Spectral are now either Cut or Boost. Sessions saved with "Both" open in Boost mode with their Boost amount; set Cut if that suits the material better.
- Tooltips now appear (1.0 set them, but had no tooltip window).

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
