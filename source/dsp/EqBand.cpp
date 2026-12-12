/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EqBand.h"
#include <cmath>

void EqBand::prepare (double sr, int maxBlockSize)
{
    sampleRate = sr;

    for (auto& f : filters)
        f.prepare (sr);

    smoothedFreq.reset (sr, 0.02);  // 20ms smoothing
    smoothedGain.reset (sr, 0.02);
    smoothedQ.reset (sr, 0.02);

    for (auto& e : envFollowers)
        e.prepare (sr);
    for (auto& d : dynamicProcs)
        d.prepare (sr);
    for (auto& d : detectors)
        d.prepare (sr);
    detectorFreq = -1.0f; // force re-configuration at the new rate
    if (dynamicEnabled)
        configureDetector (currentParams);
    // Allocate for the largest oversampled block (4x) up front so the
    // oversampling factor can change later without allocating.
    for (auto& sp : spectralProcs)
        sp.prepare (sr, maxBlockSize * 4);
}

void EqBand::configureDetector (const BandParameters& p)
{
    // Band-limit the dynamic detector to the band's region, as Pro-Q does,
    // so e.g. a 5 kHz de-ess band does not react to the kick drum.
    FilterType detType = FilterType::BandPass;
    double detQ = juce::jlimit (0.5, 8.0, (double) p.q);
    detectorBroadband = false;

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

    smoothedFreq.reset (sr, 0.02);
    smoothedGain.reset (sr, 0.02);
    smoothedQ.reset (sr, 0.02);

    for (auto& e : envFollowers)
        e.prepare (sr);
    for (auto& d : dynamicProcs)
        d.prepare (sr);
    for (auto& d : detectors)
        d.prepare (sr);
    detectorFreq = -1.0f; // force re-configuration at the new rate
    if (dynamicEnabled)
        configureDetector (currentParams);
    for (auto& sp : spectralProcs)
        sp.setSampleRate (sr);

    // Re-apply the current parameters at the new rate
    if (active)
        for (auto& f : filters)
            f.setParameters (filterType, smoothedFreq.getCurrentValue(), smoothedQ.getCurrentValue(),
                             smoothedGain.getCurrentValue(), currentParams.slopeDBPerOct);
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
    for (auto& sp : spectralProcs)
        sp.reset();
}

void EqBand::setAnalogMode (bool enabled)
{
    analogMode = enabled;
}

void EqBand::setCharacterMode (int mode)
{
    characterMode = mode;
    analogMode = (mode >= 1);
}

void EqBand::setSpectralDynamics (bool enabled, float threshold, float range, float ratio)
{
    spectralEnabled = enabled;
    spectralThreshold = threshold;
    spectralRange = range;
    spectralRatio = ratio;

    for (auto& sp : spectralProcs)
    {
        sp.setParameters (threshold, range, ratio);
        if (enabled)
            sp.setBandRegion (currentParams.type, currentParams.frequency, currentParams.q);
    }
}

void EqBand::updateParameters (const BandParameters& params)
{
    // Reset filters when stereo placement changes to prevent clicks from stale state
    if (params.stereoPlacement != stereoPlacement && active)
        reset();

    // Band switched on: start from clean filter state at the new settings
    // instead of stale state from when it was last active and a 20 ms sweep
    // from old smoothed values (e.g. 1 kHz default -> new frequency).
    if (params.active && ! active)
    {
        reset();
        smoothedFreq.setCurrentAndTargetValue (params.frequency);
        smoothedGain.setCurrentAndTargetValue (params.gain);
        smoothedQ.setCurrentAndTargetValue (params.q);
    }

    currentParams = params;
    active = params.active;
    filterType = params.type;
    stereoPlacement = params.stereoPlacement;

    // Dynamic EQ parameters
    dynamicEnabled = params.dynamicEnabled;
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
            d.setThreshold (params.dynamicThreshold);
            d.setRange (params.dynamicRange);
        }
    }

    if (! active)
        return;

    smoothedFreq.setTargetValue (params.frequency);
    smoothedGain.setTargetValue (params.gain);
    smoothedQ.setTargetValue (params.q);

    // Update filters with current (possibly smoothed) values
    float freq = smoothedFreq.getCurrentValue();
    float gain = smoothedGain.getCurrentValue();
    float q = smoothedQ.getCurrentValue();

    // Proportional Q: bell filters tighten as gain increases (analog behavior)
    // Aggressive mode uses stronger tightening factor
    if (analogMode && params.type == FilterType::Bell)
    {
        float qFactor = (characterMode == 3) ? 0.7f : 0.4f;
        q *= (1.0f + qFactor * std::abs (gain) / 30.0f);
    }

    for (auto& f : filters)
        f.setParameters (params.type, freq, q, gain, params.slopeDBPerOct);

    needsUpdate = false;
}

