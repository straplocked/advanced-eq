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

#include "ProcessingChain.h"
#include "MidSideProcessor.h"
#include "../utils/MathUtils.h"
#include <limits>

void ProcessingChain::prepare (double sr, int maxBlock, int numCh)
{
    sampleRate = sr;
    maxBlockSize = maxBlock;
    numChannels = numCh;

    for (auto& band : bands)
        band.prepare (sr);
    spectralEngine.prepare (sr, numCh);
    triggerSignal.setSize (2, maxBlock);
    for (auto* filters : { &triggerLowCut, &triggerHighCut })
        for (auto& f : *filters)
            f.prepare (sr);
    soloFilterL.prepare (sr);
    soloFilterR.prepare (sr);

    outputGain.reset (sr, 0.02); // 20ms smoothing

    switchStep = (float) (1.0 / (0.005 * sr));
    switchFade = SwitchFade::none;
    switchGain = 1.0f;
    processedSinceReset = false;
    restartBands = true;

    // Pre-create oversampling objects (2x and 4x)
    oversampler2x = std::make_unique<juce::dsp::Oversampling<float>> (
        numCh, 1, // factor 1 = 2x oversampling
        juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    oversampler2x->initProcessing ((size_t) maxBlock);

    oversampler4x = std::make_unique<juce::dsp::Oversampling<float>> (
        numCh, 2, // factor 2 = 4x oversampling
        juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    oversampler4x->initProcessing ((size_t) maxBlock);

    currentOversamplingIndex = 0;
    requestedOversamplingIndex = 0;

    // External sidechain: views at the band rate, plus a delay line for the
    // stages ahead of the bands (spectral, FIR) and oversamplers matching the
    // main path's.
    scWork.setSize (4, maxBlock * 4);
    scWork.clear();
    scDelay.setSize (2, getMaxLatencyInSamples() + maxBlock + 1);
    scDelay.clear();
    scDelayPos = 0;
    scValid = false;
    scOversampler2x = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    scOversampler2x->initProcessing ((size_t) maxBlock);
    scOversampler4x = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    scOversampler4x->initProcessing ((size_t) maxBlock);

    // Phase engines
    linearPhaseEngine.prepare (sr, maxBlock, numCh);
    naturalPhaseEngine.prepare (sr, maxBlock, numCh);

    // Target-response model at the base rate (not the live, smoothed or
    // dynamically modulated filters, which the audio thread is mutating).
    {
        const juce::SpinLock::ScopedLockType lock (responseLock);
        for (auto& f : responseFilters)
            f.prepare (sr);
        responseDirty = true;
    }

    auto responseOfGroup = [this] (int group, const double* frequencies, std::complex<double>* response, int numPoints)
    {
        return computeGroupResponse (group, frequencies, response, numPoints);
    };
    linearPhaseEngine.setResponseCallback (responseOfGroup);
    naturalPhaseEngine.setResponseCallback (responseOfGroup);
}

void ProcessingChain::reset()
{
    for (auto& band : bands)
        band.reset();

    if (oversampler2x) oversampler2x->reset();
    if (oversampler4x) oversampler4x->reset();
    if (scOversampler2x) scOversampler2x->reset();
    if (scOversampler4x) scOversampler4x->reset();
    scDelay.clear();
    spectralEngine.reset();

    switchFade = SwitchFade::none;
    switchGain = 1.0f;
    processedSinceReset = false;
    restartBands = true;
}

bool ProcessingChain::requestStructure (const Structure& wanted)
{
    if (! processedSinceReset)
    {
        structure = wanted;     // nothing played yet: no fade
        return true;
    }

    if (switchFade == SwitchFade::silent)
    {
        structure = wanted;
        return true;
    }

    if (wanted == structure)
        return true;

    if (switchFade == SwitchFade::none)
        switchFade = SwitchFade::out;
    return false;
}

void ProcessingChain::structureApplied()
{
    if (switchFade != SwitchFade::silent)
        return;

    // Start the new path empty, and stay silent until it delivers audio.
    restartBands = true;
    spectralEngine.reset();
    if (currentProcessingMode == 1)
        naturalPhaseEngine.reset();
    else if (currentProcessingMode == 2)
        linearPhaseEngine.reset();
    if (oversampler2x) oversampler2x->reset();
    if (oversampler4x) oversampler4x->reset();
    if (scOversampler2x) scOversampler2x->reset();
    if (scOversampler4x) scOversampler4x->reset();

    switchHoldSamples = getLatencyInSamples();
    switchFade = SwitchFade::in;
}

int ProcessingChain::samplesUntilSilent() const
{
    return switchFade == SwitchFade::out ? juce::jmax (1, (int) std::ceil (switchGain / switchStep))
                                         : std::numeric_limits<int>::max();
}

void ProcessingChain::applySwitchFade (juce::AudioBuffer<float>& buffer)
{
    if (switchFade == SwitchFade::none)
        return;

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        if (switchFade == SwitchFade::out)
            switchGain = juce::jmax (0.0f, switchGain - switchStep);
        else if (switchFade == SwitchFade::in && switchHoldSamples > 0)
            --switchHoldSamples;
        else if (switchFade == SwitchFade::in)
            switchGain = juce::jmin (1.0f, switchGain + switchStep);

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.getWritePointer (ch)[i] *= switchGain;
    }

    if (switchFade == SwitchFade::out && switchGain <= 0.0f)
        switchFade = SwitchFade::silent;
    else if (switchFade == SwitchFade::in && switchGain >= 1.0f)
        switchFade = SwitchFade::none;
}

void ProcessingChain::prepareSidechain (int numSamplesAtBandRate)
{
    scValid = false;
    if (sidechain == nullptr || sidechain->getNumChannels() == 0 || scWork.getNumChannels() < 4)
        return;

    const int n = sidechain->getNumSamples();
    const int factor = 1 << currentOversamplingIndex;
    if (n * factor != numSamplesAtBandRate || numSamplesAtBandRate > scWork.getNumSamples()
        || n > maxBlockSize)
        return;

    const int scCh = juce::jmin (2, sidechain->getNumChannels());
    scWork.copyFrom (0, 0, *sidechain, 0, 0, n);
    scWork.copyFrom (1, 0, *sidechain, scCh - 1, 0, n);

    // Line the key up with the signal, which the earlier stages delayed
    if (const int delay = fixedDelayBeforeBands(); delay > 0)
    {
        const int len = scDelay.getNumSamples();
        jassert (delay <= len - n);
        for (int ch = 0; ch < 2; ++ch)
        {
            float* ring = scDelay.getWritePointer (ch);
            float* io = scWork.getWritePointer (ch);
            int pos = scDelayPos;
            for (int i = 0; i < n; ++i)
            {
                ring[pos] = io[i];
                int rd = pos - delay;
                if (rd < 0) rd += len;
                io[i] = ring[rd];
                if (++pos == len) pos = 0;
            }
        }
        scDelayPos = (scDelayPos + n) % len;
    }

    if (currentOversamplingIndex > 0)
    {
        auto* os = (currentOversamplingIndex == 1) ? scOversampler2x.get() : scOversampler4x.get();
        juce::dsp::AudioBlock<float> in (scWork.getArrayOfWritePointers(), 2, (size_t) n);
        auto up = os->processSamplesUp (in);
        for (int ch = 0; ch < 2; ++ch)
            scWork.copyFrom (ch, 0, up.getChannelPointer ((size_t) ch), numSamplesAtBandRate);
    }

    float* l = scWork.getWritePointer (0);
    float* r = scWork.getWritePointer (1);
    float* m = scWork.getWritePointer (2);
    float* s = scWork.getWritePointer (3);
    for (int i = 0; i < numSamplesAtBandRate; ++i)
    {
        m[i] = 0.5f * (l[i] + r[i]);
        s[i] = 0.5f * (l[i] - r[i]);
    }

    scNumChannels = scCh;
    scValid = true;
}

void ProcessingChain::setOversamplingFactor (int factorIndex)
{
    requestedOversamplingIndex = juce::jlimit (0, 2, factorIndex);
    applyOversamplingRate();
}

void ProcessingChain::applyOversamplingRate()
{
    // Oversampling applies to the zero latency (IIR) path only. In the
    // linear/natural phase modes the dynamic bands that run after the FIR
    // stage process at the host rate.
    const int factorIndex = effectiveOversamplingIndex();

    if (factorIndex == currentOversamplingIndex)
        return;

    currentOversamplingIndex = factorIndex;

    // Switch bands to the oversampled rate. setProcessingRate() does not
    // allocate (this runs on the audio thread when the parameter changes).
    const double effectiveRate = sampleRate * (double) (1 << factorIndex);

    for (auto& band : bands)
        band.setProcessingRate (effectiveRate);

    soloFilterL.prepare (effectiveRate);
    soloFilterR.prepare (effectiveRate);

    if (oversampler2x) oversampler2x->reset();
    if (oversampler4x) oversampler4x->reset();
}

float ProcessingChain::computeAutoGainFromTargets() const
{
    constexpr int numFreqs = 31;
    double frequencies[numFreqs];
    double magnitudes[numFreqs];

    // Log-spaced frequencies from 20 Hz to 20 kHz
    for (int i = 0; i < numFreqs; ++i)
    {
        double t = (double) i / (double) (numFreqs - 1);
        frequencies[i] = 20.0 * std::pow (1000.0, t); // 20 Hz to 20 kHz
    }

    computeTargetCompositeMagnitude (frequencies, magnitudes, numFreqs);

    // Compute RMS energy offset: convert dB magnitudes to power, average, back to dB
    double sumPower = 0.0;
    for (int i = 0; i < numFreqs; ++i)
    {
        double linearGain = std::pow (10.0, magnitudes[i] / 20.0);
        sumPower += linearGain * linearGain;
    }

    double avgPower = sumPower / numFreqs;
    double rmsGainDB = 10.0 * std::log10 (std::max (avgPower, 1e-10));

    return (float) -rmsGainDB;
}

void ProcessingChain::commitParameterChanges()
{
    if (! responseDirty)
        return;

    // Real time: try-lock (the kernel thread may be reading; retry next
    // block). Offline: wait for it, so this block's kernels are up to date.
    const juce::SpinLock::ScopedTryLockType lock (responseLock);
    if (! lock.isLocked())
    {
        if (! nonRealtime)
            return;
        const juce::SpinLock::ScopedLockType blocking (responseLock);
        commitLocked();
        return;
    }
    commitLocked();
}

void ProcessingChain::commitLocked()
{
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        const auto& p = lastParams[(size_t) i];
        if (p.active)
        {
            const float q = p.type == FilterType::Bell ? EqBand::tightenQ (p.q, p.gain, targetProportionalQ) : p.q;
            responseFilters[(size_t) i].setParameters (p.type, p.frequency, q, p.gain, p.slope);
        }
    }

    // Snapshot for the kernel thread (lastParams is written without a lock)
    committedParams = lastParams;

    cachedAutoGainDb = computeAutoGainFromTargets();
    responseDirty = false;

    if (currentProcessingMode == 1)
        naturalPhaseEngine.requestKernelUpdate();
    else if (currentProcessingMode == 2)
        linearPhaseEngine.requestKernelUpdate();
}

