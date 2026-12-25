/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EqBand.h"
#include <cmath>
#include <utility>

void EqBand::prepare (double sr)
{
    running = false;
    setProcessingRate (sr);
}

void EqBand::prepareDetectors()
{
    for (auto& d : detectors)
        d.prepare (sampleRate);
    for (auto& d : detectorHighCuts)
        d.prepare (sampleRate);
    detectorFreq = detectorHighFreq = -1.0f;    // configure again at the new rate
    if (dynamicEnabled)
        configureDetector (currentParams);
}

void EqBand::configureDetector (const BandParameters& p)
{
    // Band-limit the dynamic detector to the band's region, as Pro-Q does,
    // so e.g. a 5 kHz de-ess band does not react to the kick drum.
    FilterType detType = FilterType::BandPass;
    double detQ = juce::jlimit (0.5, 8.0, (double) p.q);
    detectorBroadband = false;

    const bool wasFree = std::exchange (detectorFree, p.freeTrigger);
    if (detectorFree)
    {
        if (wasFree && p.triggerLow == detectorFreq && p.triggerHigh == detectorHighFreq)
            return;

        detectorType = FilterType::HighPass;
        detectorFreq = p.triggerLow;
        detectorHighFreq = p.triggerHigh;
        for (auto& d : detectors)
            d.setParameters (FilterType::HighPass, p.triggerLow, 0.7071, 0.0);
        for (auto& d : detectorHighCuts)
            d.setParameters (FilterType::LowPass, p.triggerHigh, 0.7071, 0.0);
        return;
    }
    if (wasFree)
        detectorFreq = -1.0f;

    switch (p.type)
    {
        case FilterType::LowShelf:
        case FilterType::HighPass:   detType = FilterType::LowPass;  detQ = 0.7071; break;
        case FilterType::HighShelf:
        case FilterType::LowPass:    detType = FilterType::HighPass; detQ = 0.7071; break;
        case FilterType::TiltShelf:
        case FilterType::FlatTilt:   detectorBroadband = true; break;
        default: break;
    }

    if (detectorBroadband)
        return;

    if (detType == detectorType && p.frequency == detectorFreq && detQ == detectorQ)
        return;

    detectorType = detType;
    detectorFreq = p.frequency;
    detectorQ = detQ;

    for (auto& d : detectors)
        d.setParameters (detType, p.frequency, detQ, 0.0);
}

void EqBand::setProcessingRate (double sr)
{
    sampleRate = sr;

    for (auto& f : filters)
        f.prepare (sr);
    for (auto& f : oldFilters)
        f.prepare (sr);

    fadeStep = (float) (1.0 / (kFadeSeconds * sr));
    typeFade = 1.0f;

    smoothedFreq.reset (sr, 0.02);
    smoothedGain.reset (sr, 0.02);
    smoothedQ.reset (sr, 0.02);
    proportionalQ.reset (sr, 0.02);

    for (auto& e : envFollowers)
        e.prepare (sr);
    for (auto& d : dynamicProcs)
        d.prepare (sr);
    prepareDetectors();

    if (active)
        configureFilters();
}

void EqBand::reset()
{
    for (auto& f : filters)
        f.reset();
    for (auto& e : envFollowers)
        e.reset();
    for (auto& d : dynamicProcs)
        d.reset();
    for (auto& d : detectors)
        d.reset();
    for (auto& d : detectorHighCuts)
        d.reset();
    typeFade = 1.0f;
    running = false;
}

void EqBand::setProportionalQ (float amount)
{
    if (running)
        proportionalQ.setTargetValue (amount);
    else
        proportionalQ.setCurrentAndTargetValue (amount);
}

void EqBand::adoptParameters()
{
    filterType = currentParams.type;
    slope = currentParams.slope;
    stereoPlacement = currentParams.stereoPlacement;
    smoothedFreq.setCurrentAndTargetValue (currentParams.frequency);
    smoothedGain.setCurrentAndTargetValue (currentParams.gain);
    smoothedQ.setCurrentAndTargetValue (currentParams.q);
    proportionalQ.setCurrentAndTargetValue (proportionalQ.getTargetValue());
}

