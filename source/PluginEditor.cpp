/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "PluginEditor.h"
#include "utils/Constants.h"
#include "utils/MathUtils.h"
#include "parameters/ParameterIDs.h"
#include "ui/LookAndFeel/ColourPalette.h"

#include <cstdlib>

namespace
{
    // How long to wait for the GL renderer to become usable before giving up
    // and painting in software instead.
    constexpr int kGLProbeIntervalMs = 250;
    constexpr int kGLProbeMaxAttempts = 8;   // ~2 seconds

    constexpr int kMinWidth = 825, kMinHeight = 495;

    /** Returns true unless the user has opted in to OpenGL rendering with
     *  ADVANCED_EQ_ENABLE_OPENGL=1 (any value other than "0"). */
    bool openGLDisabledByEnvironment()
    {
        // Software painting is the default: on macOS, JUCE's OpenGL path cost
        // the EQ window 55% of a core vs 40% for software at the same rate.
        // ADVANCED_EQ_ENABLE_OPENGL=1 opts back in to the GL renderer.
        if (const char* raw = std::getenv ("ADVANCED_EQ_ENABLE_OPENGL"))
            return juce::String (raw).trim() == "0";

        return true;
    }
}

AdvancedEQEditor::AdvancedEQEditor (AdvancedEQProcessor& p)
    : ScaledEditor (p),
      processorRef (p),
      headerToolbar (p),
      clashMonitor (p.getTrackLink()),
      curveDisplay (p, clashMonitor),
      controlStrip (p),
      levelMeter (p),
      matchPanel (p, clashMonitor),
      presetBrowser (p.getPresetManager()),
      clashPanel (p.getTrackLink(), clashMonitor, ColourPalette::clashColours()),
      allEqsPanel (p, clashMonitor),
      midiMappingsPanel (p.getMidiLearnManager())
{
    // Read first: laying out writes the size back
    const juce::Point<int> saved (processorRef.windowSize.width, processorRef.windowSize.height);

    processorRef.editorOpened();
    setLookAndFeel (&lookAndFeel);

    content.addAndMakeVisible (headerToolbar);
    content.addAndMakeVisible (curveDisplay);
    content.addAndMakeVisible (controlStrip);
    content.addAndMakeVisible (levelMeter);

    // Wire band selection callback to bottom control strip
    curveDisplay.onBandSelected = [this] (int band)
    {
        controlStrip.setSelectedBand (band);
    };

    // Wire freeze toggle (bottom control strip)
    controlStrip.onFreezeToggled = [this] (bool frozen)
    {
        curveDisplay.setAnalyzerFrozen (frozen);
    };

    // Wire match button (bottom control strip)
    controlStrip.onMatchClicked = [this]
    {
        showMatchPanel (! matchPanel.isVisible());
    };
    matchPanel.onClose = [this] { showMatchPanel (false); };

    // Sketch mode toggle (bottom control strip)
    controlStrip.onSketchToggled = [this] (bool active)
    {
        curveDisplay.setSketchMode (active);
    };

    // Preset name click - toggle browser panel
    headerToolbar.onPresetNameClicked = [this]
    {
        presetBrowser.setVisible (! presetBrowser.isVisible());
    };
    onPresetFiles = [this] (const juce::StringArray& files)
    {
        presetBrowser.setVisible (true);
        presetBrowser.importFiles (files);
    };

    headerToolbar.onViewClicked = [this] (juce::Component& button) { showViewMenu (button); };

    // Match panel (initially hidden, overlaid on curve display)
    content.addChildComponent (matchPanel);

    // Preset browser panel (initially hidden)
    content.addChildComponent (presetBrowser);

    // Track clash panel (initially hidden)
    content.addChildComponent (clashPanel);
    curveDisplay.getSelectedClash = [this] { return clashPanel.getSelected(); };
    controlStrip.onClashClicked = [this] { showClashPanel (! clashPanel.isVisible()); };
    clashPanel.onClose = [this] { showClashPanel (false); };
    clashPanel.onStateChanged = [this] { processorRef.sessionStateChanged(); };
    clashPanel.onOwnCut = [this] (const pfs::link::CutRequest& cut)
    {
        const int band = processorRef.addCut (cut);
        curveDisplay.selectBand (band);
        return band >= 0;
    };
    clashPanel.onDuck = [this] (const pfs::link::CutRequest& cut, float otherLevelDb)
    {
        const int band = processorRef.addDuck (cut, otherLevelDb);
        curveDisplay.selectBand (band);
        return band >= 0;
    };

    // All EQs of the session, in place of the graph
    content.addChildComponent (allEqsPanel);
    controlStrip.onAllEqsClicked = [this] { showAllEqs (! allEqsPanel.isVisible()); };
    allEqsPanel.onClose = [this] { showAllEqs (false); };

    // MIDI mappings panel (initially hidden)
    content.addChildComponent (midiMappingsPanel);

    // Wire MIDI Map button in control strip
    controlStrip.onMidiMapClicked = [this]
    {
        midiMappingsPanel.setVisible (! midiMappingsPanel.isVisible());
    };

    // Help overlay (topmost child, transparent to mouse clicks — shows on hover)
    content.addAndMakeVisible (helpOverlay);

    // Register keyboard listener for undo/redo
    addKeyListener (this);

    setResizable (true, true);
    setContentLimits (kMinWidth, kMinHeight, 3840, 2160);
    setContentSize (saved.x > 0 ? saved.x : Constants::kDefaultEditorWidth, saved.y > 0 ? saved.y : Constants::kDefaultEditorHeight);
    if (processorRef.overview.open)
        showAllEqs (true);

    addAllPlugins (p.getTrackLink(), ColourPalette::clashColours(), headerToolbar.getAllButton(), headerToolbar, helpOverlay);

    // Software painting by default (cheaper on macOS); the OpenGL renderer is
    // kept as an opt-in with ADVANCED_EQ_ENABLE_OPENGL=1.
    if (openGLDisabledByEnvironment())
    {
        curveDisplay.setUseOpenGL (false);
    }
    else
    {
        curveDisplay.setGLTargetComponent (this);
        openGLContext.setRenderer (curveDisplay.getGLRenderer());
        openGLContext.setComponentPaintingEnabled (true);
        openGLContext.setContinuousRepainting (false);
        openGLContext.setMultisamplingEnabled (true);
        openGLContext.attachTo (*this);
        openGLActive = true;

        // Attaching does not guarantee the renderer will come up, so check back
        // shortly and fall back to software if it has not.
        startTimer (kGLProbeIntervalMs);
    }
}

