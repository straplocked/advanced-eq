/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "BottomControlStrip.h"
#include "GraphGestures.h"
#include "MidiLearnHelper.h"
#include "../../utils/FrequencyUtils.h"
#include "../../utils/Constants.h"
#include <pfs_core/pfs_core.h>

BottomControlStrip::BottomControlStrip (AdvancedEQProcessor& p)
    : processor (p)
{
    // Band label (colour dot + number)
    bandLabel.setJustificationType (juce::Justification::centred);
    bandLabel.setFont (pfs::Fonts::getBody (14.0f));
    bandLabel.setColour (juce::Label::textColourId, ColourPalette::textBright());
    addChildComponent (bandLabel);

    // Type selector
    typeSelector.addItemList (ParamIDs::getFilterTypeNames(), 1);
    typeSelector.setJustificationType (juce::Justification::centred);
    typeSelector.onChange = [this] { updateDependentControls(); };
    addChildComponent (typeSelector);

    // Slope selector
    addChildComponent (slopeSelector);

    // Stereo placement selector
    stereoSelector.addItemList (ParamIDs::getStereoPlacementNames(), 1);
    stereoSelector.setJustificationType (juce::Justification::centred);
    addChildComponent (stereoSelector);

    // Frequency knob
    freqSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    freqSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    freqSlider.onValueChange = [this] { updateValueLabels(); };
    addChildComponent (freqSlider);

    // Gain knob
    gainSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    gainSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    gainSlider.onValueChange = [this] { updateValueLabels(); };
    addChildComponent (gainSlider);

    // Q knob
    qSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    qSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    qSlider.onValueChange = [this] { updateValueLabels(); };
    addChildComponent (qSlider);

    // Value labels
    auto setupLabel = [] (juce::Label& label)
    {
        label.setJustificationType (juce::Justification::centred);
        label.setFont (pfs::Fonts::getBody (11.0f));
        label.setColour (juce::Label::textColourId, ColourPalette::axisText());
    };

    setupLabel (freqLabel);
    setupLabel (gainLabel);
    setupLabel (qLabel);

    addChildComponent (freqLabel);
    addChildComponent (gainLabel);
    addChildComponent (qLabel);

    // Band solo: audition the selected band's region (like Pro-Q's solo)
    soloButton.setClickingTogglesState (true);
    soloButton.setTooltip ("Solo: listen to the selected band's frequency region");
    soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd166).withAlpha (0.35f));
    soloButton.onClick = [this]
    {
        processor.setSoloBand (soloButton.getToggleState() ? selectedBand : -1);
    };
    addChildComponent (soloButton);

    // Dynamic EQ controls
    dynEnableButton.setClickingTogglesState (true);
    dynEnableButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff9e6b).withAlpha (0.3f));
    dynEnableButton.onClick = [this] { updateDependentControls(); };
    addChildComponent (dynEnableButton);

    for (auto* button : { &bypassButton, &spectralButton, &autoThresholdButton, &sidechainButton, &triggerButton, &spectralTiltButton })
    {
        button->setClickingTogglesState (true);
        button->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff9e6b).withAlpha (0.3f));
        button->onClick = [this] { updateDependentControls(); };
        addChildComponent (button);
    }
    bypassButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff6b6b).withAlpha (0.35f));

    // You hear the trigger range while you move it
    for (auto* slider : { &triggerLowSlider, &triggerHighSlider })
    {
        slider->onDragStart = [this] { processor.setTriggerAudition (selectedBand); };
        slider->onDragEnd = [this] { processor.setTriggerAudition (-1); };
    }

    auto setupDynKnob = [] (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    };

    setupDynKnob (dynThreshSlider);
    setupDynKnob (dynRangeSlider);
    setupDynKnob (dynAttackSlider);
    setupDynKnob (dynReleaseSlider);
    for (auto* slider : { &triggerLowSlider, &triggerHighSlider, &densitySlider })
    {
        setupDynKnob (*slider);
        slider->onValueChange = [this] { updateValueLabels(); };
        addChildComponent (slider);
    }

    addChildComponent (dynThreshSlider);
    addChildComponent (dynRangeSlider);
    addChildComponent (dynAttackSlider);
    addChildComponent (dynReleaseSlider);

    // Knob modifiers, matching the EQ graph: Cmd/Ctrl-click (or double-click)
    // resets to the default, Shift-drag is fine adjustment, double-click
    // anywhere else on the graph types values.
    auto setupKnobModifiers = [] (juce::Slider& slider, double defaultValue)
    {
        slider.setDoubleClickReturnValue (true, defaultValue, juce::ModifierKeys::commandModifier);
        slider.setVelocityModeParameters (0.15, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    };
    setupKnobModifiers (freqSlider, Constants::kDefaultFrequency);
    setupKnobModifiers (gainSlider, Constants::kDefaultGain);
    setupKnobModifiers (qSlider, Constants::kDefaultQ);
    setupKnobModifiers (dynThreshSlider, -20.0);
    setupKnobModifiers (dynRangeSlider, 0.0);
    setupKnobModifiers (dynAttackSlider, 10.0);
    setupKnobModifiers (dynReleaseSlider, 100.0);
    setupKnobModifiers (triggerLowSlider, 200.0);
    setupKnobModifiers (triggerHighSlider, 5000.0);
    setupKnobModifiers (densitySlider, 50.0);
    slopeSelector.setDoubleClickReturnValue (false, Slope::kDefault);

    // Right-click menus
    for (juce::Slider* slider : std::initializer_list<juce::Slider*> { &freqSlider, &gainSlider, &qSlider, &slopeSelector,
                                                                       &dynThreshSlider, &dynRangeSlider, &dynAttackSlider, &dynReleaseSlider,
                                                                       &triggerLowSlider, &triggerHighSlider, &densitySlider })
        slider->addMouseListener (this, false);

    setupLabel (dynThreshLabel);
    setupLabel (dynRangeLabel);
    setupLabel (dynAttackLabel);
    setupLabel (dynReleaseLabel);

    for (auto* label : { &triggerLowLabel, &triggerHighLabel, &densityLabel })
    {
        setupLabel (*label);
        label->setBorderSize ({ 0, 0, 0, 0 });
        addChildComponent (label);
    }
    addChildComponent (dynThreshLabel);
    addChildComponent (dynRangeLabel);
    addChildComponent (dynAttackLabel);
    addChildComponent (dynReleaseLabel);

    // Title labels above knobs and selectors
    auto setupTitleLabel = [] (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centred);
        label.setFont (pfs::Fonts::getBody (10.0f));
        label.setColour (juce::Label::textColourId, ColourPalette::textDim());
    };

    setupTitleLabel (typeTitleLabel, "Type");
    setupTitleLabel (slopeTitleLabel, "Slope");
    setupTitleLabel (stereoTitleLabel, "Stereo");
    setupTitleLabel (freqTitleLabel, "Freq");
    setupTitleLabel (gainTitleLabel, "Gain");
    setupTitleLabel (qTitleLabel, "Q");
    setupTitleLabel (dynThreshTitleLabel, "Thresh");
    setupTitleLabel (dynRangeTitleLabel, "Range");
    setupTitleLabel (dynAttackTitleLabel, "Attack");
    setupTitleLabel (dynReleaseTitleLabel, "Release");

    setupTitleLabel (triggerLowTitleLabel, "From");
    setupTitleLabel (triggerHighTitleLabel, "To");
    setupTitleLabel (densityTitleLabel, "Density");
    for (auto* label : { &triggerLowTitleLabel, &triggerHighTitleLabel, &densityTitleLabel })
        addChildComponent (label);

    addChildComponent (typeTitleLabel);
    addChildComponent (slopeTitleLabel);
    addChildComponent (stereoTitleLabel);
    addChildComponent (freqTitleLabel);
    addChildComponent (gainTitleLabel);
    addChildComponent (qTitleLabel);
    addChildComponent (dynThreshTitleLabel);
    addChildComponent (dynRangeTitleLabel);
    addChildComponent (dynAttackTitleLabel);
    addChildComponent (dynReleaseTitleLabel);

    // Component IDs for help system (band controls)
    typeSelector.setComponentID ("bottom.typeSelector");
    slopeSelector.setComponentID ("bottom.slopeSelector");
    stereoSelector.setComponentID ("bottom.stereoSelector");
    freqSlider.setComponentID ("bottom.freqKnob");
    gainSlider.setComponentID ("bottom.gainKnob");
    qSlider.setComponentID ("bottom.qKnob");
    dynEnableButton.setComponentID ("bottom.dynEnable");
    dynThreshSlider.setComponentID ("bottom.dynThreshKnob");
    dynRangeSlider.setComponentID ("bottom.dynRangeKnob");
    dynAttackSlider.setComponentID ("bottom.dynAttackKnob");
    dynReleaseSlider.setComponentID ("bottom.dynReleaseKnob");
    bypassButton.setComponentID ("bottom.bandBypass");
    soloButton.setComponentID ("bottom.solo");
    spectralButton.setComponentID ("bottom.spectral");
    autoThresholdButton.setComponentID ("bottom.autoThreshold");
    sidechainButton.setComponentID ("bottom.sidechain");
    triggerButton.setComponentID ("bottom.trigger");
    triggerLowSlider.setComponentID ("bottom.triggerLow");
    triggerHighSlider.setComponentID ("bottom.triggerHigh");
    densitySlider.setComponentID ("bottom.density");
    spectralTiltButton.setComponentID ("bottom.spectralTilt");
    oversamplingSelector.setComponentID ("bottom.oversampling");

    // --- Global tools (right zone, always visible) ---
    auto& apvts = processor.getAPVTS();

    // Phase invert
    phaseInvertButton.setClickingTogglesState (true);
    phaseInvertButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff6b6b).withAlpha (0.3f));
    addAndMakeVisible (phaseInvertButton);
    phaseInvertAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        apvts, ParamIDs::kPhaseInvert, phaseInvertButton);

    // Character mode selector
    characterSelector.addItemList (ParamIDs::getCharacterModeNames(), 1);
    characterSelector.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (characterSelector);
    characterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParamIDs::kAnalogMode, characterSelector);

    // Analyzer toggle
    analyzerButton.setClickingTogglesState (true);
    analyzerButton.setColour (juce::TextButton::buttonOnColourId, ColourPalette::compositeCurve().withAlpha (0.3f));
    addAndMakeVisible (analyzerButton);
    analyzerAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        apvts, ParamIDs::kAnalyzerOn, analyzerButton);
    analyzerMenuButton.onClick = [this] { showAnalyzerMenu(); };
    addAndMakeVisible (analyzerMenuButton);

    // Freeze toggle
    freezeButton.setClickingTogglesState (true);
    freezeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff4488ff).withAlpha (0.3f));
    freezeButton.onClick = [this]
    {
        if (onFreezeToggled)
            onFreezeToggled (freezeButton.getToggleState());
    };
    addAndMakeVisible (freezeButton);

    // Match button
    matchButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    matchButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    matchButton.setColour (juce::TextButton::buttonOnColourId, ColourPalette::compositeCurve().withAlpha (0.3f));
    matchButton.onClick = [this]
    {
        if (onMatchClicked)
            onMatchClicked();
    };
    addAndMakeVisible (matchButton);

    // Track clash panel
    clashButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff4d4d).withAlpha (0.35f));
    clashButton.onClick = [this]
    {
        if (onClashClicked)
            onClashClicked();
    };
    addAndMakeVisible (clashButton);

    // The EQs of all tracks
    allEqsButton.setColour (juce::TextButton::buttonOnColourId, ColourPalette::compositeCurve().withAlpha (0.3f));
    allEqsButton.onClick = [this]
    {
        if (onAllEqsClicked)
            onAllEqsClicked();
    };
    addAndMakeVisible (allEqsButton);

    // Sketch toggle
    sketchButton.setClickingTogglesState (true);
    sketchButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffcc00).withAlpha (0.3f));
    sketchButton.onClick = [this]
    {
        if (onSketchToggled)
            onSketchToggled (sketchButton.getToggleState());
    };
    addAndMakeVisible (sketchButton);

    // MIDI Program Change toggle
    midiPCButton.setClickingTogglesState (true);
    midiPCButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff66ccff).withAlpha (0.3f));
    addAndMakeVisible (midiPCButton);
    midiPCAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        apvts, ParamIDs::kMidiProgramChange, midiPCButton);

    // Process mode selector
    processModeSelector.addItemList (ParamIDs::getProcessingModeNames(), 1);
    processModeSelector.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (processModeSelector);
    processModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParamIDs::kProcessMode, processModeSelector);

    // Linear phase quality selector
    lpQualitySelector.addItemList (ParamIDs::getLinearPhaseQualityNames(), 1);
    lpQualitySelector.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (lpQualitySelector);
    lpQualityAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParamIDs::kLinearPhaseQuality, lpQualitySelector);

    int id = 1;
    for (const auto& factor : ParamIDs::getOversamplingNames())
        oversamplingSelector.addItem ("OS " + factor, id++);
    oversamplingSelector.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (oversamplingSelector);
    oversamplingAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParamIDs::kOversample, oversamplingSelector);

    // MIDI Map panel toggle
    midiMapButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    midiMapButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    midiMapButton.onClick = [this]
    {
        if (onMidiMapClicked)
            onMidiMapClicked();
    };
    addAndMakeVisible (midiMapButton);

    // Component IDs for help system (global tools)
    phaseInvertButton.setComponentID ("bottom.phaseInvert");
    characterSelector.setComponentID ("bottom.character");
    analyzerButton.setComponentID ("bottom.analyzer");
    analyzerMenuButton.setComponentID ("bottom.analyzerMenu");
    freezeButton.setComponentID ("bottom.freeze");
    matchButton.setComponentID ("bottom.match");
    clashButton.setComponentID ("bottom.clashes");
    allEqsButton.setComponentID ("bottom.allEqs");
    sketchButton.setComponentID ("bottom.sketch");
    midiPCButton.setComponentID ("bottom.midiPC");
    midiMapButton.setComponentID ("bottom.midiMap");
    processModeSelector.setComponentID ("bottom.processMode");
    lpQualitySelector.setComponentID ("bottom.lpQuality");

    startTimerHz (10);
}

