/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "PhaseFirEngine.h"
#include <cmath>

namespace
{
    using Conv = juce::dsp::Convolution;

    float besselI0 (float x)
    {
        float sum = 1.0f, term = 1.0f;
        for (int k = 1; k < 30; ++k)
        {
            term *= (x * x) / (4.0f * (float) (k * k));
            sum += term;
            if (term < 1e-10f * sum)
                break;
        }
        return sum;
    }

    void applyKaiserWindow (float* kernel, int n, float beta)
    {
        const float halfN = (float) (n - 1) / 2.0f;
        const float denom = besselI0 (beta);
        for (int i = 0; i < n; ++i)
        {
            const float ratio = ((float) i - halfN) / halfN;
            kernel[i] *= besselI0 (beta * std::sqrt (std::max (0.0f, 1.0f - ratio * ratio))) / denom;
        }
    }

    /** Zero-phase real spectrum (n/2 + 1 bins) -> causal symmetric FIR
        centred at n/2, Kaiser windowed. */
    void zeroPhaseKernel (const std::vector<double>& spectrum, float* out, int n, juce::dsp::FFT& fft)
    {
        std::vector<float> data ((size_t) n * 2, 0.0f);
        const int half = n / 2;
        for (int k = 0; k <= half; ++k)
            data[(size_t) (k * 2)] = (float) spectrum[(size_t) k];
        for (int k = 1; k < half; ++k)
            data[(size_t) ((n - k) * 2)] = data[(size_t) (k * 2)];

        fft.performRealOnlyInverseTransform (data.data());

        for (int i = 0; i < n; ++i)
            out[i] = data[(size_t) ((i + half) % n)];

        applyKaiserWindow (out, n, 8.0f);
    }

    bool isFlat (const std::vector<double>& db)
    {
        for (auto v : db)
            if (std::abs (v) > 1.0e-9)
                return false;
        return true;
    }
}

PhaseFirEngine::PhaseFirEngine (Phase p) : phase (p) {}

PhaseFirEngine::~PhaseFirEngine()
{
    if (kernelThread)
    {
        kernelThread->stopThread (4000);
        kernelThread.reset();
    }
}

int PhaseFirEngine::numOtherConvolvers() const
{
    // Mono: one convolver for channel 0. Otherwise one per pair of
    // channels from 2 upwards (surround), each running the Stereo kernel.
    return numChannels <= 1 ? 1 : (numChannels - 2 + 1) / 2;
}

void PhaseFirEngine::prepare (double sr, int maxBlock, int numCh)
{
    {
        // Wait for any design in progress; it would be for the old config.
        std::lock_guard<std::mutex> lock (callbackMutex);
        sampleRate = sr;
        maxBlockSize = juce::jmax (1, maxBlock);
        numChannels = juce::jmax (1, numCh);
        ++epoch;

        const int wanted = numOtherConvolvers();
        if ((int) others.size() != wanted)
        {
            others.clear();
            for (int i = 0; i < wanted; ++i)
                others.push_back (std::make_unique<Conv> (queue));
        }

        scratch.setSize (2, maxBlockSize);

        {
            const juce::SpinLock::ScopedLockType pl (pendingLock);
            pendingReady = false;
        }
        crossActive = false;
        loadInitialKernels();
    }

    if (! kernelThread)
    {
        kernelThread = std::make_unique<KernelThread> (*this);
        kernelThread->startThread (juce::Thread::Priority::low);
    }

    prepared = true;
    requestKernelUpdate();
}