void ProcessingChain::setNonRealtime (bool shouldBeNonRealtime)
{
    nonRealtime = shouldBeNonRealtime;
    linearPhaseEngine.setNonRealtime (shouldBeNonRealtime);
    naturalPhaseEngine.setNonRealtime (shouldBeNonRealtime);
}

void ProcessingChain::updatePhaseKernelsNow()
{
    {
        const juce::SpinLock::ScopedLockType lock (responseLock);
        commitLocked();
    }

    if (currentProcessingMode == 1)
        naturalPhaseEngine.updateKernelsNow();
    else if (currentProcessingMode == 2)
        linearPhaseEngine.updateKernelsNow();
}

void ProcessingChain::setProcessingMode (int mode)
{
    mode = juce::jlimit (0, 2, mode);
    if (mode == currentProcessingMode)
        return;

    currentProcessingMode = mode;
    applyOversamplingRate();

    if (mode == 1)
        naturalPhaseEngine.requestKernelUpdate();
    else if (mode == 2)
        linearPhaseEngine.requestKernelUpdate();
}

int ProcessingChain::fixedDelayBeforeBands() const
{
    const int spectral = spectralActive ? spectralEngine.getLatencyInSamples() : 0;
    return spectral + (currentProcessingMode == 1 ? naturalPhaseEngine.getLatencyInSamples()
                       : currentProcessingMode == 2 ? linearPhaseEngine.getLatencyInSamples() : 0);
}

