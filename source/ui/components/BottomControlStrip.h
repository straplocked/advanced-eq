/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../../PluginProcessor.h"
#include "../../parameters/ParameterIDs.h"
#include "../../dsp/FilterTypes.h"
#include "../LookAndFeel/ColourPalette.h"
#include "SlopeControl.h"

class BottomControlStrip : public juce::Component,
                           public juce::Timer
{
public:
    explicit BottomControlStrip (AdvancedEQProcessor& processor);
    ~BottomControlStrip() override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void timerCallback() override;
    void mouseDown (const juce::MouseEvent& e) override;

    void setSelectedBand (int bandIndex);
    int getSelectedBand() const { return selectedBand; }

    // Global tool callbacks (moved from HeaderToolbar)
    std::function<void (bool)> onFreezeToggled;
    std::function<void()> onMatchClicked;
    std::function<void()> onClashClicked;
    std::function<void()> onAllEqsClicked;
    void setAllEqsOpen (bool open) { allEqsButton.setToggleState (open, juce::dontSendNotification); }
    void setMatchPanelOpen (bool open) { matchButton.setToggleState (open, juce::dontSendNotification); }
    void setClashPanelOpen (bool open) { clashButton.setToggleState (open, juce::dontSendNotification); }
    std::function<void (bool)> onSketchToggled;

private:
    AdvancedEQProcessor& processor;
    int selectedBand = -1;

    // Band indicator
    juce::Label bandLabel;

    // Selectors
    juce::ComboBox typeSelector;
    SlopeControl slopeSelector;
    juce::ComboBox stereoSelector;

    // Rotary knobs
    juce::Slider freqSlider;
    juce::Slider gainSlider;
    juce::Slider qSlider;

    // Value labels under knobs
    juce::Label freqLabel;
    juce::Label gainLabel;
    juce::Label qLabel;

    // Dynamic EQ controls
    juce::TextButton dynEnableButton { "Dyn" };
    juce::TextButton soloButton { "S" };
    juce::TextButton bypassButton { "Byp" };
    juce::TextButton spectralButton { "Spectral" };
    juce::TextButton autoThresholdButton { "Auto" };
    juce::TextButton sidechainButton { "Ext SC" };

    // The last part of the dynamics section: what triggers the band, or how
    // fine the spectral mode works
    juce::TextButton triggerButton { "Trigger" };
    juce::TextButton spectralTiltButton { "Tilt" };
    juce::Slider triggerLowSlider, triggerHighSlider, densitySlider;
    juce::Label triggerLowLabel, triggerHighLabel, densityLabel;
    juce::Label triggerLowTitleLabel, triggerHighTitleLabel, densityTitleLabel;
    juce::Slider dynThreshSlider;
    juce::Slider dynRangeSlider;
    juce::Slider dynAttackSlider;
    juce::Slider dynReleaseSlider;
    juce::Label dynThreshLabel;
    juce::Label dynRangeLabel;
    juce::Label dynAttackLabel;
    juce::Label dynReleaseLabel;

    // Title labels (shown above knobs/selectors when a band is selected)
    juce::Label typeTitleLabel, slopeTitleLabel, stereoTitleLabel;
    juce::Label freqTitleLabel, gainTitleLabel, qTitleLabel;
    juce::Label dynThreshTitleLabel, dynRangeTitleLabel, dynAttackTitleLabel, dynReleaseTitleLabel;

    // --- Global tools (right zone) ---
    juce::TextButton phaseInvertButton { juce::String::charToString (0x00D8) };
    juce::ComboBox characterSelector;
    juce::TextButton analyzerButton { "Analyzer" };
    juce::TextButton analyzerMenuButton { juce::String::charToString (0x25BE) };  // ▾
    juce::TextButton freezeButton { juce::String::charToString (0x2744) };  // ❄
    juce::TextButton matchButton { "Match" };
    juce::TextButton clashButton { "Clashes" };
    juce::TextButton allEqsButton { "All EQs" };
    juce::TextButton sketchButton { juce::String::charToString (0x270E) }; // ✎
    juce::TextButton midiPCButton { "MIDI PC" };
    juce::ComboBox processModeSelector;
    juce::ComboBox lpQualitySelector;
    juce::ComboBox oversamplingSelector;    // takes the place of the resolution without linear phase

    // Global tool attachments
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> phaseInvertAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> characterAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> analyzerAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> processModeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> lpQualityAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> oversamplingAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> midiPCAttachment;

    // Attachments to the selected band; empty without one
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> bandComboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> bandSliderAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> bandButtonAttachments;

    // MIDI Learn visual feedback
    bool wasLearning = false;

    // MIDI Map panel toggle
    juce::TextButton midiMapButton { "MIDI" };

    void showAnalyzerMenu();
    void updateAttachments();
    void clearAttachments();

    /** Shows, hides and dims what depends on the settings of the band. */
    void updateDependentControls();
    void updateValueLabels();
    void setControlsVisible (bool visible);

public:
    std::function<void()> onMidiMapClicked;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BottomControlStrip)
};
