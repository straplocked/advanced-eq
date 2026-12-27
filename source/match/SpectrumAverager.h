/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_dsp/juce_dsp.h>
#include <pfs_core/pfs_core.h>
#include <atomic>
#include <vector>

/** Energy in dB per band, the same bands and scale that the track link sends.
    So a file, the sidechain and another track can all be compared. */
using MatchBands = pfs::ClashDetector::Bands;

/** Hands audio to the message thread without locks. Nothing is copied, and no
    memory is used, until somebody wants to listen. */
class AudioTap
{
public:
    static constexpr int kSize = 1 << 17;       // 2.7 s at 48 kHz

    void setSampleRate (double rate) { sampleRate.store (rate); }
    double getSampleRate() const { return sampleRate.load(); }

    /** Message thread. */
    void setActive (bool shouldBeActive);
    bool isActive() const { return active.load (std::memory_order_acquire); }

    /** Audio thread. Drops what does not fit. */
    void push (const juce::AudioBuffer<float>& buffer) noexcept;

    /** Message thread: calls use (left, right, numSamples) for what is new. */
    template <typename Use>
    void read (Use&& use)
    {
        if (left.empty())
            return;
        const auto scope = fifo.read (fifo.getNumReady());
        if (scope.blockSize1 > 0)
            use (left.data() + scope.startIndex1, right.data() + scope.startIndex1, scope.blockSize1);
        if (scope.blockSize2 > 0)
            use (left.data() + scope.startIndex2, right.data() + scope.startIndex2, scope.blockSize2);
    }

private:
    juce::AbstractFifo fifo { kSize };
    std::vector<float> left, right;             // allocated once, before the first activation
    std::atomic<bool> active { false };
    std::atomic<double> sampleRate { 0.0 };
};

/** The average spectrum of everything pushed in. Silence does not count. */
class SpectrumAverager
{
public:
    /** Frames below this do not count (energy, dBFS). */
    static constexpr float kGateDb = -70.0f;

    void reset();
    void push (const float* left, const float* right, int numSamples, double sampleRate);

    /** What comes next does not continue what was pushed so far. */
    void startNewPiece() { fill = 0; }

    /** Adds a spectrum that was measured elsewhere. */
    void addBands (const MatchBands& levelsDb, double seconds);

    /** How much audible material is in the average. */
    double getSeconds() const { return seconds; }
    /** Whether the newest frame was audible. */
    bool isHearing() const { return hearing; }
    MatchBands getAverage() const;

private:
    void plan (double sampleRate);
    void analyse();

    double plannedRate = 0.0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;
    std::vector<juce::dsp::Complex<float>> input, timeData, freqData;
    std::vector<double> power;
    int fill = 0;

    std::array<double, pfs::link::kNumBands> sum {};
    double seconds = 0.0;
    bool hearing = false;
};