int ProcessingChain::getLatencyInSamples() const
{
    const auto* oversampler = currentOversamplingIndex == 1 ? oversampler2x.get()
                            : currentOversamplingIndex == 2 ? oversampler4x.get() : nullptr;
    return fixedDelayBeforeBands() + (oversampler != nullptr ? (int) oversampler->getLatencyInSamples() : 0);
}

void ProcessingChain::processBands (juce::AudioBuffer<float>& buffer, bool dynamicOnly)
{
    int numSamples = buffer.getNumSamples();
    bool isStereo = buffer.getNumChannels() >= 2;

    for (auto& band : bands)
        band.beginBlock (! dynamicOnly || band.isDynamicBand(), buffer.getNumChannels(), restartBands);
    const bool restarted = restartBands;
    restartBands = false;

    auto runs = [] (const EqBand& band, StereoPlacement placement)
    {
        return band.isRunning() && band.getRunningPlacement() == placement;
    };

    // External sidechain keys (L, R, mid, side at the band rate)
    const bool sc = scValid && numSamples <= scWork.getNumSamples();
    const float* scL = sc ? scWork.getReadPointer (0) : nullptr;
    const float* scR = sc ? scWork.getReadPointer (1) : nullptr;
    const float* scM = sc ? scWork.getReadPointer (2) : nullptr;
    const float* scS = sc ? scWork.getReadPointer (3) : nullptr;
    // Main channel c is keyed by sidechain channel c; mono main and
    // surround channels 2+ by the sidechain mid.
    const float* stereoKeys[3] = { scL, scR, scM };
    const float* monoKeys[1] = { scM };

    // --- Pass 1: Stereo bands (process both L and R) ---
    for (auto& band : bands)
    {
        if (runs (band, StereoPlacement::Stereo))
        {
            if (! sc)
                band.setSidechain (nullptr, 0);
            else if (isStereo)
                band.setSidechain (stereoKeys, 3);
            else
                band.setSidechain (monoKeys, 1);

            band.process (buffer, numSamples);
        }
    }

    if (isStereo)
    {
        float* dataL = buffer.getWritePointer (0);
        float* dataR = buffer.getWritePointer (1);

        // --- Pass 2: Left-only bands ---
        for (auto& band : bands)
        {
            if (runs (band, StereoPlacement::Left))
                band.processSingleChannel (dataL, numSamples, scL);
        }

        // --- Pass 3: Right-only bands ---
        for (auto& band : bands)
        {
            if (runs (band, StereoPlacement::Right))
                band.processSingleChannel (dataR, numSamples, scR);
        }

        // --- Pass 4: Mid/Side bands ---
        bool hasMid = false, hasSide = false;
        for (const auto& band : bands)
        {
            if (runs (band, StereoPlacement::Mid))  hasMid = true;
            if (runs (band, StereoPlacement::Side)) hasSide = true;
        }

        if (hasMid || hasSide)
        {
            MidSideProcessor::encode (dataL, dataR, numSamples);

            for (auto& band : bands)
            {
                if (runs (band, StereoPlacement::Mid))
                    band.processSingleChannel (dataL, numSamples, scM);
            }

            for (auto& band : bands)
            {
                if (runs (band, StereoPlacement::Side))
                    band.processSingleChannel (dataR, numSamples, scS);
            }

            MidSideProcessor::decode (dataL, dataR, numSamples);
        }
    }

    // Band solo: hear only the range the band works on
    if (soloBandIndex >= 0 && soloBandIndex < Constants::kMaxBands)
    {
        if (soloParams.active && updateSoloFilters (soloParams))
        {
            soloFilterL.process (buffer.getWritePointer (0), numSamples);
            if (buffer.getNumChannels() > 1)
                soloFilterR.process (buffer.getWritePointer (1), numSamples);
        }
    }

    // Character (Smooth / Vintage / Aggressive), once per chain
    updateCharacterMode (restarted);
    if (characterMode >= 1)
    {
        applyCharacter (buffer);
        if (characterMode >= 2)
            applyCrosstalkAndNoise (buffer);
        characterMix = characterMixAt (buffer.getNumSamples() - 1);
    }
}

