/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../../PluginProcessor.h"
#include "../../link/EqLink.h"
#include <juce_gui_basics/juce_gui_basics.h>

/**
 * All EQs of the session side by side, sorted by track, each with its curve,
 * its spectrum and where it clashes. Bands can be edited right there.
 */
class AllEqsPanel : public juce::Component,
                    private juce::Timer
{
public:
    AllEqsPanel (AdvancedEQProcessor& processor, pfs::ClashMonitor& monitor);
    ~AllEqsPanel() override;

    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    /** For the shortcuts of the editor: the EQ under the mouse. False if there is none. */
    bool copyUnderMouse();
    bool pasteUnderMouse();
    bool undoUnderMouse (bool redo);

    void copyEq (uint64_t instance);
    /** False if the clipboard holds no settings of this plugin. */
    bool pasteEq (uint64_t instance);

    void mouseMagnify (const juce::MouseEvent&, float scale) override;

    /** The card of an EQ, for tests. */
    juce::Component* findCard (uint64_t instance) const;
    int getNumVisibleCards() const;

private:
    class Card;

    void timerCallback() override { refresh(); }
    void refresh();
    void layOutCards();
    void setColumns (int columns);
    Card* findCardUnderMouse() const;
    void addPresetItems (juce::PopupMenu& menu, uint64_t instance);

    AdvancedEQProcessor& processor;
    pfs::ClashMonitor& monitor;
    EqLink::Session session;

    juce::Label title;
    juce::TextEditor filter;
    juce::TextButton fewer { "+" }, more { "-" }, closeButton { "X" };
    juce::Viewport viewport;
    juce::Component content;
    std::vector<std::unique_ptr<Card>> cards;      // in the order shown
    juce::String message;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AllEqsPanel)
};
