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

#include "EqCurveDisplay.h"
#include "../../parameters/ParameterIDs.h"
#include "../../utils/FrequencyUtils.h"
#include <pfs_core/pfs_core.h>

EqCurveDisplay::EqCurveDisplay (AdvancedEQProcessor& p, pfs::ClashMonitor& m)
    : processor (p), clashMonitor (m)
{
    spectrumAnalyzerPre.prepare (Constants::kCurveResolution);
    spectrumAnalyzerPost.prepare (Constants::kCurveResolution);
    spectrumAnalyzerSidechain.prepare (Constants::kCurveResolution);
    setView ({});
    applyAnalyzerView();
    previewFilter.prepare (44100.0);

    // Create GL renderer for hardware-accelerated curve display
    glRenderer = std::make_unique<CurveDisplayRenderer> (*this);

    setComponentID ("curve.display");
    setWantsKeyboardFocus (true);

    startTimerHz (Constants::kUITimerHz);
}

void EqCurveDisplay::setDisplayRange (DisplayRange range)
{
    currentRange = range;
    switch (range)
    {
        case dB3:  displayMinDB = -3.0f;  displayMaxDB = 3.0f;  break;
        case dB6:  displayMinDB = -6.0f;  displayMaxDB = 6.0f;  break;
        case dB12: displayMinDB = -12.0f; displayMaxDB = 12.0f; break;
        case dB30: displayMinDB = -30.0f; displayMaxDB = 30.0f; break;
    }
    repaint();
}

void EqCurveDisplay::growRangeFor (float gainDb)
{
    while (currentRange != dB30 && std::abs (gainDb) > displayMaxDB)
        setDisplayRange ((DisplayRange) (currentRange + 1));
}

void EqCurveDisplay::setView (GraphGestures::View newView)
{
    view = newView.limited();
    for (int i = 0; i < Constants::kCurveResolution; ++i)
        frequencyPoints[(size_t) i] = (double) MathUtils::normalizedToFrequency (
            view.fromScreen ((float) i / (float) (Constants::kCurveResolution - 1)));
    spectrumAnalyzerPre.setView (view.start, view.span);
    spectrumAnalyzerPost.setView (view.start, view.span);
    spectrumAnalyzerSidechain.setView (view.start, view.span);
    repaint();
}

float EqCurveDisplay::getGridStep() const
{
    switch (currentRange)
    {
        case dB3:  return 1.0f;
        case dB6:  return 2.0f;
        case dB12: return 3.0f;
        case dB30: return 6.0f;
    }
    return 6.0f;
}

juce::Rectangle<float> EqCurveDisplay::getRangeButtonRect (int index) const
{
    float btnW = 22.0f;
    float btnH = 16.0f;
    float spacing = 2.0f;
    float startX = (float) getWidth() - 4 * (btnW + spacing) - 4.0f;
    float startY = 6.0f;
    return { startX + index * (btnW + spacing), startY, btnW, btnH };
}

void EqCurveDisplay::drawRangeButtons (juce::Graphics& g)
{
    static const char* labels[] = { "3", "6", "12", "30" };
    static const DisplayRange ranges[] = { dB3, dB6, dB12, dB30 };

    g.setFont (pfs::Fonts::getBody (11.0f));
    for (int i = 0; i < 4; ++i)
    {
        auto rect = getRangeButtonRect (i);
        bool isActive = (currentRange == ranges[i]);

        // Gradient fill — active = accent, inactive = inset
        if (isActive)
        {
            juce::ColourGradient grad (ColourPalette::compositeCurve().withAlpha (0.35f), 0, rect.getY(),
                                       ColourPalette::compositeCurve().withAlpha (0.15f), 0, rect.getBottom(), false);
            g.setGradientFill (grad);
        }
        else
        {
            juce::ColourGradient grad (ColourPalette::knobBackground().darker (0.2f), 0, rect.getY(),
                                       ColourPalette::knobBackground().brighter (0.1f), 0, rect.getBottom(), false);
            g.setGradientFill (grad);
        }
        g.fillRoundedRectangle (rect, 3.0f);

        // Bevel edges
        g.setColour (isActive ? ColourPalette::bevelLight().withMultipliedAlpha (1.5f)
                              : ColourPalette::bevelDark());
        g.drawLine (rect.getX() + 3.0f, rect.getY(), rect.getRight() - 3.0f, rect.getY(), 1.0f);

        // Outline
        g.setColour (ColourPalette::gridLine().withAlpha (0.5f));
        g.drawRoundedRectangle (rect, 3.0f, 0.5f);

        g.setColour (isActive ? ColourPalette::textBright() : ColourPalette::axisText());
        g.drawText (labels[i], rect, juce::Justification::centred, false);
    }
}

/** The external sidechain, only as a line: there are two filled ones already. */
void EqCurveDisplay::drawSidechainSpectrum (juce::Graphics& g)
{
    if (! shownSidechain || ! isAnalyzerOn())
        return;
    pfs::SpectrumVisualiser::Style style;
    style.accent = ColourPalette::spectrumSidechain();
    style.fill = style.trails = style.peakHold = false;
    style.strokeAlpha = 0.7f;
    visualiserSidechain.paint (g, getLocalBounds().toFloat(), style);
}

/** EQ Match: where the overall curve has to go to sound like the reference. */
void EqCurveDisplay::drawMatchTarget (juce::Graphics& g)
{
    const auto& match = processor.getEqMatch();
    if (! match.isOpen() || ! match.isReady())
        return;

    juce::Path line;
    for (int i = 0; i < Constants::kCurveResolution; ++i)
    {
        // The bands that were there before stay, the target comes on top
        double db = compositeMagnitudes[(size_t) i] + match.getTargetDb ((float) frequencyPoints[(size_t) i]);
        for (int band : match.getBands())
            if (processor.getBandAttachment (band).getCurrentParameters().active)
                db -= bandMagnitudes[(size_t) band][(size_t) i];
        const juce::Point<float> point ((float) i / (float) (Constants::kCurveResolution - 1) * (float) getWidth(), gainToY ((float) db));
        if (i == 0)
            line.startNewSubPath (point);
        else
            line.lineTo (point);
    }
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.strokePath (line, juce::PathStrokeType (1.6f));
}

void EqCurveDisplay::drawClashes (juce::Graphics& g)
{
    const pfs::ClashOverlay::Axes axes {
        getLocalBounds().toFloat(),
        [this] (float hz) { return frequencyToX (hz); },
        [this] (float db) { return visualiserPost.dbToNormY (db) * (float) getHeight(); },
        processor.getAnalyzerView().tilt
    };
    const auto colours = ColourPalette::clashColours();
    if (processor.getTrackLink().isShownOnGraph())
        pfs::ClashOverlay::paint (g, clashMonitor, axes, colours);
    if (getSelectedClash)
        if (const auto* clash = getSelectedClash())
            pfs::ClashOverlay::paintSelection (g, *clash, axes, colours);
}

bool EqCurveDisplay::isAnalyzerOn() const
{
    return processor.getAPVTS().getRawParameterValue (ParamIDs::kAnalyzerOn)->load() >= 0.5f;
}

/** Follows the choices in the analyzer menu. */
void EqCurveDisplay::applyAnalyzerView()
{
    const auto& settings = processor.getAnalyzerView();
    const int range = settings.range;
    if (range != shownRange)
    {
        shownRange = range;
        for (auto* v : { &visualiserPre, &visualiserPost, &visualiserSidechain })
            v->prepare (Constants::kCurveResolution, Constants::kAnalyzerMaxDB - (float) range, Constants::kAnalyzerMaxDB);
    }

    // Peaks and trails of a spectrum that was away for a while are old
    const bool sidechain = settings.showSidechain;
    if (sidechain != shownSidechain)
    {
        shownSidechain = sidechain;
        visualiserSidechain.clear();
    }

    // The Speed value was tuned per frame at 60 fps: keep the same decay per
    // second at the current UI rate.
    const float speed = processor.getAPVTS().getRawParameterValue (ParamIDs::kAnalyzerSpd)->load();
    const float smoothing = std::pow (speed, 60.0f / (float) Constants::kUITimerHz);
    for (auto* a : { &spectrumAnalyzerPre, &spectrumAnalyzerPost, &spectrumAnalyzerSidechain })
    {
        a->setTiltSlope (settings.tilt);
        a->setSmoothing (smoothing);
    }
}

void EqCurveDisplay::timerCallback()
{
    updateCurves();
    applyAnalyzerView();
    if (isShowing())    // a hidden window should not keep all tracks analysing
        clashMonitor.update();

    // Update spectrum analyzers (skip when frozen to keep last captured state)
    if (isAnalyzerOn() && ! analyzerFrozen)
    {
        float w = (float) getWidth();
        float h = (float) getHeight();
        if (w > 0 && h > 0)
        {
            if (spectrumAnalyzerPre.update (processor.getFFTProcessorPre(), w, h))
                visualiserPre.pushFrame (spectrumAnalyzerPre.getSmoothedMagnitudes().data(),
                                         spectrumAnalyzerPre.getNumPoints());
            if (shownSidechain && spectrumAnalyzerSidechain.update (processor.getFFTProcessorSidechain(), w, h))
                visualiserSidechain.pushFrame (spectrumAnalyzerSidechain.getSmoothedMagnitudes().data(),
                                               spectrumAnalyzerSidechain.getNumPoints());
            if (spectrumAnalyzerPost.update (processor.getFFTProcessorPost(), w, h))
            {
                auto& fft = processor.getFFTProcessorPost();
                visualiserPost.pushFrame (spectrumAnalyzerPost.getSmoothedMagnitudes().data(),
                                          spectrumAnalyzerPost.getNumPoints());
                visualiserPost.pushRawBins (fft.getMagnitudeBuffer().getReadPointer(), fft.getNumBins(),
                                            (float) (fft.getSampleRate() / (double) fft.getCurrentFFTSize()));
            }
        }
    }

    const float dt = 1.0f / (float) Constants::kUITimerHz;
    visualiserPre.tick (dt);
    visualiserPost.tick (dt);
    visualiserSidechain.tick (dt);

    if (useOpenGL && glRenderer != nullptr)
        prepareGLData();

    repaint();
}