void ProcessingChain::updateCharacterMode (bool jump)
{
    if (jump)
        characterMix = 0.0f;

    // The old mode fades out before the new one fades in
    if (characterMode == targetCharacterMode || (characterMode != 0 && characterMix > 0.0f))
    {
        if (jump)
            characterMix = 1.0f;
        return;
    }

    characterMode = targetCharacterMode;
    characterMix = jump ? 1.0f : 0.0f;
    dcX.fill (0.0f);
    dcY.fill (0.0f);
}

float ProcessingChain::characterMixAt (int sample) const
{
    const float step = (float) (100.0 / (sampleRate * (double) (1 << currentOversamplingIndex)));   // 10 ms
    const float direction = characterMode == targetCharacterMode ? 1.0f : -1.0f;
    return juce::jlimit (0.0f, 1.0f, characterMix + direction * step * (float) (sample + 1));
}

void ProcessingChain::applyCrosstalkAndNoise (juce::AudioBuffer<float>& buffer)
{
    // Aggressive: stronger crosstalk and noise than Vintage
    const float crosstalk = (characterMode == 3) ? 0.006f : 0.002f; // ~-44 dB vs ~-54 dB
    const float noiseLevel = (characterMode == 3) ? 3e-5f : 1e-5f;  // ~-90 dBFS vs ~-100 dBFS
    const int numCh = juce::jmin (buffer.getNumChannels(), 2);
    float* const* data = buffer.getArrayOfWritePointers();

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const float mix = characterMixAt (i);

        if (numCh == 2)
        {
            const float l = data[0][i];
            const float r = data[1][i];
            data[0][i] = l + mix * crosstalk * r;
            data[1][i] = r + mix * crosstalk * l;
        }

        // Pink-ish noise floor (one-pole filtered white noise per channel)
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float white = noiseRng.nextFloat() * 2.0f - 1.0f;
            pinkState[ch] = 0.99f * pinkState[ch] + 0.01f * white;
            data[ch][i] += mix * pinkState[ch] * noiseLevel;
        }
    }
}