BottomControlStrip::~BottomControlStrip()
{
    processor.setSoloBand (-1); // never leave a solo active without its UI
    processor.setTriggerAudition (-1);

    // Global tool attachments
    phaseInvertAttachment.reset();
    characterAttachment.reset();
    analyzerAttachment.reset();
    processModeAttachment.reset();
    lpQualityAttachment.reset();
    oversamplingAttachment.reset();
    midiPCAttachment.reset();

    clearAttachments();
}

void BottomControlStrip::setSelectedBand (int bandIndex)
{
    if (selectedBand == bandIndex)
        return;

    selectedBand = bandIndex;

    // Solo follows the selection; deselecting ends it
    if (soloButton.getToggleState())
    {
        if (selectedBand < 0)
            soloButton.setToggleState (false, juce::dontSendNotification);
        processor.setSoloBand (selectedBand);
    }

    if (selectedBand < 0)
    {
        setControlsVisible (false);
        clearAttachments();
    }
    else
    {
        updateAttachments();
        updateValueLabels();
        setControlsVisible (true);
        updateDependentControls();
        bandLabel.setText (juce::String (selectedBand + 1), juce::dontSendNotification);
        resized();
    }

    repaint();
}

void BottomControlStrip::setControlsVisible (bool visible)
{
    bandLabel.setVisible (visible);
    typeSelector.setVisible (visible);
    slopeSelector.setVisible (visible);
    stereoSelector.setVisible (visible);
    freqSlider.setVisible (visible);
    gainSlider.setVisible (visible);
    qSlider.setVisible (visible);
    freqLabel.setVisible (visible);
    gainLabel.setVisible (visible);
    qLabel.setVisible (visible);

    soloButton.setVisible (visible);
    bypassButton.setVisible (visible);
    if (! visible)
        for (auto* control : std::initializer_list<juce::Component*> {
                 &spectralButton, &autoThresholdButton, &sidechainButton, &triggerButton, &spectralTiltButton,
                 &triggerLowSlider, &triggerHighSlider, &densitySlider, &triggerLowLabel, &triggerHighLabel, &densityLabel,
                 &triggerLowTitleLabel, &triggerHighTitleLabel, &densityTitleLabel })
            control->setVisible (false);

    // Dynamic EQ controls
    dynEnableButton.setVisible (visible);
    dynThreshSlider.setVisible (visible);
    dynRangeSlider.setVisible (visible);
    dynAttackSlider.setVisible (visible);
    dynReleaseSlider.setVisible (visible);
    dynThreshLabel.setVisible (visible);
    dynRangeLabel.setVisible (visible);
    dynAttackLabel.setVisible (visible);
    dynReleaseLabel.setVisible (visible);

    // Title labels
    typeTitleLabel.setVisible (visible);
    slopeTitleLabel.setVisible (visible);
    stereoTitleLabel.setVisible (visible);
    freqTitleLabel.setVisible (visible);
    gainTitleLabel.setVisible (visible);
    qTitleLabel.setVisible (visible);
    dynThreshTitleLabel.setVisible (visible);
    dynRangeTitleLabel.setVisible (visible);
    dynAttackTitleLabel.setVisible (visible);
    dynReleaseTitleLabel.setVisible (visible);
}

