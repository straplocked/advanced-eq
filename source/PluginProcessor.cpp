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

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "parameters/ParameterLayout.h"
#include "parameters/ParameterIDs.h"
#include "presets/StateMigration.h"
#include "utils/MathUtils.h"
#include "ui/LookAndFeel/ColourPalette.h"
#include "ui/components/GraphGestures.h"

AdvancedEQProcessor::AdvancedEQProcessor()
    : AudioProcessor (BusesProperties()
                      .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                      .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undoManager, "AdvancedEQState", ParameterLayout::createLayout()),
      bandEditor (apvts),
      presetManager (apvts),
      midiLearnManager (apvts)
{
    // Initialize band parameter attachments
    for (int i = 0; i < Constants::kMaxBands; ++i)
        bandAttachments[(size_t) i].init (i, apvts);

    // Cache global parameter pointers
    rawOutputGain  = apvts.getRawParameterValue (ParamIDs::kOutputGain);
    rawAnalyzerOn  = apvts.getRawParameterValue (ParamIDs::kAnalyzerOn);
    rawAnalyzerPre = apvts.getRawParameterValue (ParamIDs::kAnalyzerPre);
    rawAnalogMode  = apvts.getRawParameterValue (ParamIDs::kAnalogMode);
    rawOversample  = apvts.getRawParameterValue (ParamIDs::kOversample);
    rawAutoGain    = apvts.getRawParameterValue (ParamIDs::kAutoGain);
    rawPhaseInvert = apvts.getRawParameterValue (ParamIDs::kPhaseInvert);
    rawAnalyzerRes = apvts.getRawParameterValue (ParamIDs::kAnalyzerRes);
    rawProcessMode = apvts.getRawParameterValue (ParamIDs::kProcessMode);
    rawOutputWidth = apvts.getRawParameterValue (ParamIDs::kOutputWidth);
    rawOutputPan   = apvts.getRawParameterValue (ParamIDs::kOutputPan);
    rawLPQuality   = apvts.getRawParameterValue (ParamIDs::kLinearPhaseQuality);
    rawGainQ       = apvts.getRawParameterValue (ParamIDs::kGainQ);
    rawPanMode     = apvts.getRawParameterValue (ParamIDs::kPanMode);
    rawBypass      = apvts.getRawParameterValue (ParamIDs::kPluginBypass);

    presetManager.applyUserDefault();       // before anything can be undone
    presetManager.setUndoableChangeHandler ([this] (const std::function<void()>& change)
    {
        // copyState() hands pending changes to the undo manager
        apvts.copyState();
        undoManager.beginNewTransaction();
        change();
        apvts.copyState();
        undoManager.beginNewTransaction();
    });

    trackLink.setCutHandler ([this] (const pfs::link::CutRequest& cut) { addCut (cut); });
    trackLink.setChangeHandler ([this] { sessionStateChanged(); });
    eqPublisher = std::make_unique<EqLink::Publisher> (trackLink.getId(), bandEditor, apvts, undoManager,
        EqLink::Publisher::Source { [this] (EqLink::State& state) { describeForOthers (state); },
                                    [this] { apvts.copyState(); undoManager.beginNewTransaction(); },
                                    [this] (const auto& values) { presetManager.applyValues (values); },
                                    [this] (const juce::String& name, bool isFactory) { loadPresetByName (name, isFactory); } });

    pfs::SettingsPublisher::Plugin plugin;
    plugin.controls = { ParamIDs::kOutputGain, ParamIDs::kGainScale, ParamIDs::kAnalogMode, ParamIDs::kAutoGain,
                        ParamIDs::kProcessMode, ParamIDs::kOutputWidth, ParamIDs::kOutputPan, ParamIDs::kPhaseInvert };
    plugin.shortNames = { "Output", "Scale", "Character", "", "Mode", "Width", "Pan", "" };
    plugin.units = { " dB", " %" };
    plugin.bypass = ParamIDs::kPluginBypass;
    plugin.hostTrack = &hostTrack;
    plugin.describe = [this] (pfs::link::InstanceState& state) { describeCard (state); };
    plugin.startUndoStep = [this] { apvts.copyState(); undoManager.beginNewTransaction(); };
    plugin.addHandle = [this] (float hz, float db)
    {
        const float scale = apvts.getRawParameterValue (ParamIDs::kGainScale)->load() * 0.01f;
        return addCut ({ hz, db / juce::jmax (0.05f, scale), 1.0f }) >= 0;
    };
    settingsPublisher = std::make_unique<pfs::SettingsPublisher> (trackLink, apvts, undoManager, presetManager, plugin);
}

