/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "FilterTypes.h"
#include "../utils/Constants.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <complex>
#include <memory>
#include <vector>

/**
 * Spectral dynamics for all bands together: within a band's range, only the
 * frequencies that stick out are turned down (or up).
 *
 * One windowed FFT stage serves every band, so the delay is the same for one
 * band as for 24, and every stereo placement works. It has no phase shift.
 * All memory is allocated in prepare().
 */
class SpectralEngine
{
public:
    struct Band
    {
        bool enabled = false;
        FilterType type = FilterType::Bell;
        float frequency = 1000.0f;
        float q = 1.0f;
        StereoPlacement placement = StereoPlacement::Stereo;
        bool autoThreshold = true;
        float threshold = -20.0f;   // dB, for the energy within one smoothing width
        float range = 0.0f;         // dB, reached kFullRangeDb above the threshold
        float attackMs = 10.0f;
        float releaseMs = 100.0f;
        float density = 50.0f;      // %, how narrow the affected ranges are
        bool tilt = true;           // 3 dB/oct towards the highs before triggering
        bool externalSidechain = false;

        bool operator== (const Band&) const = default;
    };

    static constexpr int kNumResolutions = 3;
    static constexpr int kMaxLatency = 4096 * 4;
    static constexpr int kMaxChannels = 16;
    static constexpr float kFullRangeDb = 12.0f;

    void prepare (double sampleRate, int numChannels);
    void reset();

    /** 0 = low, 1 = medium, 2 = high. Clears the signal: only call while the
        output is muted. */
    void setResolution (int resolution);
    void setBand (int index, const Band& band);
    /** Glides back to no change with the settings it had. */
    void disableBand (int index) { bands[(size_t) index].enabled = false; }

    /** @param sidechain  at the same time as the buffer, or nullptr */
    void process (juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain);

    int getLatencyInSamples() const { return fftSize - 1; }

    /** For the display: gain change of all bands together, any thread. */
    static constexpr int kDisplayPoints = 128;
    static float displayFrequency (int point);
    float getDisplayGainDb (int point) const { return displayGain[(size_t) point].load (std::memory_order_relaxed); }
    /** The largest gain change within one band. */
    float getBandGainDb (int band) const { return bandGain[(size_t) band].load (std::memory_order_relaxed); }

private:
    using Complex = std::complex<float>;

    struct State
    {
        std::vector<float> weights;             // how far the band reaches, per bin
        std::vector<int> narrowLow, narrowHigh; // smoothing window per bin
        std::vector<float> usual;               // slow average around each bin, for the auto threshold
        std::vector<float> gainDb;
        bool idle = true;                       // nothing left to fade out
        bool settled = false;                   // `usual` has seen a signal
    };

    void updateShape (int index);
    void updateAllShapes();
    void processFrame();
    void transform (const std::vector<float>& ring, Complex* spectrum);
    void computeGains (int index);
    void publish();

    double sampleRate = 44100.0;
    int channels = 2;
    int baseOrder = 11;     // medium resolution at this sample rate
    int fftSize = 2048, hop = 512, numBins = 1025;
    int resolution = 1;

    std::array<std::unique_ptr<juce::dsp::FFT>, kNumResolutions> ffts;
    std::vector<float> window, work;
    std::vector<std::vector<float>> input, output;      // rings, per channel; the last two inputs are the sidechain
    std::vector<std::vector<Complex>> spectra;          // same order
    std::vector<float> power;
    std::vector<double> powerSum;                       // running sum over bins
    std::vector<int> broadLow, broadHigh;               // a window of two octaves
    std::vector<float> total;                           // display
    int position = 0, untilHop = 512;
    bool hasSidechain = false;

    std::array<Band, Constants::kMaxBands> bands;
    std::array<State, Constants::kMaxBands> states;
    std::array<std::atomic<float>, kDisplayPoints> displayGain {};
    std::array<std::atomic<float>, Constants::kMaxBands> bandGain {};
};