void EqBand::configureFilters()
{
    const float freq = smoothedFreq.getCurrentValue();
    const float gain = smoothedGain.getCurrentValue();
    float q = smoothedQ.getCurrentValue();

    if (filterType == FilterType::Bell)
        q = tightenQ (q, gain, proportionalQ.getCurrentValue());

    setCoefficients (freq, q, gain);
}

void EqBand::setCoefficients (float freq, float q, float gain)
{
    configuredGain = gain;
    filters[0].setParameters (filterType, freq, q, gain, slope);
    for (int ch = 1; ch < numChannelsInUse; ++ch)
        filters[(size_t) ch].copyCoefficientsFrom (filters[0]);
}

void EqBand::startDynamics()
{
    // Old levels would make the gain jump
    for (auto& e : envFollowers)
        e.reset();
    for (auto& d : dynamicProcs)
        d.reset();
    for (auto& d : detectors)
        d.reset();
    for (auto& d : detectorHighCuts)
        d.reset();
}

void EqBand::updateParameters (const BandParameters& params)
{
    currentParams = params;
    active = params.active;

    const bool wantsDynamics = params.dynamicEnabled && ! params.spectral;
    if (wantsDynamics != dynamicEnabled)
    {
        if (wantsDynamics && ! dynamicReleasing)
            startDynamics();
        dynamicReleasing = ! wantsDynamics && running;
        dynamicEnabled = wantsDynamics;
    }

    if (dynamicEnabled)
    {
        configureDetector (params);

        for (auto& e : envFollowers)
        {
            e.setAttack (params.dynamicAttack);
            e.setRelease (params.dynamicRelease);
            e.setBandFrequency (params.frequency);
        }
        for (auto& d : dynamicProcs)
        {
            d.setAutoThreshold (params.autoThreshold);
            d.setThreshold (params.dynamicThreshold);
            d.setRange (params.dynamicRange);
        }
    }

    if (! running)
    {
        // Not audible: take the settings as they are (the display reads the filters)
        if (active)
        {
            adoptParameters();
            configureFilters();
        }
        return;
    }

    if (! active)
        return;     // fading out with the settings it had

    // A new type or slope crossfades from the old filter. A change during a
    // crossfade waits for the next block after it.
    if ((params.type != filterType || params.slope != slope) && typeFade >= 1.0f)
    {
        for (int ch = 0; ch < numChannelsInUse; ++ch)
            oldFilters[(size_t) ch] = filters[(size_t) ch];
        typeFade = 0.0f;
        filterType = params.type;
        slope = params.slope;
    }

    smoothedFreq.setTargetValue (params.frequency);
    smoothedGain.setTargetValue (params.gain);
    smoothedQ.setTargetValue (params.q);
    configureFilters();
}

void EqBand::beginBlock (bool included, int channels, bool jump)
{
    channels = juce::jlimit (1, kMaxChannels, channels);
    if (channels != numChannelsInUse)
    {
        numChannelsInUse = channels;
        for (int ch = 1; ch < channels; ++ch)
            filters[(size_t) ch].copyCoefficientsFrom (filters[0]);
    }
    const bool wanted = active && included;

    if (running && ! jump)
    {
        presenceTarget = (wanted && stereoPlacement == currentParams.stereoPlacement) ? 1.0f : 0.0f;
        if (presence > 0.0f || presenceTarget > 0.0f)
            return;
    }

    running = wanted;
    if (! wanted)
        return;

    // Start from clean filters at the current settings
    adoptParameters();
    configureFilters();
    for (int ch = 0; ch < numChannelsInUse; ++ch)
        filters[(size_t) ch].reset();
    startDynamics();
    dynamicReleasing = false;
    typeFade = 1.0f;
    presenceTarget = 1.0f;
    presence = jump ? 1.0f : 0.0f;
}

void EqBand::process (juce::AudioBuffer<float>& buffer, int numSamples)
{
    if (! running)
        return;

    const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);

    // External sidechain: detector channel per main channel
    const bool external = currentParams.externalSidechain && sidechainChannels != nullptr
                          && numSidechainChannels > 0;
    const float* keys[kMaxChannels] = {};
    for (int ch = 0; ch < numChannels; ++ch)
        keys[ch] = external ? sidechainChannels[juce::jmin (ch, numSidechainChannels - 1)]
                            : buffer.getReadPointer (ch);

    run (buffer.getArrayOfWritePointers(), keys, numChannels, numSamples);
}