AdvancedEQProcessor::~AdvancedEQProcessor()
{
    settingsPublisher.reset();
    eqPublisher.reset();
}

void AdvancedEQProcessor::describeForOthers (EqLink::State& state)
{
    for (int b = 0; b < Constants::kMaxBands; ++b)
        state.dynamicGainDb[(size_t) b] = processingChain.getBand (b)->getCurrentDynamicGainReduction();
    state.outputGainDb = rawOutputGain->load();
    state.gainScale = apvts.getRawParameterValue (ParamIDs::kGainScale)->load() * 0.01f;
    state.proportionalQ = ProcessingChain::proportionalQFor ((int) rawAnalogMode->load(), rawGainQ->load() >= 0.5f);
    state.sampleRate = getSampleRate() > 0.0 ? (float) getSampleRate() : 48000.0f;
    state.bypassed = rawBypass->load() >= 0.5f ? 1u : 0u;
}

/** For a window on another track. Without a name: the settings of a fresh EQ. */
void AdvancedEQProcessor::loadPresetByName (const juce::String& name, bool isFactory)
{
    if (name.isEmpty())
    {
        presetManager.applyInit();
        return;
    }
    if (! isFactory)
        presetManager.rescanUserPresets();      // it may have been saved a moment ago
    const auto& presets = presetManager.getAllPresets();
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].isFactory == isFactory && presets[i].name == name)
        {
            presetManager.applyPreset ((int) i);
            return;
        }
}

const juce::String AdvancedEQProcessor::getName() const
{
    return JucePlugin_Name;
}

void AdvancedEQProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    preparedBlockSize = juce::jmax (1, samplesPerBlock);
    trackLink.prepare (sampleRate);
    processingChain.prepare (sampleRate, preparedBlockSize, getMainBusNumOutputChannels());

    // Apply the latency-relevant parameters now so the host gets the right
    // latency before playback starts (not only after the first block).
    processingChain.setProcessingMode ((int) rawProcessMode->load());
    const auto structure = getWantedStructure();
    processingChain.setResolution (structure.resolution);
    processingChain.setSpectralActive (structure.spectral);
    processingChain.setOversamplingFactor ((int) rawOversample->load());
    setLatencySamples (processingChain.getLatencyInSamples());

    // Natural/Linear Phase: design the FIR kernels for the current settings
    // now, so the first processed block is already correct (they used to
    // arrive from a background thread some blocks later).
    pushBandParameters();
    processingChain.setNonRealtime (isNonRealtime());
    processingChain.updatePhaseKernelsNow();

    hostBypass.prepare (sampleRate, preparedBlockSize, getMainBusNumInputChannels(),
                        processingChain.getMaxLatencyInSamples());

    fftProcessorPre.prepare (sampleRate, samplesPerBlock);
    fftProcessorPost.prepare (sampleRate, samplesPerBlock);
    fftProcessorSidechain.prepare (sampleRate, samplesPerBlock);
    eqMatch.prepare (sampleRate);

    // RMS window: ~300ms
    rmsWindowSamples = (int) (sampleRate * 0.3);
    rmsAccumL = 0.0f;
    rmsAccumR = 0.0f;
    rmsSampleCount = 0;

    // Peak decay: ~20 dB/s at the given sample rate
    smoothedWidth.reset (sampleRate, 0.02);
    smoothedWidth.setCurrentAndTargetValue (rawOutputWidth->load());
    smoothedPan.reset (sampleRate, 0.02);
    smoothedPan.setCurrentAndTargetValue (rawOutputPan->load());
    panSides = rawPanMode->load() >= 0.5f;
    smoothedPolarity.reset (sampleRate, 0.01);
    smoothedPolarity.setCurrentAndTargetValue (rawPhaseInvert->load() >= 0.5f ? -1.0f : 1.0f);

    peakDecayCoeff = std::exp (-1.0f / (float) (sampleRate * 0.3f));
    peakHoldL = 0.0f;
    peakHoldR = 0.0f;
}

void AdvancedEQProcessor::releaseResources()
{
    processingChain.reset();
    fftProcessorPre.reset();
    fftProcessorPost.reset();
    fftProcessorSidechain.reset();
}