void EqCurveDisplay::updateCurves()
{
    auto& apvts = processor.getAPVTS();
    double sr = processor.getSampleRate();
    if (sr <= 0.0)
        sr = 44100.0;

    // Zero all accumulators
    compositeMagnitudes.fill (0.0);
    std::array<double, Constants::kCurveResolution> stereoAccum {};
    leftCompositeMagnitudes.fill (0.0);
    rightCompositeMagnitudes.fill (0.0);
    midCompositeMagnitudes.fill (0.0);
    sideCompositeMagnitudes.fill (0.0);

    bool hasLeft = false, hasRight = false, hasMid = false, hasSide = false;

    const float proportionalQ = ProcessingChain::proportionalQFor (
        (int) apvts.getRawParameterValue (ParamIDs::kAnalogMode)->load(),
        apvts.getRawParameterValue (ParamIDs::kGainQ)->load() >= 0.5f);
    auto& chain = processor.getProcessingChain();
    bool anySpectral = false;

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        auto& mags = bandMagnitudes[(size_t) b];
        auto& state = curveStates[(size_t) b];
        if (! bands().isUsed (b))
        {
            if (state.valid)
                mags.fill (0.0);
            state.valid = false;
            continue;
        }

        // Directly from the parameters, without the smoothing of the audio side
        const auto params = processor.getBandAttachment (b).getCurrentParameters();
        const auto qFor = [&] (float gain) { return params.type == FilterType::Bell ? EqBand::tightenQ (params.q, gain, proportionalQ) : params.q; };

        if (! state.valid || ! (state.params == params) || state.proportionalQ != proportionalQ
            || state.sampleRate != sr || state.view.start != view.start || state.view.span != view.span)
        {
            state = { params, proportionalQ, sr, view, true };
            auto& filter = uiFilters[(size_t) b];
            filter.prepare (sr);
            filter.setParameters (params.type, params.frequency, qFor (params.gain), params.gain, params.slope);
            for (int i = 0; i < Constants::kCurveResolution; ++i)
                mags[(size_t) i] = filter.getMagnitudeAtFrequency (frequencyPoints[(size_t) i]);
        }
        if (! params.active)
            continue;       // bypassed: keeps its own curve, dimmed

        // The overall curve moves with the dynamics; the band's own curve stays
        const auto* contribution = &mags;
        std::array<double, Constants::kCurveResolution> moving;
        anySpectral = anySpectral || (params.dynamicEnabled && params.spectral);
        if (params.dynamicEnabled && ! params.spectral)
        {
            const float gain = params.gain + chain.getBand (b)->getCurrentDynamicGainReduction();
            if (std::abs (gain - params.gain) > 0.05f)
            {
                movingFilter.prepare (sr);
                movingFilter.setParameters (params.type, params.frequency, qFor (gain), gain, params.slope);
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    moving[(size_t) i] = movingFilter.getMagnitudeAtFrequency (frequencyPoints[(size_t) i]);
                contribution = &moving;
            }
        }

        for (int i = 0; i < Constants::kCurveResolution; ++i)
            compositeMagnitudes[(size_t) i] += (*contribution)[(size_t) i];
        const auto placement = params.stereoPlacement;

        // Partition into per-channel buckets
        switch (placement)
        {
            case StereoPlacement::Stereo:
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    stereoAccum[(size_t) i] += (*contribution)[(size_t) i];
                break;
            case StereoPlacement::Left:
                hasLeft = true;
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    leftCompositeMagnitudes[(size_t) i] += (*contribution)[(size_t) i];
                break;
            case StereoPlacement::Right:
                hasRight = true;
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    rightCompositeMagnitudes[(size_t) i] += (*contribution)[(size_t) i];
                break;
            case StereoPlacement::Mid:
                hasMid = true;
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    midCompositeMagnitudes[(size_t) i] += (*contribution)[(size_t) i];
                break;
            case StereoPlacement::Side:
                hasSide = true;
                for (int i = 0; i < Constants::kCurveResolution; ++i)
                    sideCompositeMagnitudes[(size_t) i] += (*contribution)[(size_t) i];
                break;
        }
    }

    if (anySpectral)
    {
        const auto& spectral = chain.getSpectralEngine();
        const float first = std::log (SpectralEngine::displayFrequency (0)), last = std::log (SpectralEngine::displayFrequency (SpectralEngine::kDisplayPoints - 1));
        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            const float at = (std::log ((float) frequencyPoints[(size_t) i]) - first) / (last - first) * (float) (SpectralEngine::kDisplayPoints - 1);
            const float point = juce::jlimit (0.0f, (float) SpectralEngine::kDisplayPoints - 1.001f, at);
            const int k = (int) point;
            const float a = spectral.getDisplayGainDb (k), b = spectral.getDisplayGainDb (k + 1);
            const double gain = a + (point - (float) k) * (b - a);
            compositeMagnitudes[(size_t) i] += gain;
            stereoAccum[(size_t) i] += gain;
        }
    }

    // Add stereo base to each active channel composite
    showPerChannelLR = hasLeft || hasRight;
    showPerChannelMS = hasMid || hasSide;

    if (showPerChannelLR)
    {
        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            leftCompositeMagnitudes[(size_t) i] += stereoAccum[(size_t) i];
            rightCompositeMagnitudes[(size_t) i] += stereoAccum[(size_t) i];
        }
    }

    if (showPerChannelMS)
    {
        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            midCompositeMagnitudes[(size_t) i] += stereoAccum[(size_t) i];
            sideCompositeMagnitudes[(size_t) i] += stereoAccum[(size_t) i];
        }
    }
}

// --- Coordinate mapping ---

float EqCurveDisplay::frequencyToX (float freq) const
{
    return view.toScreen (MathUtils::frequencyToNormalized (freq)) * (float) getWidth();
}

float EqCurveDisplay::xToFrequency (float x) const
{
    return MathUtils::normalizedToFrequency (view.fromScreen (x / (float) juce::jmax (1, getWidth())));
}

float EqCurveDisplay::gainToY (float gainDB) const
{
    return MathUtils::gainToY (gainDB, (float) getHeight(), displayMinDB, displayMaxDB);
}

float EqCurveDisplay::yToGain (float y) const
{
    return MathUtils::yToGain (y, (float) getHeight(), displayMinDB, displayMaxDB);
}

// --- Drawing ---

void EqCurveDisplay::setUseOpenGL (bool shouldUseOpenGL)
{
    if (useOpenGL == shouldUseOpenGL)
        return;

    useOpenGL = shouldUseOpenGL;
    repaint();
}

void EqCurveDisplay::paint (juce::Graphics& g)
{
    if (! useOpenGL || glRenderer == nullptr || ! glRenderer->isReady())
    {
        paintSoftware (g);
        return;
    }

    // GL renders: background, grid, spectrum, band curves, composite curve
    // Software overlay renders: text, handles, tooltips, range buttons, previews

    // Recessed screen inner shadows (software overlay — gradients)
    {
        float w = (float) getWidth();
        float h = (float) getHeight();
        auto shadow = ColourPalette::screenShadow();
        auto transparent = shadow.withAlpha (0.0f);

        juce::ColourGradient topShadow (shadow, 0, 0, transparent, 0, 8.0f, false);
        g.setGradientFill (topShadow);
        g.fillRect (0.0f, 0.0f, w, 8.0f);

        juce::ColourGradient leftShadow (shadow, 0, 0, transparent, 6.0f, 0, false);
        g.setGradientFill (leftShadow);
        g.fillRect (0.0f, 0.0f, 6.0f, h);

        g.setColour (ColourPalette::screenHighlight());
        g.drawLine (0.0f, h - 0.5f, w, h - 0.5f, 1.0f);
        g.drawLine (w - 0.5f, 0.0f, w - 0.5f, h, 1.0f);
    }

    drawSidechainSpectrum (g);
    drawClashes (g);
    drawMatchTarget (g);

    // Preview and sketch (lightweight, software-only)
    if (showPreview && ! sketchMode)
        drawPreviewCurve (g);
    if (sketchMode && ! sketchPoints.empty())
        drawSketchPath (g);

    drawBandHandles (g);
    drawTooltip (g);
    if (isAnalyzerOn() && processor.getAnalyzerView().showPost)
        visualiserPost.paintFrozenOverlay (g, getLocalBounds().toFloat(), postStyle(),
                                           [this] (int i) { return frequencyForDisplayPoint (i); });
    drawFrequencyLabels (g);
    drawGainLabels (g);
    drawRangeButtons (g);
    drawInteractionOverlays (g);
}

void EqCurveDisplay::paintSoftware (juce::Graphics& g)
{
    // Background
    g.fillAll (ColourPalette::curveArea());

    // Recessed screen inner shadows
    {
        float w = (float) getWidth();
        float h = (float) getHeight();
        auto shadow = ColourPalette::screenShadow();
        auto transparent = shadow.withAlpha (0.0f);

        juce::ColourGradient topShadow (shadow, 0, 0, transparent, 0, 8.0f, false);
        g.setGradientFill (topShadow);
        g.fillRect (0.0f, 0.0f, w, 8.0f);

        juce::ColourGradient leftShadow (shadow, 0, 0, transparent, 6.0f, 0, false);
        g.setGradientFill (leftShadow);
        g.fillRect (0.0f, 0.0f, 6.0f, h);

        g.setColour (ColourPalette::screenHighlight());
        g.drawLine (0.0f, h - 0.5f, w, h - 0.5f, 1.0f);
        g.drawLine (w - 0.5f, 0.0f, w - 0.5f, h, 1.0f);
    }

    drawGrid (g);

    // Spectrum analyzer (drawn behind EQ curves)
    if (isAnalyzerOn())
    {
        auto area = getLocalBounds().toFloat();
        if (processor.getAnalyzerView().showPre)
            visualiserPre.paint (g, area, preStyle());
        if (processor.getAnalyzerView().showPost)
            visualiserPost.paint (g, area, postStyle());
    }
    drawSidechainSpectrum (g);
    drawClashes (g);

    drawBandCurves (g);
    if (showPreview && ! sketchMode)
        drawPreviewCurve (g);
    if (sketchMode && ! sketchPoints.empty())
        drawSketchPath (g);
    drawCompositeCurve (g);
    drawMatchTarget (g);
    drawBandHandles (g);
    drawTooltip (g);
    if (isAnalyzerOn() && processor.getAnalyzerView().showPost)
        visualiserPost.paintFrozenOverlay (g, getLocalBounds().toFloat(), postStyle(),
                                           [this] (int i) { return frequencyForDisplayPoint (i); });
    drawFrequencyLabels (g);
    drawGainLabels (g);
    drawRangeButtons (g);
    drawInteractionOverlays (g);
}

void EqCurveDisplay::drawGrid (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    // Sub-octave frequency lines (very faint, fills in the gaps)
    static const float subFreqLines[] = { 30, 40, 60, 70, 80, 150, 250, 300, 400, 600,
                                          700, 800, 1500, 2500, 3000, 4000, 6000, 7000,
                                          8000, 15000 };
    g.setColour (ColourPalette::gridLine().withMultipliedAlpha (0.4f));
    for (float freq : subFreqLines)
    {
        float x = frequencyToX (freq);
        g.drawLine (x, bounds.getY(), x, bounds.getBottom(), 1.0f);
    }

    // Octave frequency lines (labeled frequencies)
    static const float freqLines[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (float freq : freqLines)
    {
        float x = frequencyToX (freq);
        bool isMajor = (freq > 99.0f && freq < 101.0f)
                     || (freq > 999.0f && freq < 1001.0f)
                     || (freq > 9999.0f && freq < 10001.0f);

        if (isMajor)
        {
            // Decade marks: brighter, accent-tinted, slightly wider
            g.setColour (ColourPalette::compositeCurve().withAlpha (0.12f));
            g.drawLine (x, bounds.getY(), x, bounds.getBottom(), 1.5f);
        }
        else
        {
            g.setColour (ColourPalette::gridLineStrong());
            g.drawLine (x, bounds.getY(), x, bounds.getBottom(), 1.0f);
        }
    }

    // Gain grid lines (anti-aliased, dynamic step)
    float step = getGridStep();
    for (float db = displayMinDB; db <= displayMaxDB; db += step)
    {
        float y = gainToY (db);
        bool isZero = (std::abs (db) < 0.1f);

        if (isZero)
        {
            // 0 dB line: accent-tinted like decade frequency marks
            g.setColour (ColourPalette::compositeCurve().withAlpha (0.12f));
            g.drawLine (bounds.getX(), y, bounds.getRight(), y, 1.5f);
        }
        else
        {
            g.setColour (ColourPalette::gridLine());
            g.drawLine (bounds.getX(), y, bounds.getRight(), y, 1.0f);
        }
    }
}

void EqCurveDisplay::drawFrequencyLabels (juce::Graphics& g)
{
    g.setColour (ColourPalette::axisText());
    g.setFont (pfs::Fonts::getBody (12.0f));

    // 1, 2 and 5 of each decade; zoomed in, whatever else there is room for
    float lastX = -100.0f;
    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
    {
        for (int digit = 1; digit < 10; ++digit)
        {
            const float freq = decade * (float) digit;
            const bool main = digit == 1 || digit == 2 || digit == 5;
            const float x = frequencyToX (freq);
            if (freq < 20.0f || freq > 20000.0f || x < 8.0f || x > (float) getWidth() - 8.0f || (! main && ! view.isZoomed()))
                continue;
            // A main label is worth more than one just before it
            const float nextMain = frequencyToX (decade * (digit < 2 ? 2.0f : digit < 5 ? 5.0f : 10.0f));
            if (! main && (x - lastX < 34.0f || nextMain - x < 34.0f))
                continue;

            const auto text = freq < 1000.0f ? juce::String ((int) freq) : juce::String ((int) (freq / 1000.0f)) + "k";
            g.drawText (text, (int) (x - 20), getHeight() - 16, 40, 14, juce::Justification::centred, false);
            lastX = x;
        }
    }
}

void EqCurveDisplay::drawGainLabels (juce::Graphics& g)
{
    g.setColour (ColourPalette::axisText());
    g.setFont (pfs::Fonts::getBody (11.0f));

    float step = getGridStep();
    for (float db = displayMinDB + step; db < displayMaxDB; db += step)
    {
        float y = gainToY (db);
        juce::String label;
        if (step >= 1.0f && std::abs (step - std::floor (step)) < 0.01f)
            label = (db > 0 ? "+" : "") + juce::String ((int) db);
        else
            label = (db > 0 ? "+" : "") + pfs::ValueText::fixed (db, 1);
        g.drawText (label, getWidth() - 32, (int) (y - 7), 30, 14,
                    juce::Justification::centredRight, false);
    }
}

void EqCurveDisplay::drawBandCurves (juce::Graphics& g)
{
    float w = (float) getWidth();

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! bands().isUsed (b))
            continue;
        const bool bypassed = bands().isOn (b, ParamIDs::kBypass);

        juce::Path curvePath;
        bool started = false;

        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            float x = (float) i / (float) (Constants::kCurveResolution - 1) * w;
            float y = gainToY ((float) bandMagnitudes[(size_t) b][(size_t) i]);

            if (! started)
            {
                curvePath.startNewSubPath (x, y);
                started = true;
            }
            else
            {
                curvePath.lineTo (x, y);
            }
        }

        auto colour = ColourPalette::bandColour (b);
        g.setColour (colour.withAlpha (isBandSelected (b) ? 0.5f : 0.2f));

        // Fill under/over the curve relative to 0 dB line
        if (! bypassed)
        {
            juce::Path fillPath (curvePath);
            float zeroY = gainToY (0.0f);
            fillPath.lineTo (w, zeroY);
            fillPath.lineTo (0, zeroY);
            fillPath.closeSubPath();
            g.fillPath (fillPath);
        }

        // Draw the curve line
        g.setColour (colour.withAlpha (bypassed ? 0.25f : b == selectedBand ? 1.0f : 0.6f));
        g.strokePath (curvePath, juce::PathStrokeType (b == selectedBand ? 2.0f : 1.0f));
    }
}

