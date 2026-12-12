/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests for the EQ graph's mouse/keyboard gesture rules (GraphGestures.h).
 */
#include "ui/components/GraphGestures.h"
#include <juce_core/juce_core.h>

class GraphGestureTests : public juce::UnitTest
{
public:
    GraphGestureTests() : juce::UnitTest ("Graph gestures", "AdvancedEQ") {}

    void runTest() override
    {
        using namespace GraphGestures;
        const Mods none {}, shift { true, false, false }, alt { false, true, false }, cmd { false, false, true };
        const Mods cmdAlt { false, true, true }, altShift { true, true, false };

        beginTest ("Drag target and fine scale");
        expect (dragTargetFor (none) == DragTarget::FrequencyGain);
        expect (dragTargetFor (cmd) == DragTarget::FrequencyQ);
        expectEquals (fineScale (none), 1.0f);
        expectEquals (fineScale (shift), kFineFactor);

        beginTest ("Alt-drag axis lock waits for intent, then picks the dominant axis");
        expect (resolveAxisLock (1.0f, 1.0f) == Axis::Free);
        expect (resolveAxisLock (10.0f, 3.0f) == Axis::Horizontal);
        expect (resolveAxisLock (-2.0f, -9.0f) == Axis::Vertical);

        beginTest ("Frequency drag is log-linear and clamps");
        {
            // 10 Hz..30 kHz over 1155 px: log2(3000) = 11.55 octaves → 100 px per octave
            const float w = 1155.0f;
            const float oneOct = dragFrequency (1000.0f, 100.0f * std::log2 (3000.0f) / 11.55f, w, 10.0f, 30000.0f, 1.0f);
            expectWithinAbsoluteError (oneOct, 2000.0f, 1.0f);
            const float fine = dragFrequency (1000.0f, 100.0f, w, 10.0f, 30000.0f, kFineFactor);
            expect (fine > 1000.0f && fine < 1200.0f, "fine drag moves ~0.15 octave: " + juce::String (fine));
            expectEquals (dragFrequency (1000.0f, 1.0e6f, w, 10.0f, 30000.0f, 1.0f), 30000.0f);
            expectEquals (dragFrequency (1000.0f, -1.0e6f, w, 10.0f, 30000.0f, 1.0f), 10.0f);
        }

        beginTest ("Gain drag: up raises, Shift is finer, clamps");
        expectWithinAbsoluteError (dragGain (0.0f, -50.0f, 10.0f, -30.0f, 30.0f, 1.0f), 5.0f, 1e-4f);
        expectWithinAbsoluteError (dragGain (0.0f, -50.0f, 10.0f, -30.0f, 30.0f, kFineFactor), 0.75f, 1e-4f);
        expectEquals (dragGain (0.0f, 1.0e5f, 10.0f, -30.0f, 30.0f, 1.0f), -30.0f);

        beginTest ("Cmd-drag Q: up narrows, ~100 px doubles");
        expect (dragQ (1.0f, -10.0f, 0.1f, 30.0f, 1.0f) > 1.0f);
        expect (dragQ (1.0f, 10.0f, 0.1f, 30.0f, 1.0f) < 1.0f);
        expectWithinAbsoluteError (dragQ (1.0f, -100.0f, 0.1f, 30.0f, 1.0f), 2.0f, 0.02f);
        expectEquals (dragQ (1.0f, -1.0e5f, 0.1f, 30.0f, 1.0f), 30.0f);

        beginTest ("Wheel targets");
        expect (wheelTargetFor (none, false) == WheelTarget::Q);
        expect (wheelTargetFor (none, true) == WheelTarget::Slope);
        expect (wheelTargetFor (shift, false) == WheelTarget::Q);
        expect (wheelTargetFor (cmd, true) == WheelTarget::Gain);
        expect (wheelTargetFor (alt, false) == WheelTarget::DynamicRange);
        expect (wheelTargetFor (cmdAlt, false) == WheelTarget::GainAndRange);

        beginTest ("Wheel Q is multiplicative and symmetric");
        {
            const float up = wheelQ (2.0f, 0.12f, 0.1f, 30.0f, 1.0f);
            const float back = wheelQ (up, -0.12f, 0.1f, 30.0f, 1.0f);
            expect (up > 2.0f);
            expectWithinAbsoluteError (back, 2.0f, 1e-4f);
            expect (wheelQ (2.0f, 0.12f, 0.1f, 30.0f, kFineFactor) < up);
        }

        beginTest ("Slope wheel accumulates trackpad deltas into whole steps");
        {
            float acc = 0.0f;
            int steps = 0;
            for (int i = 0; i < 10; ++i)
                steps += consumeSlopeSteps (acc, 0.03f);   // 0.30 total
            expectEquals (steps, 2);
            expectEquals (consumeSlopeSteps (acc, -0.5f), -3);   // 0.06 - 0.5 = -0.44 → 3 whole steps
        }

        beginTest ("Dot clicks");
        expect (dotClickFor (none) == DotClick::Select);
        expect (dotClickFor (alt) == DotClick::Select);          // Alt alone = axis-lock drag
        expect (dotClickFor (cmd) == DotClick::ToggleSelection);
        expect (dotClickFor (shift) == DotClick::RangeSelect);
        expect (dotClickFor (cmdAlt) == DotClick::NextShape);
        expect (dotClickFor (altShift) == DotClick::NextSlope);
        expectEquals (cycle (9, 10), 0);
        expectEquals (cycle (0, 3, -1), 2);

        beginTest ("Arrow nudges");
        expectWithinAbsoluteError (nudgeFrequency (440.0f, 12, 10.0f, 30000.0f, 1.0f), 880.0f, 0.5f);
        expectWithinAbsoluteError (nudgeQ (nudgeQ (1.0f, 1, 0.1f, 30.0f, 1.0f), -1, 0.1f, 30.0f, 1.0f), 1.0f, 1e-5f);

        beginTest ("Double-click at the edges makes cut filters");
        expectEquals (shapeForCreationAt (0.01f), 3);
        expectEquals (shapeForCreationAt (0.5f), 0);
        expectEquals (shapeForCreationAt (0.99f), 4);

        beginTest ("Typed frequencies");
        expectWithinAbsoluteError (parseFrequency ("100"), 100.0f, 1e-3f);
        expectWithinAbsoluteError (parseFrequency ("2k"), 2000.0f, 1e-3f);
        expectWithinAbsoluteError (parseFrequency ("2.5 kHz"), 2500.0f, 1e-3f);
        expectWithinAbsoluteError (parseFrequency ("1500hz"), 1500.0f, 1e-3f);
        expectWithinAbsoluteError (parseFrequency ("A4"), 440.0f, 1e-2f);
        expectWithinAbsoluteError (parseFrequency ("a3"), 220.0f, 1e-2f);
        expectWithinAbsoluteError (parseFrequency ("C#2"), 69.296f, 1e-2f);
        expectWithinAbsoluteError (parseFrequency ("Eb3"), 155.563f, 1e-2f);
        expectWithinAbsoluteError (parseFrequency ("A4+100"), 466.164f, 1e-2f);
        expectWithinAbsoluteError (parseFrequency ("A4-100"), 415.305f, 1e-2f);
        expect (parseFrequency ("") <= 0.0f);
        expect (parseFrequency ("hello") <= 0.0f);
        expect (parseFrequency ("12q") <= 0.0f);
    }
};

static GraphGestureTests graphGestureTests;
