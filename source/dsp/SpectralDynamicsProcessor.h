/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "FilterTypes.h"

#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <cmath>

/**
 * Per-frequency-bin dynamic processor using STFT overlap-add.
 * Applies per-bin envelope following and gain reduction within a band's frequency range.
 */
class SpectralDynamicsProcessor
{
public:
    static constexpr int kFftSize = 2048;

    SpectralDynamicsProcessor() = default;

    void prepare (double sampleRate, int maxBlockSize)
    {
        sr = sampleRate;
        fftSize = kFftSize;
        hopSize = fftSize / 4; // 75% overlap
        fft = std::make_unique<juce::dsp::FFT> (11); // 2^11 = 2048

        window.resize ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f * (1.0f - std::cos (2.0f * 3.14159265f * (float) i / (float) fftSize));

        fftData.resize ((size_t) fftSize * 2, 0.0f);
        inputBuffer.resize ((size_t) fftSize, 0.0f);
        outputBuffer.resize ((size_t) (fftSize + maxBlockSize), 0.0f);
        binEnvelopes.assign ((size_t) (fftSize / 2 + 1), kFloorDb);
        binWeights.assign ((size_t) (fftSize / 2 + 1), 1.0f);
        weightsFreq = -1.0f;

        inputWritePos = 0;
        outputReadPos = 0;
        samplesUntilNextHop = hopSize;
    }

    /** Change the sample rate without reallocating (audio-thread safe). */
    void setSampleRate (double sampleRate) { sr = sampleRate; weightsFreq = -1.0f; }

    /** Restrict the dynamics to the band's region: each bin's gain change is
        scaled by the band's (detector-style) magnitude at that bin. Only
        recomputes when the settings change; never allocates. */
    void setBandRegion (FilterType type, float freq, float q)
    {
        if (freq == weightsFreq && q == weightsQ && type == weightsType)
            return;

        weightsFreq = freq;
        weightsQ = q;
        weightsType = type;

        const int numBins = (int) binWeights.size();
        const double fc = std::max (1.0, (double) freq);
        const double qq = std::clamp ((double) q, 0.3, 10.0);

        for (int bin = 0; bin < numBins; ++bin)
        {
            const double f = std::max (1.0e-3, (double) bin * sr / (double) fftSize);
            const double r = f / fc;
            double w = 1.0;

            switch (type)
            {
                case FilterType::LowShelf:
                case FilterType::HighPass:  w = 1.0 / std::sqrt (1.0 + r * r * r * r); break;
                case FilterType::HighShelf:
                case FilterType::LowPass:   w = 1.0 / std::sqrt (1.0 + 1.0 / (r * r * r * r)); break;
                case FilterType::TiltShelf:
                case FilterType::FlatTilt:  w = 1.0; break;
                default:
                {
                    const double d = qq * (r - 1.0 / r);
                    w = 1.0 / std::sqrt (1.0 + d * d);
                    break;
                }
            }

            binWeights[(size_t) bin] = (float) w;
        }
    }

    void reset()
    {
        std::fill (inputBuffer.begin(), inputBuffer.end(), 0.0f);
        std::fill (outputBuffer.begin(), outputBuffer.end(), 0.0f);
        std::fill (binEnvelopes.begin(), binEnvelopes.end(), kFloorDb);
        inputWritePos = 0;
        outputReadPos = 0;
        samplesUntilNextHop = hopSize;
    }

    void setParameters (float thresholdDB, float rangeDB, float ratio)
    {
        threshold = thresholdDB;
        range = rangeDB;
        compRatio = ratio;
    }