void EqCurveDisplay::drawCompositeCurve (juce::Graphics& g)
{
    // When per-channel curves are active, draw those instead of the single yellow composite
    if (showPerChannelLR || showPerChannelMS)
    {
        drawPerChannelCompositeCurves (g);
        return;
    }

    float w = (float) getWidth();

    juce::Path curvePath;
    bool started = false;

    for (int i = 0; i < Constants::kCurveResolution; ++i)
    {
        float x = (float) i / (float) (Constants::kCurveResolution - 1) * w;
        float y = gainToY ((float) compositeMagnitudes[(size_t) i]);

        if (! started)
        {
            curvePath.startNewSubPath (x, y);
            started = true;
        }
        else
        {
            curvePath.lineTo (x, y);
        }
    }

    // Fill between composite curve and 0 dB line
    float zeroY = gainToY (0.0f);
    juce::Path fillPath (curvePath);
    fillPath.lineTo (w, zeroY);
    fillPath.lineTo (0, zeroY);
    fillPath.closeSubPath();
    g.setColour (ColourPalette::compositeFill());
    g.fillPath (fillPath);

    // Draw composite curve stroke
    g.setColour (ColourPalette::compositeCurve());
    g.strokePath (curvePath, juce::PathStrokeType (2.0f));
}

void EqCurveDisplay::drawPerChannelCompositeCurves (juce::Graphics& g)
{
    float w = (float) getWidth();
    float zeroY = gainToY (0.0f);

    // Helper lambda to draw a single per-channel composite curve
    auto drawChannelCurve = [&] (const std::array<double, Constants::kCurveResolution>& mags,
                                  juce::Colour colour)
    {
        juce::Path curvePath;
        bool started = false;

        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            float x = (float) i / (float) (Constants::kCurveResolution - 1) * w;
            float y = gainToY ((float) mags[(size_t) i]);

            if (! started)
            {
                curvePath.startNewSubPath (x, y);
                started = true;
            }
            else
            {
                curvePath.lineTo (x, y);
            }
        }

        // Fill between curve and 0 dB line
        juce::Path fillPath (curvePath);
        fillPath.lineTo (w, zeroY);
        fillPath.lineTo (0, zeroY);
        fillPath.closeSubPath();
        g.setColour (colour.withAlpha (0.08f));
        g.fillPath (fillPath);

        // Stroke
        g.setColour (colour);
        g.strokePath (curvePath, juce::PathStrokeType (2.0f));
    };

    if (showPerChannelLR)
    {
        drawChannelCurve (leftCompositeMagnitudes, ColourPalette::leftColour());
        drawChannelCurve (rightCompositeMagnitudes, ColourPalette::rightColour());
    }

    if (showPerChannelMS)
    {
        drawChannelCurve (midCompositeMagnitudes, ColourPalette::midColour());
        drawChannelCurve (sideCompositeMagnitudes, ColourPalette::sideColour());
    }
}

void EqCurveDisplay::drawPreviewCurve (juce::Graphics& g)
{
    float previewFreq = xToFrequency (previewMouseX);
    float w = (float) getWidth();

    // Determine colour for the next band that would be created
    int nextBand = bands().findFree();
    if (nextBand < 0)
        return;
    auto colour = ColourPalette::bandColour (nextBand);

    // Configure preview filter as a Bell at the hover position
    previewFilter.setParameters (FilterType::Bell, (double) previewFreq, 1.0, 0.0);

    // Draw faint crosshair at mouse position
    g.setColour (colour.withAlpha (0.08f));
    g.drawLine (previewMouseX, 0.0f, previewMouseX, (float) getHeight(), 1.0f);
    g.drawLine (0.0f, previewMouseY, w, previewMouseY, 1.0f);

    // Draw a subtle bell curve preview (showing shape, not actual boost)
    // Use a small gain to show the curve shape
    previewFilter.setParameters (FilterType::Bell, (double) previewFreq, 1.0, 6.0);

    juce::Path curvePath;
    bool started = false;

    for (int i = 0; i < Constants::kCurveResolution; ++i)
    {
        float x = (float) i / (float) (Constants::kCurveResolution - 1) * w;
        double mag = previewFilter.getMagnitudeAtFrequency (frequencyPoints[(size_t) i]);
        float y = gainToY ((float) mag);

        if (! started)
        {
            curvePath.startNewSubPath (x, y);
            started = true;
        }
        else
        {
            curvePath.lineTo (x, y);
        }
    }

    g.setColour (colour.withAlpha (0.15f));
    g.strokePath (curvePath, juce::PathStrokeType (1.5f));

    // Subtle fill
    float zeroY = gainToY (0.0f);
    juce::Path fillPath (curvePath);
    fillPath.lineTo (w, zeroY);
    fillPath.lineTo (0, zeroY);
    fillPath.closeSubPath();
    g.setColour (colour.withAlpha (0.06f));
    g.fillPath (fillPath);
}

void EqCurveDisplay::drawBandHandles (juce::Graphics& g)
{
    auto& apvts = processor.getAPVTS();

    // How far the range of a dynamic band goes, from its dot
    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! bands().isUsed (b) || ! bands().isOn (b, ParamIDs::kDynEnabled) || bands().isOn (b, ParamIDs::kBypass))
            continue;
        const auto dot = getDotPosition (b);
        const float range = getParamValue (b, ParamIDs::kDynRange) * getGainScale();
        const float end = gainToY (getParamValue (b, ParamIDs::kGain) * getGainScale() + range);
        if (std::abs (end - dot.y) < 8.0f)
            continue;
        g.setColour (ColourPalette::bandColour (b).withAlpha (0.55f));
        g.drawLine (dot.x, dot.y, dot.x, end, 1.5f);
        if (bands().isOn (b, ParamIDs::kSpectralOn))
            for (float x = -6.0f; x <= 6.0f; x += 3.0f)     // a comb: works on single frequencies
                g.drawLine (dot.x + x, end - 2.5f, dot.x + x, end + 2.5f, 1.0f);
        else
            g.drawLine (dot.x - 5.0f, end, dot.x + 5.0f, end, 1.5f);
    }

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! bands().isUsed (b))
            continue;

        const auto [x, y] = getDotPosition (b);
        const bool bypassed = bands().isOn (b, ParamIDs::kBypass);

        auto colour = ColourPalette::bandColour (b);
        bool isSelected = isBandSelected (b);
        bool isHovered = (b == hoveredBand);
        float radius = isSelected ? 5.0f : 4.0f;

        // Stereo placement indicator (tint outer ring for non-Stereo placements)
        auto* stereoParam = apvts.getRawParameterValue (
            ParamIDs::bandParam (b, ParamIDs::kStereo));
        auto placement = static_cast<StereoPlacement> ((int) stereoParam->load());

        juce::Colour ringColour = colour;
        if (placement == StereoPlacement::Left)       ringColour = ColourPalette::leftColour();
        else if (placement == StereoPlacement::Right)  ringColour = ColourPalette::rightColour();
        else if (placement == StereoPlacement::Mid)    ringColour = ColourPalette::midColour();
        else if (placement == StereoPlacement::Side)   ringColour = ColourPalette::sideColour();

        // Hover glow
        if (isHovered || isSelected)
        {
            g.setColour (colour.withAlpha (0.25f));
            float glowRadius = radius + 6.0f;
            g.fillEllipse (x - glowRadius, y - glowRadius, glowRadius * 2.0f, glowRadius * 2.0f);
        }

        // Filled dot
        const juce::Rectangle<float> dot (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
        if (bypassed)
        {
            g.setColour (ColourPalette::curveArea());
            g.fillEllipse (dot);
            g.setColour (colour.withAlpha (isHovered ? 0.8f : 0.5f));
            g.drawEllipse (dot, 1.5f);
        }
        else
        {
            g.setColour (colour.withAlpha (isHovered ? 0.95f : 0.8f));
            g.fillEllipse (dot);
        }

        // Outer ring (stereo indicator)
        if (placement != StereoPlacement::Stereo)
        {
            g.setColour (ringColour);
            g.drawEllipse (x - radius - 1.0f, y - radius - 1.0f,
                           (radius + 1.0f) * 2.0f, (radius + 1.0f) * 2.0f, 1.5f);

            // Channel letter label below the handle dot
            const char* label = nullptr;
            if (placement == StereoPlacement::Left)       label = "L";
            else if (placement == StereoPlacement::Right)  label = "R";
            else if (placement == StereoPlacement::Mid)    label = "M";
            else if (placement == StereoPlacement::Side)   label = "S";

            if (label != nullptr)
            {
                g.setFont (pfs::Fonts::getBold (12.0f));
                auto labelRect = juce::Rectangle<float> (x - 7.0f, y + radius + 2.0f, 14.0f, 13.0f);

                // Dark background pill for contrast
                g.setColour (juce::Colour (0xcc1a1a2e));
                g.fillRoundedRectangle (labelRect, 3.0f);

                g.setColour (ringColour);
                g.drawText (label, labelRect.toNearestInt(),
                            juce::Justification::centred, false);
            }
        }
    }
}

pfs::SpectrumVisualiser::Style EqCurveDisplay::preStyle() const
{
    // Pre-EQ: quiet neutral body, no trails/peaks, so the post spectrum leads
    pfs::SpectrumVisualiser::Style st;
    st.accent = ColourPalette::spectrumPre().withAlpha (1.0f);
    st.fillTopAlpha = 0.22f;
    st.fillBottomAlpha = 0.02f;
    st.strokeAlpha = 0.35f;
    st.strokeWidth = 1.0f;
    st.trails = false;
    st.peakHold = false;
    return st;
}

pfs::SpectrumVisualiser::Style EqCurveDisplay::postStyle() const
{
    pfs::SpectrumVisualiser::Style st;
    st.accent = ColourPalette::spectrumPost().withAlpha (1.0f);
    return st;
}

float EqCurveDisplay::frequencyForDisplayPoint (int index) const
{
    if (index < 0 || index >= Constants::kCurveResolution)
        return 0.0f;
    return (float) frequencyPoints[(size_t) index];
}

void EqCurveDisplay::updateFreezeState()
{
    const bool frozen = analyzerFrozen || spectrumGrabHeld;
    visualiserPre.setFrozen (frozen);
    visualiserPost.setFrozen (frozen);
    visualiserSidechain.setFrozen (frozen);
    repaint();
}

