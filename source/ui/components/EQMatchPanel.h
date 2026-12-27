/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../../PluginProcessor.h"

/** The window of EqMatch: this track and the reference on top, then either the
    Match button or, once matched, the number of bands. */
class EQMatchPanel : public juce::Component,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
public:
    static constexpr int kWidth = 430, kHeight = 158;

    EQMatchPanel (AdvancedEQProcessor& processor, pfs::ClashMonitor& monitor);
    ~EQMatchPanel() override;

    std::function<void()> onClose;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropHighlight (true); }
    void fileDragExit (const juce::StringArray&) override            { setDropHighlight (false); }
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void refresh();
    void showSourceMenu();
    void chooseFile();
    void saveReference();
    void setDropHighlight (bool on) { dropHighlight = on; repaint(); }

    /** The track link's levels of the chosen track, or nullptr. */
    const pfs::ClashMonitor::Track* findChosenTrack() const;
    juce::String describe (const SpectrumAverager& average, bool active) const;
    juce::String getHint() const;

    AdvancedEQProcessor& processor;
    EqMatch& match;
    pfs::ClashMonitor& monitor;

    juce::TextButton listenButton { "Listen" }, restartButton { "Start over" };
    juce::TextButton sourceButton, recordButton { "Record" }, saveButton { "Save" };
    juce::TextButton matchButton { "Match" }, backButton { "Back" }, finishButton { "Finish" }, closeButton { "X" };
    juce::Slider detailSlider;
    juce::Label ownState, referenceState, hint;

    juce::String chosenTrack;           // by name: the monitor renumbers its tracks
    pfs::ClashMonitor::TrackId chosenTrackId = 0;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::uint32 lastTickMs = 0;
    double ownSilentFor = 0.0;
    bool dropHighlight = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EQMatchPanel)
};
