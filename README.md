# Advanced EQ

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0--or--later-blue.svg)](LICENSE)
[![Build](https://github.com/straplocked/advanced-eq/actions/workflows/build.yml/badge.svg)](https://github.com/straplocked/advanced-eq/actions/workflows/build.yml)

An open-source parametric equalizer audio plugin built with [JUCE 8](https://juce.com/). Features 24 bands, 10 filter types, any slope up to brickwall, dynamic and spectral EQ, all EQs of a session in one window, linear/natural/zero-latency phase modes, EQ matching, spectrum grab, surround/Atmos support, MIDI learn, and a real-time spectrum analyzer.

![Advanced EQ](docs/images/plugin-screenshot.png)

## Features

### Core EQ Engine
- **24-band parametric EQ** with interactive curve display
- **10 filter types:** Bell, Low Shelf, High Shelf, Low Pass, High Pass, Notch, Band Pass, Tilt Shelf, Flat Tilt, All Pass
- **Any slope** from 0 to 96 dB/oct in steps of 0.1, for every shape but Flat Tilt, plus Brickwall cuts
- **Oversampling:** 1x, 2x, and 4x modes for reduced aliasing
- **3 processing modes:** Zero Latency, Natural Phase (the analog filters' magnitude and phase, 320 samples), Linear Phase (five resolutions)
- **Gain scale** from 0 to 200 % for all bands at once, and optional gain-Q interaction
- **Auto gain compensation:** maintains perceived loudness across EQ adjustments

### Dynamic EQ
- **Per-band dynamics** with envelope follower and bidirectional gain modulation
- **Automatic threshold** that follows the music, or set it by hand
- **Free trigger range:** let a band react to other frequencies than its own, from the track or the sidechain, and listen to them
- **Spectral mode:** only the frequencies that stick out within the band are turned down, with adjustable density and tilt
- **Configurable attack/release** with frequency-adaptive time constants
- **Threshold and range controls** for compression (negative range) and expansion (positive range)

### Analysis & Matching
- **Real-time spectrum analyzer** before and after the EQ, with the external sidechain as a third spectrum, and freeze. The arrow next to Analyzer sets range (60/90/120 dB), resolution (1024 to 8192), speed and tilt (0 to 6 dB/oct); the session keeps them, presets leave them alone
- **EQ Match:** makes a track sound like a reference: an audio file, another track, the sidechain, another part of the same track or a saved reference. A white line shows the difference while it listens, loudness does not matter, and a slider goes from a broad match with few bands to a detailed one
- **Spectrum Grab:** click near analyzer peaks to snap new bands to spectral content

### Routing & Surround
- **Per-band stereo placement:** Stereo, Left, Right, Mid, Side
- **Surround support:** mono, stereo, 5.1, 7.1, 7.1.4 and 9.1.6 (Atmos) bus layouts
- **Phase inversion** toggle

### Workflow
- **All EQs** -- the EQ of every track side by side, with spectrum and clashes. Move, add, bypass and remove bands on any of them from one window; copy a whole EQ to another track (Cmd/Ctrl+C and V with the mouse over it), load presets on any track; filter by track name, pin, zoom
- **[All plugins in one window](https://github.com/straplocked/pfs-core/blob/main/docs/all-plugins.md):** see and change the Advanced plugins of every track from here
- **Whole bands:** bypass, split into left/right or mid/side, invert, copy and paste between EQs
- **Zoom** into the frequency axis by dragging its scale
- **Undo/Redo** with Cmd+Z / Cmd+Shift+Z keyboard shortcuts
- **A/B comparison** with state snapshot toggle and copy
- **Band solo** monitor mode for isolating individual band contributions
- **MIDI Learn** -- map any CC to any parameter with learn mode
- **Track clashes** -- the Clashes button lists where this track and others with an Advanced plugin (EQ, Multiband, Compressor or Limiter) mask each other, marks it in red on the graph, and offers a cut on either track or a sidechain ducking band. Each track can be given a priority. Works while the song plays; it never changes the sound by itself
- **129 factory presets** for vocals, talk and comedy, drums, guitars, bass, synths, jams, buses and mastering, each with a hint
- **Your own presets:** save, rename, export one or all to a single file, import by drag and drop
- **MIDI program change** switches presets from a MIDI clip or controller ([how](docs/preset-system.md#switching-presets-by-midi))

### UI
- **Interactive curve** -- click to create bands, drag to adjust, scroll to change Q, plus large-screen-EQ style modifiers: Cmd/Ctrl-drag for Q, Alt/Opt-drag to lock an axis, Shift for fine moves, Cmd/Alt + wheel for gain and dynamic range, multi-select, typed values on double-click, arrow-key nudges. Press `?` on the graph for the full list
- **Piano overlay** with note markers along the frequency axis
- **Output level meter** with peak and RMS display
- **View menu:** window sizes from Mini to the whole screen (F11), and text and controls up to twice as big
- **Analog mode** with proportional Q, soft saturation, channel crosstalk, and noise floor
- **Studio rack gear visual design** with dark theme

## Screenshots

Captured headless from the real editor and processor (a synthetic drum loop over pink noise feeds the analyzer and meters). Regenerate with `tools/capture_screenshots.sh` after building the `AdvancedEQDocShotHost` target with `-DADVANCED_EQ_BUILD_TESTS=ON`.

| | |
|---|---|
| ![Three bands](docs/images/overnight-eq-bands.png) | ![Dragging a band](docs/images/overnight-eq-drag.gif) |
| A 24 dB/oct high-pass at 40 Hz, a +5 dB bell at 2.5 kHz and a +3 dB high shelf at 9 kHz, with the pre/post analyzer. | Dragging the bell's node: frequency and gain follow the mouse, the readout and band controls update live. |
| ![Linear Phase](docs/images/overnight-eq-linear-phase-menu.png) | ![Dynamic band](docs/images/overnight-eq-dynamic-band.png) |
| Processing mode set to Linear Phase. | A dynamic bell at 250 Hz (Dyn on, threshold -40 dB, range -9 dB). The curve shows what the band does right now, the line under the dot its range. |
| ![Modifiers](docs/images/eq-modifiers-wheel-drag.gif) | ![Cheat sheet](docs/images/eq-modifiers-cheat-sheet.png) |
| Wheel for Q, Ctrl/Cmd + wheel for gain, Alt/Opt-drag locked to frequency, Ctrl/Cmd-drag for Q, Shift-drag for fine moves (`tools/capture_modifiers.sh`). | The in-plugin mouse and keyboard cheat sheet (`?`). |
| ![Track clashes](docs/images/eq-track-clashes.png) | ![All EQs](docs/images/eq-all-eqs.gif) |
| Track clashes: four tracks play, the purple line is the loudest of the others, red is where they mask each other (`tools/capture_clashes.sh`). | All EQs: moving a band of the vocal's EQ from the guitar's window (`tools/capture_features.sh`). |
| ![Spectral band](docs/images/eq-spectral.gif) | ![Zoom](docs/images/eq-zoom.gif) |
| A spectral band at 880 Hz turns down a whistling tone and leaves the rest. | Zooming with the frequency scale. |
| ![Copying an EQ](docs/images/eq-all-eqs-copy.gif) | |
| The vocal's whole EQ is copied to the synth pad, which then gets a preset from its menu. | |
| ![EQ Match](docs/images/eq-match.gif) | ![Analyzer menu](docs/images/eq-analyzer-menu.png) |
| EQ Match: a guitar takes on the tone of the vocal track, then the slider changes the detail ([how it works](docs/eq-match.md), `tools/capture_match.sh`). | The analyzer menu. |

## Plugin Formats

| Format     | macOS | Windows | Linux |
|------------|-------|---------|-------|
| VST3       | Yes   | Yes     | Yes   |
| AU         | Yes   | --      | --    |
| CLAP       | Yes   | Yes     | Yes   |
| AAX        | Yes*  | Yes*    | --    |
| Standalone | Yes   | Yes     | Yes   |

*AAX requires the Avid AAX SDK (set `AAX_SDK_PATH` in CMake).

## Installation

Download the latest release for your platform from the [Releases page](https://github.com/straplocked/advanced-eq/releases).

### macOS
1. Download `AdvancedEQ-x.y.z-macOS.dmg`
2. Open the DMG and drag plugin files to:
   - **VST3** → `/Library/Audio/Plug-Ins/VST3/`
   - **AU** → `/Library/Audio/Plug-Ins/Components/`
   - **CLAP** → `/Library/Audio/Plug-Ins/CLAP/`
3. On first launch, right-click → Open to bypass Gatekeeper (unsigned builds)
4. Restart your DAW and rescan plugins

### Windows
1. Download `AdvancedEQ-x.y.z-Windows.exe`
2. Run the installer — it places the VST3 plugin in the standard location
3. Restart your DAW and rescan plugins

### Linux
1. Download `AdvancedEQ-x.y.z-Linux.tar.gz`
2. Extract and run `./install.sh` (installs to `~/.vst3/` and `~/.local/bin/`)
3. Restart your DAW and rescan plugins

## Building

### Requirements

- CMake 3.25+
- C++20-compatible compiler (Clang 13+, GCC 11+, MSVC 2022+)
- Git (for submodules)

### Quick Start

```bash
git clone --recursive https://github.com/straplocked/advanced-eq.git
cd advanced-eq
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j
```

### macOS with 10.15 SDK

If targeting x86_64 only (e.g., macOS 10.15 SDK without arm64 support):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=x86_64
cmake --build build --config Release -j
```

### CLAP Format

CLAP support requires the `clap-juce-extensions` submodule. If you cloned without `--recursive`:

```bash
git submodule update --init --recursive
```

### Build Options

| Option                      | Default | Description              |
|-----------------------------|---------|--------------------------|
| `ADVANCED_EQ_BUILD_TESTS`   | OFF     | Build unit tests         |
| `CMAKE_OSX_ARCHITECTURES`   | --      | Target architecture(s)   |
| `AAX_SDK_PATH`              | --      | Path to AAX SDK for AAX builds |

## Architecture

```
Audio Input (mono / stereo / 5.1 / 7.1 / 7.1.4 / 9.1.6)
    |
    v
[MIDI Learn] ---------> CC-to-parameter mapping
    |
    v
[Pre-EQ FFT] ---------> Spectrum Analyzer (UI)
    |
    v
ProcessingChain  (mode: IIR / Natural Phase / Linear Phase)
    |
    |--- IIR Mode (zero latency):
    |       |--- [Optional 2x/4x Oversampling]
    |       |--- Pass 1: Stereo bands (all channels)
    |       |--- Pass 2: Left-only bands
    |       |--- Pass 3: Right-only bands
    |       '--- Pass 4: Mid/Side encode -> Mid bands -> Side bands -> decode
    |       |--- [Band Solo monitor filter]
    |       '--- [Analog Mode: saturation / crosstalk / noise floor]
    |
    |--- Natural Phase Mode (FIR, analog phase, 320 samples)
    |
    '--- Linear Phase Mode (FIR, symmetric, 1024 to 65536 samples)
    |
    v
[Auto Gain Compensation]
    |
    v
[Output Gain + Phase Inversion]
    |
    v
[Post-EQ FFT] --------> Spectrum Analyzer (UI)
    |
    v
[Level Meter] ---------> Peak + RMS display
    |
    v
Audio Output
```

**DSP engine:** Cytomic TPT (Topology-Preserving Transform) state variable filters, cascaded for higher-order slopes and matched to the analog filters up to Nyquist.

**Parameter system:** 522 parameters (24 bands x 21 + 18 global) with lock-free atomic reads on the audio thread via `BandParameterAttachment`.

**UI:** Timer-driven at 30 Hz. Lock-free `TripleBuffer` transfers FFT data from the audio thread to the UI thread.

See [docs/architecture.md](docs/architecture.md) for full details.

## Project Structure

```
advanced-eq/
├── source/
│   ├── PluginProcessor.h/cpp    # Audio processor entry point
│   ├── PluginEditor.h/cpp       # UI editor entry point
│   ├── dsp/                     # DSP engine
│   │   ├── SVFFilter            # Cytomic TPT state variable filter
│   │   ├── CascadedFilter       # Multi-section cascading for slopes
│   │   ├── EqBand               # Single EQ band (N-channel, dynamic EQ)
│   │   ├── ProcessingChain      # Orchestrates all 24 bands + oversampling
│   │   ├── LinearPhaseEngine    # FIR convolution (linear phase mode)
│   │   ├── NaturalPhaseEngine   # Analog-phase FIR (natural phase mode)
│   │   ├── SpectralEngine       # STFT stage for spectral bands
│   │   ├── EnvelopeFollower     # Ballistic peak/RMS envelope detector
│   │   ├── DynamicProcessor     # Bidirectional dynamic gain computation
│   │   ├── FilterTypes          # Enums and slope utilities
│   │   ├── BiquadCoefficients   # Biquad coefficient math
│   │   └── MidSideProcessor     # Mid/Side encode/decode
│   ├── match/                   # EQ Match
│   │   ├── EqMatch              # The session: sources, averages, the bands of a match
│   │   ├── EQMatcher            # Fits bells and shelves to a difference
│   │   └── SpectrumAverager     # Average spectrum, and the audio tap that feeds it
│   ├── analyzer/                # Spectrum analysis
│   │   ├── FFTProcessor         # Multi-resolution windowed FFT + capture
│   │   ├── SpectrumAnalyzer     # Log-frequency resampling + peak detection
│   │   └── TripleBuffer         # Lock-free audio-to-UI transfer
│   ├── parameters/              # Parameter management
│   │   ├── ParameterIDs         # ID naming conventions
│   │   ├── ParameterLayout      # APVTS parameter definitions
│   │   └── BandParameterAttachment  # Lock-free parameter bridge
│   ├── presets/                 # Preset system
│   │   ├── PresetManager        # Load/save/navigate presets
│   │   ├── FactoryPresets       # 129 built-in presets
│   │   └── StateMigration       # Older sessions and presets
│   ├── link/EqLink              # Shows and edits the EQs of other tracks
│   ├── midi/                    # MIDI integration
│   │   └── MidiLearnManager     # CC-to-parameter mapping with learn mode
│   ├── ui/                      # User interface
│   │   ├── components/
│   │   │   ├── EqCurveDisplay   # Interactive EQ curve + spectrum grab
│   │   │   ├── HeaderToolbar    # Presets, mode, undo/redo, A/B, match
│   │   │   ├── BottomControlStrip  # Band parameter + dynamic EQ knobs
│   │   │   ├── AllEqsPanel      # The EQs of all tracks side by side
│   │   │   ├── EQMatchPanel     # EQ Match workflow UI
│   │   │   ├── LevelMeter       # Peak + RMS output meter
│   │   │   └── PianoOverlay     # Note name markers on frequency axis
│   │   └── LookAndFeel/
│   │       ├── AdvancedEqLookAndFeel  # Custom widget rendering
│   │       └── ColourPalette    # Centralized color scheme
│   └── utils/                   # Utilities
│       ├── Constants            # Global constants
│       ├── FrequencyUtils       # MIDI/frequency conversions
│       └── MathUtils            # dB, coordinate mapping
├── JUCE/                        # JUCE 8.0.18 (submodule)
├── libs/clap-juce-extensions/   # CLAP support (submodule)
├── docs/                        # Architecture documentation
├── tests/                       # Unit tests
├── cmake/                       # Platform build config
└── resources/                   # Fonts, icons, presets
```

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for development setup, code style, and contribution guidelines.

## License

This project is licensed under the [GNU General Public License v3.0 or later](LICENSE).