void ProcessingChain::applyCharacter (juce::AudioBuffer<float>& buffer)
{
    // Previously every active band re-saturated the whole signal with a
    // waveshaper normalised to 0 dBFS, so the small-signal gain was +3.2 dB
    // (Vintage) or +8 dB (Aggressive) *per active band* (+18 dB / +29 dB
    // with six flat bands), and the even-order terms added DC.
    // Now: one stage, unity small-signal gain, DC blocked.
    const double rate = sampleRate * (double) (1 << currentOversamplingIndex);
    const float dcCoeff = 1.0f - (float) (juce::MathConstants<double>::twoPi * 5.0 / rate);
    const int numSamples = buffer.getNumSamples();
    const int numCh = juce::jmin (buffer.getNumChannels(), EqBand::kMaxChannels);

    for (int ch = 0; ch < numCh; ++ch)
    {
        float* data = buffer.getWritePointer (ch);
        float x1 = dcX[(size_t) ch];
        float y1 = dcY[(size_t) ch];

        for (int i = 0; i < numSamples; ++i)
        {
            const float x = data[i];
            float shaped;

            if (characterMode == 1)       // Smooth: gentle 2nd harmonic
                shaped = x + 0.15f * x * x;
            else if (characterMode == 2)  // Vintage: soft asymmetric tanh
                shaped = std::tanh (1.2f * (x + 0.05f * x * x)) * (1.0f / 1.2f);
            else                          // Aggressive: harder asymmetric tanh
                shaped = std::tanh (2.5f * (x + 0.12f * x * x)) * (1.0f / 2.5f);

            // One-pole DC blocker (~5 Hz) removes the offset from even terms
            const float y = shaped - x1 + dcCoeff * y1;
            x1 = shaped;
            y1 = y;
            data[i] = x + characterMixAt (i) * (y - x);
        }

        dcX[(size_t) ch] = x1;
        dcY[(size_t) ch] = y1;
    }
}