bool AdvancedEQProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    auto mainOut = layouts.getMainOutputChannelSet();

    // Supported layouts: mono, stereo, 5.1, 7.1, 7.1.4, 9.1.6
    if (mainOut != juce::AudioChannelSet::mono()
        && mainOut != juce::AudioChannelSet::stereo()
        && mainOut != juce::AudioChannelSet::create5point1()
        && mainOut != juce::AudioChannelSet::create7point1()
        && mainOut != juce::AudioChannelSet::create7point1point4()
        && mainOut != juce::AudioChannelSet::create9point1point6())
        return false;

    if (mainOut != layouts.getMainInputChannelSet())
        return false;

    // Allow optional stereo sidechain
    if (layouts.inputBuses.size() > 1)
    {
        auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void AdvancedEQProcessor::pushBandParameters()
{
    for (int i = 0; i < Constants::kMaxBands; ++i)
        processingChain.updateBand (i, bandAttachments[(size_t) i].getCurrentParameters());
}

ProcessingChain::Structure AdvancedEQProcessor::getWantedStructure() const
{
    ProcessingChain::Structure wanted;
    wanted.processingMode = (int) rawProcessMode->load();
    if (wanted.processingMode == 0)
        wanted.oversampling = (int) rawOversample->load();
    for (const auto& band : bandAttachments)
        wanted.spectral = wanted.spectral || band.isSpectral();

    // Only what changes something: other settings need no fade
    const int resolution = (int) rawLPQuality->load();
    if (wanted.processingMode == 2)
        wanted.resolution = resolution;
    else if (wanted.spectral)
        wanted.resolution = juce::jmin (resolution, SpectralEngine::kNumResolutions - 1);
    return wanted;
}

void AdvancedEQProcessor::applyParameters()
{
    const auto wanted = getWantedStructure();
    if (! processingChain.requestStructure (wanted))
        return;     // fading out first

    pushBandParameters();

    // Offline renders make the phase-mode kernels synchronous (deterministic)
    processingChain.setNonRealtime (isNonRealtime());
    processingChain.commitParameterChanges();

    processingChain.setProcessingMode (wanted.processingMode);
    if (wanted.processingMode == 0)
        processingChain.setOversamplingFactor (wanted.oversampling);
    processingChain.setSpectralActive (wanted.spectral);
    if (wanted.processingMode == 2 || wanted.spectral)
        processingChain.setResolution (wanted.resolution);

    // Output gain with optional auto gain compensation
    float outputGainDB = rawOutputGain->load();
    if (rawAutoGain->load() >= 0.5f)
        outputGainDB += processingChain.computeAutoGainCompensation();
    processingChain.setOutputGain (outputGainDB);

    processingChain.setCharacterMode ((int) rawAnalogMode->load());
    processingChain.setGainQInteraction (rawGainQ->load() >= 0.5f);

    processingChain.structureApplied();
}

void AdvancedEQProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages)
{
    process (buffer, midiMessages, false);
}

void AdvancedEQProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    process (buffer, midiMessages, true);
}

void AdvancedEQProcessor::process (juce::AudioBuffer<float>& buffer,
                                    juce::MidiBuffer& midiMessages, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;
    pfs::removeInvalidSamples (buffer);

    auto mainBuffer = getBusBuffer (buffer, true, 0);
    hostBypass.process (mainBuffer, getLatencySamples(), bypassed || rawBypass->load() >= 0.5f,
                        [&] (juce::AudioBuffer<float>&) { render (buffer, midiMessages); });

    // After the bypass: other tracks see what actually leaves this one
    trackLink.pushOutput (mainBuffer);
}

