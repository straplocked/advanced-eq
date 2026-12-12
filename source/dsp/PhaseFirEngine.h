/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_core/juce_core.h>
#include <array>
#include <complex>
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
 * Convolution is a zero-latency uniformly-partitioned overlap-save
 * convolver (own implementation, all buffers allocated in prepare()):
 * every channel's input spectrum history is shared by the direct and cross
 * kernels, and a new kernel set takes effect with the *existing* input
 * history (no empty-tail transient), crossfading from the previous set.
 *
 * Kernels are normally designed on a background thread (design + FFT
 * partitioning) and handed to the audio thread through a try-locked slot,
 * so the real-time path never allocates or blocks. For deterministic
 * results the kernels can also be designed synchronously on the calling
 * thread: updateKernelsNow() (prepareToPlay), and automatically inside
 * process() while setNonRealtime (true) (offline bounce/render), so the
 * first processed sample after a settings change already uses the right
 * kernels however fast the host calls processBlock.
 */
class PhaseFirEngine
{
public:
    enum class Phase { Linear, Minimum };

    /** Placement groups, same order as StereoPlacement. */
    enum Group { kStereo = 0, kLeft, kRight, kMid, kSide, kNumGroups };

    static constexpr int kMaxKernelSize = 16384;

    /** Fills `magnitudesDb` with the static response (dB) of the bands in
        `group` at `frequencies`. Called on the kernel thread, or on the
        calling thread from updateKernelsNow() / non-realtime process(). */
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

    /** Offline rendering: while true, process() designs and installs any
        outstanding kernels synchronously before processing (allocates and
        may take a few ms; never use it on a real-time thread). */
    void setNonRealtime (bool shouldBeNonRealtime) { nonRealtime.store (shouldBeNonRealtime); }

    /** Designs the most recently requested kernels on the calling thread and
        installs them (crossfading if audio has already been processed since
        prepare()/reset()). Must not be called concurrently with process()
        unless from the thread that calls process(); not real-time safe. */
    void updateKernelsNow();

    /** True when the most recently requested kernels are installed. */
    bool kernelsUpToDate() const { return installedRequest >= requestCounter.load() && ! isCrossfading(); }

    /** Blocks until the most recently requested kernels have been designed
        (they are installed by the next process() call). Returns false on
        timeout. Prefer setNonRealtime (true) / updateKernelsNow(). */
    bool waitForKernels (int timeoutMs);

    /** True once the cross (L<->R) path is in use. */
    bool isCrossPathActive() const { return crossActive; }

    int getPartitionSize() const { return partitionSize; }

    /** Length of the crossfade between kernel sets, in samples. */
    int getCrossfadeLength() const { return crossfadeLength; }

private:
    using Complex = std::complex<float>;

    /** Time-domain kernels as designed. */
    struct TimeKernels
    {
        juce::AudioBuffer<float> direct;   // 2 ch: L->L, R->R
        juce::AudioBuffer<float> cross;    // 2 ch: R->L, L->R
        std::vector<float> stereo;         // St kernel for mono / surround channels
        bool crossNeeded = false;
    };

    /** Partitioned spectra of one kernel set (built off the audio thread). */
    struct KernelSet
    {
        std::array<std::vector<Complex>, 5> spectra; // dl, dr, xl, xr, st
        int numPartitions = 0;
        int partitionSize = 0;
        bool crossNeeded = false;
        int epoch = -1;
        int request = 0;
    };
    enum { kDL = 0, kDR, kXL, kXR, kST };

    std::unique_ptr<KernelSet> designKernels();
    std::unique_ptr<KernelSet> makeFlatKernels() const;
    std::unique_ptr<KernelSet> partition (const TimeKernels& tk, int n) const;
    void designLinear (int n, const std::array<std::vector<double>, kNumGroups>& groupMagDb,
                       TimeKernels& out) const;
    void designMinimum (int n, const std::array<std::vector<double>, kNumGroups>& groupMagDb,
                        TimeKernels& out) const;
    void installPendingKernels();
    void install (std::unique_ptr<KernelSet>& incoming, bool allowCrossfade);
    void computeAccumulator (const KernelSet& set, std::vector<std::vector<Complex>>& accum);
    void renderOutput (const KernelSet& set, const std::vector<Complex>& accum, int outCh,
                       int numCh, int offset, int n, float* dest);
    void processChunk (juce::AudioBuffer<float>& buffer, int numCh, int start, int n);
    bool isCrossfading() const { return crossfadePos < crossfadeLength && previous != nullptr; }

    const Phase phase;
    double sampleRate = 44100.0;
    int maxBlockSize = 512;
    int numChannels = 2;
    std::atomic<int> kernelSize { 4096 };
    std::atomic<int> epoch { 0 };
    std::atomic<bool> nonRealtime { false };

    // Convolver state (audio thread; allocated in prepare)
    int partitionSize = 512;          // B
    int numBins = 513;                // B + 1
    int maxPartitions = 32;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftWork;       // 4B floats
    std::vector<std::vector<float>> prevBlock, curBlock;           // per channel, B
    std::vector<std::vector<Complex>> fdl;                         // per channel, maxPartitions * bins
    std::vector<std::vector<Complex>> accumCurrent, accumPrevious; // per channel, bins
    std::vector<float> outCurrent, outPrevious;                    // B
    int inputPos = 0;
    int ringIndex = 0;
    bool accumValid = false;
    juce::int64 samplesSinceReset = 0;
    std::unique_ptr<KernelSet> current, previous;
    int crossfadeLength = 960;
    int crossfadePos = 0;
    int installedRequest = 0;
    bool crossActive = false;
    bool prepared = false;

    // Kernel hand-over (background thread -> audio thread)
    juce::SpinLock pendingLock;
    std::unique_ptr<KernelSet> pending;   // newest designed set
    std::unique_ptr<KernelSet> retired;   // replaced set, freed off the audio thread
    std::atomic<bool> retiredWaiting { false };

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