void EqCurveDisplay::drawTooltip (juce::Graphics& g)
{
    if ((hoveredBand < 0 && selectedBand < 0) || valueEditor != nullptr)
        return;

    int band = (selectedBand >= 0) ? selectedBand : hoveredBand;
    const auto type = bands().getType (band);
    const auto value = [&] (const char* suffix) { return getParamValue (band, suffix); };
    const bool hasGain = GraphGestures::shapeHasGain (type);

    juce::String text = ParamIDs::getFilterTypeNames()[(int) type] + "  " + FrequencyUtils::formatFrequency (value (ParamIDs::kFrequency));
    if (hasGain)
        text << "  " << pfs::ValueText::fixed (value (ParamIDs::kGain), 1) << " dB";
    text << "  Q " << pfs::ValueText::fixed (value (ParamIDs::kQ), 2);
    if (Slope::appliesTo (type))
        text << "  " << ParamIDs::slopeToText (Slope::clampFor (type, value (ParamIDs::kSlope)));
    if (const int stereo = (int) value (ParamIDs::kStereo); stereo > 0)
        text << "  " << ParamIDs::getStereoPlacementNames()[stereo];
    if (bands().isOn (band, ParamIDs::kDynEnabled))
        text << (bands().isOn (band, ParamIDs::kSpectralOn) ? "  Spectral " : "  Dynamic ")
             << pfs::ValueText::fixed (value (ParamIDs::kDynRange), 1) << " dB";
    if (bands().isOn (band, ParamIDs::kBypass))
        text << "  (bypassed)";

    const float x = getDotPosition (band).x;
    const float y = getDotPosition (band).y - 22.0f;

    auto textWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 12.0f;
    auto tooltipBounds = juce::Rectangle<float> (x - textWidth / 2, y - 10, textWidth, 18.0f);

    // Clamp to display bounds
    if (tooltipBounds.getX() < 0)
        tooltipBounds.setX (0);
    if (tooltipBounds.getRight() > (float) getWidth())
        tooltipBounds.setX ((float) getWidth() - textWidth);

    // Frosted glass background
    juce::ColourGradient tooltipGrad (ColourPalette::controlBar().withAlpha (0.92f), 0, tooltipBounds.getY(),
                                      ColourPalette::panelBottom().withAlpha (0.88f), 0, tooltipBounds.getBottom(), false);
    g.setGradientFill (tooltipGrad);
    g.fillRoundedRectangle (tooltipBounds, 4.0f);

    // 3D border edges
    g.setColour (ColourPalette::bevelLight());
    g.drawLine (tooltipBounds.getX() + 4.0f, tooltipBounds.getY(),
                tooltipBounds.getRight() - 4.0f, tooltipBounds.getY(), 0.5f);
    g.drawLine (tooltipBounds.getX(), tooltipBounds.getY() + 4.0f,
                tooltipBounds.getX(), tooltipBounds.getBottom() - 4.0f, 0.5f);
    g.setColour (ColourPalette::bevelDark());
    g.drawLine (tooltipBounds.getX() + 4.0f, tooltipBounds.getBottom(),
                tooltipBounds.getRight() - 4.0f, tooltipBounds.getBottom(), 0.5f);
    g.drawLine (tooltipBounds.getRight(), tooltipBounds.getY() + 4.0f,
                tooltipBounds.getRight(), tooltipBounds.getBottom() - 4.0f, 0.5f);

    // Subtle outline
    g.setColour (ColourPalette::gridLine().withAlpha (0.5f));
    g.drawRoundedRectangle (tooltipBounds, 4.0f, 0.5f);

    g.setColour (ColourPalette::textBright());
    g.setFont (pfs::Fonts::getBody (12.0f));
    g.drawText (text, tooltipBounds, juce::Justification::centred, false);
}

void EqCurveDisplay::resized()
{
}

// --- GL Data Preparation ---

void EqCurveDisplay::prepareGLData()
{
    float w = (float) getWidth();
    float h = (float) getHeight();
    if (w <= 0 || h <= 0)
        return;

    // --- Viewport (computed here, on the message thread, so the GL thread
    //     never touches component bounds) ---
    {
        juce::Component* target = glTarget.getComponent();
        if (target == nullptr)
            target = getTopLevelComponent();

        if (target != nullptr)
            glRenderer->updateViewport (target->getLocalArea (this, getLocalBounds()),
                                        target->getHeight());
    }

    // --- Grid Data ---
    {
        CurveDisplayRenderer::GridData grid;

        // Sub-octave frequency lines
        static const float subFreqLines[] = { 30, 40, 60, 70, 80, 150, 250, 300, 400, 600,
                                              700, 800, 1500, 2500, 3000, 4000, 6000, 7000,
                                              8000, 15000 };
        for (float freq : subFreqLines)
            grid.subFreqLineXPositions.push_back (frequencyToX (freq) / w);

        // Octave frequency lines
        static const float freqLines[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
        for (float freq : freqLines)
        {
            float normX = frequencyToX (freq) / w;
            bool isMajor = (freq > 99.0f && freq < 101.0f)
                         || (freq > 999.0f && freq < 1001.0f)
                         || (freq > 9999.0f && freq < 10001.0f);

            if (isMajor)
                grid.decadeFreqLineXPositions.push_back (normX);
            else
                grid.octaveFreqLineXPositions.push_back (normX);
        }

        // Gain lines
        float step = getGridStep();
        for (float db = displayMinDB; db <= displayMaxDB; db += step)
        {
            if (std::abs (db) >= 0.1f)  // Skip 0 dB — drawn as accent
                grid.gainLineYPositions.push_back (gainToY (db) / h);
        }

        grid.zeroDbY = gainToY (0.0f) / h;

        glRenderer->updateGridData (grid);
    }

    // --- Curve Data ---
    {
        CurveDisplayRenderer::CurveData curves;
        curves.zeroDbY = gainToY (0.0f) / h;
        curves.selectedBand = selectedBand;

        auto& apvts = processor.getAPVTS();

        for (int b = 0; b < Constants::kMaxBands; ++b)
        {
            auto* activeParam = apvts.getRawParameterValue (ParamIDs::bandParam (b, ParamIDs::kActive));
            curves.bandActive[(size_t) b] = (activeParam->load() >= 0.5f);
            curves.bandColours[(size_t) b] = ColourPalette::bandColour (b);

            if (! curves.bandActive[(size_t) b])
                continue;

            auto& bandVerts = curves.bandVertices[(size_t) b];
            for (int i = 0; i < Constants::kCurveResolution; ++i)
            {
                float normX = (float) i / (float) (Constants::kCurveResolution - 1);
                float pixelY = gainToY ((float) bandMagnitudes[(size_t) b][(size_t) i]);
                bandVerts[(size_t) (i * 2)] = normX;
                bandVerts[(size_t) (i * 2 + 1)] = pixelY / h;
            }
        }

        // Composite curve
        for (int i = 0; i < Constants::kCurveResolution; ++i)
        {
            float normX = (float) i / (float) (Constants::kCurveResolution - 1);
            float pixelY = gainToY ((float) compositeMagnitudes[(size_t) i]);
            curves.compositeVertices[(size_t) (i * 2)] = normX;
            curves.compositeVertices[(size_t) (i * 2 + 1)] = pixelY / h;
        }

        // Per-channel composites
        curves.hasPerChannelLR = showPerChannelLR;
        curves.hasPerChannelMS = showPerChannelMS;

        if (showPerChannelLR)
        {
            for (int i = 0; i < Constants::kCurveResolution; ++i)
            {
                float normX = (float) i / (float) (Constants::kCurveResolution - 1);
                curves.leftVertices[(size_t) (i * 2)] = normX;
                curves.leftVertices[(size_t) (i * 2 + 1)] = gainToY ((float) leftCompositeMagnitudes[(size_t) i]) / h;
                curves.rightVertices[(size_t) (i * 2)] = normX;
                curves.rightVertices[(size_t) (i * 2 + 1)] = gainToY ((float) rightCompositeMagnitudes[(size_t) i]) / h;
            }
        }

        if (showPerChannelMS)
        {
            for (int i = 0; i < Constants::kCurveResolution; ++i)
            {
                float normX = (float) i / (float) (Constants::kCurveResolution - 1);
                curves.midVertices[(size_t) (i * 2)] = normX;
                curves.midVertices[(size_t) (i * 2 + 1)] = gainToY ((float) midCompositeMagnitudes[(size_t) i]) / h;
                curves.sideVertices[(size_t) (i * 2)] = normX;
                curves.sideVertices[(size_t) (i * 2 + 1)] = gainToY ((float) sideCompositeMagnitudes[(size_t) i]) / h;
            }
        }

        glRenderer->updateCurveData (curves);
    }

    // --- Spectrum Data ---
    {
        CurveDisplayRenderer::SpectrumData spectrum;

        if (isAnalyzerOn())
        {
            auto toVertices = [] (const pfs::SpectrumVisualiser& vis, const std::vector<float>& dB,
                                  std::vector<float>& out)
            {
                const int n = vis.getNumPoints();
                out.resize ((size_t) n * 2);
                for (int i = 0; i < n; ++i)
                {
                    out[(size_t) (i * 2)]     = (float) i / (float) (n - 1);
                    out[(size_t) (i * 2 + 1)] = vis.dbToNormY (dB[(size_t) i]);
                }
            };

            const auto pre = preStyle();
            const auto post = postStyle();

            if (visualiserPre.hasAnyData() && processor.getAnalyzerView().showPre)
            {
                spectrum.hasPreData = true;
                toVertices (visualiserPre, visualiserPre.getLevels(), spectrum.preVertices);
                spectrum.preFillTop    = pre.accent.withAlpha (pre.fillTopAlpha);
                spectrum.preFillBottom = pre.accent.withAlpha (pre.fillBottomAlpha);
                spectrum.preStroke     = pre.accent.withAlpha (pre.strokeAlpha);
            }

            if (visualiserPost.hasAnyData() && processor.getAnalyzerView().showPost)
            {
                spectrum.hasPostData = true;
                toVertices (visualiserPost, visualiserPost.getLevels(), spectrum.postVertices);
                spectrum.postFillTop    = post.accent.withAlpha (post.fillTopAlpha);
                spectrum.postFillBottom = post.accent.withAlpha (post.fillBottomAlpha);
                spectrum.postStroke     = post.accent.withAlpha (post.strokeAlpha);

                toVertices (visualiserPost, visualiserPost.getPeakHold(), spectrum.peakVertices);
                spectrum.peakColour = post.peakColour.withAlpha (post.peakAlpha);

                if (! visualiserPost.isFrozen())
                {
                    for (int age = 0; age < pfs::SpectrumVisualiser::kNumTrails; ++age)
                    {
                        if (auto* trail = visualiserPost.getTrail (age))
                        {
                            CurveDisplayRenderer::SpectrumData::Trail t;
                            toVertices (visualiserPost, *trail, t.vertices);
                            t.colour = post.accent.withAlpha (post.trailAlpha
                                                              * pfs::SpectrumVisualiser::trailFade (age));
                            spectrum.trails.push_back (std::move (t));
                        }
                    }
                }
            }
        }

        glRenderer->updateSpectrumData (spectrum);
    }
}

// --- Mouse Interaction ---

float EqCurveDisplay::getGainScale() const
{
    return processor.getAPVTS().getRawParameterValue (ParamIDs::kGainScale)->load() * 0.01f;
}

juce::Point<float> EqCurveDisplay::getDotPosition (int band) const
{
    return { frequencyToX (getParamValue (band, ParamIDs::kFrequency)),
             gainToY (getParamValue (band, ParamIDs::kGain) * getGainScale()) };
}

bool EqCurveDisplay::isOnCompositeCurve (juce::Point<float> pos) const
{
    if (showPerChannelLR || showPerChannelMS)
        return false;
    const int point = juce::roundToInt (pos.x / (float) juce::jmax (1, getWidth()) * (float) (Constants::kCurveResolution - 1));
    if (point < 0 || point >= Constants::kCurveResolution)
        return false;
    return std::abs (pos.y - gainToY ((float) compositeMagnitudes[(size_t) point])) < 6.0f;
}

int EqCurveDisplay::findBandAtPosition (juce::Point<float> pos) const
{
    float closestDist = 20.0f; // Max click distance in pixels
    int closestBand = -1;

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! bands().isUsed (b))
            continue;
        const float dist = pos.getDistanceFrom (getDotPosition (b));
        if (dist < closestDist)
        {
            closestDist = dist;
            closestBand = b;
        }
    }
    return closestBand;
}

