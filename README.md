# Transcend — adaptive transient processor

Transcend finds transients and cuts or boosts them, either across the whole spectrum or at frequencies you place exactly. It is a VST3 plugin (plus AU on macOS and a standalone app) built with JUCE 8.

![Nodes engine](docs/gui_nodes.png)

## Engines

You switch between three engines in the header.

| Engine | How it works | Best for | Latency |
|---|---|---|---|
| **Spectral** | STFT with 8× overlap. Every FFT bin has its own transient detector. Excess is smoothed across neighbouring bins to avoid "musical noise". The processing range has soft 1/3-octave edges. | Broadband, very detailed shaping of busy material | FFT size (256–4096; doubled automatically above 60 kHz) |
| **Nodes** | Up to 8 dynamic bells. Each node listens through a bandpass at its own frequency and Q, and drives a constant-Q bell on the audio. The frequency is continuous and exact: type `2500`, `2.5k` or `2.5 kHz`. | Surgical work on one element (kick click, snare crack, pick attack) | Lookahead + oversampling |
| **Multiband** | 2–6 bands split by phase-compensated Linkwitz-Riley 24 dB/oct crossovers at exact frequencies, with one detector per band. | Classic band-wise transient control | Lookahead + oversampling |

Every node and every band has its own **Cut / Boost / Both** mode and its own **Cut** and **Boost** amounts (0–24 dB):

- **Cut:** strong transients are attenuated.
- **Boost:** transients are emphasised.
- **Both:** works as a transient leveller. Soft attacks are lifted by up to *Boost*. Strong ones (about 6 dB or more above the threshold, fully from about 18 dB) are pulled down by up to *Cut*.

### Global controls

| Control | Purpose |
|---|---|
| Speed (1–300 ms) | How long each transient is treated. The detector's slow envelope works in dB, so the treated window scales directly with this value. |
| Sensitivity | How readily onsets are detected. The threshold runs from 12 dB down to 1 dB above the body of the sound. |
| Lookahead (0–5 ms) | Delays the audio so the gain change lands on the first sample of the attack. Not available in Spectral, which looks ahead by design. |
| Mix, Output | Parallel blend, which is always sample-aligned, and output trim. |
| Delta | Listen only to what is being removed or added. |
| Sidechain | Detect from the plugin's sidechain input instead of the main input. |
| Oversampling 1×/2×/4×/8× | Used by Nodes and Multiband. Detection always runs at the base rate; only the audio path is oversampled. |

### Display

- **Nodes:**
  - Drag a handle to set its frequency. Hold Shift to drag at 1/10 speed.
  - Use the mouse wheel to change Q.
  - Double-click empty space to add a node; double-click a node to remove it.
  - Ghosted shapes show each node's possible range. The bright curve and stems show the gain being applied right now.
- **Multiband:** drag the crossover lines and click a band to select it. Bars show live gain per band.
- **Spectral:** drag the low/high range edges. The fill shows live per-frequency gain: orange is cut, yellow is boost.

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
- **CPU** (stereo, 48 kHz, one core, generic x86-64 build):

| Setting | CPU |
|---|---|
| Spectral | ~3% |
| Nodes, 1× | ~1.5% |
| Multiband, 1× | ~2.5% |
| Nodes, 8× (8 nodes) | ~13% |
| Multiband, 8× (6 bands) | ~18% |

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

Options:

- `-DJUCE_PATH=/path/to/JUCE` uses a local JUCE checkout.
- `-DTRANSCEND_STANDALONE=OFF` skips the standalone app.
- `-DTRANSCEND_SNAPSHOT=ON` builds a dev tool that renders the GUI to PNG.

### VST2

Steinberg stopped licensing VST2 in 2018, and JUCE no longer ships its headers. If you hold a VST2 license and have the SDK, you can build it:

```bash
cmake -S . -B build -DTRANSCEND_VST2=ON -DTRANSCEND_VST2_SDK=/path/to/VST2_SDK
```

Without a license, don't distribute VST2 builds.

### macOS note

CI builds are not code-signed. On another Mac, remove the quarantine flag after copying the plugin:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Transcend.vst3
```

## Licensing

- **JUCE** is dual-licensed: AGPLv3 or a commercial JUCE license. Selling a closed-source plugin requires a JUCE commercial license; the free "Starter" tier applies below its revenue limit. See juce.com.
- **Fonts:** Inter (SIL Open Font License 1.1) and DejaVu Sans Mono (Bitstream Vera license) are embedded. Their licenses are in `Resources/fonts/`.
- Transcend is an original design. It is not affiliated with or derived from any other company's product.
