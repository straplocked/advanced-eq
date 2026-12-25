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
 * @file ProcessingChain.h
 * @brief Main DSP processing pipeline orchestrating all 24 parametric EQ bands.
 *
 * ProcessingChain is the top-level audio processor called from
 * PluginProcessor::processBlock(). It implements a four-pass stereo
 * processing architecture:
 *
 *   - **Pass 1 (Stereo):** Bands with StereoPlacement::Stereo are applied
 *     to both L and R channels identically.
 *   - **Pass 2 (Left):** Bands with StereoPlacement::Left process only the
 *     left channel via processSingleChannel().
 *   - **Pass 3 (Right):** Bands with StereoPlacement::Right process only
 *     the right channel.
 *   - **Pass 4 (Mid/Side):** The stereo buffer is M/S encoded, Mid and Side
 *     bands are applied, and the buffer is decoded back to L/R.
 *
 * When analog mode is enabled, the chain also applies:
 *   - Per-band soft saturation (see setCharacterMode).
 *   - Inter-channel crosstalk at approximately -54 dB to emulate analog
 *     channel bleed.
 *   - A pink-weighted noise floor injected at approximately -100 dBFS to
 *     simulate the self-noise of analog circuitry.
 *
 * Output gain is applied with smoothing after all band processing.
 *
 * @see EqBand, PluginProcessor, MidSideProcessor
 */

#include "EqBand.h"
#include "FilterTypes.h"
#include "LinearPhaseEngine.h"
#include "NaturalPhaseEngine.h"
#include "SpectralEngine.h"
#include "../utils/Constants.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>
#include <juce_core/juce_core.h>

/**
 * @brief Top-level DSP chain that owns and orchestrates all EQ bands.
 *
 * Manages an array of Constants::kMaxBands (24) EqBand instances, routes
 * audio through the four-pass stereo model, and applies output gain with
 * optional analog-mode coloration.
 *
 * @see EqBand, PluginProcessor
 */
class ProcessingChain
{
public:
    ProcessingChain() = default;

    /**
     * @brief Initialize all bands and internal state for the given audio configuration.
     *
     * Propagates the sample rate and block size to every EqBand and
     * configures the output gain smoother.
     *
     * @param sampleRate   Host sample rate in Hz.
     * @param maxBlockSize Maximum expected samples per processing block.
     * @param numChannels  Number of audio channels (expected to be 2 for stereo).
     */
    void prepare (double sampleRate, int maxBlockSize, int numChannels);

    /**
     * @brief Reset all band filters and internal state.
     *
     * Call on transport restart or audio discontinuity.
     */
    void reset();

    // Main audio processing entry point

    /**
     * @brief Process a stereo audio buffer through the entire EQ chain.
     *
     * This is the main audio entry point, called from
     * PluginProcessor::processBlock(). Executes the four-pass routing model
     * (Stereo, Left, Right, Mid/Side), applies analog-mode effects if
     * enabled (saturation, crosstalk, noise floor), and applies smoothed
     * output gain.
     *
     * @param buffer  Stereo juce::AudioBuffer to process in-place.
     */
    void process (juce::AudioBuffer<float>& buffer);

    /** The settings that change the delay (or restart the whole path). They
        only change while the output is faded out, so they never click. */
    struct Structure
    {
        int processingMode = 0;
        int oversampling = 0;       // zero latency mode only
        int resolution = 0;         // linear phase mode and spectral bands
        bool spectral = false;      // some band works spectrally
        bool operator== (const Structure&) const = default;
    };

    /** Audio thread. Asks to use these settings. Returns true when all
        parameters may be updated now; then call structureApplied(). Returns
        false while the output is still fading: keep the old parameters. */
    bool requestStructure (const Structure& wanted);
    void structureApplied();

    /** Samples until a fade-out ends, so the caller can split its block there
        and call requestStructure() again (a large number when not fading out). */
    int samplesUntilSilent() const;
    bool isWaitingForStructure() const { return switchFade == SwitchFade::silent; }

    /** Sidechain bus for the next process() call (same length as its
        buffer), or nullptr when the host has no sidechain connected. Bands
        whose sidechain source is External key their dynamics from it;
        without a sidechain bus they fall back to their own signal. */
    void setSidechain (const juce::AudioBuffer<float>* sidechainBuffer) { sidechain = sidechainBuffer; }

    // Parameter updates

    /**
     * @brief Update the parameters of a specific EQ band.
     *
     * @param bandIndex  Zero-based band index (0 to Constants::kMaxBands - 1).
     * @param params     New parameter values for the band.
     */
    void updateBand (int bandIndex, const BandParameters& params);

    /**
     * @brief Set the output gain applied after all band processing.
     *
     * The gain is smoothed to avoid clicks during adjustment.
     *
     * @param gainDB  Output gain in decibels (0 dB = unity).
     */
    void setOutputGain (float gainDB);