// --- Selection ---

void EqCurveDisplay::notifySelection()
{
    if (onBandSelected)
        onBandSelected (selectedBand);
    repaint();
}

void EqCurveDisplay::selectOnly (int band)
{
    selection.fill (false);
    if (band >= 0 && band < Constants::kMaxBands)
        selection[(size_t) band] = true;
    selectedBand = band;
}

void EqCurveDisplay::clearSelection()
{
    selection.fill (false);
    selectedBand = -1;
}

void EqCurveDisplay::setBandInSelection (int band, bool shouldBeSelected)
{
    if (band < 0 || band >= Constants::kMaxBands)
        return;

    selection[(size_t) band] = shouldBeSelected;

    if (shouldBeSelected)
    {
        selectedBand = band;
    }
    else if (selectedBand == band)
    {
        selectedBand = -1;
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (selection[(size_t) b]) { selectedBand = b; break; }
    }
}

void EqCurveDisplay::selectRangeTo (int band)
{
    // "Consecutive" means consecutive in frequency, the order the dots sit on screen
    if (selectedBand < 0)
    {
        selectOnly (band);
        return;
    }

    const float a = getParamValue (selectedBand, ParamIDs::kFrequency);
    const float b = getParamValue (band, ParamIDs::kFrequency);
    const float lo = juce::jmin (a, b), hi = juce::jmax (a, b);

    auto& apvts = processor.getAPVTS();
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        if (apvts.getRawParameterValue (ParamIDs::bandParam (i, ParamIDs::kActive))->load() < 0.5f)
            continue;
        const float f = getParamValue (i, ParamIDs::kFrequency);
        if (f >= lo && f <= hi)
            selection[(size_t) i] = true;
    }
    selectedBand = band;
}

void EqCurveDisplay::selectAllActive()
{
    auto& apvts = processor.getAPVTS();
    selection.fill (false);
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (apvts.getRawParameterValue (ParamIDs::bandParam (b, ParamIDs::kActive))->load() >= 0.5f)
            selection[(size_t) b] = true;

    if (! isBandSelected (selectedBand))
    {
        selectedBand = -1;
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (selection[(size_t) b]) { selectedBand = b; break; }
    }
}

std::vector<int> EqCurveDisplay::getSelectedBands() const
{
    std::vector<int> result;
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (selection[(size_t) b])
            result.push_back (b);
    return result;
}

void EqCurveDisplay::selectBands (const std::vector<int>& toSelect)
{
    if (toSelect.empty())
        return;
    selection.fill (false);
    for (int b : toSelect)
        selection[(size_t) b] = true;
    selectedBand = toSelect.front();
    notifySelection();
}

int EqCurveDisplay::numSelected() const
{
    return (int) std::count (selection.begin(), selection.end(), true);
}

// --- Parameter helpers ---

void EqCurveDisplay::snapshotSelection()
{
    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! selection[(size_t) b])
            continue;
        dragStart[(size_t) b] = { getParamValue (b, ParamIDs::kFrequency),
                                  getParamValue (b, ParamIDs::kGain),
                                  getParamValue (b, ParamIDs::kQ) };
    }
}

void EqCurveDisplay::beginDragGestures()
{
    if (gesturesOpen)
        return;
    auto& apvts = processor.getAPVTS();
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (selection[(size_t) b])
            for (auto* id : { ParamIDs::kFrequency, ParamIDs::kGain, ParamIDs::kQ })
                if (auto* p = apvts.getParameter (ParamIDs::bandParam (b, id)))
                    p->beginChangeGesture();
    gesturesOpen = true;
}

void EqCurveDisplay::endDragGestures()
{
    if (! gesturesOpen)
        return;
    auto& apvts = processor.getAPVTS();
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (selection[(size_t) b])
            for (auto* id : { ParamIDs::kFrequency, ParamIDs::kGain, ParamIDs::kQ })
                if (auto* p = apvts.getParameter (ParamIDs::bandParam (b, id)))
                    p->endChangeGesture();
    gesturesOpen = false;
}

int EqCurveDisplay::createBand (float freq, float gain, FilterType type, bool dynamic)
{
    const int band = bands().add (freq, gain, type);
    if (band < 0)
        return -1;
    if (dynamic)
        setParamValue (band, ParamIDs::kDynEnabled, 1.0f);

    selectOnly (band);
    return band;
}

void EqCurveDisplay::deleteSelectedBands()
{
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (selection[(size_t) b])
            setParamValue (b, ParamIDs::kActive, 0.0f);

    if (isBandSelected (hoveredBand))
        hoveredBand = -1;
    clearSelection();
    notifySelection();
}

void EqCurveDisplay::mouseDown (const juce::MouseEvent& e)
{
    auto pos = e.position;
    bandCreatedOnPress = -1;
    dragMoved = false;
    marqueeActive = false;

    // Check range button clicks
    if (e.mods.isLeftButtonDown())
    {
        static const DisplayRange ranges[] = { dB3, dB6, dB12, dB30 };
        for (int i = 0; i < 4; ++i)
        {
            if (getRangeButtonRect (i).contains (pos))
            {
                setDisplayRange (ranges[i]);
                return;
            }
        }

        if (getHelpButtonRect().contains (pos))
        {
            setShortcutHelpVisible (! showShortcutHelp);
            return;
        }
    }

    // Any click closes the cheat sheet
    if (showShortcutHelp)
    {
        setShortcutHelpVisible (false);
        return;
    }

    if (valueEditor != nullptr)
        closeValueEditor (true);

    // Sketch mode: capture drawing
    if (sketchMode && e.mods.isLeftButtonDown() && ! e.mods.isPopupMenu())
    {
        isDrawingSketch = true;
        sketchPoints.clear();
        sketchPoints.push_back (pos);
        return;
    }

    grabKeyboardFocus();

    // The frequency scale: drag to zoom and move
    if (e.mods.isLeftButtonDown() && ! e.mods.isPopupMenu() && isOnFrequencyScale (pos))
    {
        isScaleDrag = true;
        viewAtDragStart = view;
        dragStartPos = pos;
        return;
    }

    int band = findBandAtPosition (pos);

    // Right-click context menu
    if (e.mods.isPopupMenu())
    {
        if (band >= 0)
            showBandContextMenu (band);
        else
            showEmptySpaceContextMenu (xToFrequency (pos.x), yToGain (pos.y) / juce::jmax (0.05f, getGainScale()));
        return;
    }

    // Second press of a double-click: mouseDoubleClick decides what it does
    if (e.getNumberOfClicks() >= 2)
        return;

    const auto mods = toMods (e.mods);
    dragMods = mods;
    dragStartPos = pos;
    lockedAxis = GraphGestures::Axis::Free;
    pressedBand = band;

    if (band >= 0)
    {
        pressedBandWasSelected = isBandSelected (band);

        switch (GraphGestures::dotClickFor (mods))
        {
            case GraphGestures::DotClick::ToggleSelection:
                // Adding happens now; removing waits for mouse-up so that a
                // Cmd-drag (Q) on an already selected dot keeps the group.
                if (! pressedBandWasSelected)
                    setBandInSelection (band, true);
                else
                    selectedBand = band;
                break;

            case GraphGestures::DotClick::RangeSelect:
                if (! pressedBandWasSelected)
                    selectRangeTo (band);
                else
                    selectedBand = band;
                break;

            case GraphGestures::DotClick::Select:
            case GraphGestures::DotClick::NextShape:
            case GraphGestures::DotClick::NextSlope:
            case GraphGestures::DotClick::ToggleBypass:
                if (! pressedBandWasSelected)
                    selectOnly (band);
                else
                    selectedBand = band;
                break;
        }

        isDragging = true;
    }
    else if (! mods.cmd && ! mods.shift && isOnCompositeCurve (pos))
    {
        // Pull a new band out of the overall curve
        bandCreatedOnPress = createBand (xToFrequency (pos.x), 0.0f, FilterType::Bell, mods.alt);
        isDragging = bandCreatedOnPress >= 0;
    }
    else if (mods.cmd || numSelected() == 0)
    {
        // Create: Cmd-click always, plain click only when nothing is selected
        // (with a selection, a plain click deselects instead).
        // Hold-to-capture: freeze the analyser and label its peaks while the
        // mouse is held, so the new band can be dragged onto a peak.
        spectrumGrabHeld = true;
        updateFreezeState();

        float clickFreq = xToFrequency (pos.x);
        float peakFreq = mods.cmd ? 0.0f : spectrumAnalyzerPost.findNearestPeak (clickFreq, 0.3f);

        if (peakFreq > 0.0f)
            bandCreatedOnPress = createBand (peakFreq, 0.0f, FilterType::Bell, mods.alt);   // spectrum grab
        else
            bandCreatedOnPress = createBand (clickFreq, yToGain (pos.y) / juce::jmax (0.05f, getGainScale()), FilterType::Bell, mods.alt);

        isDragging = bandCreatedOnPress >= 0;
    }
    else
    {
        // Background with a selection: deselect, and a drag draws a selection box
        marqueeAdditive = mods.shift;
        selectionBeforeMarquee = selection;
        if (! marqueeAdditive)
            clearSelection();
        marqueeActive = true;
        marqueeRect = { pos, pos };
        isDragging = false;
    }

    snapshotSelection();
    notifySelection();
}

void EqCurveDisplay::applyDrag (juce::Point<float> offset, const GraphGestures::Mods& mods)
{
    using namespace GraphGestures;

    if (mods.alt)
    {
        if (lockedAxis == Axis::Free)
            lockedAxis = resolveAxisLock (offset.x, offset.y);
    }
    else
    {
        lockedAxis = Axis::Free;
    }

    float dx = offset.x, dy = offset.y;
    if (mods.alt && lockedAxis == Axis::Free)
        return; // still deciding which axis the user means
    if (lockedAxis == Axis::Horizontal) dy = 0.0f;
    if (lockedAxis == Axis::Vertical)   dx = 0.0f;

    const float scale = fineScale (mods);
    const float h = (float) getHeight();
    const float gainScale = juce::jmax (0.05f, getGainScale());
    const float pixelsPerDb = h / (displayMaxDB - displayMinDB) * gainScale;
    const auto target = dragTargetFor (mods);

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! selection[(size_t) b])
            continue;
        const auto& s = dragStart[(size_t) b];

        setParamValue (b, ParamIDs::kFrequency,
                       dragFrequency (s.freq, dx, (float) getWidth() / view.span,
                                      Constants::kMinFrequency, Constants::kMaxFrequency, scale));

        if (target == DragTarget::FrequencyQ)
            setParamValue (b, ParamIDs::kQ, dragQ (s.q, dy, Constants::kMinQ, Constants::kMaxQ, scale));
        else
            setParamValue (b, ParamIDs::kGain,
                           dragGain (s.gain, dy, pixelsPerDb, Constants::kMinGain, Constants::kMaxGain, scale));
    }
}

void EqCurveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (isDrawingSketch)
    {
        sketchPoints.push_back (e.position);
        repaint();
        return;
    }

    if (isScaleDrag)
    {
        // Up zooms in around the point that was grabbed, sideways moves along
        const float w = (float) juce::jmax (1, getWidth());
        setView (viewAtDragStart.zoomed (std::exp2 ((e.position.y - dragStartPos.y) / 60.0f), dragStartPos.x / w)
                                .moved ((e.position.x - dragStartPos.x) / w));
        return;
    }

    if (marqueeActive)
    {
        marqueeRect = juce::Rectangle<float> (dragStartPos, e.position);
        selection = marqueeAdditive ? selectionBeforeMarquee : std::array<bool, Constants::kMaxBands> {};
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (bands().isUsed (b) && marqueeRect.contains (getDotPosition (b)))
                selection[(size_t) b] = true;
        selectedBand = -1;
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (selection[(size_t) b]) { selectedBand = b; break; }
        repaint();
        return;
    }

    if (! isDragging || numSelected() == 0)
        return;

    auto offset = e.position - dragStartPos;
    if (! dragMoved)
    {
        if (offset.getDistanceFromOrigin() < 2.0f)
            return; // a click, not a drag
        dragMoved = true;
        beginDragGestures();
    }

    // Changing Shift or Cmd mid-drag re-anchors, so the band does not jump
    // when the scale or the vertical target changes.
    const auto mods = toMods (e.mods);
    if (mods.shift != dragMods.shift || mods.cmd != dragMods.cmd)
    {
        snapshotSelection();
        dragStartPos = e.position;
        offset = {};
        lockedAxis = GraphGestures::Axis::Free;
    }
    if (mods.alt != dragMods.alt)
        lockedAxis = GraphGestures::Axis::Free;
    dragMods = mods;

    applyDrag (offset, mods);

    // Pulled past the top or bottom: show a wider range, and go on from there
    if (GraphGestures::dragTargetFor (mods) == GraphGestures::DragTarget::FrequencyGain)
    {
        const auto rangeBefore = currentRange;
        for (int b : getSelectedBands())
            growRangeFor (getParamValue (b, ParamIDs::kGain) * getGainScale());
        if (currentRange != rangeBefore)
        {
            snapshotSelection();
            dragStartPos = e.position;
        }
    }
}