void AdvancedEQEditor::timerCallback()
{
    auto* renderer = curveDisplay.getGLRenderer();

    if (renderer != nullptr && renderer->isReady())
    {
        stopTimer();   // GL is up; nothing to do
        return;
    }

    if (++glProbeAttempts >= kGLProbeMaxAttempts)
    {
        stopTimer();
        fallBackToSoftwareRendering();
    }
}

void AdvancedEQEditor::fallBackToSoftwareRendering()
{
    if (! openGLActive)
        return;

    openGLContext.detach();
    openGLActive = false;
    curveDisplay.setUseOpenGL (false);
    content.repaint();   // the editor background now has to cover the curve area again
}

AdvancedEQEditor::~AdvancedEQEditor()
{
    processorRef.editorClosed();
    stopTimer();

    if (openGLActive)
        openGLContext.detach();
    removeKeyListener (this);
    setLookAndFeel (nullptr);
}

void AdvancedEQEditor::paintContent (juce::Graphics& g)
{
    // With OpenGL active, JUCE composites this component tree *on top of*
    // the GL frame. An opaque fill over the curve area would hide everything
    // the GL renderer draws there (grid, EQ curves and the spectrum
    // analyser), so leave that region transparent while GL is in use.
    if (openGLActive && curveDisplay.isUsingOpenGL())
        g.excludeClipRegion (curveDisplay.getBounds());

    g.fillAll (ColourPalette::background());
}