void BottomControlStrip::clearAttachments()
{
    bandComboAttachments.clear();
    bandSliderAttachments.clear();
    bandButtonAttachments.clear();
}

void BottomControlStrip::updateAttachments()
{
    clearAttachments();     // before the new ones: they would write to the old band
    if (selectedBand < 0)
        return;

    auto& apvts = processor.getAPVTS();
    auto id = [this] (const char* suffix) { return ParamIDs::bandParam (selectedBand, suffix); };
    using APVTS = juce::AudioProcessorValueTreeState;

    for (auto& [box, suffix] : { std::pair<juce::ComboBox&, const char*> { typeSelector, ParamIDs::kType },
                                 { stereoSelector, ParamIDs::kStereo } })
        bandComboAttachments.push_back (std::make_unique<APVTS::ComboBoxAttachment> (apvts, id (suffix), box));

    for (auto& [slider, suffix] : { std::pair<juce::Slider&, const char*> { freqSlider, ParamIDs::kFrequency },
                                    { gainSlider, ParamIDs::kGain },
                                    { qSlider, ParamIDs::kQ },
                                    { slopeSelector, ParamIDs::kSlope },
                                    { dynThreshSlider, ParamIDs::kDynThresh },
                                    { dynRangeSlider, ParamIDs::kDynRange },
                                    { dynAttackSlider, ParamIDs::kDynAttack },
                                    { dynReleaseSlider, ParamIDs::kDynRelease },
                                    { triggerLowSlider, ParamIDs::kDynLow },
                                    { triggerHighSlider, ParamIDs::kDynHigh },
                                    { densitySlider, ParamIDs::kSpectralDensity } })
        bandSliderAttachments.push_back (std::make_unique<APVTS::SliderAttachment> (apvts, id (suffix), slider));

    for (auto& [button, suffix] : { std::pair<juce::Button&, const char*> { dynEnableButton, ParamIDs::kDynEnabled },
                                    { bypassButton, ParamIDs::kBypass },
                                    { spectralButton, ParamIDs::kSpectralOn },
                                    { autoThresholdButton, ParamIDs::kDynAuto },
                                    { sidechainButton, ParamIDs::kDynSidechain },
                                    { triggerButton, ParamIDs::kDynTrigger },
                                    { spectralTiltButton, ParamIDs::kSpectralTilt } })
        bandButtonAttachments.push_back (std::make_unique<APVTS::ButtonAttachment> (apvts, id (suffix), button));
}

