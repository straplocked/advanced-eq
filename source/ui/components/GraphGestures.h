/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#pragma once

/**
 * @file GraphGestures.h
 * @brief Pure mouse/keyboard gesture rules for the EQ graph.
 *
 * Everything here is free of JUCE components and parameters so the gesture
 * model can be unit tested. EqCurveDisplay maps juce::ModifierKeys into
 * GraphGestures::Mods and applies the results to the band parameters.
 *
 * "Cmd" means Command on macOS and Ctrl on Windows/Linux
 * (juce::ModifierKeys::isCommandDown()). "Alt" is Option on macOS.
 *
 * | Gesture                         | Result                                   |
 * |---------------------------------|------------------------------------------|
 * | drag dot                        | frequency + gain (all selected bands)    |
 * | Cmd + drag dot                  | frequency + Q (vertical = Q)             |
 * | Alt + drag dot                  | lock to one axis (decided by first move) |
 * | Shift + any drag / wheel / key  | fine adjustment                          |
 * | wheel over dot                  | Q (cut filters: slope, Shift: any slope) |
 * | Alt + click dot                 | bypass the band                          |
 * | Cmd + wheel                     | gain                                     |
 * | Alt + wheel                     | dynamic range                            |
 * | Cmd + Alt + wheel               | gain and dynamic range, reverse-linked   |
 * | Cmd + click dot                 | add/remove from selection                |
 * | Shift + click dot               | select consecutive range                 |
 * | Cmd + Alt + click dot           | next filter shape                        |
 * | Alt + Shift + click dot         | next slope                               |
 * | double-click dot                | type exact values                        |
 * | double-click / Cmd + click bg   | new band (Alt: dynamic band)             |
 * | drag background (with selection)| rubber-band select                       |
 * | drag the overall curve          | new band there                           |
 * | drag / wheel on the Hz scale    | zoom (up/down) and move (left/right)     |
 */

#include "../../dsp/FilterTypes.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>

namespace GraphGestures
{
    /** Modifier state, decoupled from juce::ModifierKeys for testing. */
    struct Mods
    {
        bool shift = false;
        bool alt = false;
        bool cmd = false;
    };

    /** Multiplier applied to every drag, wheel and arrow-key step while Shift is held. */
    constexpr float kFineFactor = 0.15f;

    /** Pixels the mouse must travel before an Alt-drag picks its locked axis. */
    constexpr float kAxisLockThresholdPx = 4.0f;

    /** Wheel delta that counts as one slope step on cut filters. */
    constexpr float kSlopeWheelStep = 0.12f;

    inline float fineScale (const Mods& m) { return m.shift ? kFineFactor : 1.0f; }

    // ------------------------------------------------------------------ drag

    enum class Axis { Free, Horizontal, Vertical };

    /** What the vertical axis of a dot drag controls. */
    enum class DragTarget { FrequencyGain, FrequencyQ };

    inline DragTarget dragTargetFor (const Mods& m)
    {
        return m.cmd ? DragTarget::FrequencyQ : DragTarget::FrequencyGain;
    }

    /** Picks the locked axis for an Alt-drag. Returns Free until the pointer
     *  has moved far enough to tell which way the user means. */
    inline Axis resolveAxisLock (float dx, float dy, float threshold = kAxisLockThresholdPx)
    {
        if (std::hypot (dx, dy) < threshold)
            return Axis::Free;
        return std::abs (dx) >= std::abs (dy) ? Axis::Horizontal : Axis::Vertical;
    }

    /** New frequency after a horizontal drag of dxPixels on a log axis spanning
     *  [minHz, maxHz] over widthPixels. Shift scales the move down. */
    inline float dragFrequency (float startHz, float dxPixels, float widthPixels,
                                float minHz, float maxHz, float scale)
    {
        if (widthPixels <= 0.0f)
            return startHz;
        const float octavesPerPx = std::log2 (maxHz / minHz) / widthPixels;
        const float hz = startHz * std::exp2 (dxPixels * octavesPerPx * scale);
        return std::clamp (hz, minHz, maxHz);
    }

    /** New gain after a vertical drag. dyPixels is screen-down positive, so
     *  dragging up raises the gain. */
    inline float dragGain (float startDb, float dyPixels, float pixelsPerDb,
                           float minDb, float maxDb, float scale)
    {
        if (pixelsPerDb <= 0.0f)
            return startDb;
        return std::clamp (startDb - dyPixels / pixelsPerDb * scale, minDb, maxDb);
    }

