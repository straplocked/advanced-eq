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
#include "SpectralDynamicsProcessor.h"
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
    int slopeDBPerOct = 12;
    StereoPlacement stereoPlacement = StereoPlacement::Stereo;

    // Dynamic EQ
    bool dynamicEnabled = false;
    float dynamicThreshold = -20.0f;
    float dynamicRange = 0.0f;
    float dynamicAttack = 10.0f;
    float dynamicRelease = 100.0f;
    bool externalSidechain = false;   // key the dynamics from the sidechain bus
};

class EqBand
{
public:
    EqBand() = default;

    void prepare (double sampleRate, int maxBlockSize);

    /** Switch the processing rate (e.g. when oversampling changes) without
        allocating, so it is safe to call from the audio thread. */
    void setProcessingRate (double sampleRate);
    void reset();
    void updateParameters (const BandParameters& params);
    void setAnalogMode (bool enabled);
    void setCharacterMode (int mode);
    void setSpectralDynamics (bool enabled, float threshold, float range, float ratio);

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

    /** Process a specific channel by index (for surround routing). */
    void processChannel (float* channelData, int numSamples, int channelIndex);

    void computeMagnitudeResponse (const double* frequencies, double* magnitudes,
                                   int numPoints) const;

    /** Adds this band's magnitude (dB) to `magnitudes` (no-op if inactive). */
    void addMagnitudeResponse (const double* frequencies, double* magnitudes,
                               int numPoints) const;

    bool isActive() const { return active; }

    /** True for bands whose gain changes over time (dynamic EQ or spectral
        dynamics). The linear/natural phase kernels only hold static bands;
        these run as IIR bands after the FIR stage. */
    bool isDynamicBand() const { return active && (dynamicEnabled || spectralEnabled); }
    bool isSpectralEnabled() const { return spectralEnabled; }

    /** Latency this band adds to the stereo pass (spectral dynamics only). */
    int getLatencyInSamples() const
    {
        return (active && spectralEnabled && stereoPlacement == StereoPlacement::Stereo)
                   ? spectralProcs[0].getLatencyInSamples() : 0;
    }
    FilterType getFilterType() const { return filterType; }
    StereoPlacement getStereoPlacement() const { return stereoPlacement; }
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
    CascadedFilter& filterR = filters[1];

    BandParameters currentParams;
    bool active = false;
    FilterType filterType = FilterType::Bell;
    StereoPlacement stereoPlacement = StereoPlacement::Stereo;

    // Smoothed parameters for zipper-free changes
    juce::SmoothedValue<float> smoothedFreq { 1000.0f };
    juce::SmoothedValue<float> smoothedGain { 0.0f };
    // Multiplicative: equal steps in dB. A linear ramp from a high to a low Q
    // does nearly all of the audible change in its last few samples (a click).
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedQ { 1.0f };

    double sampleRate = 44100.0;
    bool needsUpdate = true;
    bool analogMode = false;
    int characterMode = 0; // 0=Clean, 1=Smooth, 2=Vintage, 3=Aggressive

    // Dynamic EQ (only L/R used for stereo; index 0/1 for surround)
    std::array<EnvelopeFollower, kMaxChannels> envFollowers;
    std::array<DynamicProcessor, kMaxChannels> dynamicProcs;
    EnvelopeFollower& envFollowerL = envFollowers[0];
    EnvelopeFollower& envFollowerR = envFollowers[1];
    DynamicProcessor& dynamicProcL = dynamicProcs[0];
    DynamicProcessor& dynamicProcR = dynamicProcs[1];
    bool dynamicEnabled = false;
    std::atomic<float> dynamicGainReduction { 0.0f };

    // Band-limited sidechain filter for the dynamic detector
    std::array<SVFFilter, kMaxChannels> detectors;
    FilterType detectorType = FilterType::BandPass;
    float detectorFreq = -1.0f;
    double detectorQ = 1.0;
    bool detectorBroadband = false;
    void configureDetector (const BandParameters& p);

    const float* const* sidechainChannels = nullptr;
    int numSidechainChannels = 0;
    float detectorInput (int ch, float x)
    {
        return detectorBroadband ? x : detectors[(size_t) ch].processSample (x);
    }

    static constexpr int kCoeffUpdateInterval = 4;


    // Spectral dynamics
    bool spectralEnabled = false;
    float spectralThreshold = -20.0f;
    float spectralRange = -12.0f;
    float spectralRatio = 4.0f;
    std::array<SpectralDynamicsProcessor, kMaxChannels> spectralProcs;
};