void PhaseFirEngine::loadInitialKernels()
{
    // A flat response: a unit impulse at the reported latency (previously
    // the convolver started as a 0-delay dirac, i.e. the wrong latency until
    // the first kernel arrived). Loaded before prepare() so it is installed
    // synchronously.
    const int n = kernelSize.load();
    const int delay = getLatencyInSamples();

    juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) maxBlockSize, 2 };

    auto dirac = [&] (int channels)
    {
        juce::AudioBuffer<float> b (channels, n);
        b.clear();
        for (int ch = 0; ch < channels; ++ch)
            b.setSample (ch, delay, 1.0f);
        return b;
    };

    direct.loadImpulseResponse (dirac (2), sampleRate, Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);
    direct.prepare (spec);

    juce::AudioBuffer<float> zero (2, 1);
    zero.clear();
    cross.loadImpulseResponse (std::move (zero), sampleRate, Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);
    cross.prepare (spec);

    for (auto& c : others)
    {
        c->loadImpulseResponse (dirac (1), sampleRate, Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);
        c->prepare (spec);
    }
}

void PhaseFirEngine::reset()
{
    direct.reset();
    cross.reset();
    for (auto& c : others)
        c->reset();
}

void PhaseFirEngine::setKernelSize (int size)
{
    size = juce::jlimit (512, 16384, size);
    if (size == kernelSize.load())
        return;

    kernelSize.store (size);
    requestKernelUpdate();
}

void PhaseFirEngine::setMagnitudeCallback (GroupMagnitudeCallback callback)
{
    std::lock_guard<std::mutex> lock (callbackMutex);
    magnitudeCallback = std::move (callback);
}

void PhaseFirEngine::requestKernelUpdate()
{
    ++requestCounter;
    kernelUpdateRequested.store (true, std::memory_order_release);
    if (kernelThread)
        kernelThread->notify();
}

bool PhaseFirEngine::waitForKernels (int timeoutMs)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (designedCounter.load() < requestCounter.load())
    {
        if (juce::Time::getMillisecondCounter() > end)
            return false;
        juce::Thread::sleep (2);
    }
    return true;
}

void PhaseFirEngine::installPendingKernels()
{
    const juce::SpinLock::ScopedTryLockType lock (pendingLock);
    if (! lock.isLocked() || ! pendingReady)
        return;

    pendingReady = false;
    if (pending.epoch != epoch.load())
        return;

    // Moving an AudioBuffer does not allocate; the convolver's own queue
    // builds the new engine in the background and crossfades to it.
    direct.loadImpulseResponse (std::move (pending.direct), sampleRate,
                                Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);

    if (pending.crossNeeded || crossActive)
    {
        cross.loadImpulseResponse (std::move (pending.cross), sampleRate,
                                   Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);
        crossActive = true;
    }

    for (size_t i = 0; i < others.size() && i < pending.others.size(); ++i)
        others[i]->loadImpulseResponse (std::move (pending.others[i]), sampleRate,
                                        Conv::Stereo::yes, Conv::Trim::no, Conv::Normalise::no);
}

void PhaseFirEngine::process (juce::AudioBuffer<float>& buffer)
{
    if (! prepared)
        return;

    installPendingKernels();

    const int numCh = juce::jmin (buffer.getNumChannels(), numChannels);
    const int total = buffer.getNumSamples();
    juce::dsp::AudioBlock<float> whole (buffer);

    for (int start = 0; start < total; start += maxBlockSize)
    {
        const int len = juce::jmin (maxBlockSize, total - start);
        auto block = whole.getSubBlock ((size_t) start, (size_t) len);

        if (numCh >= 2)
        {
            auto lr = block.getSubsetChannelBlock (0, 2);
            juce::dsp::AudioBlock<float> sc (scratch.getArrayOfWritePointers(), 2, (size_t) len);

            if (crossActive)
            {
                // Swap so the cross IR's channel 0 (R->L) sees R and its
                // channel 1 (L->R) sees L.
                sc.getSingleChannelBlock (0).copyFrom (lr.getSingleChannelBlock (1));
                sc.getSingleChannelBlock (1).copyFrom (lr.getSingleChannelBlock (0));
                juce::dsp::ProcessContextReplacing<float> cc (sc);
                cross.process (cc);
            }

            juce::dsp::ProcessContextReplacing<float> dc (lr);
            direct.process (dc);

            if (crossActive)
                lr.add (sc);

            for (int ch = 2, k = 0; ch < numCh && k < (int) others.size(); ch += 2, ++k)
            {
                auto sub = block.getSubsetChannelBlock ((size_t) ch, (size_t) juce::jmin (2, numCh - ch));
                juce::dsp::ProcessContextReplacing<float> oc (sub);
                others[(size_t) k]->process (oc);
            }
        }
        else if (numCh == 1 && ! others.empty())
        {
            auto mono = block.getSubsetChannelBlock (0, 1);
            juce::dsp::ProcessContextReplacing<float> mc (mono);
            others[0]->process (mc);
        }
    }
}

