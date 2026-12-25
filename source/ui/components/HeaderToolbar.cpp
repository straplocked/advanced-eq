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

    // Output width knob
    outputWidthSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    outputWidthSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    addAndMakeVisible (outputWidthSlider);
    outputWidthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::kOutputWidth, outputWidthSlider);

    outputWidthLabel.setText ("Width", juce::dontSendNotification);
    outputWidthLabel.setJustificationType (juce::Justification::centred);
    outputWidthLabel.setFont (pfs::Fonts::getBody (11.0f));
    outputWidthLabel.setColour (juce::Label::textColourId, ColourPalette::axisText());
    addAndMakeVisible (outputWidthLabel);

    outputGainSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    outputGainSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    addAndMakeVisible (outputGainSlider);
    outputGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::kOutputGain, outputGainSlider);

    outputGainLabel.setText ("Out", juce::dontSendNotification);
    outputGainLabel.setJustificationType (juce::Justification::centred);
    outputGainLabel.setFont (pfs::Fonts::getBody (11.0f));
    outputGainLabel.setColour (juce::Label::textColourId, ColourPalette::axisText());
    addAndMakeVisible (outputGainLabel);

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

}

HeaderToolbar::~HeaderToolbar()
{
    presetManager.removeListener (this);
    outputGainAttachment.reset();
    outputWidthAttachment.reset();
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
    auto widthArea = bounds.removeFromRight (70);
    outputWidthSlider.setBounds (widthArea.removeFromRight (30).withSizeKeepingCentre (28, 28));
    outputWidthLabel.setJustificationType (juce::Justification::centredRight);
    outputWidthLabel.setBounds (widthArea.withSizeKeepingCentre (widthArea.getWidth(), 16));

    auto outArea = bounds.removeFromRight (60);
    outputGainSlider.setBounds (outArea.removeFromRight (30).withSizeKeepingCentre (28, 28));
    outputGainLabel.setJustificationType (juce::Justification::centredRight);
    outputGainLabel.setBounds (outArea.withSizeKeepingCentre (outArea.getWidth(), 16));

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

    if (outputGainSlider.getBounds().contains (pos))
    {
        MidiLearnHelper::showMidiLearnMenu (&outputGainSlider, midiLearn,
                                             ParamIDs::kOutputGain, "Output Gain");
        return;
    }

    if (outputWidthSlider.getBounds().contains (pos))
    {
        MidiLearnHelper::showMidiLearnMenu (&outputWidthSlider, midiLearn,
                                             ParamIDs::kOutputWidth, "Output Width");
        return;
    }

    Component::mouseDown (e);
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