    /** Q change per pixel of Cmd-drag: 100 px up roughly doubles Q. */
    constexpr float kQPerPixel = 0.0069f;

    /** New Q after a vertical Cmd-drag. Up = narrower (higher Q). */
    inline float dragQ (float startQ, float dyPixels, float minQ, float maxQ, float scale)
    {
        return std::clamp (startQ * std::exp (-dyPixels * kQPerPixel * scale), minQ, maxQ);
    }

    // ----------------------------------------------------------------- wheel

    enum class WheelTarget { Q, Slope, Gain, DynamicRange, GainAndRange };

    /** Decides what the wheel changes for a band. isCutFilter is true for
     *  high-pass and low-pass bands, where Q-wheel moves the slope instead. */
    inline WheelTarget wheelTargetFor (const Mods& m, bool isCutFilter)
    {
        if (m.cmd && m.alt) return WheelTarget::GainAndRange;
        if (m.cmd)          return WheelTarget::Gain;
        if (m.alt)          return WheelTarget::DynamicRange;
        return isCutFilter ? WheelTarget::Slope : WheelTarget::Q;
    }

    /** Q change per unit of wheel delta: a mouse notch (~0.1-0.2) is ~6-13 %. */
    constexpr float kQPerWheelUnit = 0.6f;

    /** Q after a wheel move. Positive delta (scroll up) narrows. Multiplicative
     *  so the feel is the same at Q 0.3 and Q 12. */
    inline float wheelQ (float q, float delta, float minQ, float maxQ, float scale)
    {
        return std::clamp (q * std::exp (delta * kQPerWheelUnit * scale), minQ, maxQ);
    }

    /** dB per unit of wheel delta (a mouse notch of ~0.1-0.2 is ~0.3-0.6 dB). */
    constexpr float kDbPerWheelUnit = 3.0f;

    inline float wheelDb (float db, float delta, float minDb, float maxDb, float scale)
    {
        return std::clamp (db + delta * kDbPerWheelUnit * scale, minDb, maxDb);
    }

    /** Accumulates wheel deltas into whole slope steps so trackpads (many tiny
     *  deltas) and mice (few big ones) step at the same rate. Returns the
     *  number of steps to apply (+ = steeper) and keeps the remainder. */
    inline int consumeSlopeSteps (float& accumulator, float delta)
    {
        accumulator += delta;
        int steps = 0;
        while (accumulator >= kSlopeWheelStep)  { ++steps; accumulator -= kSlopeWheelStep; }
        while (accumulator <= -kSlopeWheelStep) { --steps; accumulator += kSlopeWheelStep; }
        return steps;
    }

    /** dB/oct per unit of wheel delta with Shift, for slopes between the steps. */
    constexpr float kSlopePerWheelUnit = 8.0f;

    // ------------------------------------------------------------------ zoom

    /** The visible part of the frequency axis: 0 to 1 is all of it. */
    struct View
    {
        float start = 0.0f, span = 1.0f;

        static constexpr float kMinSpan = 0.12f;    // about 1.4 octaves

        bool isZoomed() const { return span < 0.9999f; }
        float toScreen (float normalised) const { return (normalised - start) / span; }
        float fromScreen (float x) const { return start + x * span; }

        /** @param anchor  the screen position (0 to 1) that stays in place */
        View zoomed (float factor, float anchor) const
        {
            const float newSpan = std::clamp (span * factor, kMinSpan, 1.0f);
            return View { fromScreen (anchor) - anchor * newSpan, newSpan }.limited();
        }
        View moved (float screenDistance) const { return View { start - screenDistance * span, span }.limited(); }
        View limited() const { return { std::clamp (start, 0.0f, 1.0f - span), span }; }
    };

    // ---------------------------------------------------------------- clicks

    enum class DotClick { Select, ToggleSelection, RangeSelect, NextShape, NextSlope, ToggleBypass };

    /** What a plain click (no drag) on a band dot does. The Alt ones
     *  fire on mouse-up so an Alt-drag that starts on a dot still drags. */
    inline DotClick dotClickFor (const Mods& m)
    {
        if (m.cmd && m.alt)   return DotClick::NextShape;
        if (m.alt && m.shift) return DotClick::NextSlope;
        if (m.alt)            return DotClick::ToggleBypass;
        if (m.cmd)            return DotClick::ToggleSelection;
        if (m.shift)          return DotClick::RangeSelect;
        return DotClick::Select;
    }