void AdvancedEQProcessor::render (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    auto totalNumInputChannels  = getTotalNumInputChannels();
    auto totalNumOutputChannels = getTotalNumOutputChannels();

    for (auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    // Process MIDI CC messages for MIDI Learn
    midiLearnManager.processMidi (midiMessages);
    programs.processMidi (midiMessages);

    // Set from the UI while listening to one band
    processingChain.setSoloBand (soloBand.load());
    processingChain.setTriggerAudition (triggerAuditionBand.load());

    applyParameters();

    // Update analyzer resolution
    fftProcessorPre.setResolution ((int) rawAnalyzerRes->load());
    fftProcessorPost.setResolution ((int) rawAnalyzerRes->load());
    fftProcessorSidechain.setResolution ((int) rawAnalyzerRes->load());

    // Only the main bus is processed. When the host enables the sidechain
    // bus, `buffer` also carries its channels after the main ones; they are
    // only read, as the key for bands whose sidechain source is External.
    auto mainBuffer = getBusBuffer (buffer, true, 0);
    juce::AudioBuffer<float> sidechainBuffer;
    bool hasSidechain = false;
    if (auto* scBus = getBus (true, 1); scBus != nullptr && scBus->isEnabled()
                                        && scBus->getNumberOfChannels() > 0)
    {
        // Refer to the bus channels in place (copy-assigning a buffer would
        // allocate on the audio thread).
        const int scOffset = getChannelIndexInProcessBlockBuffer (true, 1, 0);
        const int scChannels = scBus->getNumberOfChannels();
        if (scOffset + scChannels <= buffer.getNumChannels())
        {
            sidechainBuffer.setDataToReferTo (buffer.getArrayOfWritePointers() + scOffset,
                                              scChannels, buffer.getNumSamples());
            hasSidechain = true;
        }
    }

    // Capture pre-EQ spectrum
    // Analyzer FFTs only run while an editor is open (no CPU for closed instances).
    bool analyzerOn = rawAnalyzerOn->load() >= 0.5f && isEditorOpen();
    if (analyzerOn)
        fftProcessorPre.pushSamples (mainBuffer, mainBuffer.getNumSamples());
    if (hasSidechain)
    {
        if (analyzerOn && analyzerView.showSidechain.load())
            fftProcessorSidechain.pushSamples (sidechainBuffer, sidechainBuffer.getNumSamples());
        eqMatch.sidechainTap.push (sidechainBuffer);
    }

    // Process audio through EQ. Hosts may (incorrectly) send more samples
    // than announced in prepareToPlay; the oversamplers and convolvers are
    // sized for the prepared block, so process in prepared-size chunks.
    {
        const int total = mainBuffer.getNumSamples();
        for (int start = 0; start < total;)
        {
            const int len = juce::jmin (preparedBlockSize, total - start, processingChain.samplesUntilSilent());
            juce::AudioBuffer<float> chunk (mainBuffer.getArrayOfWritePointers(),
                                            mainBuffer.getNumChannels(), start, len);
            juce::AudioBuffer<float> scChunk;
            if (hasSidechain)
                scChunk.setDataToReferTo (sidechainBuffer.getArrayOfWritePointers(),
                                          sidechainBuffer.getNumChannels(), start, len);
            processingChain.setSidechain (hasSidechain ? &scChunk : nullptr);
            processingChain.process (chunk);
            processingChain.setSidechain (nullptr);
            start += len;

            // Faded out for a change of mode: switch right here
            if (processingChain.isWaitingForStructure())
                applyParameters();
        }
    }

    setLatencySamples (processingChain.getLatencyInSamples());

    // Output stage: stereo width, balance (pan) and polarity, all smoothed
    // so automation and toggles do not click (they were applied raw).
    {
        smoothedWidth.setTargetValue (rawOutputWidth->load());
        smoothedPolarity.setTargetValue (rawPhaseInvert->load() >= 0.5f ? -1.0f : 1.0f);

        const int ns = mainBuffer.getNumSamples();
        const int numCh = mainBuffer.getNumChannels();
        const bool stereo = numCh >= 2;

        // Between left/right and mid/side the pan passes through the centre
        const bool wantsSides = rawPanMode->load() >= 0.5f;
        if (wantsSides != panSides && std::abs (smoothedPan.getCurrentValue()) < 1.0e-4f)
            panSides = wantsSides;
        smoothedPan.setTargetValue (wantsSides == panSides ? juce::jlimit (-1.0f, 1.0f, rawOutputPan->load()) : 0.0f);

        const bool needsStage = smoothedWidth.isSmoothing() || smoothedPan.isSmoothing()
                                || smoothedPolarity.isSmoothing()
                                || std::abs (smoothedWidth.getCurrentValue() - 1.0f) > 1.0e-4f
                                || std::abs (smoothedPan.getCurrentValue()) > 1.0e-4f
                                || smoothedPolarity.getCurrentValue() < 0.0f;

        if (needsStage)
        {
            float* dataL = mainBuffer.getWritePointer (0);
            float* dataR = stereo ? mainBuffer.getWritePointer (1) : nullptr;

            for (int i = 0; i < ns; ++i)
            {
                const float width = smoothedWidth.getNextValue();
                const float pan = smoothedPan.getNextValue();
                const float polarity = smoothedPolarity.getNextValue();

                if (stereo)
                {
                    const float mid  = (dataL[i] + dataR[i]) * 0.5f;
                    const float side = (dataL[i] - dataR[i]) * 0.5f * width;
                    // Turns the far side down: L or R, or mid or side
                    const float first  = pan > 0.0f ? 1.0f - pan : 1.0f;
                    const float second = pan < 0.0f ? 1.0f + pan : 1.0f;
                    const float left  = panSides ? first * mid + second * side : first * (mid + side);
                    const float right = panSides ? first * mid - second * side : second * (mid - side);
                    dataL[i] = left * polarity;
                    dataR[i] = right * polarity;
                }
                else
                {
                    dataL[i] *= polarity;
                }
            }

            // Remaining (surround) channels: polarity only
            for (int ch = 2; ch < numCh; ++ch)
                if (smoothedPolarity.getCurrentValue() < 0.0f || smoothedPolarity.isSmoothing())
                    juce::FloatVectorOperations::multiply (mainBuffer.getWritePointer (ch),
                                                           smoothedPolarity.getCurrentValue(), ns);
        }
    }

    // Capture post-EQ spectrum
    if (analyzerOn)
        fftProcessorPost.pushSamples (mainBuffer, mainBuffer.getNumSamples());
    if (soloBand.load() < 0 && triggerAuditionBand.load() < 0)
        eqMatch.outputTap.push (mainBuffer);

    // Output level metering
    int numSamples = mainBuffer.getNumSamples();
    for (int i = 0; i < numSamples; ++i)
    {
        float sampleL = (mainBuffer.getNumChannels() > 0) ? mainBuffer.getReadPointer (0)[i] : 0.0f;
        float sampleR = (mainBuffer.getNumChannels() > 1) ? mainBuffer.getReadPointer (1)[i] : sampleL;

        // Peak detection with decay
        float absL = std::abs (sampleL);
        float absR = std::abs (sampleR);
        peakHoldL = (absL > peakHoldL) ? absL : peakHoldL * peakDecayCoeff;
        peakHoldR = (absR > peakHoldR) ? absR : peakHoldR * peakDecayCoeff;

        // RMS accumulation
        rmsAccumL += sampleL * sampleL;
        rmsAccumR += sampleR * sampleR;
        ++rmsSampleCount;

        if (rmsSampleCount >= rmsWindowSamples)
        {
            float rmsL = std::sqrt (rmsAccumL / (float) rmsSampleCount);
            float rmsR = std::sqrt (rmsAccumR / (float) rmsSampleCount);
            rmsLevelL.store (MathUtils::gainToDb (rmsL), std::memory_order_relaxed);
            rmsLevelR.store (MathUtils::gainToDb (rmsR), std::memory_order_relaxed);
            rmsAccumL = 0.0f;
            rmsAccumR = 0.0f;
            rmsSampleCount = 0;
        }
    }

    peakLevelL.store (MathUtils::gainToDb (peakHoldL), std::memory_order_relaxed);
    peakLevelR.store (MathUtils::gainToDb (peakHoldR), std::memory_order_relaxed);
}

void AdvancedEQProcessor::toggleAB()
{
    const juce::ScopedLock sl (abLock);

    // Save current state into active slot, restore the other
    if (currentSlotIsA)
    {
        stateSlotA = apvts.copyState();
        if (stateSlotB.isValid())
            apvts.replaceState (stateSlotB.createCopy());
        currentSlotIsA = false;
    }
    else
    {
        stateSlotB = apvts.copyState();
        if (stateSlotA.isValid())
            apvts.replaceState (stateSlotA.createCopy());
        currentSlotIsA = true;
    }
}

void AdvancedEQProcessor::copyAtoB()
{
    const juce::ScopedLock sl (abLock);
    stateSlotA = apvts.copyState();
    stateSlotB = stateSlotA.createCopy();
}

/** The curve and its dots, for the window that shows all plugins. */
void AdvancedEQProcessor::describeCard (pfs::link::InstanceState& state)
{
    using namespace pfs::link;
    EqLink::State now;
    for (int b = 0; b < Constants::kMaxBands; ++b)
        for (const char* suffix : { ParamIDs::kActive, ParamIDs::kBypass, ParamIDs::kType, ParamIDs::kFrequency, ParamIDs::kGain, ParamIDs::kQ,
                                    ParamIDs::kSlope, ParamIDs::kDynEnabled, ParamIDs::kSpectralOn })
            now.bands[(size_t) b][(size_t) EqLink::indexOf (suffix)] = bandEditor.get (b, suffix);
    describeForOthers (now);

    float largest = 0.0f;
    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! now.isUsed (b))
            continue;
        const bool hasGain = GraphGestures::shapeHasGain (now.getType (b));
        const auto id = [b] (const char* suffix) { return hashOf (ParamIDs::bandParam (b, suffix)); };
        auto& handle = state.handles[state.numHandles++];
        handle.hz = now.get (b, ParamIDs::kFrequency);
        handle.db = hasGain ? now.get (b, ParamIDs::kGain) * now.gainScale : 0.0f;
        handle.q = now.get (b, ParamIDs::kQ);
        handle.dbPerGain = now.gainScale;
        handle.colourARGB = ColourPalette::bandColour (b).getARGB();
        handle.bypassed = now.isOn (b, ParamIDs::kBypass) ? 1u : 0u;
        handle.frequency = id (ParamIDs::kFrequency);
        handle.gain = hasGain ? id (ParamIDs::kGain) : 0u;
        handle.quality = id (ParamIDs::kQ);
        handle.bypass = id (ParamIDs::kBypass);
        handle.active = id (ParamIDs::kActive);
        largest = juce::jmax (largest, std::abs (handle.db));
    }

    if (std::memcmp (&now, &cardState, sizeof (now)) != 0)
    {
        cardState = now;
        cardCurve.fill (0.0f);
        for (int b = 0; b < Constants::kMaxBands; ++b)
        {
            if (! now.isUsed (b) || now.isOn (b, ParamIDs::kBypass))
                continue;
            const auto type = now.getType (b);
            const bool dynamic = now.isOn (b, ParamIDs::kDynEnabled) && ! now.isOn (b, ParamIDs::kSpectralOn);
            const float gain = juce::jlimit (-60.0f, 60.0f, now.get (b, ParamIDs::kGain) * now.gainScale
                                                              + (dynamic ? now.dynamicGainDb[(size_t) b] : 0.0f));
            const float q = now.get (b, ParamIDs::kQ);
            cardFilter.prepare (juce::jmax (8000.0f, now.sampleRate));
            cardFilter.setParameters (type, now.get (b, ParamIDs::kFrequency), type == FilterType::Bell ? EqBand::tightenQ (q, gain, now.proportionalQ) : q,
                                      gain, now.get (b, ParamIDs::kSlope));
            for (int i = 0; i < kNumBands; ++i)
                cardCurve[(size_t) i] += (float) cardFilter.getMagnitudeAtFrequency (bandToHz ((float) i));
        }
        for (auto& db : cardCurve)
            db = juce::jlimit (-90.0f, 90.0f, db);
    }
    state.hasCurve = 1;
    state.curveDb = cardCurve;
    state.curveRangeDb = largest > 14.5f ? 32.0f : 16.0f;
}

