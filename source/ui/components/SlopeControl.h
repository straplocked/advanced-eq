/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../../dsp/FilterTypes.h"
#include "../../parameters/ParameterIDs.h"
#include "../LookAndFeel/ColourPalette.h"
#include <pfs_core/pfs_core.h>

/**
 * The slope of a band as a box: drag for any slope, click for a menu of the
 * usual ones, wheel to step through them.
 */
class SlopeControl : public juce::Slider
{
public:
    SlopeControl()
    {
        setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        setMouseDragSensitivity (300);
        setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);
    }

    void setShape (FilterType newType)
    {
        if (type != newType)
        {
            type = newType;
            repaint();
        }
    }

    double snapValue (double value, DragMode) override
    {
        if (value > Slope::kMax)
            value = Slope::isBrickwall (value) ? Slope::kBrickwall : Slope::kMax;
        else if (! juce::ModifierKeys::currentModifiers.isShiftDown())
            value = std::round (value);
        return Slope::clampFor (type, value);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        juce::Slider::mouseUp (e);
        if (isEnabled() && ! e.mouseWasDraggedSinceMouseDown() && e.getNumberOfClicks() == 1 && ! e.mods.isAnyModifierKeyDown() && ! e.mods.isPopupMenu())
            showMenu();
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        if (! isEnabled())
            return;
        turned += wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
        if (std::abs (turned) < 0.12f)
            return;
        setValue (Slope::step (type, getValue(), turned > 0.0f ? 1 : -1), juce::sendNotificationSync);
        turned = 0.0f;
    }

    void paint (juce::Graphics& g) override
    {
        const auto box = getLocalBounds().toFloat().reduced (0.5f);
        const float alpha = isEnabled() ? 1.0f : 0.4f;
        const double slope = Slope::clampFor (type, getValue());

        g.setColour (ColourPalette::knobBackground().withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (box, 4.0f);
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (box.withWidth (box.getWidth() * (float) (slope / Slope::kBrickwall)).toNearestInt());
            g.setColour (ColourPalette::compositeCurve().withAlpha (0.22f * alpha));
            g.fillRoundedRectangle (box, 4.0f);
        }
        g.setColour (ColourPalette::gridLine().withAlpha (0.6f * alpha));
        g.drawRoundedRectangle (box, 4.0f, 1.0f);

        g.setColour (ColourPalette::textBright().withMultipliedAlpha (alpha));
        g.setFont (pfs::Fonts::getBody (12.0f));
        g.drawText (ParamIDs::slopeToText (slope), getLocalBounds().reduced (3, 0), juce::Justification::centred, false);
    }

private:
    void showMenu()
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        const double now = Slope::clampFor (type, getValue());
        for (double step : Slope::kSteps)
            if (juce::exactlyEqual (Slope::clampFor (type, step), step))
                menu.addItem (ParamIDs::slopeToText (step), true, std::abs (now - step) < 0.05,
                              [this, step] { setValue (step, juce::sendNotificationSync); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withDeletionCheck (*this));
    }

    FilterType type = FilterType::Bell;
    float turned = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlopeControl)
};