void EqBand::process (juce::AudioBuffer<float>& buffer, int numSamples)
{
    if (! active)
        return;

    // Spectral dynamics: STFT per-bin dynamics confined to the band's
    // region, followed by the band's normal (static) filter. Previously
    // this replaced the band filter entirely and compressed every bin.
    if (spectralEnabled)
    {
        int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        for (int ch = 0; ch < numChannels; ++ch)
            spectralProcs[(size_t) ch].process (buffer.getWritePointer (ch), numSamples);
    }

    bool isSmoothing = smoothedFreq.isSmoothing() || smoothedGain.isSmoothing() || smoothedQ.isSmoothing();

    int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);

    // Dynamic EQ: per-sample processing when enabled
    // External sidechain: detector channel per main channel
    const bool external = currentParams.externalSidechain && sidechainChannels != nullptr
                          && numSidechainChannels > 0;
    const float* keyChannels[kMaxChannels] = {};
    for (int ch = 0; ch < numChannels; ++ch)
        keyChannels[ch] = external ? sidechainChannels[juce::jmin (ch, numSidechainChannels - 1)]
                                   : buffer.getReadPointer (ch);

    if (dynamicEnabled || isSmoothing)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            // Recompute coefficients every kCoeffUpdateInterval samples
            // (tan/pow per section per channel was done every sample).
            const bool updateCoeffs = (i % kCoeffUpdateInterval) == 0;
            float freq = smoothedFreq.getNextValue();
            float gain = smoothedGain.getNextValue();
            float q = smoothedQ.getNextValue();

            if (analogMode && filterType == FilterType::Bell)
                q *= (1.0f + ((characterMode == 3) ? 0.7f : 0.4f) * std::abs (gain) / 30.0f);

            // Dynamic gain modulation
            if (dynamicEnabled)
            {
                // Average envelope across all channels
                float dynGainSum = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    float env = envFollowers[ch].processSample (detectorInput (ch, keyChannels[ch][i]));
                    dynGainSum += dynamicProcs[ch].computeGainDB (env);
                }
                float dynGainAvg = dynGainSum / (float) numChannels;
                float modulatedGain = gain + dynGainAvg;

                for (int ch = 0; ch < numChannels; ++ch)
                    if (updateCoeffs) filters[ch].setParameters (filterType, freq, q, modulatedGain, currentParams.slopeDBPerOct);

                dynamicGainReduction.store (dynGainAvg, std::memory_order_relaxed);
            }
            else
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    if (updateCoeffs) filters[ch].setParameters (filterType, freq, q, gain, currentParams.slopeDBPerOct);
            }

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* data = buffer.getWritePointer (ch);
                data[i] = filters[ch].processSample (data[i]);
            }
        }
    }
    else
    {
        // Block processing (more efficient when parameters are stable)
        for (int ch = 0; ch < numChannels; ++ch)
            filters[ch].process (buffer.getWritePointer (ch), numSamples);
    }

}

void EqBand::processSingleChannel (float* channelData, int numSamples, const float* sidechain)
{
    if (! active)
        return;

    const float* key = (currentParams.externalSidechain && sidechain != nullptr) ? sidechain : channelData;

    bool isSmoothing = smoothedFreq.isSmoothing() || smoothedGain.isSmoothing() || smoothedQ.isSmoothing();

    if (dynamicEnabled || isSmoothing)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            // Recompute coefficients every kCoeffUpdateInterval samples
            // (tan/pow per section per channel was done every sample).
            const bool updateCoeffs = (i % kCoeffUpdateInterval) == 0;
            float freq = smoothedFreq.getNextValue();
            float gain = smoothedGain.getNextValue();
            float q = smoothedQ.getNextValue();

            if (analogMode && filterType == FilterType::Bell)
                q *= (1.0f + ((characterMode == 3) ? 0.7f : 0.4f) * std::abs (gain) / 30.0f);

            if (dynamicEnabled)
            {
                float env = envFollowerL.processSample (detectorInput (0, key[i]));
                float dynGain = dynamicProcL.computeGainDB (env);
                float modulatedGain = gain + dynGain;

                if (updateCoeffs) filterL.setParameters (filterType, freq, q, modulatedGain, currentParams.slopeDBPerOct);
                dynamicGainReduction.store (dynGain, std::memory_order_relaxed);
            }
            else
            {
                if (updateCoeffs) filterL.setParameters (filterType, freq, q, gain, currentParams.slopeDBPerOct);
            }

            channelData[i] = filterL.processSample (channelData[i]);
        }
    }
    else
    {
        filterL.process (channelData, numSamples);
    }

}

void EqBand::processChannel (float* channelData, int numSamples, int channelIndex)
{
    if (! active || channelIndex < 0 || channelIndex >= kMaxChannels)
        return;

    auto& filter = filters[channelIndex];

    bool isSmoothing = smoothedFreq.isSmoothing() || smoothedGain.isSmoothing() || smoothedQ.isSmoothing();

    if (dynamicEnabled || isSmoothing)
    {
        auto& envFollower = envFollowers[channelIndex];
        auto& dynamicProc = dynamicProcs[channelIndex];

        for (int i = 0; i < numSamples; ++i)
        {
            // Recompute coefficients every kCoeffUpdateInterval samples
            // (tan/pow per section per channel was done every sample).
            const bool updateCoeffs = (i % kCoeffUpdateInterval) == 0;
            float freq = smoothedFreq.getNextValue();
            float gain = smoothedGain.getNextValue();
            float q = smoothedQ.getNextValue();

            if (analogMode && filterType == FilterType::Bell)
                q *= (1.0f + ((characterMode == 3) ? 0.7f : 0.4f) * std::abs (gain) / 30.0f);

            if (dynamicEnabled)
            {
                float env = envFollower.processSample (detectorInput (channelIndex, channelData[i]));
                float dynGain = dynamicProc.computeGainDB (env);
                float modulatedGain = gain + dynGain;
                if (updateCoeffs) filter.setParameters (filterType, freq, q, modulatedGain, currentParams.slopeDBPerOct);
                dynamicGainReduction.store (dynGain, std::memory_order_relaxed);
            }
            else
            {
                if (updateCoeffs) filter.setParameters (filterType, freq, q, gain, currentParams.slopeDBPerOct);
            }

            channelData[i] = filter.processSample (channelData[i]);
        }
    }
    else
    {
        filter.process (channelData, numSamples);
    }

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