void EqBand::processSingleChannel (float* channelData, int numSamples, const float* sidechain)
{
    if (! running)
        return;

    const float* key = (currentParams.externalSidechain && sidechain != nullptr) ? sidechain : channelData;
    run (&channelData, &key, 1, numSamples);
}

void EqBand::run (float* const* data, const float* const* keys, int numChannels, int numSamples)
{
    const bool isSmoothing = smoothedFreq.isSmoothing() || smoothedGain.isSmoothing() || smoothedQ.isSmoothing()
                          || proportionalQ.isSmoothing();
    const bool dynamic = dynamicEnabled || dynamicReleasing;
    const bool isFading = typeFade < 1.0f || presence != 1.0f || presenceTarget != 1.0f;

    if (! dynamic && ! isSmoothing && ! isFading)
    {
        // Block processing (more efficient when parameters are stable)
        for (int ch = 0; ch < numChannels; ++ch)
            filters[(size_t) ch].process (data[ch], numSamples);
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float freq = smoothedFreq.getNextValue();
        float gain = smoothedGain.getNextValue();
        float q = smoothedQ.getNextValue();

        const float tightening = proportionalQ.getNextValue();
        if (filterType == FilterType::Bell)
            q = tightenQ (q, gain, tightening);

        // Dynamic gain modulation, averaged across the channels
        if (dynamic)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& proc = dynamicProcs[(size_t) ch];
                sum += dynamicEnabled
                         ? proc.computeGainDB (envFollowers[(size_t) ch].processSample (detectorInput (ch, keys[ch][i])))
                         : proc.releaseGainDB();
            }
            const float dynGain = sum / (float) numChannels;
            gain += dynGain;
            dynamicGainReduction.store (dynGain, std::memory_order_relaxed);
        }

        // Recompute coefficients every kCoeffUpdateInterval samples
        // (tan/pow per section per channel was done every sample).
        if ((i % kCoeffUpdateInterval) == 0 && (isSmoothing || std::abs (gain - configuredGain) > kInaudibleDb))
            setCoefficients (freq, q, gain);

        if (! isFading)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                data[ch][i] = filters[(size_t) ch].processSample (data[ch][i]);
            continue;
        }

        const bool crossfading = typeFade < 1.0f;
        if (crossfading)
            typeFade = juce::jmin (1.0f, typeFade + fadeStep);
        presence = presence < presenceTarget ? juce::jmin (presenceTarget, presence + fadeStep)
                                             : juce::jmax (presenceTarget, presence - fadeStep);
        const float newMix = smoothFade (typeFade);
        const float wetMix = smoothFade (presence);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float dry = data[ch][i];
            float wet = filters[(size_t) ch].processSample (dry);
            if (crossfading)
            {
                const float old = oldFilters[(size_t) ch].processSample (dry);
                wet = old + newMix * (wet - old);
            }
            data[ch][i] = dry + wetMix * (wet - dry);
        }
    }

    // The glide back from the dynamic gain ends in the block after it is inaudible
    if (dynamicReleasing && std::abs (dynamicProcs[0].getCurrentGainReduction()) < 1.0e-3f)
        dynamicReleasing = false;
}

void EqBand::computeMagnitudeResponse (const double* frequencies, double* magnitudes,
                                        int numPoints) const
{
    if (! active)
    {
        for (int i = 0; i < numPoints; ++i)
            magnitudes[i] = 0.0; // 0 dB = unity gain
        return;
    }

    for (int i = 0; i < numPoints; ++i)
    {
        auto response = filterL.getResponse (frequencies[i]);
        double mag = std::abs (response);
        magnitudes[i] = 20.0 * std::log10 (std::max (mag, 1e-10));
    }
}

void EqBand::addMagnitudeResponse (const double* frequencies, double* magnitudes,
                                   int numPoints) const
{
    if (! active)
        return;

    for (int i = 0; i < numPoints; ++i)
        magnitudes[i] += filterL.getMagnitudeAtFrequency (frequencies[i]);
}