void BottomControlStrip::updateDependentControls()
{
    // Without linear phase or a spectral band the resolution does nothing
    const auto& global = processor.getAPVTS();
    const int mode = (int) global.getRawParameterValue (ParamIDs::kProcessMode)->load();
    bool usesResolution = mode == (int) ProcessingMode::LinearPhase;
    for (int b = 0; b < Constants::kMaxBands; ++b)
        usesResolution = usesResolution || processor.getBandAttachment (b).isSpectral();
    lpQualitySelector.setVisible (usesResolution);
    oversamplingSelector.setVisible (! usesResolution);
    oversamplingSelector.setEnabled (mode == (int) ProcessingMode::ZeroLatency);
    oversamplingSelector.setAlpha (oversamplingSelector.isEnabled() ? 1.0f : 0.4f);

    if (selectedBand < 0)
        return;

    auto& bands = processor.getBandEditor();
    const auto type = bands.getType (selectedBand);
    const bool dynamic = bands.isOn (selectedBand, ParamIDs::kDynEnabled);
    const bool spectral = bands.isOn (selectedBand, ParamIDs::kSpectralOn);
    const bool freeTrigger = bands.isOn (selectedBand, ParamIDs::kDynTrigger);
    const bool automatic = bands.isOn (selectedBand, ParamIDs::kDynAuto);

    auto enable = [] (juce::Component& c, bool on)
    {
        c.setEnabled (on);
        c.setAlpha (on ? 1.0f : 0.4f);
    };

    slopeSelector.setShape (type);
    slopeSelector.setEnabled (Slope::appliesTo (type));     // dims itself
    enable (gainSlider, GraphGestures::shapeHasGain (type));
    enable (gainLabel, GraphGestures::shapeHasGain (type));

    for (auto* c : std::initializer_list<juce::Component*> { &spectralButton, &autoThresholdButton, &sidechainButton,
                                                             &dynRangeSlider, &dynRangeLabel, &dynAttackSlider, &dynAttackLabel,
                                                             &dynReleaseSlider, &dynReleaseLabel, &triggerButton, &spectralTiltButton,
                                                             &densitySlider, &triggerLowSlider, &triggerHighSlider })
        enable (*c, dynamic);
    enable (dynThreshSlider, dynamic && ! automatic);
    enable (dynThreshLabel, dynamic);

    for (auto* c : std::initializer_list<juce::Component*> { &spectralButton, &autoThresholdButton, &sidechainButton })
        c->setVisible (true);
    for (auto* c : std::initializer_list<juce::Component*> { &densitySlider, &densityLabel, &densityTitleLabel, &spectralTiltButton })
        c->setVisible (spectral);
    triggerButton.setVisible (! spectral);
    for (auto* c : std::initializer_list<juce::Component*> { &triggerLowSlider, &triggerLowLabel, &triggerLowTitleLabel,
                                                             &triggerHighSlider, &triggerHighLabel, &triggerHighTitleLabel })
        c->setVisible (! spectral && freeTrigger);
}