void AdvancedEQProcessor::copyBtoA()
{
    const juce::ScopedLock sl (abLock);
    stateSlotB = apvts.copyState();
    stateSlotA = stateSlotB.createCopy();
}

int AdvancedEQProcessor::addBand (const pfs::link::CutRequest& cut, const std::function<void (int)>& extra)
{
    // copyState() writes pending parameter changes to the tree, so that one
    // undo takes back this band and nothing else.
    apvts.copyState();
    undoManager.beginNewTransaction ("Clash cut");

    const int band = bandEditor.add (cut.hz, cut.gainDb, FilterType::Bell, cut.q);
    if (band >= 0)
        extra (band);

    apvts.copyState();
    undoManager.beginNewTransaction();
    return band;
}

int AdvancedEQProcessor::addCut (const pfs::link::CutRequest& cut)
{
    return addBand (cut, [] (int) {});
}

int AdvancedEQProcessor::addDuck (const pfs::link::CutRequest& cut, float keyLevelDb)
{
    auto still = cut;
    still.gainDb = 0.0f;
    return addBand (still, [&] (int band)
    {
        // The full range is reached 20 dB above the threshold, so with the
        // threshold 10 dB below the usual level, half of it is typical.
        bandEditor.set (band, ParamIDs::kDynEnabled, 1.0f);
        bandEditor.set (band, ParamIDs::kDynSidechain, 1.0f);
        bandEditor.set (band, ParamIDs::kDynAuto, 0.0f);
        bandEditor.set (band, ParamIDs::kDynThresh, juce::jlimit (Constants::kMinThreshold, Constants::kMaxThreshold, keyLevelDb - 10.0f));
        bandEditor.set (band, ParamIDs::kDynRange, 2.0f * cut.gainDb);
    });
}

