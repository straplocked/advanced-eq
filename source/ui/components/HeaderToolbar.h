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

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../../PluginProcessor.h"
#include "../../parameters/ParameterIDs.h"
#include "../../presets/PresetManager.h"
#include "../LookAndFeel/ColourPalette.h"

class HeaderToolbar : public juce::Component
{
public:
    explicit HeaderToolbar (AdvancedEQProcessor& processor);
    ~HeaderToolbar() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Opens the plugins of all tracks: see pfs::ScaledEditor::addAllPlugins(). */
    juce::TextButton& getAllButton() { return allButton; }
    void mouseDown (const juce::MouseEvent& e) override;

    std::function<void (juce::Component&)> onViewClicked;
    std::function<void()> onPresetNameClicked;

private:
    AdvancedEQProcessor& processor;
    PresetManager& presetManager;
    pfs::PresetActions presetActions { presetManager, *this };

    // Preset controls
    juce::TextButton prevButton { juce::String::charToString (0x25C0) };   // ◀
    juce::TextButton nextButton { juce::String::charToString (0x25B6) };   // ▶
    juce::TextButton presetNameButton { "Init" };
    juce::TextButton saveButton { juce::String::charToString (0x2913) };   // ⤓ (save/download)

    // Undo/Redo and A/B
    juce::TextButton undoButton { juce::String::charToString (0x21A9) };   // ↩
    juce::TextButton redoButton { juce::String::charToString (0x21AA) };   // ↪
    juce::TextButton abToggleButton { "A" };
    juce::TextButton copyABButton { "A>B" };

    // Right-side controls
    juce::TextButton viewButton { juce::String::charToString (0x2922) }; // ⤢
    juce::TextButton allButton { "All" };
    juce::Slider outputGainSlider;
    juce::Slider outputWidthSlider;
    juce::Slider outputPanSlider;
    juce::Slider gainScaleSlider;
    juce::Label outputGainLabel;
    juce::Label outputWidthLabel;
    juce::Label outputPanLabel;
    juce::Label gainScaleLabel;
    juce::TextButton bypassButton { "Bypass" };

    // Attachments
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> knobAttachments;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    std::unique_ptr<juce::ParameterAttachment> autoGainAttachment, panModeAttachment;   // for the knob names
    void toggleParameter (const char* id);

    void showPresetMenu();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HeaderToolbar)
};
