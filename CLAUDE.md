# CLAUDE.md — Advanced EQ

## Project Overview

Advanced EQ is a professional-grade open-source parametric equalizer audio plugin built with **C++20** and **JUCE 8.0.18**. It provides 24 bands, 10 filter types, any slope from 0 to 96 dB/oct plus brickwall, dynamic and spectral EQ, an overview of the EQs on all tracks, real-time spectrum analysis, EQ matching, Mid/Side processing, and analog emulation. Ships as VST3, AU, CLAP, AAX, and Standalone.

**License**: GPL-3.0-or-later
**Version**: 0.1.0

## Shared code (pfs-core)

Fonts, value formatting (`pfs::ValueText`), `pfs::TripleBuffer`, the spectrum visualiser, the help overlay, the preset browser + favourites and (except the EQ) MIDI learn live in the shared JUCE module `libs/pfs-core` (submodule, repo straplocked/pfs-core), namespace `pfs`. Include `<pfs_core/pfs_core.h>`. Change shared code there, not in this repo, and keep all four Advanced plugins building.

`tests/ConformanceTests.cpp` runs the shared conformance tests from pfs-core (`libs/pfs-core/test/README.md`): buffer sizes, latency, bypass, bad input, state, allocations, clicks. When you add a mode or a control that adds latency, add it to the setups there.

## Build Commands

```bash
# Configure (from repo root)
cmake -B build

# Build
cmake --build build

# Build with tests
cmake -B build -DADVANCED_EQ_BUILD_TESTS=ON
cmake --build build

# Run tests (JUCE UnitTest runner; on headless Linux wrap in xvfb-run)
ctest --test-dir build --output-on-failure   # or: build/tests/AdvancedEQTests

# Linux dependencies (install first)
sudo apt-get install libasound2-dev libfreetype6-dev libfontconfig1-dev libx11-dev libxrandr-dev libxcursor-dev libxinerama-dev libgl1-mesa-dev libxcomposite-dev
```

Build artifacts land in `build/AdvancedEQ_artefacts/`. On macOS, AU/VST3 are auto-copied to system plugin directories.

No linter or formatter commands. Code quality enforced by compiler warnings (`-Wall -Wextra -Wpedantic` / `/W4`).

## Architecture

### Source Layout

```
source/
├── PluginProcessor.h/cpp    # Audio entry point, APVTS, state, A/B compare
├── PluginEditor.h/cpp       # UI editor, component aggregation, window sizing
├── dsp/                     # DSP engine
│   ├── SVFFilter            # Cytomic TPT state variable filter (all shapes)
│   ├── CascadedFilter       # Multi-section cascading for slopes (up to 14x)
│   ├── EqBand               # Single band: stereo pair + smoothing + dynamic
│   ├── ProcessingChain      # Four-pass stereo routing orchestrator
│   ├── BiquadCoefficients   # Audio EQ Cookbook coefficients
│   ├── DynamicProcessor     # Per-band dynamics (header-only)
│   ├── EnvelopeFollower     # Attack/release envelope (header-only)
│   ├── LinearPhaseEngine    # Symmetric FIR convolution
│   ├── NaturalPhaseEngine   # FIR with the analog filters' magnitude and phase
│   ├── MidSideProcessor     # M/S encode/decode (header-only)
│   ├── SpectralEngine       # One STFT stage for all spectral bands
│   └── FilterTypes          # Enums: FilterType, StereoPlacement, ProcessingMode, slope limits
├── match/                   # EQ Match
│   ├── EqMatch              # Lives in the processor: sources, averages, bands, undo
│   ├── EQMatcher            # Fits bells and shelves to a difference
│   └── SpectrumAverager     # Average spectrum + lock-free AudioTap
├── analyzer/                # Spectrum analysis
│   ├── FFTProcessor         # Ring buffer, FFT, magnitude computation
│   ├── SpectrumAnalyzer     # Log-frequency resampling, peak detection
│   └── TripleBuffer         # Lock-free SPSC template
├── parameters/              # Parameter system (522 total: 24 bands × 21 + 18 global)
│   ├── ParameterIDs         # ID constants, string arrays for UI
│   ├── ParameterLayout      # APVTS layout factory
│   ├── BandEditor           # Edits whole bands: add, split, copy, clipboard
│   └── BandParameterAttachment  # Atomic pointer bridge (lock-free reads)
├── presets/                 # Preset management
│   ├── PresetManager        # What presets leave alone; the rest is pfs::PresetLibrary
│   ├── FactoryPresets       # 129 presets with category and hint
│   ├── StateMigration       # Older sessions and presets
│   └── PresetMetadata       # Category/metadata types
├── link/EqLink              # Shows and edits the EQs of other tracks (shared memory)
├── midi/MidiLearnManager    # CC-to-parameter MIDI learn
├── ui/                      # UI components
│   ├── EqCurveDisplay       # Interactive curve + spectrum overlay + spectrum grab
│   ├── HeaderToolbar        # Presets, mode, analog, analyzer, gain
│   ├── BottomControlStrip   # Band parameter editing controls
│   ├── AllEqsPanel          # The EQs of all tracks side by side
│   ├── EQMatchPanel, LevelMeter, PianoOverlay
│   ├── PresetBrowserPanel, HelpOverlay (the track clash panel is in pfs-core)
│   └── LookAndFeel/         # AdvancedEqLookAndFeel, ColourPalette, Fonts
└── utils/
    ├── Constants.h          # 23 compile-time constants
    ├── FrequencyUtils       # Hz ↔ pixel conversions
    └── MathUtils            # dB conversions, interpolation
```

