/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "CascadedFilter.h"
#include "SVFFilter.h"
#include "FilterTypes.h"
#include "EnvelopeFollower.h"
#include "DynamicProcessor.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <complex>

struct BandParameters
{
    bool active = false;
    FilterType type = FilterType::Bell;
    float frequency = 1000.0f;
    float gain = 0.0f;
    float q = 1.0f;
    float slope = 12.0f;                // dB/oct, see Slope
    StereoPlacement stereoPlacement = StereoPlacement::Stereo;

    // Dynamic EQ
    bool dynamicEnabled = false;
    bool autoThreshold = false;         // follows what the band usually hears
    float dynamicThreshold = -20.0f;
    float dynamicRange = 0.0f;
    float dynamicAttack = 10.0f;
    float dynamicRelease = 100.0f;
    bool externalSidechain = false;     // key the dynamics from the sidechain bus
    bool freeTrigger = false;           // listens to a range of its own, not the band's
    float triggerLow = 200.0f;
    float triggerHigh = 5000.0f;

    // Spectral mode: SpectralEngine does the dynamics, this band only its static curve
    bool spectral = false;
    float spectralDensity = 50.0f;
    bool spectralTilt = true;

    bool operator== (const BandParameters&) const = default;
};

class EqBand
{
public:
    EqBand() = default;

    void prepare (double sampleRate);

    /** Switch the processing rate (e.g. when oversampling changes) without
        allocating, so it is safe to call from the audio thread. */
    void setProcessingRate (double sampleRate);
    void reset();
    void updateParameters (const BandParameters& params);

    /** How much bells tighten as their gain grows (0 = not at all). */
    void setProportionalQ (float amount);

    /** A bell's Q after that. */
    static float tightenQ (float q, float gainDb, float amount) { return q * (1.0f + amount * std::abs (gainDb) / 30.0f); }

    /** Call before processing each block. Starts, stops or moves the band
        without a click: it fades to and from the dry signal.
        @param included  false while something else renders this band (static
                         bands in the linear/natural phase modes)
        @param channels  main bus channels
        @param jump      no fades: nothing was playing, or the output is muted */
    void beginBlock (bool included, int channels, bool jump);

    /** True while the band has anything to process, including its fade-out. */
    bool isRunning() const { return running; }

    /** The placement being processed: follows the setting after a fade. */
    StereoPlacement getRunningPlacement() const { return stereoPlacement; }

    void process (juce::AudioBuffer<float>& buffer, int numSamples);

    /** @param sidechain  detector input for this channel/domain (L, R, M or S
                          of the sidechain bus), or nullptr for none. Used only
                          when the band's sidechain source is External. */
    void processSingleChannel (float* channelData, int numSamples, const float* sidechain = nullptr);

    /** Sidechain channels for the next process() call (nullptr/0 = none).
        Channel c of the main bus is keyed by sidechain channel c; channels
        beyond the sidechain's count use the sidechain's mid (L+R)/2,
        provided by the caller as the last entry of `channels`. */
    void setSidechain (const float* const* channels, int numChannels)
    {
        sidechainChannels = channels;
        numSidechainChannels = numChannels;
    }
    bool usesExternalSidechain() const { return dynamicEnabled && currentParams.externalSidechain; }

    void computeMagnitudeResponse (const double* frequencies, double* magnitudes,
                                   int numPoints) const;

    /** Adds this band's magnitude (dB) to `magnitudes` (no-op if inactive). */
    void addMagnitudeResponse (const double* frequencies, double* magnitudes,
                               int numPoints) const;

    bool isActive() const { return active; }

    /** True for bands whose own gain changes over time. The linear/natural
        phase kernels only hold static bands; these run as IIR bands after the
        FIR stage. */
    bool isDynamicBand() const { return active && dynamicEnabled; }
    FilterType getFilterType() const { return filterType; }
    StereoPlacement getStereoPlacement() const { return currentParams.stereoPlacement; }
    const BandParameters& getCurrentParams() const { return currentParams; }

    /** Returns the current dynamic gain reduction/boost in dB (for UI metering). */
    float getCurrentDynamicGainReduction() const
    {
        return dynamicGainReduction.load (std::memory_order_relaxed);
    }

    static constexpr int kMaxChannels = 16; // 9.1.6 Atmos = 16 channels

private:
    std::array<CascadedFilter, kMaxChannels> filters;
    // Legacy accessors for internal use
    CascadedFilter& filterL = filters[0];

    void adoptParameters();
    void configureFilters();
    void setCoefficients (float freq, float q, float gain);
    void startDynamics();
    void run (float* const* data, const float* const* keys, int numChannels, int numSamples);

    // Switching without clicks. A new type or slope crossfades from a copy of
    // the old filter; on/off and placement fade against the dry signal.
    std::array<CascadedFilter, kMaxChannels> oldFilters;
    static constexpr double kFadeSeconds = 0.01;
    float fadeStep = 0.002f;
    float typeFade = 1.0f;          // 1 = no crossfade in progress
    float presence = 0.0f;          // 0 = dry, 1 = band fully in
    float presenceTarget = 0.0f;
    bool running = false;
    int numChannelsInUse = kMaxChannels;
    static float smoothFade (float x) { return x * x * (3.0f - 2.0f * x); }

    BandParameters currentParams;
    bool active = false;
    FilterType filterType = FilterType::Bell;
    float slope = 12.0f;
    StereoPlacement stereoPlacement = StereoPlacement::Stereo;

    // Smoothed parameters for zipper-free changes
    juce::SmoothedValue<float> smoothedFreq { 1000.0f };
    juce::SmoothedValue<float> smoothedGain { 0.0f };
    // Multiplicative: equal steps in dB. A linear ramp from a high to a low Q
    // does nearly all of the audible change in its last few samples (a click).
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedQ { 1.0f };

    double sampleRate = 44100.0;
    juce::SmoothedValue<float> proportionalQ { 0.0f };  // set by the character mode

    // Dynamic EQ (only L/R used for stereo; index 0/1 for surround)
    std::array<EnvelopeFollower, kMaxChannels> envFollowers;
    std::array<DynamicProcessor, kMaxChannels> dynamicProcs;
    bool dynamicEnabled = false;
    bool dynamicReleasing = false;  // switched off, gain still gliding back
    std::atomic<float> dynamicGainReduction { 0.0f };

    // Band-limited sidechain filter for the dynamic detector
    std::array<SVFFilter, kMaxChannels> detectors;
    FilterType detectorType = FilterType::BandPass;
    float detectorFreq = -1.0f;
    double detectorQ = 1.0;
    bool detectorBroadband = false;
    void configureDetector (const BandParameters& p);

    // A trigger range of its own: a low cut (`detectors`) and a high cut
    std::array<SVFFilter, kMaxChannels> detectorHighCuts;
    float detectorHighFreq = -1.0f;
    bool detectorFree = false;
    void prepareDetectors();

    const float* const* sidechainChannels = nullptr;
    int numSidechainChannels = 0;
    float detectorInput (int ch, float x)
    {
        if (detectorBroadband)
            return x;
        x = detectors[(size_t) ch].processSample (x);
        return detectorFree ? detectorHighCuts[(size_t) ch].processSample (x) : x;
    }

    static constexpr int kCoeffUpdateInterval = 4;
    static constexpr float kInaudibleDb = 0.001f;   // smaller gain changes keep the coefficients
    float configuredGain = 0.0f;
};
