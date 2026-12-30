# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/), and this project adheres to [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
- **All** button: the Advanced plugins of every track in one window. Change, bypass, copy and load presets on any of them from here, and select several to move a control on all of them. See [All plugins in one window](https://github.com/straplocked/pfs-core/blob/main/docs/all-plugins.md)
- MIDI PC: the preset browser shows the program numbers, and presets saved in the category "Programs" make up your own numbered list
- All EQs window: copy the whole EQ of one track and paste it on another, load a preset on any track, or reset it. In the menu of each EQ; Cmd/Ctrl+C, V and Z work on the EQ under the mouse. One undo step on that track; its bypass, oversampling and analyzer stay as they are
- EQ Match is new: the reference can be an audio file (also dropped on the panel), another track with an Advanced plugin, the sidechain, another part of the same track or a saved reference. A white line shows the difference while it listens; a slider sets how many bands to use, and all of it is one undo step
- Analyzer menu: before/after the EQ, external sidechain spectrum, range, resolution, speed and tilt
- 129 factory presets sorted by what you put them on: vocals, talk and comedy, drums, guitars, bass, keys and synths, jams, buses, mastering. Each has a hint that says what to adjust first
- User presets: save, overwrite and rename with your own categories; export one, all or the current settings to a single file; import by dragging files or folders onto the plugin
- The preset name shows when a setting has changed since loading, and is kept with the session
- Track clashes: a panel and red marks on the graph show where this track and others with an Advanced plugin mask each other. One click adds a cut on this track or on the other one, or a ducking band keyed from the sidechain. Tracks can be lead, support, background or ignored
- EQ graph mouse/keyboard modifiers: Cmd/Ctrl-drag for Q, Alt/Opt-drag axis lock, Shift fine adjust, wheel for Q (slope on cut filters), Cmd/Ctrl + wheel for gain, Alt/Opt + wheel for dynamic range, Cmd+Alt + wheel for reverse-linked gain/range, Cmd+Alt-click next shape, Alt+Shift-click next slope
- Multi-band selection: Cmd/Ctrl-click, Shift-click range, rubber-band box, Cmd/Ctrl+A; drags, wheel and arrow keys act on the whole selection
- Double-click a band dot to type frequency (Hz, kHz or note names like A4), gain and Q
- Double-click or Cmd/Ctrl-click empty space for a new band (high-/low-pass at the edges; Alt/Opt for a dynamic band)
- Arrow-key nudges, Delete removes selected bands, Esc deselects
- In-plugin "?" cheat sheet and a live modifier hint line on the graph
- Band strip knobs: Cmd/Ctrl-click resets to default, Shift-drag for fine adjust

### Changed
- MIDI PC works in the VST3 version too. It did nothing there, because VST3 passes program changes on in another way
- The analyzer shows 90 dB from top to bottom (was 106); the menu has 60 and 120 too
- EQ Match compares tone only. It used to read a difference in loudness as an EQ change, listened for 3 seconds and used bells only
- Double-clicking a band dot now opens value entry instead of removing the band (remove with Delete/Backspace or the right-click menu)
- With bands selected, a plain click on empty space deselects instead of adding a band (double-click or Cmd/Ctrl-click to add)
- Graph drags now send host change gestures, so automation and host undo see one move per drag

### Changed
- Open source release under GPL-3.0-or-later
- Linear Phase and Natural Phase now honour per-band Left/Right/Mid/Side placement, dynamic EQ, spectral dynamics, character, band solo, and process (and delay) every surround channel
- Per-band dynamic EQ sidechain source "External" now keys the band from the sidechain bus (was a no-op parameter)
- Zero latency bells and shelves now follow the analog curve up to 20 kHz (matched-magnitude "decramped" design instead of the bilinear transform); worst error vs analog below 1 dB at 44.1 kHz, was up to 14 dB

### Removed
- The unused "instances" panel and its shared file, which compared band settings instead of sound

## [0.1.0] - 2026-02-12

### Added
- 24-band parametric EQ with interactive curve display
- 9 filter types: Bell, Low Shelf, High Shelf, Low Pass, High Pass, Notch, Band Pass, Tilt Shelf, Flat Tilt
- 10 slope options: 6, 12, 18, 24, 36, 48, 72, 96 dB/oct, and Brickwall
- Cytomic TPT state variable filters with Butterworth pole placement
- 3 processing modes: Zero Latency (IIR), Natural Phase (mixed-phase FIR), Linear Phase (symmetric FIR)
- Oversampling (1x, 2x, 4x) for reduced aliasing
- Auto gain compensation
- Per-band dynamic EQ with envelope follower and bidirectional gain modulation
- Real-time spectrum analyzer with pre/post EQ views, freeze mode, and configurable resolution
- Spectrum tilt compensation for pink noise reference display
- EQ Match: capture reference and current spectra, auto-fit bands to match the difference
- Spectrum Grab: click near analyzer peaks to snap new bands to spectral content
- Per-band stereo placement: Stereo, Left, Right, Mid, Side
- Surround support: mono, stereo, 5.1, 7.1, and 7.1.4 (Atmos) bus layouts
- Phase inversion toggle
- Undo/redo with Cmd+Z / Cmd+Shift+Z keyboard shortcuts
- A/B comparison with state snapshot toggle and copy
- Band solo monitor mode
- MIDI Learn with CC-to-parameter mapping
- Inter-instance collision detection
- 57 factory presets across Instruments, Bus, and Mastering categories
- User preset save/load with categories and JSON import/export
- Piano overlay with note markers on frequency axis
- Output level meter with peak and RMS display
- Window size presets: Mini, Small, Medium, Large, XL
- Analog mode with proportional Q, soft saturation, channel crosstalk, and noise floor
- Hover help tooltips for all controls
- 298 automatable parameters (24 bands x 12 + 10 global)
- VST3, AU, CLAP, and Standalone formats (AAX optional with SDK)

[Unreleased]: https://github.com/straplocked/advanced-eq/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/straplocked/advanced-eq/releases/tag/v0.1.0