### Threading Model

- **Audio thread** (`processBlock`): Zero allocations, no locks. Reads parameters via `std::atomic<float>*` (504 band + 18 global). All DSP uses `juce::SmoothedValue`. FFT data published via `TripleBuffer` with release fence.
- **Message thread** (UI): 30 Hz timer. Reads spectrum data via `TripleBuffer` with acquire fence. Computes 512-point curves. Writes parameters via APVTS.

### Processing Pipeline

Four-pass routing in `ProcessingChain`:
1. Stereo bands → full stereo buffer
2. Left-only bands → left channel
3. Right-only bands → right channel
4. Mid/Side bands → M/S encode, process, decode

### DSP Class Pattern

All DSP classes follow:
```cpp
void prepare( double sampleRate, int samplesPerBlock );
void reset();
void process( juce::AudioBuffer<float>& buffer );
```

## Tests

`tests/` builds `AdvancedEQTests`, a JUCE UnitTest console app linked against the
plugin's shared-code library. `FilterResponseTests.cpp` checks filter shapes against
the analog prototypes / Pro-Q conventions; `ProcessorTests.cpp` drives the whole
`AdvancedEQProcessor` (layouts, block sizes, phase modes, character, dynamics,
spectral, state, A/B, solo). Arguments pick tests by name: `AdvancedEQTests slopes "band dyn"`. Every DSP fix should come with a test here.

## Code Style

- **Indentation**: 4 spaces, no tabs
- **Braces**: Allman style (opening brace on new line for functions/classes)
- **Spacing inside parens**: `if ( condition )`, `foo( bar, baz )`
- **File naming**: PascalCase matching class name (`EqBand.h`, `EqBand.cpp`)
- **Includes**: JUCE via module includes, project headers via relative paths
- **Header-only**: Used for simple processors (`MidSideProcessor.h`, `DynamicProcessor.h`, `EnvelopeFollower.h`)

## Key Conventions

- **Parameter attachments**: Always use APVTS attachments (`SliderAttachment`, `ComboBoxAttachment`, `ButtonAttachment`). Never use `Slider::Listener` for parameter-connected controls.
- **Audio thread safety**: No allocations, no mutexes, no I/O on the audio thread. Parameters via `std::atomic<float>*` in `BandParameterAttachment`.
- **Lock-free data transfer**: `TripleBuffer` for audio→UI spectrum data.
- **State persistence**: Binary XML serialization via `getStateInformation`/`setStateInformation`.
- **User presets**: XML files stored per-platform (`~/Library/Application Support/Advanced EQ/User Presets/` on macOS, `~/.config/Advanced EQ/User Presets/` on Linux, `%APPDATA%/Advanced EQ/User Presets/` on Windows).

## How to Add Things

**New filter type**: Add enum in `FilterTypes.h` → coefficients in `SVFFilter::updateCoefficients()` → name in `ParameterIDs.h` string arrays → update `Constants::kNumFilterTypes`

**New per-band parameter**: Add ID in `ParameterIDs.h` and `BandEditor::allSuffixes()` (then change `EqLink::kNumValues` and the block name) → range/default in `Constants.h` → APVTS layout in `ParameterLayout.cpp` (×24 bands) → atomic pointer in `BandParameterAttachment.h` → use in `EqBand`/`ProcessingChain`

**New factory preset**: Add at the end of the list in `FactoryPresets.cpp` (MIDI program changes use the position)

## CI/CD

- **build.yml**: Runs on push/PR to `main`. Builds on macOS (macos-15), Windows (VS 2022), Linux (ubuntu-latest). Uploads plugin artifacts.
- **release.yml**: Triggered by `v*` tags. Validates version against CMakeLists.txt, builds platform installers (DMG, NSIS .exe, tar.gz), creates GitHub Release.

## Documentation

Detailed architecture docs live in `docs/`:
- `architecture.md` — System overview, threading, state, constants
- `signal-flow.md` — Complete processBlock() flow
- `filter-engine.md` — SVF implementation, Butterworth pole placement
- `parameter-system.md` — APVTS layout, band/global parameters
- `preset-system.md` — Factory/user preset architecture
- `ui-architecture.md` — Component hierarchy
- `phase-5-filter-slopes.md` — Slope cascade implementation
- `phase-6-spectrum-analyzer.md` — FFT pipeline, TripleBuffer
- `phase-7-mid-side-stereo.md` — M/S encoding/decoding
- `eq-match.md` — EQ Match: use, averaging, fitting