    /**
     * @brief Set the oversampling factor.
     *
     * @param factorIndex  0 = 1x (off), 1 = 2x, 2 = 4x.
     */
    void setOversamplingFactor (int factorIndex);

    /** Set the processing mode: 0=ZeroLatency (IIR), 1=NaturalPhase, 2=LinearPhase */
    void setProcessingMode (int mode);

    /**
     * @brief Compute auto gain compensation in dB.
     *
     * Evaluates the composite magnitude response at log-spaced frequencies
     * across the audible range, computes the RMS energy change, and returns
     * its inverse in dB so that the overall perceived loudness stays constant.
     *
     * @return Compensation gain in dB (negative if EQ is boosting overall).
     */
    float computeAutoGainCompensation() const { return cachedAutoGainDb; }

    /**
     * @brief Apply pending band-parameter changes to the target-response model.
     *
     * Call once per block after all updateBand() calls. When any band's
     * parameters changed this rebuilds the target-response filters used for
     * auto gain and phase-mode kernels, refreshes the cached auto-gain value
     * and requests a kernel rebuild. Allocation-free; uses a try-lock so it
     * never blocks the audio thread (retries next block if contended).
     */
    void commitParameterChanges();

    /** Offline rendering (AudioProcessor::isNonRealtime()): parameter
        commits and the Natural/Linear Phase kernels become synchronous, so a
        render as fast as possible is sample-accurate from the first block. */
    void setNonRealtime (bool shouldBeNonRealtime);

    /** Commits pending parameter changes and designs/installs the current
        phase mode's FIR kernels on the calling thread. For prepareToPlay()
        (not the real-time audio thread). */
    void updatePhaseKernelsNow();

    /** Set character mode: 0=Clean, 1=Smooth, 2=Vintage, 3=Aggressive */
    void setCharacterMode (int mode);

    /** How much bells tighten in a character mode, see EqBand::tightenQ(). */
    static float proportionalQFor (int characterMode, bool gainQInteraction);

    /** Bells tighten as their gain grows, in every character. */
    void setGainQInteraction (bool enabled);

    /** Resolution of the linear phase mode and of spectral bands: 0 = low,
        1 = medium, 2 = high, 3 = very high, 4 = maximum. */
    void setResolution (int resolution);

    /** Runs the spectral stage. It adds delay, so it is part of the Structure. */
    void setSpectralActive (bool active);
    const SpectralEngine& getSpectralEngine() const { return spectralEngine; }

    /** While set, the output is what this band's dynamics listen to (-1 = off). */
    void setTriggerAudition (int bandIndex) { triggerAuditionBand = bandIndex; }

    /** Set the solo band index (-1 = off, 0-23 = solo that band). */
    void setSoloBand (int bandIndex);
    int getSoloBand() const { return soloBandIndex; }

    // For UI: compute magnitude responses

    /**
     * @brief Compute the composite magnitude response of all active bands.
     *
     * Sums (in dB) the magnitude responses of every active band to produce
     * the overall EQ curve for UI display.
     *
     * @param frequencies  Array of frequencies in Hz.
     * @param magnitudes   Output array for composite magnitude in dB.
     * @param numPoints    Number of frequency points.
     */
    void computeCompositeMagnitude (const double* frequencies,
                                    double* magnitudes, int numPoints) const;

    /**
     * @brief Compute the magnitude response of a single band for UI display.
     *
     * @param bandIndex    Zero-based band index.
     * @param frequencies  Array of frequencies in Hz.
     * @param magnitudes   Output array for magnitude values in dB.
     * @param numPoints    Number of frequency points.
     */
    void computeBandMagnitude (int bandIndex, const double* frequencies,
                               double* magnitudes, int numPoints) const;

    /**
     * @brief Get a pointer to a specific EqBand instance.
     *
     * @param index  Zero-based band index.
     * @return       Pointer to the EqBand, or nullptr if the index is out of range.
     */
    EqBand* getBand (int index);

    /**
     * @brief Report the processing latency introduced by oversampling and/or phase mode.
     * @return Latency in samples.
     */
    int getLatencyInSamples() const;

    /** Upper bound of getLatencyInSamples(). */
    static constexpr int getMaxLatencyInSamples()
    {
        return SpectralEngine::kMaxLatency + PhaseFirEngine::kMaxKernelSize / 2;
    }

    /** Linear/natural phase engines (exposed for tests). */
    LinearPhaseEngine& getLinearPhaseEngine() { return linearPhaseEngine; }
    NaturalPhaseEngine& getNaturalPhaseEngine() { return naturalPhaseEngine; }

private:
    /** Runs the four-pass band routing, solo and character. With
        `dynamicOnly`, only dynamic/spectral bands run (the static bands are
        already in the linear/natural phase FIR). */
    void processBands (juce::AudioBuffer<float>& buffer, bool dynamicOnly = false);

