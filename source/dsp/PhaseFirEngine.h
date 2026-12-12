/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

/**
 * FIR engine shared by Linear Phase and Natural Phase modes.
 *
 * The IIR (zero latency) path routes bands in four passes: Stereo bands on
 * every channel, then Left/Right bands on channels 0/1, then Mid/Side bands
 * inside an M/S encode/decode of channels 0/1. Because every stage is linear
 * and time invariant, the whole static EQ is exactly a 2x2 filter matrix on
 * channels 0/1 plus one filter (the Stereo group) on every other channel:
 *
 *   Lout = St*L*(M+S)/2 * Lin  +  St*R*(M-S)/2 * Rin
 *   Rout = St*L*(M-S)/2 * Lin  +  St*R*(M+S)/2 * Rin
 *   Cout = St * Cin                     (mono, surround channels 2..15)
 *
 * where St, L, R, M, S are the responses of the bands in each placement
 * group. This engine designs those kernels (zero-phase for Linear,
 * minimum-phase per group for Natural, so Natural keeps the IIR phase) and
 * convolves with one latency for every channel. The cross terms are only
 * non-zero when Mid/Side bands differ; the cross convolver runs only after
 * such a kernel has been loaded once (until the next prepare()).
 *
 * Kernels are designed on a background thread and handed to the audio
 * thread through a try-locked slot; only the audio thread posts IRs to the
 * convolvers, so JUCE's single-producer message queue is never raced.
 */
class PhaseFirEngine
{
public:
    enum class Phase { Linear, Minimum };

    /** Placement groups, same order as StereoPlacement. */
    enum Group { kStereo = 0, kLeft, kRight, kMid, kSide, kNumGroups };

    /** Fills `magnitudesDb` with the static response (dB) of the bands in
        `group` at `frequencies`. Called on the kernel thread. */
    using GroupMagnitudeCallback = std::function<void (int group, const double* frequencies,
                                                       double* magnitudesDb, int numPoints)>;

    explicit PhaseFirEngine (Phase phase);
    virtual ~PhaseFirEngine();

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void process (juce::AudioBuffer<float>& buffer);

    void setKernelSize (int size);
    int getKernelSize() const { return kernelSize.load(); }

    /** Linear: kernelSize / 2. Minimum: 0. */
    int getLatencyInSamples() const { return phase == Phase::Linear ? kernelSize.load() / 2 : 0; }

    void setMagnitudeCallback (GroupMagnitudeCallback callback);
    void requestKernelUpdate();

    /** Blocks until the most recently requested kernels have been designed
        (and will be installed by the next process() call). For tests and
        offline use; returns false on timeout. */
    bool waitForKernels (int timeoutMs);

    /** True once the cross (L<->R) convolver is in use. */
    bool isCrossPathActive() const { return crossActive; }

private:
    struct KernelSet
    {
        juce::AudioBuffer<float> direct;            // 2 ch: L->L, R->R
        juce::AudioBuffer<float> cross;             // 2 ch: R->L, L->R
        std::vector<juce::AudioBuffer<float>> others; // one mono St kernel per extra convolver
        bool crossNeeded = false;
        int epoch = -1;
    };

    void designKernels();
    void designLinear (int n, const std::array<std::vector<double>, kNumGroups>& groupMagDb,
                       KernelSet& out) const;
    void designMinimum (int n, const std::array<std::vector<double>, kNumGroups>& groupMagDb,
                        KernelSet& out) const;
    void installPendingKernels();
    void loadInitialKernels();
    int numOtherConvolvers() const;

    const Phase phase;
    double sampleRate = 44100.0;
    int maxBlockSize = 512;
    int numChannels = 2;
    std::atomic<int> kernelSize { 4096 };
    std::atomic<int> epoch { 0 };

    // Shared background queue (declared first: convolvers use it).
    juce::dsp::ConvolutionMessageQueue queue;
    juce::dsp::Convolution direct { queue };
    juce::dsp::Convolution cross { queue };
    std::vector<std::unique_ptr<juce::dsp::Convolution>> others; // mono / surround channels
    juce::AudioBuffer<float> scratch;
    bool crossActive = false;
    bool prepared = false;

    // Kernel hand-over
    juce::SpinLock pendingLock;
    KernelSet pending;
    bool pendingReady = false;

    std::mutex callbackMutex;
    GroupMagnitudeCallback magnitudeCallback;
    std::atomic<bool> kernelUpdateRequested { false };
    std::atomic<int> requestCounter { 0 };
    std::atomic<int> designedCounter { 0 };

    class KernelThread : public juce::Thread
    {
    public:
        explicit KernelThread (PhaseFirEngine& owner) : juce::Thread ("PhaseFirKernel"), engine (owner) {}
        void run() override;
    private:
        PhaseFirEngine& engine;
    };

    std::unique_ptr<KernelThread> kernelThread;
};
