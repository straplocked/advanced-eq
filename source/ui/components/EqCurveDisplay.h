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

/**
 * @file EqCurveDisplay.h
 * @brief Interactive parametric EQ curve display with spectrum analyzer overlay.
 */

#include <juce_gui_basics/juce_gui_basics.h>
#include "../../PluginProcessor.h"
#include "../../utils/Constants.h"
#include "../../utils/MathUtils.h"
#include "../../dsp/FilterTypes.h"
#include "../../dsp/SVFFilter.h"
#include "../../dsp/CascadedFilter.h"
#include "../../analyzer/SpectrumAnalyzer.h"
#include <pfs_core/pfs_core.h>
#include "../LookAndFeel/ColourPalette.h"
#include "CurveDisplayRenderer.h"
#include "GraphGestures.h"

/**
 * @class EqCurveDisplay
 * @brief Main visual component for the parametric EQ curve editor.
 *
 * Renders per-band EQ curves, a composite magnitude response, and a real-time
 * spectrum analyzer overlay (pre- and post-EQ). Handles all mouse interaction
 * for creating, selecting, and editing EQ bands.
 *
 * **Interaction model** (full table in GraphGestures.h; press ? in the
 * display for the in-plugin cheat sheet):
 * - Drag a dot: frequency + gain of every selected band (Cmd: Q, Alt: lock
 *   axis, Shift: fine)
 * - Wheel over a dot: Q (cut filters: slope; Cmd: gain; Alt: dynamic range)
 * - Click / Cmd-click / Shift-click a dot: select / add / select range
 * - Double-click a dot: type exact frequency, gain and Q
 * - Click empty space: new band when nothing is selected, otherwise deselect;
 *   double-click or Cmd-click always creates (Alt: dynamic band)
 * - Drag empty space with a selection: rubber-band select
 * - Keys: arrows nudge, Delete removes, Cmd+A selects all, Esc deselects
 * - Right-click: context menu (bypass, delete, set type/slope/stereo, reset)
 *
 * @see ProcessingChain, BottomControlStrip
 */