void AdvancedEQEditor::layoutContent()
{
    processorRef.windowSize.width = getChosenSize().x;
    processorRef.windowSize.height = getChosenSize().y;

    auto bounds = content.getLocalBounds();

    headerToolbar.setBounds (bounds.removeFromTop (36));
    controlStrip.setBounds (bounds.removeFromBottom (120));

    // Level meter on the right edge
    levelMeter.setBounds (bounds.removeFromRight (20));

    // The clash panel takes its own space: the graph next to it stays whole
    if (clashPanel.isVisible())
        clashPanel.setBounds (bounds.removeFromRight (pfs::ClashPanel::kWidth));

    curveDisplay.setBounds (bounds);
    allEqsPanel.setBounds (bounds);

    // Match panel: low on the graph, where it hides little of the curve
    matchPanel.setBounds (curveDisplay.getBounds().withTrimmedBottom (26).removeFromBottom (EQMatchPanel::kHeight)
                              .withSizeKeepingCentre (EQMatchPanel::kWidth, EQMatchPanel::kHeight));

    // Preset browser panel (right overlay on curve display)
    auto curveBoundsForBrowser = curveDisplay.getBounds();
    presetBrowser.setBounds (curveBoundsForBrowser.getRight() - 350,
                              curveBoundsForBrowser.getY(),
                              350, curveBoundsForBrowser.getHeight());

    // MIDI mappings panel (left overlay on curve display)
    midiMappingsPanel.setBounds (curveBoundsForBrowser.getX(),
                                  curveBoundsForBrowser.getY(),
                                  300, curveBoundsForBrowser.getHeight());

    // Help overlay covers entire editor, always on top
    helpOverlay.setBounds (content.getLocalBounds());
    helpOverlay.toFront (false);
}

void AdvancedEQEditor::showClashPanel (bool show)
{
    // Opening it also shows the other tracks on the graph
    if (show && ! clashPanel.isVisible())
        processorRef.getTrackLink().setShownOnGraph (true);
    clashPanel.setVisible (show);
    controlStrip.setClashPanelOpen (show);
    layoutContent();
}

void AdvancedEQEditor::showMatchPanel (bool show)
{
    if (show)
        showAllEqs (false);     // the match is drawn on the graph
    matchPanel.setVisible (show);
    controlStrip.setMatchPanelOpen (show);
}

void AdvancedEQEditor::showAllEqs (bool show)
{
    if (show)
        showMatchPanel (false);
    processorRef.overview.open = show;
    allEqsPanel.setVisible (show);
    curveDisplay.setVisible (! show);
    controlStrip.setAllEqsOpen (show);
}

bool AdvancedEQEditor::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    auto commandKey = juce::ModifierKeys::commandModifier;

    // Cmd+Z = Undo
    if (key == juce::KeyPress ('z', commandKey, 0))
    {
        if (! (allEqsPanel.isVisible() && allEqsPanel.undoUnderMouse (false)))
            processorRef.getUndoManager().undo();
        return true;
    }

    // Cmd+Shift+Z = Redo
    if (key == juce::KeyPress ('z', commandKey | juce::ModifierKeys::shiftModifier, 0))
    {
        if (! (allEqsPanel.isVisible() && allEqsPanel.undoUnderMouse (true)))
            processorRef.getUndoManager().redo();
        return true;
    }

    if (key == juce::KeyPress ('c', commandKey, 0))
    {
        if (allEqsPanel.isVisible())
            allEqsPanel.copyUnderMouse();
        else
            curveDisplay.copySelectedBands();
        return true;
    }

    if (key == juce::KeyPress ('v', commandKey, 0))
    {
        if (allEqsPanel.isVisible())
            allEqsPanel.pasteUnderMouse();
        else
            curveDisplay.pasteBands();
        return true;
    }

    // F11 = Toggle fullscreen
    if (key == juce::KeyPress (juce::KeyPress::F11Key))
    {
        toggleFullScreen();
        return true;
    }

    // Escape = Exit fullscreen
    if (key == juce::KeyPress (juce::KeyPress::escapeKey) && isFullScreen)
    {
        toggleFullScreen();
        return true;
    }

    return false;
}

void AdvancedEQEditor::toggleFullScreen()
{
    if (isFullScreen)
    {
        sizePicked (previousSize.x, previousSize.y);
        return;
    }
    previousSize = getChosenSize();
    fillScreen();
    isFullScreen = true;
}

void AdvancedEQEditor::sizePicked (int width, int height)
{
    isFullScreen = false;
    setContentSize (width, height);
}

void AdvancedEQEditor::showViewMenu (juce::Component& button)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    addViewItems (menu, { { "Mini", kMinWidth, kMinHeight },
                          { "Small", 935, 561 },
                          { "Medium", Constants::kDefaultEditorWidth, Constants::kDefaultEditorHeight },
                          { "Large", 1320, 792 },
                          { "Extra large", 1650, 990 } });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button).withDeletionCheck (*this));
}