void EqCurveDisplay::applyDotClick (GraphGestures::DotClick action)
{
    const bool bypass = pressedBand >= 0 && ! bands().isOn (pressedBand, ParamIDs::kBypass);

    for (int b : getSelectedBands())
    {
        if (action == GraphGestures::DotClick::NextShape)
            setParamValue (b, ParamIDs::kType,
                           (float) GraphGestures::cycle ((int) bands().getType (b), ParamIDs::getFilterTypeNames().size()));
        else if (action == GraphGestures::DotClick::NextSlope)
            bands().nextSlope (b);
        else if (action == GraphGestures::DotClick::ToggleBypass)
            setParamValue (b, ParamIDs::kBypass, bypass ? 1.0f : 0.0f);
    }
}

void EqCurveDisplay::mouseUp (const juce::MouseEvent& e)
{
    if (isDrawingSketch)
    {
        isDrawingSketch = false;
        processSketch();
        sketchPoints.clear();
        repaint();
        return;
    }

    if (std::exchange (isScaleDrag, false))
        return;

    if (marqueeActive)
    {
        marqueeActive = false;
        notifySelection();
        return;
    }

    endDragGestures();

    // A click without a drag on a dot: the deferred click actions
    if (isDragging && ! dragMoved && pressedBand >= 0 && bandCreatedOnPress < 0
        && e.getNumberOfClicks() < 2)
    {
        const auto action = GraphGestures::dotClickFor (toMods (e.mods));
        if (action == GraphGestures::DotClick::NextShape || action == GraphGestures::DotClick::NextSlope
            || action == GraphGestures::DotClick::ToggleBypass)
            applyDotClick (action);
        else if (action == GraphGestures::DotClick::ToggleSelection && pressedBandWasSelected)
            setBandInSelection (pressedBand, false);
        else if (action == GraphGestures::DotClick::Select && numSelected() > 1)
            selectOnly (pressedBand);
        notifySelection();
    }

    isDragging = false;
    pressedBand = -1;

    if (spectrumGrabHeld)
    {
        spectrumGrabHeld = false;
        updateFreezeState();
    }
}

void EqCurveDisplay::mouseMove (const juce::MouseEvent& e)
{
    int band = findBandAtPosition (e.position);

    bool needsRepaint = false;
    if (band != hoveredBand)
    {
        hoveredBand = band;
        needsRepaint = true;
    }

    // Preview curve: only where a plain click would create a band
    const bool onScale = isOnFrequencyScale (e.position);
    const bool onCurve = band < 0 && ! onScale && isOnCompositeCurve (e.position);
    setMouseCursor (onScale ? juce::MouseCursor::UpDownLeftRightResizeCursor
                    : onCurve ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    bool shouldShowPreview = (band < 0 && ! onScale && ! isDragging && numSelected() == 0
                              && ! getHelpButtonRect().contains (e.position));
    if (shouldShowPreview != showPreview
        || (shouldShowPreview && (std::abs (previewMouseX - e.position.x) > 0.5f
                               || std::abs (previewMouseY - e.position.y) > 0.5f)))
    {
        showPreview = shouldShowPreview;
        previewMouseX = e.position.x;
        previewMouseY = e.position.y;
        needsRepaint = true;
    }

    if (needsRepaint)
        repaint();
}

void EqCurveDisplay::mouseExit (const juce::MouseEvent&)
{
    if (showPreview || hoveredBand >= 0)
    {
        showPreview = false;
        hoveredBand = -1;
        repaint();
    }
}

void EqCurveDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (sketchMode || showShortcutHelp || getHelpButtonRect().contains (e.position))
        return;
    for (int i = 0; i < 4; ++i)
        if (getRangeButtonRect (i).contains (e.position))
            return;

    if (isOnFrequencyScale (e.position))
    {
        setView ({});
        return;
    }

    const auto mods = toMods (e.mods);
    const int shape = GraphGestures::shapeForCreationAt (e.position.x / (float) juce::jmax (1, getWidth()));

    // The first press of this double-click already made a band here: just
    // give it the shape for this spot (cut filter at the edges).
    if (bandCreatedOnPress >= 0)
    {
        if (shape != 0)
        {
            setParamValue (bandCreatedOnPress, ParamIDs::kType, (float) shape);
            setParamValue (bandCreatedOnPress, ParamIDs::kGain, 0.0f);
        }
        bandCreatedOnPress = -1;
        repaint();
        return;
    }

    int band = findBandAtPosition (e.position);
    if (band >= 0)
    {
        selectOnly (band);
        notifySelection();
        openValueEditor (band, 0);
        return;
    }

    const float gain = (shape == 0) ? yToGain (e.position.y) / juce::jmax (0.05f, getGainScale()) : 0.0f;
    if (createBand (xToFrequency (e.position.x), gain, static_cast<FilterType> (shape), mods.alt) >= 0)
        notifySelection();
}

void EqCurveDisplay::mouseWheelMove (const juce::MouseEvent& e,
                                      const juce::MouseWheelDetails& wheel)
{
    using namespace GraphGestures;

    if (isOnFrequencyScale (e.position))
    {
        const float direction = wheel.isReversed ? -1.0f : 1.0f;
        setView (view.zoomed (std::exp2 (-direction * wheel.deltaY * 1.5f), e.position.x / (float) juce::jmax (1, getWidth()))
                     .moved (direction * wheel.deltaX * 0.5f));
        return;
    }

    int band = findBandAtPosition (e.position);
    if (band < 0)
        band = selectedBand;
    if (band < 0)
    {
        Component::mouseWheelMove (e, wheel);
        return;
    }

    float delta = std::abs (wheel.deltaY) > 1.0e-9f ? wheel.deltaY : -wheel.deltaX;
    if (wheel.isReversed)
        delta = -delta;
    if (std::abs (delta) < 1.0e-9f)
        return;

    const auto mods = toMods (e.mods);
    const float scale = fineScale (mods);

    // Over a selected dot the wheel moves the whole selection, otherwise just that band
    std::array<bool, Constants::kMaxBands> targets {};
    if (isBandSelected (band))
        targets = selection;
    else
        targets[(size_t) band] = true;

    auto isCut = [this] (int b)
    {
        auto t = static_cast<FilterType> ((int) getParamValue (b, ParamIDs::kType));
        return t == FilterType::HighPass || t == FilterType::LowPass;
    };

    const auto target = wheelTargetFor (mods, isCut (band));
    const int slopeSteps = (target == WheelTarget::Slope && ! mods.shift) ? consumeSlopeSteps (slopeWheelAccumulator, delta) : 0;

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! targets[(size_t) b])
            continue;

        switch (target)
        {
            case WheelTarget::Q:
                setParamValue (b, ParamIDs::kQ,
                               wheelQ (getParamValue (b, ParamIDs::kQ), delta, Constants::kMinQ, Constants::kMaxQ, scale));
                break;

            case WheelTarget::Slope:
                if (! isCut (b))
                    break;
                if (mods.shift)     // any slope between the steps
                {
                    const auto type = bands().getType (b);
                    const double slope = Slope::clampFor (type, getParamValue (b, ParamIDs::kSlope));
                    setParamValue (b, ParamIDs::kSlope, juce::jlimit (0.0f, (float) Slope::kMax, (float) slope + delta * kSlopePerWheelUnit));
                }
                else
                {
                    for (int i = 0; i < std::abs (slopeSteps); ++i)
                        bands().stepSlope (b, slopeSteps > 0 ? 1 : -1);
                }
                break;

            case WheelTarget::Gain:
                setParamValue (b, ParamIDs::kGain,
                               wheelDb (getParamValue (b, ParamIDs::kGain), delta,
                                        Constants::kMinGain, Constants::kMaxGain, scale));
                break;

            case WheelTarget::DynamicRange:
            case WheelTarget::GainAndRange:
            {
                // Dynamic range on a static band turns it into a dynamic band
                if (getParamValue (b, ParamIDs::kDynEnabled) < 0.5f)
                    setParamValue (b, ParamIDs::kDynEnabled, 1.0f);

                const float range = getParamValue (b, ParamIDs::kDynRange);
                if (target == WheelTarget::GainAndRange)
                {
                    // Reverse-linked: gain goes one way, range the other, so the
                    // band's loudest-moment response stays where it was.
                    const float g0 = getParamValue (b, ParamIDs::kGain);
                    const float g1 = wheelDb (g0, delta, Constants::kMinGain, Constants::kMaxGain, scale);
                    setParamValue (b, ParamIDs::kGain, g1);
                    setParamValue (b, ParamIDs::kDynRange,
                                   juce::jlimit (Constants::kMinRange, Constants::kMaxRange, range - (g1 - g0)));
                }
                else
                {
                    setParamValue (b, ParamIDs::kDynRange,
                                   wheelDb (range, delta, Constants::kMinRange, Constants::kMaxRange, scale));
                }
                break;
            }
        }
    }
    repaint();
}

// --- Keyboard ---

void EqCurveDisplay::nudgeSelection (int dFreq, int dGain, int dQ, bool fine)
{
    const float scale = fine ? GraphGestures::kFineFactor : 1.0f;
    auto& apvts = processor.getAPVTS();

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! selection[(size_t) b])
            continue;

        const char* id = dFreq != 0 ? ParamIDs::kFrequency : (dGain != 0 ? ParamIDs::kGain : ParamIDs::kQ);
        auto* p = apvts.getParameter (ParamIDs::bandParam (b, id));
        if (p == nullptr)
            continue;

        float v = getParamValue (b, id);
        if (dFreq != 0)
            v = GraphGestures::nudgeFrequency (v, dFreq, Constants::kMinFrequency, Constants::kMaxFrequency, scale);
        else if (dGain != 0)
            v = juce::jlimit (Constants::kMinGain, Constants::kMaxGain,
                              v + (float) dGain * GraphGestures::kArrowDb * scale);
        else
            v = GraphGestures::nudgeQ (v, dQ, Constants::kMinQ, Constants::kMaxQ, scale);

        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }
    repaint();
}

bool EqCurveDisplay::keyPressed (const juce::KeyPress& key)
{
    const auto m = key.getModifiers();
    const int code = key.getKeyCode();

    if (key.getTextCharacter() == '?' || (code == '/' && m.isShiftDown()))
    {
        setShortcutHelpVisible (! showShortcutHelp);
        return true;
    }

    if (code == juce::KeyPress::escapeKey)
    {
        if (showShortcutHelp)
            setShortcutHelpVisible (false);
        else
        {
            clearSelection();
            notifySelection();
        }
        return true;
    }

    if (m.isCommandDown() && (code == 'A' || code == 'a'))
    {
        selectAllActive();
        notifySelection();
        return true;
    }

    if (numSelected() == 0)
        return false;

    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        deleteSelectedBands();
        return true;
    }

    const bool fine = m.isShiftDown();
    if (code == juce::KeyPress::leftKey)  { nudgeSelection (-1, 0, 0, fine); return true; }
    if (code == juce::KeyPress::rightKey) { nudgeSelection (+1, 0, 0, fine); return true; }
    if (code == juce::KeyPress::upKey)
    {
        m.isCommandDown() ? nudgeSelection (0, 0, +1, fine) : nudgeSelection (0, +1, 0, fine);
        return true;
    }
    if (code == juce::KeyPress::downKey)
    {
        m.isCommandDown() ? nudgeSelection (0, 0, -1, fine) : nudgeSelection (0, -1, 0, fine);
        return true;
    }

    return false;
}