void BottomControlStrip::updateValueLabels()
{
    freqLabel.setText (FrequencyUtils::formatFrequency ((float) freqSlider.getValue()),
                       juce::dontSendNotification);
    gainLabel.setText (pfs::ValueText::fixed (gainSlider.getValue(), 1) + " dB",
                       juce::dontSendNotification);
    qLabel.setText (pfs::ValueText::fixed (qSlider.getValue(), 2),
                     juce::dontSendNotification);

    // Dynamic EQ labels
    dynThreshLabel.setText (autoThresholdButton.getToggleState() ? juce::String ("Auto")
                                                                 : pfs::ValueText::fixed (dynThreshSlider.getValue(), 1) + " dB",
                            juce::dontSendNotification);
    dynRangeLabel.setText (pfs::ValueText::fixed (dynRangeSlider.getValue(), 1) + " dB",
                           juce::dontSendNotification);
    dynAttackLabel.setText (pfs::ValueText::fixed (dynAttackSlider.getValue(), 1) + " ms",
                            juce::dontSendNotification);
    dynReleaseLabel.setText (juce::String (dynReleaseSlider.getValue(), 0) + " ms",
                             juce::dontSendNotification);
    triggerLowLabel.setText (FrequencyUtils::formatFrequency ((float) triggerLowSlider.getValue()), juce::dontSendNotification);
    triggerHighLabel.setText (FrequencyUtils::formatFrequency ((float) triggerHighSlider.getValue()), juce::dontSendNotification);
    densityLabel.setText (juce::String (juce::roundToInt (densitySlider.getValue())) + " %", juce::dontSendNotification);
}

void BottomControlStrip::timerCallback()
{
    updateDependentControls();
    if (selectedBand >= 0)
        updateValueLabels();

    // MIDI learn visual feedback
    bool nowLearning = processor.getMidiLearnManager().isLearning();
    if (nowLearning != wasLearning)
    {
        wasLearning = nowLearning;
        repaint();
    }
}

void BottomControlStrip::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || selectedBand < 0)
    {
        Component::mouseDown (e);
        return;
    }

    auto& midiLearn = processor.getMidiLearnManager();

    struct SliderParam { juce::Slider& slider; const char* suffix; const char* name; };
    SliderParam sliders[] = {
        { freqSlider,       ParamIDs::kFrequency,   "Frequency" },
        { gainSlider,       ParamIDs::kGain,        "Gain" },
        { qSlider,          ParamIDs::kQ,           "Q" },
        { dynThreshSlider,  ParamIDs::kDynThresh,   "Dyn Threshold" },
        { dynRangeSlider,   ParamIDs::kDynRange,    "Dyn Range" },
        { dynAttackSlider,  ParamIDs::kDynAttack,   "Dyn Attack" },
        { dynReleaseSlider, ParamIDs::kDynRelease,  "Dyn Release" },
        { slopeSelector,    ParamIDs::kSlope,       "Slope" },
        { triggerLowSlider, ParamIDs::kDynLow,      "Trigger Low" },
        { triggerHighSlider, ParamIDs::kDynHigh,    "Trigger High" },
        { densitySlider,    ParamIDs::kSpectralDensity, "Spectral Density" },
    };

    auto pos = e.getEventRelativeTo (this).getPosition();
    for (auto& sp : sliders)
    {
        if (sp.slider.isVisible() && sp.slider.getBounds().contains (pos))
        {
            auto paramID = ParamIDs::bandParam (selectedBand, sp.suffix);
            MidiLearnHelper::showMidiLearnMenu (&sp.slider, midiLearn, paramID, sp.name);
            return;
        }
    }

    Component::mouseDown (e);
}