void PhaseFirEngine::designLinear (int n, const std::array<std::vector<double>, kNumGroups>& db,
                                   KernelSet& out) const
{
    const int bins = n / 2 + 1;
    std::vector<double> dl ((size_t) bins), dr ((size_t) bins), xl ((size_t) bins),
                        xr ((size_t) bins), st ((size_t) bins);
    double maxDiff = 0.0;

    for (int k = 0; k < bins; ++k)
    {
        auto g = [&] (int grp) { return std::pow (10.0, db[(size_t) grp][(size_t) k] / 20.0); };
        const double s = g (kStereo), l = g (kLeft), r = g (kRight), m = g (kMid), sd = g (kSide);
        const double sum = 0.5 * (m + sd), diff = 0.5 * (m - sd);
        dl[(size_t) k] = s * l * sum;
        dr[(size_t) k] = s * r * sum;
        xl[(size_t) k] = s * r * diff;   // R input -> L output
        xr[(size_t) k] = s * l * diff;   // L input -> R output
        st[(size_t) k] = s;
        maxDiff = std::max (maxDiff, std::abs (diff));
    }

    juce::dsp::FFT fft ((int) std::round (std::log2 ((double) n)));
    out.direct.setSize (2, n);
    out.cross.setSize (2, n);
    zeroPhaseKernel (dl, out.direct.getWritePointer (0), n, fft);
    zeroPhaseKernel (dr, out.direct.getWritePointer (1), n, fft);
    zeroPhaseKernel (xl, out.cross.getWritePointer (0), n, fft);
    zeroPhaseKernel (xr, out.cross.getWritePointer (1), n, fft);
    out.crossNeeded = maxDiff > 1.0e-7;

    std::vector<float> stKernel ((size_t) n);
    zeroPhaseKernel (st, stKernel.data(), n, fft);
    for (auto& b : out.others)
    {
        b.setSize (1, n);
        b.copyFrom (0, 0, stKernel.data(), n);
    }
}

