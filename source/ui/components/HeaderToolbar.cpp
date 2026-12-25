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

#include "HeaderToolbar.h"
#include "MidiLearnHelper.h"
#include <pfs_core/pfs_core.h>

HeaderToolbar::HeaderToolbar (AdvancedEQProcessor& p)
    : processor (p),
      presetManager (p.getPresetManager())
{
    presetManager.addListener (this);

    auto& apvts = processor.getAPVTS();

    // --- Preset controls ---

    prevButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    prevButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    prevButton.onClick = [this] { presetManager.previousPreset(); };
    addAndMakeVisible (prevButton);

    nextButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    nextButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    nextButton.onClick = [this] { presetManager.nextPreset(); };
    addAndMakeVisible (nextButton);

    presetNameButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    presetNameButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textBright());
    presetNameButton.onClick = [this] { if (onPresetNameClicked) onPresetNameClicked(); };
    addAndMakeVisible (presetNameButton);

    saveButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    saveButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    saveButton.onClick = [this] { showSaveDialog(); };
    addAndMakeVisible (saveButton);

    updatePresetName();

    // --- Undo/Redo ---
    undoButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    undoButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    undoButton.onClick = [this] { processor.getUndoManager().undo(); };
    addAndMakeVisible (undoButton);

    redoButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    redoButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    redoButton.onClick = [this] { processor.getUndoManager().redo(); };
    addAndMakeVisible (redoButton);

    // --- A/B Comparison ---
    abToggleButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    abToggleButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textBright());
    abToggleButton.onClick = [this]
    {
        processor.toggleAB();
        abToggleButton.setButtonText (processor.isSlotA() ? "A" : "B");
    };
    abToggleButton.setButtonText (processor.isSlotA() ? "A" : "B"); // slot is restored with the session
    addAndMakeVisible (abToggleButton);

    copyABButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    copyABButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    copyABButton.onClick = [this]
    {
        if (processor.isSlotA())
            processor.copyAtoB();
        else
            processor.copyBtoA();
    };
    addAndMakeVisible (copyABButton);

    // --- Right-side controls ---

    // Fullscreen button
    fullscreenButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    fullscreenButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    fullscreenButton.onClick = [this]
    {
        if (onFullscreenClicked)
            onFullscreenClicked();
    };
    addAndMakeVisible (fullscreenButton);

    // Output knobs. Their values show while they move.
    struct Knob { juce::Slider& slider; juce::Label& label; const char* id; const char* name; double neutral; std::function<juce::String (double)> text; };
    const Knob knobs[] = {
        { gainScaleSlider, gainScaleLabel, ParamIDs::kGainScale, "Scale", 100.0,
          [] (double v) { return juce::String (juce::roundToInt (v)) + " %"; } },
        { outputPanSlider, outputPanLabel, ParamIDs::kOutputPan, "Pan", 0.0,
          [this] (double v)
          {
              const bool sides = processor.getAPVTS().getRawParameterValue (ParamIDs::kPanMode)->load() >= 0.5f;
              const int percent = juce::roundToInt (std::abs (v) * 100.0);
              return percent == 0 ? juce::String ("Centre")
                                  : juce::String (percent) + " % " + (sides ? (v < 0 ? "mid" : "side") : (v < 0 ? "left" : "right"));
          } },
        { outputGainSlider, outputGainLabel, ParamIDs::kOutputGain, "Out", 0.0,
          [] (double v) { return pfs::ValueText::fixed (v, 1) + " dB"; } },
        { outputWidthSlider, outputWidthLabel, ParamIDs::kOutputWidth, "Width", 1.0,
          [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; } } };
    for (const auto& knob : knobs)
    {
        auto& slider = knob.slider;
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        slider.setVelocityModeParameters (0.15, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        slider.setPopupDisplayEnabled (true, true, this);
        slider.addMouseListener (this, false);      // right-click menus
        addAndMakeVisible (slider);
        knobAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, knob.id, slider));
        slider.setDoubleClickReturnValue (true, knob.neutral, juce::ModifierKeys::commandModifier);
        slider.textFromValueFunction = knob.text;   // the attachment sets its own

        knob.label.setText (knob.name, juce::dontSendNotification);
        knob.label.setJustificationType (juce::Justification::centredRight);
        knob.label.setFont (pfs::Fonts::getBody (11.0f));
        knob.label.setColour (juce::Label::textColourId, ColourPalette::axisText());
        addAndMakeVisible (knob.label);
    }

    autoGainAttachment = std::make_unique<juce::ParameterAttachment> (*apvts.getParameter (ParamIDs::kAutoGain),
        [this] (float on) { outputGainLabel.setText (on >= 0.5f ? "Auto" : "Out", juce::dontSendNotification); });
    autoGainAttachment->sendInitialUpdate();
    panModeAttachment = std::make_unique<juce::ParameterAttachment> (*apvts.getParameter (ParamIDs::kPanMode),
        [this] (float sides) { outputPanLabel.setText (sides >= 0.5f ? "M/S" : "Pan", juce::dontSendNotification); });
    panModeAttachment->sendInitialUpdate();

    bypassButton.setClickingTogglesState (true);
    bypassButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    bypassButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    bypassButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff6b6b).withAlpha (0.35f));
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, ParamIDs::kPluginBypass, bypassButton);

    // Component IDs for help system
    prevButton.setComponentID ("header.prevPreset");
    nextButton.setComponentID ("header.nextPreset");
    presetNameButton.setComponentID ("header.presetName");
    saveButton.setComponentID ("header.savePreset");
    undoButton.setComponentID ("header.undo");
    redoButton.setComponentID ("header.redo");
    abToggleButton.setComponentID ("header.abToggle");
    copyABButton.setComponentID ("header.copyAB");
    fullscreenButton.setComponentID ("header.fullscreen");
    outputGainSlider.setComponentID ("header.outputGain");
    outputWidthSlider.setComponentID ("header.outputWidth");
    outputPanSlider.setComponentID ("header.outputPan");
    gainScaleSlider.setComponentID ("header.gainScale");
    bypassButton.setComponentID ("header.bypass");

}