void ProcessingChain::applyOutputGain (juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();

    if (outputGain.isSmoothing())
    {
        // One gain ramp shared by all channels (each channel used to pull
        // its own values from the smoother, so only channel 0 ramped right).
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = outputGain.getNextValue();
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.getWritePointer (ch)[i] *= g;
        }
    }
    else
    {
        const float gainValue = outputGain.getCurrentValue();
        if (std::abs (gainValue - 1.0f) > 1e-6f)
            buffer.applyGain (gainValue);
    }
}

void ProcessingChain::process (juce::AudioBuffer<float>& buffer)
{
    processedSinceReset = true;
    captureTrigger (buffer);

    // Spectral bands, at the host rate and ahead of everything else
    if (spectralActive)
        spectralEngine.process (buffer, sidechain);

    // Linear/Natural phase: the static bands are one FIR stage (per
    // placement path, see PhaseFirEngine); dynamic/spectral bands, solo and
    // character then run on its output, so all band features work in every
    // mode. (These used to be silently dropped in the FIR modes.)
    if (currentProcessingMode == 2 || currentProcessingMode == 1)
    {
        if (currentProcessingMode == 2)
            linearPhaseEngine.process (buffer);
        else
            naturalPhaseEngine.process (buffer);

        prepareSidechain (buffer.getNumSamples());
        processBands (buffer, true);
        applyOutputGain (buffer);
        applyTriggerAudition (buffer);
        applySwitchFade (buffer);
        return;
    }

    // Zero-latency IIR mode with optional oversampling
    if (currentOversamplingIndex > 0)
    {
        auto* oversampler = (currentOversamplingIndex == 1) ? oversampler2x.get()
                                                            : oversampler4x.get();
        juce::dsp::AudioBlock<float> inputBlock (buffer);
        auto oversampledBlock = oversampler->processSamplesUp (inputBlock);

        int osChannels = (int) oversampledBlock.getNumChannels();
        int osSamples = (int) oversampledBlock.getNumSamples();

        // Wrap the oversampled block data in an AudioBuffer (zero-copy).
        // Must cover every channel: surround layouts have up to 16.
        osChannels = juce::jmin (osChannels, EqBand::kMaxChannels);
        float* channelPtrs[EqBand::kMaxChannels] = {};
        for (int ch = 0; ch < osChannels; ++ch)
            channelPtrs[ch] = oversampledBlock.getChannelPointer ((size_t) ch);

        juce::AudioBuffer<float> osBuffer (channelPtrs, osChannels, osSamples);

        prepareSidechain (osSamples);
        processBands (osBuffer);

        oversampler->processSamplesDown (inputBlock);
    }
    else
    {
        prepareSidechain (buffer.getNumSamples());
        processBands (buffer);
    }

    // Output gain (always at original sample rate, after downsampling)
    applyOutputGain (buffer);
    applyTriggerAudition (buffer);
    applySwitchFade (buffer);
}

void ProcessingChain::updateBand (int bandIndex, const BandParameters& newParams)
{
    if (bandIndex >= 0 && bandIndex < Constants::kMaxBands)
    {
        auto params = newParams;
        if (bandIndex == soloBandIndex)
        {
            // Solo plays what a cut takes away, so the cut itself has to stop
            soloParams = newParams;
            if (newParams.type == FilterType::HighPass || newParams.type == FilterType::LowPass)
                params.active = false;
        }

        bands[(size_t) bandIndex].updateParameters (params);
        updateSpectralBand (bandIndex, params);

        // Track changes of the static settings; the target-response model,
        // auto gain and phase-mode kernels are refreshed only when they change
        // (previously every block requested a kernel rebuild, keeping the
        // kernel thread busy permanently in linear/natural phase modes).
        auto& last = lastParams[(size_t) bandIndex];
        const bool changed = last.active != params.active
            || (params.active && (last.type != params.type
                                  || last.frequency != params.frequency
                                  || last.gain != params.gain
                                  || last.q != params.q
                                  || last.slope != params.slope
                                  || last.stereoPlacement != params.stereoPlacement));
        if (changed)
        {
            last = params;
            responseDirty = true;
        }
        else if (isDynamic (last) != isDynamic (params))
        {
            // Dynamic bands move out of (or back into) the FIR kernels
            last = params;
            responseDirty = true;
        }
    }
}