class EqCurveDisplay : public juce::Component,
                       public juce::Timer
{
public:
    /** @brief Constructs the curve display, referencing the processor for parameter and DSP access.
     *  @param processor The audio processor that owns the APVTS and processing chain.
     *  @param clashMonitor The other tracks, drawn behind the curves when switched on.
     */
    EqCurveDisplay (AdvancedEQProcessor& processor, pfs::ClashMonitor& clashMonitor);
    ~EqCurveDisplay() override = default;

    /** @brief Paints the grid, band curves, composite response, spectrum, handles, and tooltip. */
    void paint (juce::Graphics& g) override;

    /** @brief Recalculates coordinate mapping and pre-computes frequency points on resize. */
    void resized() override;

    /** @brief Timer-driven UI refresh: updates curves and spectrum data at the configured rate. */
    void timerCallback() override;

    // Mouse interaction
    /** @brief Handles band selection, creation, and right-click context menus.
     *  @param e The mouse event with position and modifier information.
     */
    void mouseDown (const juce::MouseEvent& e) override;

    /** @brief Drags the selected band handle to adjust frequency and gain.
     *  @param e The mouse event with current drag position.
     */
    void mouseDrag (const juce::MouseEvent& e) override;

    /** @brief Ends a band drag operation.
     *  @param e The mouse event at release position.
     */
    void mouseUp (const juce::MouseEvent& e) override;

    /** @brief Updates hover state and preview curve as the mouse moves.
     *  @param e The mouse event with current cursor position.
     */
    void mouseMove (const juce::MouseEvent& e) override;

    /** @brief Deactivates the band under the cursor on double-click.
     *  @param e The mouse event at the double-click position.
     */
    void mouseDoubleClick (const juce::MouseEvent& e) override;

    /** @brief Adjusts Q factor of the hovered or selected band via mouse wheel.
     *  @param e     The mouse event with cursor position.
     *  @param wheel The scroll delta information.
     */
    void mouseWheelMove (const juce::MouseEvent& e,
                         const juce::MouseWheelDetails& wheel) override;

    /** @brief Clears hover state when the mouse leaves the component.
     *  @param e The mouse event.
     */
    void mouseExit (const juce::MouseEvent& e) override;

    /** @brief Arrow-key nudges, Delete, Cmd+A, Esc and ? (shortcut sheet). */
    bool keyPressed (const juce::KeyPress& key) override;

    /** @brief Repaints the modifier hint line when Shift/Alt/Cmd change. */
    void modifierKeysChanged (const juce::ModifierKeys& mods) override;

    /** @brief True if the band is part of the multi-selection. */
    bool isBandSelected (int band) const
    {
        return band >= 0 && band < Constants::kMaxBands && selection[(size_t) band];
    }

    /** @brief Shows or hides the mouse/keyboard cheat sheet overlay. */
    void setShortcutHelpVisible (bool visible) { showShortcutHelp = visible; repaint(); }
    bool isShortcutHelpVisible() const { return showShortcutHelp; }

    /** @brief Returns the index of the currently selected band, or -1 if none.
     *  @return The selected band index.
     */
    int getSelectedBand() const { return selectedBand; }

    /** @brief Selects one band (ignored if negative) and tells the control strip. */
    void selectBand (int band)
    {
        if (band < 0)
            return;
        selectOnly (band);
        notifySelection();
    }

    /** @brief The clash picked in the side panel, or nullptr. */
    std::function<const pfs::ClashMonitor::Clash*()> getSelectedClash;

    /** @brief Returns the GL renderer for attachment to an OpenGLContext.
     *  @return Pointer to the CurveDisplayRenderer, or nullptr if not available.
     */
    CurveDisplayRenderer* getGLRenderer() { return glRenderer.get(); }

    /** @brief Sets the component the OpenGLContext is attached to (the editor).
     *  The GL viewport is computed relative to it on the message thread. */
    void setGLTargetComponent (juce::Component* target) { glTarget = target; }

    /** @brief Chooses between GPU and software rendering for this display.
     *
     *  The editor calls this with false when an OpenGL context could not be
     *  brought up, so the curve, grid and analyser still draw via paintSoftware().
     *
     *  @param shouldUseOpenGL True to render via OpenGL, false for software.
     */
    void setUseOpenGL (bool shouldUseOpenGL);

    /** @brief Returns true if this display is currently rendering via OpenGL. */
    bool isUsingOpenGL() const { return useOpenGL; }

    /** @brief Freezes or unfreezes the spectrum analyzer display.
     *  @param frozen True to freeze the analyzer, false to resume real-time updates.
     */
    void setAnalyzerFrozen (bool frozen) { analyzerFrozen = frozen; updateFreezeState(); }

    /** @brief Returns whether the spectrum analyzer is currently frozen.
     *  @return True if frozen, false otherwise.
     */
    bool isAnalyzerFrozen() const { return analyzerFrozen; }

    /** @brief Callback invoked when the selected band changes.
     *
     * The parameter is the new band index, or -1 if selection is cleared.
     */
    std::function<void (int)> onBandSelected;

    // Public accessors for editor keyboard shortcuts / toolbar
    void copySelectedBands();
    void pasteBands();
    void setSketchMode (bool active) { sketchMode = active; }

private:
    AdvancedEQProcessor& processor;
    pfs::ClashMonitor& clashMonitor;
    void drawClashes (juce::Graphics& g);
    void drawSidechainSpectrum (juce::Graphics& g);
    void drawMatchTarget (juce::Graphics& g);
    bool isAnalyzerOn() const;
    void applyAnalyzerView();

    // Display range
    enum DisplayRange { dB3 = 0, dB6, dB12, dB30 };
    DisplayRange currentRange = dB30;
    float displayMinDB = -30.0f;
    float displayMaxDB = 30.0f;
    void setDisplayRange (DisplayRange range);
    void growRangeFor (float gainDb);

    // Zoom of the frequency axis
    GraphGestures::View view;
    bool isScaleDrag = false;
    GraphGestures::View viewAtDragStart;
    void setView (GraphGestures::View newView);
    bool isOnFrequencyScale (juce::Point<float> pos) const { return pos.y > (float) getHeight() - 18.0f; }
    float getGridStep() const;
    void drawRangeButtons (juce::Graphics& g);
    juce::Rectangle<float> getRangeButtonRect (int index) const;

    // Interaction state
    int selectedBand = -1;   // focused band (bottom strip, tooltip)
    int hoveredBand = -1;
    bool isDragging = false;

    // --- Multi-selection and gestures (see GraphGestures.h) ---
    std::array<bool, Constants::kMaxBands> selection {};
    void selectOnly (int band);
    void clearSelection();
    void setBandInSelection (int band, bool shouldBeSelected);
    void selectRangeTo (int band);
    void selectAllActive();
    int numSelected() const;
    void notifySelection();

    struct BandSnapshot { float freq = 1000.0f, gain = 0.0f, q = 1.0f; };
    std::array<BandSnapshot, Constants::kMaxBands> dragStart {};
    juce::Point<float> dragStartPos;
    GraphGestures::Mods dragMods;
    GraphGestures::Axis lockedAxis = GraphGestures::Axis::Free;
    bool dragMoved = false;
    bool gesturesOpen = false;
    int pressedBand = -1;
    bool pressedBandWasSelected = false;
    int bandCreatedOnPress = -1;
    float slopeWheelAccumulator = 0.0f;

    bool marqueeActive = false;
    bool marqueeAdditive = false;
    std::array<bool, Constants::kMaxBands> selectionBeforeMarquee {};
    juce::Rectangle<float> marqueeRect;

    static GraphGestures::Mods toMods (const juce::ModifierKeys& m)
    {
        return { m.isShiftDown(), m.isAltDown(), m.isCommandDown() };
    }
    BandEditor& bands() const { return processor.getBandEditor(); }
    float getParamValue (int band, const char* suffix) const { return bands().get (band, suffix); }
    void setParamValue (int band, const char* suffix, float value) { bands().set (band, suffix, value); }
    std::vector<int> getSelectedBands() const;
    void selectBands (const std::vector<int>& toSelect);

    /** Where a band's dot sits: at its gain times the gain scale. */
    juce::Point<float> getDotPosition (int band) const;
    float getGainScale() const;
    bool isOnCompositeCurve (juce::Point<float> pos) const;
    void snapshotSelection();
    void beginDragGestures();
    void endDragGestures();
    void applyDrag (juce::Point<float> offset, const GraphGestures::Mods& mods);
    void applyDotClick (GraphGestures::DotClick action);
    void deleteSelectedBands();
    int createBand (float freq, float gain, FilterType type, bool dynamic);
    void nudgeSelection (int dFreq, int dGain, int dQ, bool fine);

    // --- Value entry (double-click a dot) ---
    struct ValueEntryEditor : public juce::TextEditor
    {
        std::function<void (bool backwards)> onTab;
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k.getKeyCode() == juce::KeyPress::tabKey && onTab)
            {
                onTab (k.getModifiers().isShiftDown());
                return true;
            }
            return juce::TextEditor::keyPressed (k);
        }
    };
    std::unique_ptr<ValueEntryEditor> valueEditor;
    int valueEditBand = -1;
    int valueEditField = 0;   // 0 frequency, 1 gain, 2 Q
    void openValueEditor (int band, int field);
    bool commitValueEditor();
    void closeValueEditor (bool commit);

    // --- In-plugin shortcut help ---
    bool showShortcutHelp = false;
    juce::Rectangle<float> getHelpButtonRect() const;
    void drawInteractionOverlays (juce::Graphics& g);
    void drawHelpButton (juce::Graphics& g);
    void drawModifierHint (juce::Graphics& g);
    void drawShortcutSheet (juce::Graphics& g);

    // Hover preview
    bool showPreview = false;
    float previewMouseX = 0.0f;
    float previewMouseY = 0.0f;
    SVFFilter previewFilter;
    void drawPreviewCurve (juce::Graphics& g);

    // Pre-computed frequency points for curve rendering
    std::array<double, Constants::kCurveResolution> frequencyPoints {};
    std::array<double, Constants::kCurveResolution> compositeMagnitudes {};
    std::array<std::array<double, Constants::kCurveResolution>, Constants::kMaxBands> bandMagnitudes {};

    // UI-side filters for lag-free magnitude computation (bypasses DSP-layer smoothing)
    std::array<CascadedFilter, Constants::kMaxBands> uiFilters;

    // The curve of a band is only computed again when something changed
    struct CurveState
    {
        BandParameters params;
        float proportionalQ = 0.0f;
        double sampleRate = 0.0;
        GraphGestures::View view;
        bool valid = false;
    };
    std::array<CurveState, Constants::kMaxBands> curveStates;
    CascadedFilter movingFilter;    // a dynamic band as it is right now

    // Per-channel composite curves
    bool showPerChannelLR = false;
    bool showPerChannelMS = false;
    std::array<double, Constants::kCurveResolution> leftCompositeMagnitudes {};
    std::array<double, Constants::kCurveResolution> rightCompositeMagnitudes {};
    std::array<double, Constants::kCurveResolution> midCompositeMagnitudes {};
    std::array<double, Constants::kCurveResolution> sideCompositeMagnitudes {};

    // Coordinate mapping
    float frequencyToX (float freq) const;
    float xToFrequency (float x) const;
    float gainToY (float gainDB) const;
    float yToGain (float y) const;

    // Drawing helpers
    void drawGrid (juce::Graphics& g);
    void drawFrequencyLabels (juce::Graphics& g);
    void drawGainLabels (juce::Graphics& g);
    void drawBandCurves (juce::Graphics& g);
    void drawCompositeCurve (juce::Graphics& g);
    void drawPerChannelCompositeCurves (juce::Graphics& g);
    void drawBandHandles (juce::Graphics& g);
    void drawTooltip (juce::Graphics& g);

    // Interaction helpers
    int findBandAtPosition (juce::Point<float> pos) const;
    void showBandContextMenu (int band);
    void showEmptySpaceContextMenu (float freq, float gain);

    void updateCurves();

    // EQ Sketch (sketchMode set via public setSketchMode)
    bool sketchMode = false;
    bool isDrawingSketch = false;
    std::vector<juce::Point<float>> sketchPoints;
    void processSketch();
    void drawSketchPath (juce::Graphics& g);

    // Spectrum analyzers (pre and post EQ)
    SpectrumAnalyzer spectrumAnalyzerPre;
    SpectrumAnalyzer spectrumAnalyzerPost;
    SpectrumAnalyzer spectrumAnalyzerSidechain;
    bool analyzerFrozen = false;     // Freeze button
    bool spectrumGrabHeld = false;   // mouse held on empty space (hold-to-capture)
    void updateFreezeState();

    // House-style spectrum visuals (trails, peak hold, hold-to-capture labels)
    pfs::SpectrumVisualiser visualiserPre;
    pfs::SpectrumVisualiser visualiserPost;
    pfs::SpectrumVisualiser visualiserSidechain;
    int shownRange = 0;             // what the visualisers are set up for
    bool shownSidechain = false;
    pfs::SpectrumVisualiser::Style preStyle() const;
    pfs::SpectrumVisualiser::Style postStyle() const;
    float frequencyForDisplayPoint (int index) const;

    // OpenGL rendering
    std::unique_ptr<CurveDisplayRenderer> glRenderer;
    juce::Component::SafePointer<juce::Component> glTarget;
    bool useOpenGL = true;

    void prepareGLData();
    void paintSoftware (juce::Graphics& g);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqCurveDisplay)
};