void EqCurveDisplay::modifierKeysChanged (const juce::ModifierKeys&)
{
    if (hoveredBand >= 0 || numSelected() > 0)
        repaint();
}

// --- Value entry ---

void EqCurveDisplay::openValueEditor (int band, int field)
{
    if (valueEditor == nullptr)
    {
        valueEditor = std::make_unique<ValueEntryEditor>();
        valueEditor->setJustification (juce::Justification::centred);
        valueEditor->setSelectAllWhenFocused (true);
        valueEditor->setFont (pfs::Fonts::getMono (13.0f));
        valueEditor->setColour (juce::TextEditor::backgroundColourId, ColourPalette::controlBar().withAlpha (0.97f));
        valueEditor->setColour (juce::TextEditor::textColourId, ColourPalette::textBright());
        valueEditor->setColour (juce::TextEditor::outlineColourId, ColourPalette::bandColour (band));
        valueEditor->setColour (juce::TextEditor::focusedOutlineColourId, ColourPalette::bandColour (band));
        valueEditor->onReturnKey = [this] { closeValueEditor (true); };
        valueEditor->onEscapeKey = [this] { closeValueEditor (false); };
        valueEditor->onFocusLost = [this] { juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<EqCurveDisplay> (this)]
                                                                            { if (sp != nullptr && sp->valueEditor != nullptr && ! sp->valueEditor->hasKeyboardFocus (true)) sp->closeValueEditor (true); }); };
        valueEditor->onTab = [this] (bool backwards)
        {
            commitValueEditor();
            openValueEditor (valueEditBand, GraphGestures::cycle (valueEditField, 3, backwards ? -1 : 1));
        };
        addAndMakeVisible (*valueEditor);
    }

    valueEditBand = band;
    valueEditField = field;

    juce::String text;
    if (field == 0)      text = FrequencyUtils::formatFrequency (getParamValue (band, ParamIDs::kFrequency));
    else if (field == 1) text = pfs::ValueText::fixed (getParamValue (band, ParamIDs::kGain), 1) + " dB";
    else                 text = pfs::ValueText::fixed (getParamValue (band, ParamIDs::kQ), 2);

    const auto [x, y] = getDotPosition (band);
    auto r = juce::Rectangle<float> (x - 45.0f, y - 44.0f, 90.0f, 22.0f);
    if (r.getY() < 24.0f) r.setY (y + 18.0f);
    r = r.constrainedWithin (getLocalBounds().toFloat().reduced (2.0f));

    valueEditor->setBounds (r.toNearestInt());
    valueEditor->setText (text, false);
    valueEditor->grabKeyboardFocus();
    valueEditor->selectAll();
    repaint();
}

bool EqCurveDisplay::commitValueEditor()
{
    if (valueEditor == nullptr || valueEditBand < 0)
        return false;

    const auto text = valueEditor->getText().trim();
    float v = 0.0f;
    const char* id = ParamIDs::kFrequency;

    if (valueEditField == 0)
    {
        v = GraphGestures::parseFrequency (text.toRawUTF8());
        if (v <= 0.0f) return false;
        v = juce::jlimit (Constants::kMinFrequency, Constants::kMaxFrequency, v);
    }
    else
    {
        auto num = text.retainCharacters ("0123456789.-+");
        if (num.isEmpty()) return false;
        v = num.getFloatValue();
        if (valueEditField == 1) { id = ParamIDs::kGain; v = juce::jlimit (Constants::kMinGain, Constants::kMaxGain, v); }
        else                     { id = ParamIDs::kQ;    v = juce::jlimit (Constants::kMinQ, Constants::kMaxQ, v); }
    }

    if (auto* p = processor.getAPVTS().getParameter (ParamIDs::bandParam (valueEditBand, id)))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }
    return true;
}

void EqCurveDisplay::closeValueEditor (bool commit)
{
    if (valueEditor == nullptr)
        return;
    if (commit)
        commitValueEditor();

    // Delete after this call stack unwinds (we may be inside the editor's own callback)
    auto* dying = valueEditor.release();
    removeChildComponent (dying);
    juce::MessageManager::callAsync ([dying] { delete dying; });
    valueEditBand = -1;
    grabKeyboardFocus();
    repaint();
}

void EqCurveDisplay::showBandContextMenu (int band)
{
    // On a selected band the menu is about the whole selection
    const auto targets = isBandSelected (band) ? getSelectedBands() : std::vector<int> { band };
    const auto forAll = [this, targets] (std::function<void (int)> action)
    {
        return [this, targets, action = std::move (action)]
        {
            for (int b : targets)
                action (b);
            repaint();
        };
    };
    const auto setAll = [this, forAll] (const char* suffix, float value)
    {
        return forAll ([this, suffix, value] (int b) { setParamValue (b, suffix, value); });
    };

    const auto type = bands().getType (band);
    const bool bypassed = bands().isOn (band, ParamIDs::kBypass);
    juce::PopupMenu menu;
    menu.addItem ("Bypass", true, bypassed, setAll (ParamIDs::kBypass, bypassed ? 0.0f : 1.0f));
    menu.addItem ("Delete", [this, targets]
    {
        for (int b : targets)
        {
            setParamValue (b, ParamIDs::kActive, 0.0f);
            setBandInSelection (b, false);
        }
        hoveredBand = -1;
        notifySelection();
    });
    menu.addSeparator();

    juce::PopupMenu typeMenu;
    const auto typeNames = ParamIDs::getFilterTypeNames();
    for (int i = 0; i < typeNames.size(); ++i)
        typeMenu.addItem (typeNames[i], true, i == (int) type, setAll (ParamIDs::kType, (float) i));
    menu.addSubMenu ("Shape", typeMenu);

    juce::PopupMenu slopeMenu;
    const double slope = Slope::clampFor (type, getParamValue (band, ParamIDs::kSlope));
    for (double step : Slope::kSteps)
        if (Slope::clampFor (type, step) == step)
            slopeMenu.addItem (ParamIDs::slopeToText (step), true, std::abs (slope - step) < 0.05, setAll (ParamIDs::kSlope, (float) step));
    menu.addSubMenu ("Slope", slopeMenu, Slope::appliesTo (type));

    juce::PopupMenu stereoMenu;
    const auto stereoNames = ParamIDs::getStereoPlacementNames();
    for (int i = 0; i < stereoNames.size(); ++i)
        stereoMenu.addItem (stereoNames[i], true, i == (int) getParamValue (band, ParamIDs::kStereo), setAll (ParamIDs::kStereo, (float) i));
    menu.addSubMenu ("Stereo", stereoMenu);

    const auto split = [this, band] (StereoPlacement first, StereoPlacement second)
    {
        return [this, band, first, second]
        {
            if (const int other = bands().split (band, first, second); other >= 0)
                selectBands ({ band, other });
        };
    };
    const bool roomToSplit = bands().findFree() >= 0;
    menu.addItem ("Split into Left and Right", roomToSplit, false, split (StereoPlacement::Left, StereoPlacement::Right));
    menu.addItem ("Split into Mid and Side", roomToSplit, false, split (StereoPlacement::Mid, StereoPlacement::Side));

    menu.addSeparator();
    menu.addItem ("Invert Gain", GraphGestures::shapeHasGain (type), false, forAll ([this] (int b) { bands().invertGain (b); }));
    menu.addItem ("Reset", forAll ([this] (int b)
    {
        const float hz = getParamValue (b, ParamIDs::kFrequency);
        bands().reset (b);
        setParamValue (b, ParamIDs::kFrequency, hz);
    }));
    menu.addItem ("Copy", [this, targets] { juce::SystemClipboard::copyTextToClipboard (bands().toText (targets)); });
    menu.addItem ("Paste Over This Band", BandEditor::isBandText (juce::SystemClipboard::getTextFromClipboard()), false,
                  [this, band] { bands().replaceFromText (band, juce::SystemClipboard::getTextFromClipboard()); repaint(); });

    // MIDI learn
    menu.addSeparator();
    static const std::pair<const char*, const char*> learnable[] = {
        { ParamIDs::kFrequency, "Frequency" }, { ParamIDs::kGain, "Gain" }, { ParamIDs::kQ, "Q" },
        { ParamIDs::kSlope, "Slope" }, { ParamIDs::kBypass, "Bypass" },
        { ParamIDs::kDynThresh, "Dyn Threshold" }, { ParamIDs::kDynRange, "Dyn Range" },
        { ParamIDs::kDynAttack, "Dyn Attack" }, { ParamIDs::kDynRelease, "Dyn Release" } };
    juce::PopupMenu learnMenu;
    const auto mappings = processor.getMidiLearnManager().getMappings();
    for (const auto& [suffix, name] : learnable)
    {
        const auto id = ParamIDs::bandParam (band, suffix);
        juce::String label (name);
        for (const auto& [cc, mapping] : mappings)
            if (mapping.parameterID == id)
                label << " (CC " << cc << ")";
        learnMenu.addItem (label, [this, id] { processor.getMidiLearnManager().startLearn (id); });
    }
    learnMenu.addSeparator();
    learnMenu.addItem ("Clear All Band Mappings", [this, band]
    {
        for (const auto& entry : learnable)
            processor.getMidiLearnManager().removeMapping (ParamIDs::bandParam (band, entry.first));
    });
    menu.addSubMenu ("MIDI Learn", learnMenu);

    menu.setLookAndFeel (&getLookAndFeel());
    menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this));
}

void EqCurveDisplay::showEmptySpaceContextMenu (float freq, float gain)
{
    std::vector<int> used;
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (bands().isUsed (b))
            used.push_back (b);

    juce::PopupMenu menu;
    menu.addItem ("Add Band Here", bands().findFree() >= 0, false, [this, freq, gain]
    {
        createBand (freq, gain, FilterType::Bell, false);
        notifySelection();
    });
    menu.addSeparator();
    menu.addItem ("Copy All Bands", ! used.empty(), false,
                  [this, used] { juce::SystemClipboard::copyTextToClipboard (bands().toText (used)); });
    menu.addItem ("Paste Bands", BandEditor::isBandText (juce::SystemClipboard::getTextFromClipboard()), false, [this] { pasteBands(); });
    menu.addItem ("Invert All Gains", ! used.empty(), false, [this, used]
    {
        for (int b : used)
            bands().invertGain (b);
    });
    menu.addItem ("Delete All Bands", ! used.empty(), false, [this]
    {
        selectAllActive();
        deleteSelectedBands();
    });
    menu.addSeparator();
    auto* gainQ = processor.getAPVTS().getParameter (ParamIDs::kGainQ);
    menu.addItem ("Bells Narrow with Gain", true, gainQ->getValue() >= 0.5f,
                  [gainQ] { gainQ->setValueNotifyingHost (gainQ->getValue() >= 0.5f ? 0.0f : 1.0f); });
    menu.addItem ("Show All Frequencies", view.isZoomed(), false, [this] { setView ({}); });

    menu.setLookAndFeel (&getLookAndFeel());
    menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this));
}

// --- Band Clipboard ---

void EqCurveDisplay::copySelectedBands()
{
    if (const auto selected = getSelectedBands(); ! selected.empty())
        juce::SystemClipboard::copyTextToClipboard (bands().toText (selected));
}

void EqCurveDisplay::pasteBands()
{
    selectBands (bands().addFromText (juce::SystemClipboard::getTextFromClipboard()));
}

// --- EQ Sketch ---

void EqCurveDisplay::drawSketchPath (juce::Graphics& g)
{
    if (sketchPoints.size() < 2)
        return;

    juce::Path path;
    path.startNewSubPath (sketchPoints[0]);
    for (size_t i = 1; i < sketchPoints.size(); ++i)
        path.lineTo (sketchPoints[i]);

    g.setColour (juce::Colour (0xaaffcc00));
    g.strokePath (path, juce::PathStrokeType (2.0f));
}