void PhaseFirEngine::designMinimum (int n, const std::array<std::vector<double>, kNumGroups>& db,
                                    KernelSet& out) const
{
    // Minimum-phase spectrum of each group via the real cepstrum on a grid
    // 4x longer than the kernel, so the low-frequency shape survives.
    using C = juce::dsp::Complex<float>;
    const int fftSize = n * 4;
    juce::dsp::FFT fft ((int) std::round (std::log2 ((double) fftSize)));

    std::array<std::vector<C>, kNumGroups> spec;
    std::vector<C> a ((size_t) fftSize), b ((size_t) fftSize);

    for (int grp = 0; grp < kNumGroups; ++grp)
    {
        auto& s = spec[(size_t) grp];
        s.assign ((size_t) fftSize, C (1.0f, 0.0f));
        if (isFlat (db[(size_t) grp]))
            continue;

        for (int k = 0; k < fftSize; ++k)
        {
            const int bin = (k <= fftSize / 2) ? k : fftSize - k;
            a[(size_t) k] = C ((float) (db[(size_t) grp][(size_t) bin] * (std::log (10.0) / 20.0)), 0.0f);
        }

        fft.perform (a.data(), b.data(), true);            // real cepstrum

        for (int i = 0; i < fftSize; ++i)                  // fold to causal
        {
            float w = 0.0f;
            if (i == 0 || i == fftSize / 2) w = 1.0f;
            else if (i < fftSize / 2)       w = 2.0f;
            a[(size_t) i] = C (b[(size_t) i].real() * w, 0.0f);
        }

        fft.perform (a.data(), b.data(), false);
        for (int k = 0; k < fftSize; ++k)
            s[(size_t) k] = std::exp (b[(size_t) k]);
    }

    auto toKernel = [&] (const std::vector<C>& spectrum, float* dest)
    {
        fft.perform (spectrum.data(), b.data(), true);
        for (int i = 0; i < n; ++i)
            dest[i] = b[(size_t) i].real();

        // Fade out the last quarter of the truncated response (half Hann)
        const int fadeLen = n / 4;
        for (int i = 0; i < fadeLen; ++i)
            dest[n - fadeLen + i] *= 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi
                                                               * (float) (i + 1) / (float) fadeLen));
    };

    std::vector<C> dl ((size_t) fftSize), dr ((size_t) fftSize), xl ((size_t) fftSize), xr ((size_t) fftSize);
    float maxDiff = 0.0f;
    for (int k = 0; k < fftSize; ++k)
    {
        const auto s = spec[kStereo][(size_t) k], l = spec[kLeft][(size_t) k], r = spec[kRight][(size_t) k];
        const auto sum = 0.5f * (spec[kMid][(size_t) k] + spec[kSide][(size_t) k]);
        const auto diff = 0.5f * (spec[kMid][(size_t) k] - spec[kSide][(size_t) k]);
        dl[(size_t) k] = s * l * sum;
        dr[(size_t) k] = s * r * sum;
        xl[(size_t) k] = s * r * diff;
        xr[(size_t) k] = s * l * diff;
        maxDiff = std::max (maxDiff, std::abs (diff));
    }

    out.direct.setSize (2, n);
    out.cross.setSize (2, n);
    toKernel (dl, out.direct.getWritePointer (0));
    toKernel (dr, out.direct.getWritePointer (1));
    toKernel (xl, out.cross.getWritePointer (0));
    toKernel (xr, out.cross.getWritePointer (1));
    out.crossNeeded = maxDiff > 1.0e-7f;

    std::vector<float> stKernel ((size_t) n);
    toKernel (spec[kStereo], stKernel.data());
    for (auto& buf : out.others)
    {
        buf.setSize (1, n);
        buf.copyFrom (0, 0, stKernel.data(), n);
    }
}

void PhaseFirEngine::designKernels()
{
    KernelSet set;
    {
        std::lock_guard<std::mutex> lock (callbackMutex);
        if (! magnitudeCallback || sampleRate <= 0.0)
            return;

        const int n = kernelSize.load();
        const int fftSize = (phase == Phase::Linear) ? n : n * 4;
        const int bins = fftSize / 2 + 1;

        std::vector<double> freqs ((size_t) bins);
        for (int k = 0; k < bins; ++k)
            freqs[(size_t) k] = (double) k * sampleRate / (double) fftSize;

        std::array<std::vector<double>, kNumGroups> db;
        for (int grp = 0; grp < kNumGroups; ++grp)
        {
            db[(size_t) grp].assign ((size_t) bins, 0.0);
            magnitudeCallback (grp, freqs.data(), db[(size_t) grp].data(), bins);
        }

        set.others.resize ((size_t) numOtherConvolvers());
        set.epoch = epoch.load();

        if (phase == Phase::Linear)
            designLinear (n, db, set);
        else
            designMinimum (n, db, set);
    }

    const juce::SpinLock::ScopedLockType lock (pendingLock);
    pending = std::move (set);
    pendingReady = true;
}

void PhaseFirEngine::KernelThread::run()
{
    while (! threadShouldExit())
    {
        if (engine.kernelUpdateRequested.exchange (false, std::memory_order_acquire))
        {
            const int request = engine.requestCounter.load();
            engine.designKernels();
            engine.designedCounter.store (request);
        }

        wait (100);
    }
}