HeaderToolbar::~HeaderToolbar()
{
    presetManager.removeListener (this);
    knobAttachments.clear();
    bypassAttachment.reset();
}

void HeaderToolbar::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    // Vertical gradient background
    juce::ColourGradient grad (ColourPalette::panelTop(), 0, bounds.getY(),
                               ColourPalette::panelBottom(), 0, bounds.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRect (bounds);

    // Bottom edge bevel groove
    float bottomY = bounds.getBottom();
    g.setColour (ColourPalette::bevelLight());
    g.drawLine (0.0f, bottomY - 1.5f, bounds.getRight(), bottomY - 1.5f, 1.0f);
    g.setColour (ColourPalette::bevelDark());
    g.drawLine (0.0f, bottomY - 0.5f, bounds.getRight(), bottomY - 0.5f, 1.0f);

    // Title with drop shadow (Audiowide branding font)
    g.setFont (pfs::Fonts::getTitle (17.5f));
    g.setColour (juce::Colour (0x40000000));
    g.drawText ("ADVANCED EQ", 13, 1, 155, getHeight(), juce::Justification::centredLeft, true);
    g.setColour (ColourPalette::textBright());
    g.drawText ("ADVANCED EQ", 12, 0, 155, getHeight(), juce::Justification::centredLeft, true);
}

void HeaderToolbar::resized()
{
    auto bounds = getLocalBounds().reduced (8, 4);

    // --- Left side: title, undo/redo, A/B ---
    bounds.removeFromLeft (160); // title "ADVANCED EQ" (Audiowide font)

    auto undoArea = bounds.removeFromLeft (36);
    undoButton.setBounds (undoArea.withHeight (22).withCentre (undoArea.getCentre()));

    auto redoArea = bounds.removeFromLeft (36);
    redoButton.setBounds (redoArea.withHeight (22).withCentre (redoArea.getCentre()));

    bounds.removeFromLeft (6);

    auto abArea = bounds.removeFromLeft (22);
    abToggleButton.setBounds (abArea.withHeight (22).withCentre (abArea.getCentre()));

    bounds.removeFromLeft (2);

    auto copyArea = bounds.removeFromLeft (30);
    copyABButton.setBounds (copyArea.withHeight (22).withCentre (copyArea.getCentre()));

    bounds.removeFromLeft (8);

    // --- Right side: output knobs, fullscreen ---
    // Knob names sit to the left of each knob: the header is too short for a
    // label underneath (it used to get a 2 px tall box and was invisible).
    const std::tuple<juce::Slider&, juce::Label&, int> knobs[] = {
        { outputWidthSlider, outputWidthLabel, 66 }, { outputGainSlider, outputGainLabel, 60 },
        { outputPanSlider, outputPanLabel, 56 }, { gainScaleSlider, gainScaleLabel, 64 } };
    for (const auto& [slider, label, width] : knobs)
    {
        auto area = bounds.removeFromRight (width);
        slider.setBounds (area.removeFromRight (30).withSizeKeepingCentre (28, 28));
        label.setBounds (area.withSizeKeepingCentre (area.getWidth(), 16));
    }

    bounds.removeFromRight (6);
    bypassButton.setBounds (bounds.removeFromRight (52).withSizeKeepingCentre (52, 22));

    bounds.removeFromRight (4);

    auto fsArea = bounds.removeFromRight (22);
    fullscreenButton.setBounds (fsArea.withHeight (22).withCentre (fsArea.getCentre()));

    bounds.removeFromRight (8);

    // --- Centre: preset controls ---
    auto presetArea = bounds.withSizeKeepingCentre (
        juce::jmin (320, bounds.getWidth()), bounds.getHeight());

    auto prevArea = presetArea.removeFromLeft (24);
    prevButton.setBounds (prevArea.withHeight (22).withCentre (prevArea.getCentre()));

    presetArea.removeFromLeft (4);

    auto saveBtnArea = presetArea.removeFromRight (38);
    saveButton.setBounds (saveBtnArea.withHeight (22).withCentre (saveBtnArea.getCentre()));

    presetArea.removeFromRight (4);

    auto nextBtnArea = presetArea.removeFromRight (24);
    nextButton.setBounds (nextBtnArea.withHeight (22).withCentre (nextBtnArea.getCentre()));

    presetArea.removeFromRight (4);
    presetArea.removeFromLeft (4);
    presetNameButton.setBounds (presetArea.withHeight (22).withCentre (presetArea.getCentre()));
}

