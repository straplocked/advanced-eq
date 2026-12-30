/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_core/juce_core.h>
#include <unordered_map>

namespace HelpText
{

inline juce::String getHelpText (const juce::String& componentID)
{
    static const std::unordered_map<std::string, const char*> database = {
        // HeaderToolbar
        { "header.prevPreset",   "Previous Preset \xe2\x80\x94 cycles backward through the preset list." },
        { "header.nextPreset",   "Next Preset \xe2\x80\x94 cycles forward through the preset list." },
        { "header.presetName",   "Current Preset \xe2\x80\x94 click to browse and select factory or user presets." },
        { "header.savePreset",   "Presets \xe2\x80\x94 save, rename, import and export presets, copy and paste settings, or choose what new instances start with. You can also drop preset files on the window." },
        { "header.undo",         "Undo \xe2\x80\x94 reverses the last parameter change (Cmd+Z)." },
        { "header.redo",         "Redo \xe2\x80\x94 re-applies the last undone change (Cmd+Shift+Z)." },
        { "header.abToggle",     "A/B Compare \xe2\x80\x94 toggles between two independent EQ states for quick comparison." },
        { "header.copyAB",       "Copy A to B (or B to A) \xe2\x80\x94 copies the active EQ state to the inactive slot." },
        { "bottom.phaseInvert",  "Phase Invert \xe2\x80\x94 flips output polarity (180\xc2\xb0 phase shift)." },
        { "bottom.character",    "Character Mode \xe2\x80\x94 selects analog modeling flavor: Clean, Smooth, Vintage, or Aggressive." },
        { "bottom.analyzer",     "Spectrum Analyzer \xe2\x80\x94 toggles real-time FFT spectrum display (pre/post EQ)." },
        { "bottom.analyzerMenu", "Analyzer settings \xe2\x80\x94 which spectra to show, range, resolution, speed and tilt. A tilt of 4.5 dB/oct makes most music look level." },
        { "bottom.freeze",       "Freeze Analyzer \xe2\x80\x94 pauses the spectrum at the current frame for inspection." },
        { "bottom.match",        "EQ Match \xe2\x80\x94 makes this track sound like a reference: a file, another track, the sidechain or another part." },
        { "bottom.allEqs",       "All EQs \xe2\x80\x94 the EQ of every track side by side. Move, add and remove bands on any of them, copy whole EQs and load presets from here." },
        { "allEqs.filter",       "Filter \xe2\x80\x94 only shows the tracks with this in their name." },
        { "allEqs.zoom",         "Size \xe2\x80\x94 larger cards, or more of them at once. Pinching does the same." },
        { "allEqs.close",        "Close \xe2\x80\x94 back to the graph of this EQ." },
        { "allEqs.bypass",       "Bypass \xe2\x80\x94 switches the EQ on that track off and on." },
        { "allEqs.pin",          "Pin \xe2\x80\x94 keeps this EQ at the top of the list." },
        { "allEqs.menu",         "Menu \xe2\x80\x94 copy this EQ, paste another one here, load a preset or start over. Cmd+C and Cmd+V copy and paste the EQ under the mouse." },
        { "allEqs.output",       "Output \xe2\x80\x94 the output gain of that EQ. Double-click for 0 dB." },
        { "bottom.clashes",      "Track Clashes \xe2\x80\x94 shows where this track and others with an Advanced plugin get in each other's way, and offers cuts that fix it." },
        { "bottom.sketch",       "EQ Sketch \xe2\x80\x94 draw a freehand curve and auto-generate matching bands." },
        { "bottom.browse",       "Preset Browser \xe2\x80\x94 search, filter, and favorite presets." },
        { "bottom.midiPC",       "MIDI Program Change \xe2\x80\x94 MIDI program changes load presets. The preset browser shows their numbers; presets saved in the category Programs replace the usual list." },
        { "bottom.processMode",  "Processing Mode \xe2\x80\x94 Zero Latency, Natural Phase (the phase of analog filters up to 20 kHz, short delay) or Linear Phase (no phase shift, longer delay)." },
        { "bottom.lpQuality",    "Resolution \xe2\x80\x94 of Linear Phase and spectral bands. Higher is more exact in the bass and adds more delay. Spectral bands go up to High." },
        { "header.view",         "View \xe2\x80\x94 window sizes, and bigger text and controls. F11 fills the screen." },
        { "header.all", "All plugins \xe2\x80\x94 the Advanced plugins of every track in one window. Change, bypass and copy any of them from here." },
        { "all.track", "Track \xe2\x80\x94 click to keep it at the top." },
        { "all.card", "Plugin \xe2\x80\x94 drag or click a value to change it, double-click for its default. Click the name to select it, with Shift or Cmd for several: the same control then moves on all of them. Double-click the name for a large view. The arrow has presets, copy, paste and undo." },
        { "all.filter", "Filter \xe2\x80\x94 only shows the tracks with this in their name." },
        { "all.kind", "Type \xe2\x80\x94 only shows one kind of plugin." },
        { "all.size", "Size \xe2\x80\x94 larger cards with more controls, or more of them at once. Pinching does the same." },
        { "all.close", "Close \xe2\x80\x94 back to this plugin. Esc does the same." },
        { "header.outputGain",   "Output Gain \xe2\x80\x94 adjusts overall output level after EQ processing (-30 to +30 dB)." },
        { "bottom.help",         "Help Mode \xe2\x80\x94 hover over any control to see what it does." },

        { "header.outputWidth", "Stereo Width \xe2\x80\x94 0 % is mono, 100 % leaves the stereo image as it is." },
        { "header.outputPan", "Pan \xe2\x80\x94 balance of the output. Right-click to pan between mid and side instead of left and right." },
        { "header.gainScale", "Gain Scale \xe2\x80\x94 turns the gain and range of all bands up or down together. 0 % is flat, 100 % as set, 200 % double." },
        { "header.bypass", "Bypass \xe2\x80\x94 compare with the untouched sound, at the same delay." },
        { "bottom.bandBypass", "Band Bypass \xe2\x80\x94 switches this band off and keeps its settings (Alt-click its dot)." },
        { "bottom.solo", "Solo \xe2\x80\x94 hear only the range this band works on. On a cut filter: what it takes away." },
        { "bottom.spectral", "Spectral \xe2\x80\x94 works on the single frequencies that stick out within the band, not on all of it. Adds delay." },
        { "bottom.autoThreshold", "Auto Threshold \xe2\x80\x94 follows how loud the band usually is, so it keeps working when the level changes." },
        { "bottom.sidechain", "External Sidechain \xe2\x80\x94 the band listens to the sidechain input instead of this track." },
        { "bottom.trigger", "Trigger Range \xe2\x80\x94 the band listens to a frequency range of its own. You hear that range while you move From and To." },
        { "bottom.triggerLow", "Trigger From \xe2\x80\x94 the lowest frequency that triggers the band." },
        { "bottom.triggerHigh", "Trigger To \xe2\x80\x94 the highest frequency that triggers the band." },
        { "bottom.density", "Density \xe2\x80\x94 low works on wide areas, high on single narrow peaks." },
        { "bottom.spectralTilt", "Tilt \xe2\x80\x94 weighs high frequencies up by 3 dB per octave, as music has less of them." },
        { "bottom.oversampling", "Oversampling \xe2\x80\x94 runs the filters at 2 or 4 times the sample rate (Zero Latency mode)." },

        // EqCurveDisplay
        { "curve.display",       "EQ Curve Display \xe2\x80\x94 click to add a band or pull one out of the overall curve, drag to adjust, scroll for Q, double-click to type values. Drag the frequency scale to zoom. Right-click for options." },

        // BottomControlStrip
        { "bottom.typeSelector",    "Filter Type \xe2\x80\x94 Bell, Low Shelf, High Shelf, High Pass, Low Pass, Notch, Band Pass, Tilt Shelf, Flat Tilt, or All Pass." },
        { "bottom.freqKnob",        "Frequency \xe2\x80\x94 center/cutoff frequency of the selected band (10 Hz \xe2\x80\x93 30 kHz)." },
        { "bottom.gainKnob",        "Gain \xe2\x80\x94 boost or cut amount (-30 to +30 dB)." },
        { "bottom.qKnob",           "Q (Bandwidth) \xe2\x80\x94 higher Q = narrower band. On cut filters it is the resonance, and 1 is none. Range: 0.1 to 30." },
        { "bottom.slopeSelector",   "Slope \xe2\x80\x94 drag for any slope from 0 to 96 dB/oct, click for the usual ones. Cut filters also have Brickwall." },
        { "bottom.stereoSelector",  "Stereo Placement \xe2\x80\x94 which channels this band affects: Stereo, Left, Right, Mid, or Side." },
        { "bottom.dynEnable",       "Dynamic EQ \xe2\x80\x94 makes this band's gain respond to the input signal level in real time." },
        { "bottom.dynThreshKnob",   "Threshold \xe2\x80\x94 the level above which the band starts to move (-60 to 0 dB). Turn Auto off to set it yourself." },
        { "bottom.dynRangeKnob",    "Range \xe2\x80\x94 how far the gain moves when the band gets loud. Negative turns it down, positive up (-30 to +30 dB)." },
        { "bottom.dynAttackKnob",   "Attack \xe2\x80\x94 how quickly the dynamic EQ responds when signal exceeds threshold (0.1 \xe2\x80\x93 500 ms)." },
        { "bottom.dynReleaseKnob",  "Release \xe2\x80\x94 how quickly the dynamic EQ recovers after signal drops below threshold (1 \xe2\x80\x93 5000 ms)." },

        // LevelMeter
        { "levelMeter",          "Output Level Meter \xe2\x80\x94 peak and RMS output levels (L/R). Red indicates clipping." },

        // EQMatchPanel
        { "match.listen",        "Listen \xe2\x80\x94 averages the sound of this track, after its EQ. Play the part that should change; about 30 seconds is plenty." },
        { "match.restart",       "Start over \xe2\x80\x94 forgets what was heard of this track so far." },
        { "match.source",        "Reference \xe2\x80\x94 what this track should sound like: another part of it, the sidechain, another track with an Advanced plugin, an audio file, or a saved reference. You can also drop an audio file here." },
        { "match.record",        "Record \xe2\x80\x94 averages this track as the reference. Play the part you like, then stop, and listen to the part that should change." },
        { "match.save",          "Save \xe2\x80\x94 keeps the average of the reference as a small file, to use it in any session." },
        { "match.go",            "Match \xe2\x80\x94 adds EQ bands for the white line. How loud the reference is makes no difference." },
        { "match.detail",        "Detail \xe2\x80\x94 the number of bands. Few bands follow the overall tone, many follow small details too." },
        { "match.back",          "Back \xe2\x80\x94 removes the new bands and analyzes again." },
        { "match.finish",        "Finish \xe2\x80\x94 keeps the new bands. One undo removes them all." },
        { "match.close",         "Close \xe2\x80\x94 hides the EQ Match panel. New bands stay." },
    };

    auto it = database.find (componentID.toStdString());
    if (it != database.end())
        return juce::String::fromUTF8 (it->second);

    return {};
}

} // namespace HelpText