void ProcessingChain::setOutputGain (float gainDB)
{
    outputGain.setTargetValue (MathUtils::dbToGain (gainDB));
}

void ProcessingChain::setCharacterMode (int mode)
{
    mode = juce::jlimit (0, 3, mode);
    if (mode == targetCharacterMode)
        return;

    targetCharacterMode = mode;     // picked up by updateCharacterMode()
    updateProportionalQ();
}

float ProcessingChain::proportionalQFor (int characterMode, bool gainQInteraction)
{
    // The coloured characters tighten bells anyway, like the analog EQs they are after
    constexpr float characterAmounts[] = { 0.0f, 0.4f, 0.4f, 0.7f };
    return juce::jmax (characterAmounts[juce::jlimit (0, 3, characterMode)], gainQInteraction ? 0.5f : 0.0f);
}

void ProcessingChain::setGainQInteraction (bool enabled)
{
    if (enabled == gainQInteraction)
        return;

    gainQInteraction = enabled;
    updateProportionalQ();
}

void ProcessingChain::updateProportionalQ()
{
    targetProportionalQ = proportionalQFor (targetCharacterMode, gainQInteraction);
    responseDirty = true;           // changes the FIR kernels

    for (auto& band : bands)
        band.setProportionalQ (targetProportionalQ);
}

void ProcessingChain::setResolution (int resolution)
{
    constexpr int kernelSizes[] = { 2048, 4096, 8192, 32768, 131072 };
    resolution = juce::jlimit (0, 4, resolution);
    linearPhaseEngine.setKernelSize (kernelSizes[resolution]);
    spectralEngine.setResolution (resolution);      // has nothing above high
}

void ProcessingChain::setSpectralActive (bool active)
{
    spectralActive = active;
}

void ProcessingChain::updateSpectralBand (int index, const BandParameters& params)
{
    SpectralEngine::Band band;
    band.enabled = params.active && params.dynamicEnabled && params.spectral;
    if (band.enabled)
    {
        band.type = params.type;
        band.frequency = params.frequency;
        band.q = params.q;
        band.placement = params.stereoPlacement;
        band.autoThreshold = params.autoThreshold;
        band.threshold = params.dynamicThreshold;
        band.range = params.dynamicRange;
        band.attackMs = params.dynamicAttack;
        band.releaseMs = params.dynamicRelease;
        band.density = params.spectralDensity;
        band.tilt = params.spectralTilt;
        band.externalSidechain = params.externalSidechain;
        spectralEngine.setBand (index, band);
    }
    else
    {
        spectralEngine.disableBand (index);
    }
}

void ProcessingChain::setSoloBand (int bandIndex)
{
    if (bandIndex == soloBandIndex)
        return;

    soloBandIndex = bandIndex;
    soloParams = {};    // from the next updateBand() on
    const double rate = sampleRate * (double) (1 << currentOversamplingIndex);
    soloFilterL.prepare (rate);
    soloFilterR.prepare (rate);
}

bool ProcessingChain::updateSoloFilters (const BandParameters& params)
{
    // Cuts let you hear what they take away
    auto type = FilterType::BandPass;
    float q = params.q;
    float slope = 12.0f;
    switch (params.type)
    {
        case FilterType::LowShelf:  type = FilterType::LowPass;  q = 1.0f; break;
        case FilterType::HighShelf: type = FilterType::HighPass; q = 1.0f; break;
        case FilterType::HighPass:  type = FilterType::LowPass;  q = 1.0f; slope = juce::jmax (12.0f, params.slope); break;
        case FilterType::LowPass:   type = FilterType::HighPass; q = 1.0f; slope = juce::jmax (12.0f, params.slope); break;
        case FilterType::TiltShelf:
        case FilterType::FlatTilt:  return false;     // work on everything
        default: break;
    }
    soloFilterL.setParameters (type, params.frequency, q, 0.0, slope);
    soloFilterR.copyCoefficientsFrom (soloFilterL);
    return true;
}