    /** Process a mono buffer through spectral dynamics. */
    void process (float* buffer, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            // Write input sample into circular buffer
            inputBuffer[(size_t) inputWritePos] = buffer[i];
            inputWritePos = (inputWritePos + 1) % fftSize;

            --samplesUntilNextHop;
            if (samplesUntilNextHop <= 0)
            {
                processFrame();
                samplesUntilNextHop = hopSize;
            }

            // Read output from overlap-add buffer
            buffer[i] = outputBuffer[(size_t) outputReadPos];
            outputBuffer[(size_t) outputReadPos] = 0.0f; // Clear after reading
            outputReadPos = (outputReadPos + 1) % (int) outputBuffer.size();
        }
    }

    /** Input sample n leaves the overlap-add buffer at n + fftSize - 1. */
    int getLatencyInSamples() const { return fftSize - 1; }

private:
    void processFrame()
    {
        int numBins = fftSize / 2 + 1;

        // Copy input with window
        for (int i = 0; i < fftSize; ++i)
        {
            int readIdx = (inputWritePos - fftSize + i + fftSize * 2) % fftSize;
            // JUCE real-only FFT: input samples are contiguous in the first
            // half of the 2N buffer (they were written interleaved with zeros,
            // which processed a zero-stuffed half frame: -6 dB, smeared).
            fftData[(size_t) i] = inputBuffer[(size_t) readIdx] * window[(size_t) i];
        }
        std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);

        // Forward FFT
        fft->performRealOnlyForwardTransform (fftData.data(), true);

        // Per-bin dynamics. The envelopes update once per hop, so the time
        // constants are per hop (they were per sample, i.e. 512x too slow:
        // the "5 ms" attack took ~2.5 s).
        const float hopSeconds = (float) hopSize / (float) sr;
        const float attackCoeff  = std::exp (-hopSeconds / 0.005f); // 5 ms attack
        const float releaseCoeff = std::exp (-hopSeconds / 0.050f); // 50 ms release

        for (int bin = 0; bin < numBins; ++bin)
        {
            float re = fftData[(size_t) (bin * 2)];
            float im = fftData[(size_t) (bin * 2 + 1)];
            float magnitude = std::sqrt (re * re + im * im);
            float magDB = 20.0f * std::log10 (std::max (magnitude, 1e-10f));

            // Envelope follower
            float& env = binEnvelopes[(size_t) bin];
            float coeff = (magDB > env) ? attackCoeff : releaseCoeff;
            env = coeff * env + (1.0f - coeff) * magDB;

            // Compute gain reduction
            float gainDB = 0.0f;
            if (env > threshold)
            {
                float excess = env - threshold;
                float compressed = excess / compRatio;
                gainDB = compressed - excess;
                gainDB = std::max (gainDB, range); // Clamp to range
            }

            gainDB *= binWeights[(size_t) bin]; // confine to the band's region

            float gainLinear = std::pow (10.0f, gainDB / 20.0f);

            // Apply gain with 3-bin smoothing kernel
            fftData[(size_t) (bin * 2)] *= gainLinear;
            fftData[(size_t) (bin * 2 + 1)] *= gainLinear;
        }

        // Inverse FFT
        fft->performRealOnlyInverseTransform (fftData.data());

        // Overlap-add into output buffer
        for (int i = 0; i < fftSize; ++i)
        {
            int writeIdx = (outputReadPos + i) % (int) outputBuffer.size();
            outputBuffer[(size_t) writeIdx] += fftData[(size_t) i] * window[(size_t) i] * (2.0f / 3.0f);
        }
    }

    double sr = 44100.0;
    int fftSize = 2048;
    int hopSize = 512;
    int inputWritePos = 0;
    int outputReadPos = 0;
    int samplesUntilNextHop = 0;

    float threshold = -20.0f;
    float range = -12.0f;
    float compRatio = 4.0f;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;
    std::vector<float> fftData;
    std::vector<float> inputBuffer;
    std::vector<float> outputBuffer;
    std::vector<float> binEnvelopes;
    std::vector<float> binWeights;
    float weightsFreq = -1.0f;
    float weightsQ = 1.0f;
    FilterType weightsType = FilterType::Bell;
    static constexpr float kFloorDb = -120.0f;
};