void EqCurveDisplay::processSketch()
{
    if (sketchPoints.size() < 3)
        return;

    // Resample sketch points to 512-point log-frequency grid
    constexpr int gridSize = 512;
    std::vector<float> sketchCurve (gridSize, 0.0f);
    float w = (float) getWidth();

    for (int i = 0; i < gridSize; ++i)
    {
        float x = (float) i / (float) (gridSize - 1) * w;

        // Find nearest sketch points and interpolate
        float bestDist = 999999.0f;
        float value = 0.0f;
        for (auto& pt : sketchPoints)
        {
            float dist = std::abs (pt.x - x);
            if (dist < bestDist)
            {
                bestDist = dist;
                value = yToGain (pt.y);
            }
        }
        sketchCurve[(size_t) i] = value;
    }

    // Smooth with 5-point moving average
    std::vector<float> smoothed (gridSize, 0.0f);
    for (int i = 0; i < gridSize; ++i)
    {
        float sum = 0.0f;
        int count = 0;
        for (int j = i - 2; j <= i + 2; ++j)
        {
            if (j >= 0 && j < gridSize)
            {
                sum += sketchCurve[(size_t) j];
                ++count;
            }
        }
        smoothed[(size_t) i] = sum / (float) count;
    }

    // Peak-pick: find up to 8 significant peaks/valleys
    struct SketchBand { float freq; float gain; float q; };
    std::vector<SketchBand> matchBands;

    std::vector<float> residual = smoothed;

    for (int iter = 0; iter < 8; ++iter)
    {
        int peakIdx = 0;
        float peakAbs = 0.0f;
        for (int i = 2; i < gridSize - 2; ++i)
        {
            float absVal = std::abs (residual[(size_t) i]);
            if (absVal > peakAbs)
            {
                peakAbs = absVal;
                peakIdx = i;
            }
        }

        if (peakAbs < 1.0f)
            break;

        float peakX = (float) peakIdx / (float) (gridSize - 1) * w;
        float freq = xToFrequency (peakX);
        float gain = residual[(size_t) peakIdx];

        // Estimate Q from peak width
        float halfGain = peakAbs * 0.5f;
        int leftIdx = peakIdx, rightIdx = peakIdx;
        for (int i = peakIdx - 1; i >= 0; --i)
        {
            if (std::abs (residual[(size_t) i]) < halfGain) { leftIdx = i; break; }
            leftIdx = i;
        }
        for (int i = peakIdx + 1; i < gridSize; ++i)
        {
            if (std::abs (residual[(size_t) i]) < halfGain) { rightIdx = i; break; }
            rightIdx = i;
        }

        float leftFreq = xToFrequency ((float) leftIdx / (float) (gridSize - 1) * w);
        float rightFreq = xToFrequency ((float) rightIdx / (float) (gridSize - 1) * w);
        float bw = rightFreq - leftFreq;
        float q = (bw > 0.0f) ? freq / bw : 1.0f;
        q = juce::jlimit (0.1f, 10.0f, q);
        gain = juce::jlimit (-15.0f, 15.0f, gain);

        matchBands.push_back ({ freq, gain, q });

        // Subtract bell response from residual
        for (int i = 0; i < gridSize; ++i)
        {
            float bx = (float) i / (float) (gridSize - 1) * w;
            float bf = xToFrequency (bx);
            float logRatio = std::log2 (bf / freq);
            float bellMag = gain * std::exp (-0.5f * logRatio * logRatio * q * q * 4.0f);
            residual[(size_t) i] -= bellMag;
        }
    }

    for (const auto& mb : matchBands)
        bands().add (mb.freq, mb.gain, FilterType::Bell, mb.q);
}

// --- Interaction overlays: selection box, value entry label, hints, cheat sheet ---

namespace
{
   #if JUCE_MAC
    const juce::String kCmd = "Cmd", kAlt = "Opt";
   #else
    const juce::String kCmd = "Ctrl", kAlt = "Alt";
   #endif
}

juce::Rectangle<float> EqCurveDisplay::getHelpButtonRect() const
{
    return getRangeButtonRect (0).translated (-28.0f, 0.0f).withWidth (22.0f);
}

void EqCurveDisplay::drawHelpButton (juce::Graphics& g)
{
    auto rect = getHelpButtonRect();
    g.setColour (showShortcutHelp ? ColourPalette::compositeCurve().withAlpha (0.35f)
                                  : ColourPalette::knobBackground());
    g.fillRoundedRectangle (rect, 3.0f);
    g.setColour (ColourPalette::gridLine().withAlpha (0.5f));
    g.drawRoundedRectangle (rect, 3.0f, 0.5f);
    g.setColour (showShortcutHelp ? ColourPalette::textBright() : ColourPalette::axisText());
    g.setFont (pfs::Fonts::getBold (12.0f));
    g.drawText ("?", rect, juce::Justification::centred, false);
}

void EqCurveDisplay::drawModifierHint (juce::Graphics& g)
{
    // One line of context help at the bottom of the graph: what the mouse does
    // right now, given the band under it and the modifiers held.
    const auto mods = juce::ModifierKeys::currentModifiers;
    const bool overDot = hoveredBand >= 0;
    const bool hasSelection = numSelected() > 0;
    if (! overDot && ! (hasSelection && (mods.isCommandDown() || mods.isAltDown() || mods.isShiftDown()))
        && ! isDragging)
        return;

    juce::String text;
    if (isDragging && dragMoved)
    {
        if (mods.isAltDown())
            text = lockedAxis == GraphGestures::Axis::Vertical ? "Locked: vertical only" : "Locked: frequency only";
        else if (mods.isCommandDown())
            text = "Dragging Q (up = narrower)";
        else
            text = "Dragging frequency + gain";
        if (mods.isShiftDown())
            text << "  |  fine";
    }
    else if (mods.isCommandDown() && mods.isAltDown())
        text = kCmd + "+" + kAlt + ": click = next shape  |  wheel = gain + range (linked)";
    else if (mods.isAltDown() && mods.isShiftDown())
        text = kAlt + "+Shift: click = next slope";
    else if (mods.isCommandDown())
        text = kCmd + ": drag = Q  |  wheel = gain  |  click = add to selection";
    else if (mods.isAltDown())
        text = kAlt + ": click = bypass  |  drag = lock axis  |  wheel = dynamic range";
    else if (mods.isShiftDown())
        text = "Shift: fine drag/wheel  |  click = select range";
    else
        text = "Drag: freq/gain   Wheel: Q   " + kCmd + ": Q/gain   " + kAlt + ": lock/range   "
             "Shift: fine   Double-click: type values   ?: all shortcuts";

    g.setFont (pfs::Fonts::getBody (11.0f));
    const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 14.0f;
    auto r = juce::Rectangle<float> (8.0f, (float) getHeight() - 38.0f, tw, 17.0f);
    g.setColour (ColourPalette::controlBar().withAlpha (0.85f));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (ColourPalette::gridLine().withAlpha (0.6f));
    g.drawRoundedRectangle (r, 4.0f, 0.5f);
    g.setColour (ColourPalette::textBright().withAlpha (0.9f));
    g.drawText (text, r, juce::Justification::centred, false);
}

void EqCurveDisplay::drawShortcutSheet (juce::Graphics& g)
{
    struct Row { juce::String keys, action; };
    const std::vector<std::pair<juce::String, std::vector<Row>>> sections = {
        { "Bands", {
            { "Drag dot", "Frequency + gain (all selected)" },
            { kCmd + " + drag", "Frequency + Q" },
            { kAlt + " + drag", "Lock to one axis" },
            { "Shift + drag / wheel", "Fine adjust" },
            { "Wheel", "Q  (cut filters: slope, Shift: any slope)" },
            { kCmd + " + wheel", "Gain" },
            { kAlt + " + wheel", "Dynamic range (makes band dynamic)" },
            { kCmd + " + " + kAlt + " + wheel", "Gain and range, reverse-linked" },
            { kCmd + " + " + kAlt + " + click", "Next filter shape" },
            { kAlt + " + Shift + click", "Next slope" },
            { kAlt + " + click", "Bypass band" },
            { "Double-click dot", "Type values (Tab: freq/gain/Q, e.g. 2k, A4)" } } },
        { "Create & select", {
            { "Click empty", "New band (if none selected) / deselect" },
            { "Double-click / " + kCmd + " + click", "New band (edges: cut filter)" },
            { kAlt + " + create", "Dynamic band" },
            { kCmd + " + click dot", "Add / remove from selection" },
            { "Shift + click dot", "Select range" },
            { "Drag empty", "Selection box (Shift: add)" },
            { "Drag overall curve", "New band there" },
            { "Drag / wheel on Hz scale", "Zoom and move (double-click: all)" } } },
        { "Keys", {
            { "Left / Right", "Frequency -/+ 1 semitone" },
            { "Up / Down", "Gain -/+ 0.5 dB" },
            { kCmd + " + Up / Down", "Q" },
            { "Delete", "Remove selected bands" },
            { kCmd + " + A  /  Esc", "Select all  /  deselect" },
            { kCmd + " + C  /  V", "Copy  /  paste bands" },
            { "?", "Show / hide this sheet" } } } };

    auto area = getLocalBounds().toFloat().reduced (40.0f, 30.0f);
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillAll();
    g.setColour (ColourPalette::controlBar().withAlpha (0.96f));
    g.fillRoundedRectangle (area, 8.0f);
    g.setColour (ColourPalette::compositeCurve().withAlpha (0.6f));
    g.drawRoundedRectangle (area, 8.0f, 1.0f);

    auto inner = area.reduced (18.0f, 12.0f);
    g.setColour (ColourPalette::textBright());
    g.setFont (pfs::Fonts::getBold (15.0f));
    g.drawText ("Mouse & keyboard", inner.removeFromTop (22.0f), juce::Justification::centredLeft, false);
    g.setFont (pfs::Fonts::getBody (11.0f));
    g.setColour (ColourPalette::axisText());
    g.drawText ("Click anywhere or press Esc to close", inner.removeFromTop (16.0f), juce::Justification::centredLeft, false);
    inner.removeFromTop (6.0f);

    // Two columns: Bands on the left, the rest on the right
    auto left = inner.removeFromLeft (inner.getWidth() * 0.52f);
    auto right = inner.withTrimmedLeft (12.0f);
    const float rowH = juce::jmin (17.0f, (inner.getHeight() - 40.0f) / 17.0f);

    auto drawSection = [&] (juce::Rectangle<float>& col, const juce::String& title, const std::vector<Row>& rows)
    {
        g.setColour (ColourPalette::compositeCurve());
        g.setFont (pfs::Fonts::getBold (12.0f));
        g.drawText (title, col.removeFromTop (rowH + 2.0f), juce::Justification::centredLeft, false);
        g.setFont (pfs::Fonts::getBody (11.5f));
        for (auto& r : rows)
        {
            auto line = col.removeFromTop (rowH);
            auto keyArea = line.removeFromLeft (juce::jmin (150.0f, line.getWidth() * 0.42f));
            g.setColour (ColourPalette::textBright());
            g.drawText (r.keys, keyArea, juce::Justification::centredLeft, true);
            g.setColour (ColourPalette::axisText());
            g.drawText (r.action, line, juce::Justification::centredLeft, true);
        }
        col.removeFromTop (8.0f);
    };

    drawSection (left, sections[0].first, sections[0].second);
    drawSection (right, sections[1].first, sections[1].second);
    drawSection (right, sections[2].first, sections[2].second);
}

void EqCurveDisplay::drawInteractionOverlays (juce::Graphics& g)
{
    if (marqueeActive && ! marqueeRect.isEmpty())
    {
        g.setColour (ColourPalette::compositeCurve().withAlpha (0.10f));
        g.fillRect (marqueeRect);
        g.setColour (ColourPalette::compositeCurve().withAlpha (0.7f));
        g.drawRect (marqueeRect, 1.0f);
    }

    if (valueEditor != nullptr && valueEditBand >= 0)
    {
        static const char* names[] = { "Frequency", "Gain", "Q" };
        auto r = valueEditor->getBounds().toFloat().translated (0.0f, -14.0f).withHeight (13.0f);
        g.setFont (pfs::Fonts::getBody (10.5f));
        g.setColour (ColourPalette::textBright().withAlpha (0.85f));
        g.drawText (juce::String (names[valueEditField]) + "  (Tab: next)", r.expanded (30.0f, 0.0f),
                    juce::Justification::centred, false);
    }

    drawHelpButton (g);

    if (showShortcutHelp)
        drawShortcutSheet (g);
    else
        drawModifierHint (g);
}