void HeaderToolbar::presetChanged()
{
    updatePresetName();
}

void HeaderToolbar::updatePresetName()
{
    presetNameButton.setButtonText (presetManager.getCurrentPresetName());
}

void HeaderToolbar::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
    {
        Component::mouseDown (e);
        return;
    }

    auto& midiLearn = processor.getMidiLearnManager();
    auto pos = e.getEventRelativeTo (this).getPosition();

    struct Item { juce::Slider& slider; const char* id; const char* name; const char* toggle; const char* toggleName; };
    const Item items[] = {
        { outputGainSlider, ParamIDs::kOutputGain, "Output Gain", ParamIDs::kAutoGain, "Auto Gain" },
        { outputWidthSlider, ParamIDs::kOutputWidth, "Output Width", nullptr, nullptr },
        { outputPanSlider, ParamIDs::kOutputPan, "Output Pan", ParamIDs::kPanMode, "Between Mid and Side" },
        { gainScaleSlider, ParamIDs::kGainScale, "Gain Scale", ParamIDs::kGainQ, "Bells Narrow with Gain" } };
    for (const auto& item : items)
    {
        if (! item.slider.getBounds().contains (pos))
            continue;

        if (item.toggle == nullptr)
        {
            MidiLearnHelper::showMidiLearnMenu (&item.slider, midiLearn, item.id, item.name);
            return;
        }

        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        const auto* parameter = processor.getAPVTS().getParameter (item.toggle);
        menu.addItem (item.toggleName, true, parameter->getValue() >= 0.5f, [this, id = item.toggle] { toggleParameter (id); });
        menu.addSeparator();
        menu.addItem ("MIDI Learn...", [this, item] { MidiLearnHelper::showMidiLearnMenu (&item.slider, processor.getMidiLearnManager(), item.id, item.name); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (item.slider).withDeletionCheck (*this));
        return;
    }

    Component::mouseDown (e);
}

void HeaderToolbar::toggleParameter (const char* id)
{
    auto* parameter = processor.getAPVTS().getParameter (id);
    parameter->setValueNotifyingHost (parameter->getValue() >= 0.5f ? 0.0f : 1.0f);
}

void HeaderToolbar::showSaveDialog()
{
    auto* nameEditor = new juce::AlertWindow ("Save Preset", "Enter a name and category for your preset:", juce::MessageBoxIconType::NoIcon);
    nameEditor->addTextEditor ("name", presetManager.getCurrentPresetName(), "Preset name:");
    nameEditor->addComboBox ("category", {}, "Category:");

    // Populate the category combo box with existing categories + make it editable
    if (auto* combo = nameEditor->getComboBoxComponent ("category"))
    {
        combo->setEditableText (true);
        auto cats = presetManager.getCategories();
        int id = 1;
        for (auto& cat : cats)
            combo->addItem (cat, id++);

        // Default to "User" if it exists, otherwise first item
        bool foundUser = false;
        for (int i = 0; i < combo->getNumItems(); ++i)
        {
            if (combo->getItemText (i) == "User")
            {
                combo->setSelectedItemIndex (i);
                foundUser = true;
                break;
            }
        }
        if (! foundUser && combo->getNumItems() > 0)
            combo->setSelectedItemIndex (0);
    }

    nameEditor->addButton ("Save", 1);
    nameEditor->addButton ("Cancel", 0);

    nameEditor->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, nameEditor] (int result)
        {
            if (result == 1)
            {
                auto name = nameEditor->getTextEditorContents ("name");
                juce::String category = "User";
                if (auto* combo = nameEditor->getComboBoxComponent ("category"))
                    category = combo->getText();
                if (category.isEmpty())
                    category = "User";
                presetManager.saveCurrentAsPreset (name, category);
            }
            delete nameEditor;
        }), false);
}