    /** Builds the per-block sidechain views (resampled / delayed to match the
        signal the bands see). Returns the number of samples available. */
    void prepareSidechain (int numSamplesAtBandRate);
    void applyOutputGain (juce::AudioBuffer<float>& buffer);
    void applySwitchFade (juce::AudioBuffer<float>& buffer);

    enum class SwitchFade { none, out, silent, in };
    SwitchFade switchFade = SwitchFade::none;
    Structure structure;
    float switchGain = 1.0f;
    float switchStep = 0.004f;
    int switchHoldSamples = 0;
    bool processedSinceReset = false;
    bool restartBands = true;   // no per-band fades in the next block
    void applyOversamplingRate();
    int effectiveOversamplingIndex() const { return currentProcessingMode == 0 ? requestedOversamplingIndex : 0; }
    void updateCharacterMode (bool jump);
    float characterMixAt (int sample) const;
    void applyCharacter (juce::AudioBuffer<float>& buffer);
    void applyCrosstalkAndNoise (juce::AudioBuffer<float>& buffer);
    float computeAutoGainFromTargets() const;

    /** Composite magnitude of the *target* parameters (not the smoothed or
        dynamically modulated live filters). Caller must hold responseLock. */
    void computeTargetCompositeMagnitude (const double* frequencies, double* magnitudes,
                                          int numPoints) const;

    /** Target response of the static bands in one placement group, for the
        FIR kernels. Returns false if there are none. Any thread. */
    bool computeGroupResponse (int group, const double* frequencies, std::complex<double>* response,
                               int numPoints);

    /** Bands whose own gain moves run as IIR filters after the FIR stage. */
    static bool isDynamic (const BandParameters& p) { return p.dynamicEnabled && ! p.spectral; }

    void updateProportionalQ();
    void updateSpectralBand (int index, const BandParameters& params);
    void captureTrigger (const juce::AudioBuffer<float>& input);
    void applyTriggerAudition (juce::AudioBuffer<float>& buffer);
    int fixedDelayBeforeBands() const;

    // Target-response model (static band settings), used for auto gain and
    // the linear/natural phase kernels.
    std::array<CascadedFilter, Constants::kMaxBands> responseFilters;
    std::array<BandParameters, Constants::kMaxBands> lastParams {};
    std::array<BandParameters, Constants::kMaxBands> committedParams {};   // guarded by responseLock
    int targetCharacterMode = 0;
    bool gainQInteraction = false;
    float targetProportionalQ = 0.0f;
    juce::SpinLock responseLock;
    bool responseDirty = true;
    bool nonRealtime = false;
    void commitLocked(); // commitParameterChanges() body, responseLock held
    float cachedAutoGainDb = 0.0f;

    std::array<EqBand, Constants::kMaxBands> bands;

    juce::SmoothedValue<float> outputGain { 1.0f };

    double sampleRate = 44100.0;
    int maxBlockSize = 512;
    int numChannels = 2;

    // Character mode state (0=Clean, 1=Smooth, 2=Vintage, 3=Aggressive)
    int characterMode = 0;      // being processed; follows targetCharacterMode after a fade
    float characterMix = 1.0f;  // fades out around a change of characterMode
    juce::Random noiseRng;
    float pinkState[2] = { 0.0f, 0.0f };

    // Character saturation DC blocker state (one per channel)
    std::array<float, EqBand::kMaxChannels> dcX {};
    std::array<float, EqBand::kMaxChannels> dcY {};

    // External sidechain
    const juce::AudioBuffer<float>* sidechain = nullptr;
    juce::AudioBuffer<float> scWork;     // 4 ch: L, R, mid, side at the band rate
    juce::AudioBuffer<float> scDelay;    // 2 ch circular delay up to the bands
    int scDelayPos = 0;
    bool scValid = false;
    int scNumChannels = 0;
    std::unique_ptr<juce::dsp::Oversampling<float>> scOversampler2x, scOversampler4x;

    // Band solo
    int soloBandIndex = -1;
    BandParameters soloParams;
    CascadedFilter soloFilterL;
    CascadedFilter soloFilterR;
    bool updateSoloFilters (const BandParameters& params);

    // Listening to a band's trigger
    int triggerAuditionBand = -1;
    bool triggerCaptured = false;
    juce::AudioBuffer<float> triggerSignal;
    std::array<SVFFilter, 2> triggerLowCut, triggerHighCut;

    SpectralEngine spectralEngine;
    bool spectralActive = false;

    // Oversampling
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler2x;
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler4x;
    int currentOversamplingIndex = 0;   // rate the bands run at: 0=1x, 1=2x, 2=4x
    int requestedOversamplingIndex = 0; // user setting (only used in zero latency mode)

    // Phase modes
    int currentProcessingMode = 0; // 0=IIR, 1=Natural, 2=Linear
    LinearPhaseEngine linearPhaseEngine;
    NaturalPhaseEngine naturalPhaseEngine;
};