juce::AudioProcessorEditor* AdvancedEQProcessor::createEditor()
{
    return new AdvancedEQEditor (*this);
}

void AdvancedEQProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    StateMigration::stamp (state);
    presetManager.writeSelection (state);

    // Append MIDI mappings to the state tree
    state.appendChild (midiLearnManager.getState(), nullptr);

    // Persist A/B compare: which slot is active and the inactive slot's state
    // (it used to be lost on session reload).
    {
        const juce::ScopedLock sl (abLock);
        juce::ValueTree ab (kABStateId);
        ab.setProperty ("activeSlot", currentSlotIsA ? "A" : "B", nullptr);
        const auto& other = currentSlotIsA ? stateSlotB : stateSlotA;
        if (other.isValid())
        {
            auto copy = other.createCopy();
            StateMigration::stamp (copy);
            ab.appendChild (copy, nullptr);
        }
        state.appendChild (ab, nullptr);
    }

    state.appendChild (trackLink.toValueTree(), nullptr);

    juce::ValueTree view (kAnalyzerViewId);
    view.setProperty ("range", analyzerView.range.load(), nullptr);
    view.setProperty ("tilt", analyzerView.tilt.load(), nullptr);
    view.setProperty ("pre", analyzerView.showPre.load(), nullptr);
    view.setProperty ("post", analyzerView.showPost.load(), nullptr);
    view.setProperty ("sidechain", analyzerView.showSidechain.load(), nullptr);
    view.setProperty ("windowWidth", windowSize.width.load(), nullptr);
    view.setProperty ("windowHeight", windowSize.height.load(), nullptr);
    state.appendChild (view, nullptr);

    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void AdvancedEQProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
    {
        auto newState = juce::ValueTree::fromXml (*xml);

        // Restore MIDI mappings
        auto midiTree = newState.getChildWithName ("MidiMappings");
        if (midiTree.isValid())
        {
            midiLearnManager.setState (midiTree);
            newState.removeChild (midiTree, nullptr);
        }

        // Name and priority on the track link (absent in older sessions)
        auto linkTree = newState.getChildWithName (pfs::TrackLink::stateType);
        trackLink.fromValueTree (linkTree);
        if (linkTree.isValid())
            newState.removeChild (linkTree, nullptr);

        // The look of the analyzer (absent in older sessions: the defaults)
        {
            const AnalyzerView defaults;
            auto view = newState.getChildWithName (kAnalyzerViewId);
            const int range = view.getProperty ("range", defaults.range.load());
            analyzerView.range = juce::jlimit (60, 120, range);
            analyzerView.tilt = juce::jlimit (0.0f, 6.0f, (float) view.getProperty ("tilt", defaults.tilt.load()));
            analyzerView.showPre = view.getProperty ("pre", defaults.showPre.load());
            analyzerView.showPost = view.getProperty ("post", defaults.showPost.load());
            analyzerView.showSidechain = view.getProperty ("sidechain", defaults.showSidechain.load());
            windowSize.width = view.getProperty ("windowWidth", 0);
            windowSize.height = view.getProperty ("windowHeight", 0);
            if (view.isValid())
                newState.removeChild (view, nullptr);
        }

        // Restore A/B compare slots
        {
            const juce::ScopedLock sl (abLock);
            auto abTree = newState.getChildWithName (kABStateId);
            currentSlotIsA = true;
            stateSlotA = {};
            stateSlotB = {};

            if (abTree.isValid())
            {
                currentSlotIsA = abTree.getProperty ("activeSlot", "A").toString() != "B";
                auto other = abTree.getChildWithName (apvts.state.getType());
                if (other.isValid())
                {
                    other = other.createCopy();
                    StateMigration::upgrade (other);
                    (currentSlotIsA ? stateSlotB : stateSlotA) = other;
                }
                newState.removeChild (abTree, nullptr);
            }
        }

        StateMigration::upgrade (newState);
        apvts.replaceState (newState);
        presetManager.readSelection (newState);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AdvancedEQProcessor();
}