void BottomControlStrip::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    // Vertical gradient background
    juce::ColourGradient grad (ColourPalette::panelTop(), 0, bounds.getY(),
                               ColourPalette::controlBar(), 0, bounds.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRect (bounds);

    // Top edge bevel (raised ridge)
    g.setColour (ColourPalette::bevelDark());
    g.drawLine (0.0f, 0.5f, bounds.getRight(), 0.5f, 1.0f);
    g.setColour (ColourPalette::bevelLight());
    g.drawLine (0.0f, 1.5f, bounds.getRight(), 1.5f, 1.0f);

    // Horizontal separator between band controls (top) and global toolbar (bottom)
    float sepY = bounds.getBottom() - 30.0f;
    g.setColour (ColourPalette::bevelDark());
    g.drawLine (4.0f, sepY, bounds.getRight() - 4.0f, sepY, 1.0f);
    g.setColour (ColourPalette::bevelLight());
    g.drawLine (4.0f, sepY + 1.0f, bounds.getRight() - 4.0f, sepY + 1.0f, 1.0f);

    if (selectedBand < 0)
    {
        // Show help text when no band selected (band controls zone only)
        auto bandZone = getLocalBounds().withBottom ((int) sepY);
        g.setColour (ColourPalette::textDim());
        g.setFont (pfs::Fonts::getBody (12.0f));
        g.drawText ("Click to add band  |  Drag to adjust  |  Scroll for Q  |  Press ? on the graph for all shortcuts",
                     bandZone, juce::Justification::centred, false);
    }
    else
    {
        // Band colour indicator with glow halo
        auto colour = ColourPalette::bandColour (selectedBand);
        float dotX = bandLabel.getBounds().getCentreX();
        float dotY = (sepY - bounds.getY()) * 0.5f;

        // Glow
        g.setColour (colour.withAlpha (0.15f));
        g.fillEllipse (dotX - 10.0f, dotY - 10.0f, 20.0f, 20.0f);

        // Dot
        g.setColour (colour);
        g.fillEllipse (dotX - 5.0f, dotY - 5.0f, 10.0f, 10.0f);
    }

    // MIDI learn active indicator border
    if (processor.getMidiLearnManager().isLearning())
    {
        g.setColour (juce::Colour (0xff66ccff).withAlpha (0.6f));
        g.drawRect (getLocalBounds().toFloat(), 2.0f);
    }
}

void BottomControlStrip::showAnalyzerMenu()
{
    auto& view = processor.getAnalyzerView();
    auto& apvts = processor.getAPVTS();
    juce::PopupMenu menu, range, resolution, speed, tilt;
    for (auto* m : { &menu, &range, &resolution, &speed, &tilt })
        m->setLookAndFeel (&getLookAndFeel());

    // Each choice is saved with the session, so the host has to know
    const auto choose = [this] (auto& setting, auto value)
    {
        return [this, &setting, value] { setting = value; processor.sessionStateChanged(); };
    };
    const auto setParameter = [&apvts] (const char* id, float value)
    {
        return [param = apvts.getParameter (id), value]
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 (value));
            param->endChangeGesture();
        };
    };

    menu.addItem ("Before the EQ", true, view.showPre, choose (view.showPre, ! view.showPre));
    menu.addItem ("After the EQ", true, view.showPost, choose (view.showPost, ! view.showPost));
    menu.addItem ("External sidechain", true, view.showSidechain, choose (view.showSidechain, ! view.showSidechain));
    menu.addSeparator();

    for (int dB : { 60, 90, 120 })
        range.addItem (juce::String (dB) + " dB", true, view.range == dB, choose (view.range, dB));
    menu.addSubMenu ("Range", range);

    const int currentResolution = (int) apvts.getRawParameterValue (ParamIDs::kAnalyzerRes)->load();
    const char* const resolutions[] = { "Low (fast)", "Medium", "High", "Maximum (slow)" };
    for (int i = 0; i < 4; ++i)
        resolution.addItem (resolutions[i], true, currentResolution == i, setParameter (ParamIDs::kAnalyzerRes, (float) i));
    menu.addSubMenu ("Resolution", resolution);

    const float currentSpeed = apvts.getRawParameterValue (ParamIDs::kAnalyzerSpd)->load();
    const std::pair<const char*, float> speeds[] = { { "Very slow", 0.93f }, { "Slow", 0.85f }, { "Medium", Constants::kDefaultAnalyzerSmoothing },
                                                     { "Fast", 0.5f }, { "Very fast", 0.2f } };
    for (const auto& [name, value] : speeds)
        speed.addItem (name, true, std::abs (currentSpeed - value) < 0.006f, setParameter (ParamIDs::kAnalyzerSpd, value));
    menu.addSubMenu ("Speed", speed);

    for (float dB : { 0.0f, 1.5f, 3.0f, 4.5f, 6.0f })
        tilt.addItem (pfs::ValueText::fixed (dB, 1) + " dB/oct", true, std::abs (view.tilt - dB) < 0.01f, choose (view.tilt, dB));
    menu.addSubMenu ("Tilt", tilt);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (analyzerMenuButton).withDeletionCheck (*this));
}