void ProcessingChain::captureTrigger (const juce::AudioBuffer<float>& input)
{
    const int n = input.getNumSamples();
    triggerCaptured = triggerAuditionBand >= 0 && triggerAuditionBand < Constants::kMaxBands
                   && n <= triggerSignal.getNumSamples();
    if (! triggerCaptured)
        return;

    const auto& params = bands[(size_t) triggerAuditionBand].getCurrentParams();
    const auto& source = params.externalSidechain && sidechain != nullptr && sidechain->getNumChannels() > 0 ? *sidechain : input;
    for (int ch = 0; ch < 2; ++ch)
    {
        auto& low = triggerLowCut[(size_t) ch];
        auto& high = triggerHighCut[(size_t) ch];
        low.setParameters (FilterType::HighPass, params.triggerLow, 0.7071, 0.0);
        high.setParameters (FilterType::LowPass, params.triggerHigh, 0.7071, 0.0);
        const float* in = source.getReadPointer (juce::jmin (ch, source.getNumChannels() - 1));
        float* out = triggerSignal.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
            out[i] = high.processSample (low.processSample (in[i]));
    }
}

void ProcessingChain::applyTriggerAudition (juce::AudioBuffer<float>& buffer)
{
    if (! triggerCaptured)
        return;

    buffer.clear();
    for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
        buffer.copyFrom (ch, 0, triggerSignal, ch, 0, buffer.getNumSamples());
}

void ProcessingChain::computeCompositeMagnitude (const double* frequencies,
                                                  double* magnitudes,
                                                  int numPoints) const
{
    // Sum magnitudes (in dB, since bands cascade) of the live band filters.
    // No temporary allocation: this used to build a std::vector per call.
    for (int i = 0; i < numPoints; ++i)
        magnitudes[i] = 0.0;

    for (const auto& band : bands)
        if (band.isActive())
            band.addMagnitudeResponse (frequencies, magnitudes, numPoints);
}

void ProcessingChain::computeTargetCompositeMagnitude (const double* frequencies,
                                                        double* magnitudes,
                                                        int numPoints) const
{
    for (int i = 0; i < numPoints; ++i)
        magnitudes[i] = 0.0;

    for (int b = 0; b < Constants::kMaxBands; ++b)
    {
        if (! committedParams[(size_t) b].active)
            continue;

        const auto& f = responseFilters[(size_t) b];
        for (int i = 0; i < numPoints; ++i)
            magnitudes[i] += f.getMagnitudeAtFrequency (frequencies[i]);
    }
}

void ProcessingChain::computeBandMagnitude (int bandIndex, const double* frequencies,
                                             double* magnitudes, int numPoints) const
{
    if (bandIndex >= 0 && bandIndex < Constants::kMaxBands)
        bands[(size_t) bandIndex].computeMagnitudeResponse (frequencies, magnitudes, numPoints);
}

bool ProcessingChain::computeGroupResponse (int group, const double* frequencies,
                                            std::complex<double>* response, int numPoints)
{
    // The audio thread never waits for the lock: only copy while holding it
    std::vector<CascadedFilter> filters;
    filters.reserve (Constants::kMaxBands);
    {
        const juce::SpinLock::ScopedLockType lock (responseLock);
        for (size_t b = 0; b < committedParams.size(); ++b)
            if (const auto& p = committedParams[b]; p.active && (int) p.stereoPlacement == group && ! isDynamic (p))
                filters.push_back (responseFilters[b]);
    }

    std::fill_n (response, numPoints, std::complex<double> (1.0));
    for (const auto& f : filters)
        for (int i = 0; i < numPoints; ++i)
            response[i] *= f.getAnalogResponse (frequencies[i]);
    return ! filters.empty();
}

EqBand* ProcessingChain::getBand (int index)
{
    if (index >= 0 && index < Constants::kMaxBands)
        return &bands[(size_t) index];
    return nullptr;
}