    /** Next item in a cyclic list of n entries. */
    inline int cycle (int index, int n, int step = 1)
    {
        if (n <= 0) return 0;
        return ((index + step) % n + n) % n;
    }

    // ------------------------------------------------------------- keyboard

    /** Arrow keys: left/right move frequency by a semitone (Shift: ~15 cents). */
    constexpr float kArrowSemitones = 1.0f;
    /** Arrow keys: up/down move gain by 0.5 dB (Shift: 0.075 dB). */
    constexpr float kArrowDb = 0.5f;
    /** Cmd + up/down: Q factor per press (Shift: smaller). */
    constexpr float kArrowQRatio = 1.1f;

    inline float nudgeFrequency (float hz, int direction, float minHz, float maxHz, float scale)
    {
        return std::clamp (hz * std::exp2 ((float) direction * kArrowSemitones * scale / 12.0f), minHz, maxHz);
    }

    inline float nudgeQ (float q, int direction, float minQ, float maxQ, float scale)
    {
        return std::clamp (q * std::pow (kArrowQRatio, (float) direction * scale), minQ, maxQ);
    }

    // ------------------------------------------------------- band creation

    /** Whether the gain of a band does anything. */
    inline bool shapeHasGain (FilterType type)
    {
        return type == FilterType::Bell || type == FilterType::LowShelf || type == FilterType::HighShelf
            || type == FilterType::TiltShelf || type == FilterType::FlatTilt;
    }

    /** Shape for a band created by double-click at normalised x (0 = left
     *  edge, 1 = right edge). Far left/right make cut filters, like the
     *  convention of large-screen parametric EQs. Returns the FilterType index
     *  (0 Bell, 3 High Pass, 4 Low Pass). */
    inline int shapeForCreationAt (float normalisedX)
    {
        if (normalisedX < 0.04f) return 3;   // High Pass
        if (normalisedX > 0.96f) return 4;   // Low Pass
        return 0;                            // Bell
    }

    // ------------------------------------------------------- value entry

    /** Parses a frequency typed by the user: "100", "2k", "2.5 kHz", "1500hz",
     *  or a note name with optional octave and cents: "A4", "C#2", "Eb3-20".
     *  Returns <= 0 when the text is not understood. A4 = 440 Hz. */
    inline float parseFrequency (const char* text)
    {
        if (text == nullptr) return -1.0f;
        while (*text == ' ') ++text;
        if (*text == 0) return -1.0f;

        const char c0 = (char) std::toupper ((unsigned char) text[0]);
        if (c0 >= 'A' && c0 <= 'G')
        {
            static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
            int semitone = semis[c0 - 'A'];
            const char* p = text + 1;
            if (*p == '#') { ++semitone; ++p; }
            else if (*p == 'b') { --semitone; ++p; }
            int sign = 1;
            if (*p == '-') { sign = -1; ++p; }
            if (*p < '0' || *p > '9') return -1.0f;
            int octave = 0;
            while (*p >= '0' && *p <= '9') octave = octave * 10 + (*p++ - '0');
            octave *= sign;
            float cents = 0.0f;
            if (*p == '+' || *p == '-')
            {
                const float cs = (*p == '-') ? -1.0f : 1.0f;
                ++p;
                float v = 0.0f;
                bool any = false;
                while (*p >= '0' && *p <= '9') { v = v * 10.0f + (float) (*p++ - '0'); any = true; }
                if (! any) return -1.0f;
                cents = cs * v;
            }
            while (*p == ' ') ++p;
            if (*p != 0) return -1.0f;
            const int midi = (octave + 1) * 12 + semitone;
            return 440.0f * std::exp2 (((float) midi - 69.0f + cents / 100.0f) / 12.0f);
        }

        char* end = nullptr;
        float v = std::strtof (text, &end);
        if (end == text) return -1.0f;
        while (*end == ' ') ++end;
        if (*end == 'k' || *end == 'K') { v *= 1000.0f; ++end; }
        // allow a trailing "Hz"/"hz"
        if ((end[0] == 'h' || end[0] == 'H') && (end[1] == 'z' || end[1] == 'Z')) end += 2;
        while (*end == ' ') ++end;
        if (*end != 0) return -1.0f;
        return v;
    }
}