void BottomControlStrip::resized()
{
    auto bounds = getLocalBounds().reduced (8, 2);

    // --- Bottom row: global toolbar (full width, fixed 26px) ---
    auto toolbarRow = bounds.removeFromBottom (26);
    bounds.removeFromBottom (4); // gap between rows

    // Centre the toolbar controls within the full-width row
    int totalToolW = 100 + 2 + 70 + 2 + 85 + 2 + 26  // selectors + phase
                   + 12                                   // gap
                   + 56 + 18 + 2 + 26 + 2 + 52 + 2 + 56 + 2 + 38 + 2 + 26 + 2 + 48 + 2 + 36; // buttons + MIDI Map
    auto tb = toolbarRow.withSizeKeepingCentre (juce::jmin (totalToolW, toolbarRow.getWidth()),
                                                 toolbarRow.getHeight());

    // Left group: selectors
    auto pmArea = tb.removeFromLeft (100);
    processModeSelector.setBounds (pmArea.withHeight (22).withCentre (pmArea.getCentre()));
    tb.removeFromLeft (2);
    auto lpArea = tb.removeFromLeft (70);
    lpQualitySelector.setBounds (lpArea.withHeight (22).withCentre (lpArea.getCentre()));
    oversamplingSelector.setBounds (lpQualitySelector.getBounds());
    tb.removeFromLeft (2);
    auto charArea = tb.removeFromLeft (85);
    characterSelector.setBounds (charArea.withHeight (22).withCentre (charArea.getCentre()));
    tb.removeFromLeft (2);
    auto phaseArea = tb.removeFromLeft (26);
    phaseInvertButton.setBounds (phaseArea.withHeight (22).withCentre (phaseArea.getCentre()));

    tb.removeFromLeft (12); // gap between groups

    // Right group: buttons
    auto analyzerArea = tb.removeFromLeft (56);
    analyzerButton.setBounds (analyzerArea.withHeight (22).withCentre (analyzerArea.getCentre()));
    auto analyzerMenuArea = tb.removeFromLeft (18);
    analyzerMenuButton.setBounds (analyzerMenuArea.withHeight (22).withCentre (analyzerMenuArea.getCentre()));
    tb.removeFromLeft (2);
    auto freezeArea = tb.removeFromLeft (26);
    freezeButton.setBounds (freezeArea.withHeight (22).withCentre (freezeArea.getCentre()));
    tb.removeFromLeft (2);
    auto allArea = tb.removeFromLeft (52);
    allEqsButton.setBounds (allArea.withHeight (22).withCentre (allArea.getCentre()));
    tb.removeFromLeft (2);
    auto clashArea = tb.removeFromLeft (56);
    clashButton.setBounds (clashArea.withHeight (22).withCentre (clashArea.getCentre()));
    tb.removeFromLeft (2);
    auto matchArea = tb.removeFromLeft (38);
    matchButton.setBounds (matchArea.withHeight (22).withCentre (matchArea.getCentre()));
    tb.removeFromLeft (2);
    auto sketchArea = tb.removeFromLeft (26);
    sketchButton.setBounds (sketchArea.withHeight (22).withCentre (sketchArea.getCentre()));
    tb.removeFromLeft (2);
    auto midiArea = tb.removeFromLeft (48);
    midiPCButton.setBounds (midiArea.withHeight (22).withCentre (midiArea.getCentre()));
    tb.removeFromLeft (2);
    auto midiMapArea = tb.removeFromLeft (36);
    midiMapButton.setBounds (midiMapArea.withHeight (22).withCentre (midiMapArea.getCentre()));

    // --- Top row: band controls (centred) ---
    // In small windows the controls move together
    const bool narrow = getWidth() < 1040, smallest = getWidth() < 890;
    const int knobSize = narrow ? 44 : 50;
    const int knobAreaWidth = narrow ? 50 : 66;
    const int dynKnobSize = narrow ? 34 : 38;
    const int dynAreaWidth = smallest ? 38 : narrow ? 44 : 52;
    const int buttonWidth = narrow ? 40 : 52;
    const int dynButtonWidth = narrow ? 46 : 52;
    const int typeWidth = smallest ? 66 : 84;
    const int slopeWidth = smallest ? 66 : 76;
    const int gap = narrow ? 3 : 7;

    const int totalBandW = 30 + 4                       // band number
                         + typeWidth + gap                     // type
                         + 3 * knobAreaWidth + 8 + gap  // freq, gain, Q
                         + slopeWidth + gap                     // slope
                         + 62 + 4                       // stereo
                         + 32 + gap                     // solo, bypass
                         + dynButtonWidth + 4           // dynamic, spectral
                         + 4 * dynAreaWidth + 6 + 4     // threshold, range, attack, release
                         + buttonWidth + 4              // auto, sidechain
                         + buttonWidth + 4 + 2 * dynAreaWidth;  // trigger or density

    auto bc = bounds.withSizeKeepingCentre (juce::jmin (totalBandW, bounds.getWidth()),
                                             bounds.getHeight());

    // Two buttons on top of each other
    auto stack = [] (juce::Rectangle<int> area, juce::Component& top, juce::Component& bottom)
    {
        area = area.withSizeKeepingCentre (area.getWidth(), 48);
        top.setBounds (area.removeFromTop (22));
        bottom.setBounds (area.removeFromBottom (22));
    };

    // Band indicator area
    auto bandArea = bc.removeFromLeft (30);
    bandLabel.setBounds (bandArea.removeFromBottom (20));

    bc.removeFromLeft (4); // spacing

    // Type selector
    auto typeArea = bc.removeFromLeft (typeWidth);
    typeTitleLabel.setBounds (typeArea.removeFromTop (14));
    typeSelector.setBounds (typeArea.withHeight (24).withCentre (typeArea.getCentre()));

    bc.removeFromLeft (gap);

    // Frequency knob
    auto freqArea = bc.removeFromLeft (knobAreaWidth);
    freqTitleLabel.setBounds (freqArea.removeFromTop (14));
    auto freqValArea = freqArea.removeFromBottom (14);
    freqSlider.setBounds (freqArea.withSizeKeepingCentre (knobSize, knobSize));
    freqLabel.setBounds (freqValArea);

    bc.removeFromLeft (4);

    // Gain knob
    auto gainArea = bc.removeFromLeft (knobAreaWidth);
    gainTitleLabel.setBounds (gainArea.removeFromTop (14));
    auto gainValArea = gainArea.removeFromBottom (14);
    gainSlider.setBounds (gainArea.withSizeKeepingCentre (knobSize, knobSize));
    gainLabel.setBounds (gainValArea);

    bc.removeFromLeft (4);

    // Q knob
    auto qArea = bc.removeFromLeft (knobAreaWidth);
    qTitleLabel.setBounds (qArea.removeFromTop (14));
    auto qValArea = qArea.removeFromBottom (14);
    qSlider.setBounds (qArea.withSizeKeepingCentre (knobSize, knobSize));
    qLabel.setBounds (qValArea);

    bc.removeFromLeft (gap);

    // Slope selector
    auto slopeArea = bc.removeFromLeft (slopeWidth);
    slopeTitleLabel.setBounds (slopeArea.removeFromTop (14));
    slopeSelector.setBounds (slopeArea.withHeight (24).withCentre (slopeArea.getCentre()));

    bc.removeFromLeft (gap);

    // Stereo selector
    auto stereoArea = bc.removeFromLeft (62);
    stereoTitleLabel.setBounds (stereoArea.removeFromTop (14));
    stereoSelector.setBounds (stereoArea.withHeight (24).withCentre (stereoArea.getCentre()));

    bc.removeFromLeft (4);

    stack (bc.removeFromLeft (32), soloButton, bypassButton);
    bc.removeFromLeft (gap);
    stack (bc.removeFromLeft (dynButtonWidth), dynEnableButton, spectralButton);
    bc.removeFromLeft (4);

    // Threshold knob
    auto threshArea = bc.removeFromLeft (dynAreaWidth);
    dynThreshTitleLabel.setBounds (threshArea.removeFromTop (12));
    auto threshVal = threshArea.removeFromBottom (14);
    dynThreshSlider.setBounds (threshArea.withSizeKeepingCentre (dynKnobSize, dynKnobSize));
    dynThreshLabel.setBounds (threshVal);

    bc.removeFromLeft (2);

    // Range knob
    auto rangeArea = bc.removeFromLeft (dynAreaWidth);
    dynRangeTitleLabel.setBounds (rangeArea.removeFromTop (12));
    auto rangeVal = rangeArea.removeFromBottom (14);
    dynRangeSlider.setBounds (rangeArea.withSizeKeepingCentre (dynKnobSize, dynKnobSize));
    dynRangeLabel.setBounds (rangeVal);

    bc.removeFromLeft (2);

    // Attack knob
    auto attackArea = bc.removeFromLeft (dynAreaWidth);
    dynAttackTitleLabel.setBounds (attackArea.removeFromTop (12));
    auto attackVal = attackArea.removeFromBottom (14);
    dynAttackSlider.setBounds (attackArea.withSizeKeepingCentre (dynKnobSize, dynKnobSize));
    dynAttackLabel.setBounds (attackVal);

    bc.removeFromLeft (2);

    // Release knob
    auto releaseArea = bc.removeFromLeft (dynAreaWidth);
    dynReleaseTitleLabel.setBounds (releaseArea.removeFromTop (12));
    auto releaseVal = releaseArea.removeFromBottom (14);
    dynReleaseSlider.setBounds (releaseArea.withSizeKeepingCentre (dynKnobSize, dynKnobSize));
    dynReleaseLabel.setBounds (releaseVal);

    bc.removeFromLeft (4);
    stack (bc.removeFromLeft (buttonWidth), autoThresholdButton, sidechainButton);
    bc.removeFromLeft (4);

    // Trigger range, or density and tilt of a spectral band
    const auto modeButton = bc.removeFromLeft (buttonWidth);
    triggerButton.setBounds (modeButton.withSizeKeepingCentre (buttonWidth, 22));
    spectralTiltButton.setBounds (triggerButton.getBounds());
    bc.removeFromLeft (4);

    auto placeKnob = [dynKnobSize] (juce::Rectangle<int> area, juce::Label& title, juce::Slider& knob, juce::Label& value)
    {
        title.setBounds (area.removeFromTop (12));
        value.setBounds (area.removeFromBottom (14).expanded (3, 0));
        knob.setBounds (area.withSizeKeepingCentre (dynKnobSize, dynKnobSize));
    };
    const auto first = bc.removeFromLeft (dynAreaWidth), second = bc.removeFromLeft (dynAreaWidth);
    placeKnob (first, triggerLowTitleLabel, triggerLowSlider, triggerLowLabel);
    placeKnob (second, triggerHighTitleLabel, triggerHighSlider, triggerHighLabel);
    placeKnob (first, densityTitleLabel, densitySlider, densityLabel);
}
