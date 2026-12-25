/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "PhaseFirEngine.h"
#include <cmath>

namespace
{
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

    using Spectrum = std::vector<std::complex<double>>;

    /** Spectrum (gridSize/2 + 1 bins) -> impulse response, with time 0 at `delay`. */
    std::vector<float> impulseResponse (const Spectrum& spectrum, int gridSize, int delay, juce::dsp::FFT& fft)
    {
        std::vector<float> data ((size_t) gridSize * 2, 0.0f);
        const int half = gridSize / 2;
        for (int k = 0; k <= half; ++k)
        {
            const double turn = (double) (((juce::int64) k * delay) % gridSize) / gridSize;
            const auto value = spectrum[(size_t) k] * std::polar (1.0, -juce::MathConstants<double>::twoPi * turn);
            data[(size_t) (2 * k)] = (float) value.real();
            data[(size_t) (2 * k + 1)] = (float) value.imag();
        }
        fft.performRealOnlyInverseTransform (data.data());
        return data;
    }

    /** At Nyquist the response of a digital filter is real. Ending the phase
        of an analog filter there abruptly would ring at that frequency, long
        before the sound; it glides there over the top of the spectrum. */
    void easePhaseIntoNyquist (Spectrum& spectrum)
    {
        const size_t last = spectrum.size() - 1;
        const size_t first = last * 7 / 10;
        const double pi = juce::MathConstants<double>::pi;

        std::vector<double> phase (last - first + 1);
        double previous = std::arg (spectrum[first]);
        for (size_t i = 0; i < phase.size(); ++i)
        {
            double p = std::arg (spectrum[first + i]);
            p += 2.0 * pi * std::round ((previous - p) / (2.0 * pi));
            phase[i] = previous = p;
        }

        const double target = pi * std::round (phase.back() / pi);
        for (size_t i = 0; i < phase.size(); ++i)
        {
            const double t = (double) i / (double) (phase.size() - 1);
            const double mix = 0.5 - 0.5 * std::cos (pi * t);
            spectrum[first + i] = std::polar (std::abs (spectrum[first + i]), phase[i] + mix * (target - phase[i]));
        }
    }

    /** acc += x * h over `bins` complex values (interleaved re/im). Plain
        float maths: std::complex operator* goes through the NaN-checking
        __mulsc3 path without -ffast-math, and is not vectorised. */
    inline void complexMac (std::complex<float>* accC, const std::complex<float>* xC,
                            const std::complex<float>* hC, int bins) noexcept
    {
        auto* acc = reinterpret_cast<float*> (accC);
        const auto* x = reinterpret_cast<const float*> (xC);
        const auto* h = reinterpret_cast<const float*> (hC);
        for (int k = 0; k < bins; ++k)
        {
            const float xr = x[2 * k], xi = x[2 * k + 1], hr = h[2 * k], hi = h[2 * k + 1];
            acc[2 * k]     += xr * hr - xi * hi;
            acc[2 * k + 1] += xr * hi + xi * hr;
        }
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

void PhaseFirEngine::prepare (double sr, int maxBlock, int numCh)
{
    {
        // Wait for any design in progress; it would be for the old config.
        std::lock_guard<std::mutex> lock (callbackMutex);
        sampleRate = sr;
        maxBlockSize = juce::jmax (1, maxBlock);
        numChannels = juce::jmax (1, numCh);
        ++epoch;

        // Partition size: the host block rounded up to a power of two
        // (fewer, cheaper calls), within 512..1024 samples. Zero latency for
        // any block size: partial partitions are convolved every call.
        partitionSize = juce::jlimit (512, 1024, juce::nextPowerOfTwo (maxBlockSize));
        numBins = partitionSize + 1;
        if (phase == Phase::Natural)
            kernelSize.store (sampleRate <= 50000.0 ? 16384 : sampleRate <= 100000.0 ? 32768 : 65536);
        maxPartitions = (phase == Phase::Linear ? kMaxKernelSize : kernelSize.load()) / partitionSize;
        fft = std::make_unique<juce::dsp::FFT> ((int) std::round (std::log2 ((double) (2 * partitionSize))));
        fftWork.assign ((size_t) (4 * partitionSize), 0.0f);

        prevBlock.assign ((size_t) numChannels, std::vector<float> ((size_t) partitionSize, 0.0f));
        curBlock.assign ((size_t) numChannels, std::vector<float> ((size_t) partitionSize, 0.0f));
        fdl.assign ((size_t) numChannels, std::vector<Complex> ((size_t) (maxPartitions * numBins)));
        accumCurrent.assign ((size_t) numChannels, std::vector<Complex> ((size_t) numBins));
        accumPrevious.assign ((size_t) numChannels, std::vector<Complex> ((size_t) numBins));
        outCurrent.assign ((size_t) partitionSize, 0.0f);
        outPrevious.assign ((size_t) partitionSize, 0.0f);

        crossfadeLength = juce::jmax (64, (int) std::round (sampleRate * 0.02)); // 20 ms

        {
            const juce::SpinLock::ScopedLockType pl (pendingLock);
            pending.reset();
            retired.reset();
        }

        // A flat response at the reported latency until the first design.
        previous.reset();
        current = makeFlatKernels();
        crossActive = false;
        installedRequest = 0;
        requestCounter.store (0);
        designedCounter.store (0);
    }

    reset();

    if (! kernelThread)
    {
        kernelThread = std::make_unique<KernelThread> (*this);
        kernelThread->startThread (juce::Thread::Priority::low);
    }

    prepared = true;
    requestKernelUpdate();
}

std::unique_ptr<PhaseFirEngine::KernelSet> PhaseFirEngine::makeFlatKernels() const
{
    const int n = kernelSize.load();
    TimeKernels tk;
    tk.direct.setSize (2, n);
    tk.direct.clear();
    tk.direct.setSample (0, getLatencyInSamples(), 1.0f);
    tk.direct.setSample (1, getLatencyInSamples(), 1.0f);
    tk.cross.setSize (2, n);
    tk.cross.clear();
    tk.stereo.assign ((size_t) n, 0.0f);
    tk.stereo[(size_t) getLatencyInSamples()] = 1.0f;
    auto set = partition (tk, n);
    set->epoch = epoch.load();
    return set;
}

std::unique_ptr<PhaseFirEngine::KernelSet> PhaseFirEngine::partition (const TimeKernels& tk, int n) const
{
    const int B = partitionSize;
    const int bins = B + 1;
    const int parts = (n + B - 1) / B;

    auto set = std::make_unique<KernelSet>();
    set->numPartitions = parts;
    set->partitionSize = B;
    set->crossNeeded = tk.crossNeeded;

    juce::dsp::FFT f ((int) std::round (std::log2 ((double) (2 * B))));
    std::vector<float> work ((size_t) (4 * B));

    auto doKernel = [&] (const float* src, std::vector<Complex>& dest)
    {
        dest.assign ((size_t) (parts * bins), Complex {});
        for (int p = 0; p < parts; ++p)
        {
            std::fill (work.begin(), work.end(), 0.0f);
            const int len = juce::jmin (B, n - p * B);
            std::copy (src + p * B, src + p * B + len, work.begin());
            f.performRealOnlyForwardTransform (work.data(), true);
            const auto* spec = reinterpret_cast<const Complex*> (work.data());
            std::copy (spec, spec + bins, dest.begin() + p * bins);
        }
    };

    doKernel (tk.direct.getReadPointer (0), set->spectra[kDL]);
    doKernel (tk.direct.getReadPointer (1), set->spectra[kDR]);
    if (tk.crossNeeded)
    {
        doKernel (tk.cross.getReadPointer (0), set->spectra[kXL]);
        doKernel (tk.cross.getReadPointer (1), set->spectra[kXR]);
    }
    doKernel (tk.stereo.data(), set->spectra[kST]);
    return set;
}

void PhaseFirEngine::reset()
{
    for (auto& b : prevBlock) std::fill (b.begin(), b.end(), 0.0f);
    for (auto& b : curBlock)  std::fill (b.begin(), b.end(), 0.0f);
    for (auto& f : fdl)       std::fill (f.begin(), f.end(), Complex {});
    inputPos = 0;
    ringIndex = 0;
    accumValid = false;
    samplesSinceReset = 0;
    crossfadePos = crossfadeLength;   // no crossfade in progress
}

void PhaseFirEngine::setKernelSize (int size)
{
    size = juce::jlimit (512, kMaxKernelSize, size);
    if (size == kernelSize.load())
        return;

    kernelSize.store (size);
    requestKernelUpdate();
}

void PhaseFirEngine::setResponseCallback (GroupResponseCallback callback)
{
    std::lock_guard<std::mutex> lock (callbackMutex);
    responseCallback = std::move (callback);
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

void PhaseFirEngine::updateKernelsNow()
{
    if (! prepared)
        return;

    const int request = requestCounter.load();
    auto set = designKernels();
    if (set == nullptr)
    {
        installedRequest = juce::jmax (installedRequest, request); // nothing to design
        return;
    }

    set->request = request;
    if (set->epoch != epoch.load() || set->partitionSize != partitionSize)
        return;

    install (set, true);
    set.reset();   // the replaced set; we are not on a real-time thread
}

void PhaseFirEngine::install (std::unique_ptr<KernelSet>& incoming, bool allowCrossfade)
{
    // incoming <- the set no longer needed (freed by the caller's owner)
    const bool fade = allowCrossfade && samplesSinceReset > 0 && current != nullptr;

    std::swap (previous, current);        // previous = old current
    std::swap (current, incoming);        // current = new, incoming = old previous
    std::swap (accumPrevious, accumCurrent);

    installedRequest = juce::jmax (installedRequest, current->request);
    if (current->crossNeeded)
        crossActive = true;

    computeAccumulator (*current, accumCurrent);
    crossfadePos = fade ? 0 : crossfadeLength;
    if (! fade)
    {
        // previous is unused; hand it back too (incoming may hold the older one)
        if (incoming == nullptr)
            std::swap (incoming, previous);
    }
}

void PhaseFirEngine::installPendingKernels()
{
    if (isCrossfading())
        return;   // finish the current crossfade first

    const juce::SpinLock::ScopedTryLockType lock (pendingLock);
    if (! lock.isLocked() || pending == nullptr || retired != nullptr)
        return;

    if (pending->epoch != epoch.load() || pending->partitionSize != partitionSize
        || pending->request <= installedRequest)
    {
        retired = std::move (pending);
        retiredWaiting.store (true);
        return;
    }

    // No allocation or deallocation here: the replaced set goes to `retired`,
    // which the kernel thread frees.
    install (pending, true);
    retired = std::move (pending);
    retiredWaiting.store (true);
}

void PhaseFirEngine::computeAccumulator (const KernelSet& set, std::vector<std::vector<Complex>>& accum)
{
    const int numCh = numChannels;
    const int bins = numBins;

    auto mac = [bins] (Complex* acc, const Complex* x, const Complex* h) { complexMac (acc, x, h, bins); };

    for (int o = 0; o < numCh; ++o)
    {
        auto* acc = accum[(size_t) o].data();
        std::fill (acc, acc + bins, Complex {});

        for (int p = 1; p < set.numPartitions; ++p)
        {
            const int slot = (ringIndex - p + maxPartitions) % maxPartitions;
            const size_t hOff = (size_t) (p * bins);
            const size_t xOff = (size_t) (slot * bins);

            if (numCh >= 2 && o < 2)
            {
                mac (acc, fdl[(size_t) o].data() + xOff, set.spectra[o == 0 ? kDL : kDR].data() + hOff);
                if (set.crossNeeded)
                    mac (acc, fdl[(size_t) (1 - o)].data() + xOff, set.spectra[o == 0 ? kXL : kXR].data() + hOff);
            }
            else
            {
                mac (acc, fdl[(size_t) o].data() + xOff, set.spectra[kST].data() + hOff);
            }
        }
    }
}

void PhaseFirEngine::renderOutput (const KernelSet& set, const std::vector<Complex>& accum, int o,
                                   int numCh, int offset, int n, float* dest)
{
    const int B = partitionSize;
    const int bins = numBins;
    auto* spec = reinterpret_cast<Complex*> (fftWork.data());
    std::copy (accum.begin(), accum.end(), spec);
    std::fill (fftWork.begin() + 2 * bins, fftWork.end(), 0.0f);

    const size_t xOff = (size_t) (ringIndex * bins);
    auto mac = [&] (const Complex* x, const Complex* h) { complexMac (spec, x, h, bins); };

    if (numCh >= 2 && o < 2)
    {
        mac (fdl[(size_t) o].data() + xOff, set.spectra[o == 0 ? kDL : kDR].data());
        if (set.crossNeeded)
            mac (fdl[(size_t) (1 - o)].data() + xOff, set.spectra[o == 0 ? kXL : kXR].data());
    }
    else
    {
        mac (fdl[(size_t) o].data() + xOff, set.spectra[kST].data());
    }

    fft->performRealOnlyInverseTransform (fftWork.data());
    std::copy (fftWork.begin() + B + offset, fftWork.begin() + B + offset + n, dest);
}

void PhaseFirEngine::processChunk (juce::AudioBuffer<float>& buffer, int numCh, int start, int n)
{
    const int B = partitionSize;
    const int bins = numBins;

    // 1. Input spectra of [previous partition | current partition so far]
    for (int c = 0; c < numCh; ++c)
    {
        auto& cur = curBlock[(size_t) c];
        std::copy (buffer.getReadPointer (c) + start, buffer.getReadPointer (c) + start + n,
                   cur.begin() + inputPos);

        std::copy (prevBlock[(size_t) c].begin(), prevBlock[(size_t) c].end(), fftWork.begin());
        std::copy (cur.begin(), cur.end(), fftWork.begin() + B);
        std::fill (fftWork.begin() + 2 * B, fftWork.end(), 0.0f);
        fft->performRealOnlyForwardTransform (fftWork.data(), true);
        const auto* spec = reinterpret_cast<const Complex*> (fftWork.data());
        std::copy (spec, spec + bins, fdl[(size_t) c].begin() + ringIndex * bins);
    }

    // 2. Older partitions, once per partition period
    if (! accumValid)
    {
        computeAccumulator (*current, accumCurrent);
        if (isCrossfading())
            computeAccumulator (*previous, accumPrevious);
        accumValid = true;
    }

    // 3. Outputs (all inputs captured above, so in-place cross terms are safe)
    const bool fading = isCrossfading();
    for (int o = 0; o < numCh; ++o)
    {
        auto* out = buffer.getWritePointer (o) + start;
        if (! fading)
        {
            renderOutput (*current, accumCurrent[(size_t) o], o, numCh, inputPos, n, out);
            continue;
        }

        renderOutput (*current, accumCurrent[(size_t) o], o, numCh, inputPos, n, outCurrent.data());
        renderOutput (*previous, accumPrevious[(size_t) o], o, numCh, inputPos, n, outPrevious.data());
        for (int i = 0; i < n; ++i)
        {
            const float g = juce::jmin (1.0f, (float) (crossfadePos + i) / (float) crossfadeLength);
            out[i] = outPrevious[(size_t) i] + g * (outCurrent[(size_t) i] - outPrevious[(size_t) i]);
        }
    }

    if (fading)
        crossfadePos = juce::jmin (crossfadeLength, crossfadePos + n);

    inputPos += n;
    if (inputPos == B)
    {
        for (int c = 0; c < numCh; ++c)
        {
            std::swap (prevBlock[(size_t) c], curBlock[(size_t) c]);
            std::fill (curBlock[(size_t) c].begin(), curBlock[(size_t) c].end(), 0.0f);
        }
        ringIndex = (ringIndex + 1) % maxPartitions;
        inputPos = 0;
        accumValid = false;
    }
}

void PhaseFirEngine::process (juce::AudioBuffer<float>& buffer)
{
    if (! prepared || current == nullptr)
        return;

    if (nonRealtime.load())
    {
        // Offline: deterministic. Design and install outstanding kernels
        // right here (after any crossfade in progress has finished).
        if (installedRequest < requestCounter.load() && ! isCrossfading())
            updateKernelsNow();
    }
    else
    {
        installPendingKernels();
    }

    const int numCh = juce::jmin (buffer.getNumChannels(), numChannels);
    const int total = buffer.getNumSamples();

    for (int start = 0; start < total;)
    {
        const int n = juce::jmin (total - start, partitionSize - inputPos);
        processChunk (buffer, numCh, start, n);
        start += n;

        // Offline: a change requested while crossfading is applied as soon
        // as that crossfade ends, not one host block later.
        if (nonRealtime.load() && ! isCrossfading() && installedRequest < requestCounter.load()
            && start < total)
            updateKernelsNow();
    }

    samplesSinceReset += total;
}

std::unique_ptr<PhaseFirEngine::KernelSet> PhaseFirEngine::designKernels()
{
    std::lock_guard<std::mutex> lock (callbackMutex);
    if (! responseCallback || sampleRate <= 0.0)
        return nullptr;

    const bool linear = phase == Phase::Linear;
    const int n = kernelSize.load();
    const int gridSize = linear ? n : n * 2;
    const size_t bins = (size_t) (gridSize / 2 + 1);

    std::vector<double> freqs (bins);
    for (size_t k = 0; k < bins; ++k)
        freqs[k] = (double) k * sampleRate / (double) gridSize;

    // An empty spectrum stands for "no change"
    std::array<Spectrum, kNumGroups> groups;
    for (int g = 0; g < kNumGroups; ++g)
    {
        auto& spectrum = groups[(size_t) g];
        spectrum.resize (bins);
        if (! responseCallback (g, freqs.data(), spectrum.data(), (int) bins))
            spectrum.clear();
        else if (linear)
            for (auto& value : spectrum)
                value = std::abs (value);
        else
            easePhaseIntoNyquist (spectrum);
    }

    auto at = [&groups] (int g, size_t k) { return groups[(size_t) g].empty() ? std::complex<double> (1.0) : groups[(size_t) g][k]; };

    juce::dsp::FFT gridFft ((int) std::round (std::log2 ((double) gridSize)));
    const int delay = linear ? n / 2 : kNaturalLatency;

    auto toKernel = [&] (float* dest, auto&& valueAt)
    {
        Spectrum spectrum (bins);
        for (size_t k = 0; k < bins; ++k)
            spectrum[k] = valueAt (k);
        const auto response = impulseResponse (spectrum, gridSize, delay, gridFft);
        std::copy_n (response.begin(), n, dest);

        if (linear)
        {
            applyKaiserWindow (dest, n, 8.0f);
            return;
        }

        // Half Hann fades: into what little rings ahead, and out of the tail
        auto fade = [] (float x) { return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * x); };
        const int fadeIn = delay / 2, fadeOut = n / 4;
        for (int i = 0; i < fadeIn; ++i)
            dest[i] *= fade ((float) i / (float) fadeIn);
        for (int i = 0; i < fadeOut; ++i)
            dest[n - 1 - i] *= fade ((float) i / (float) fadeOut);
    };

    TimeKernels tk;
    tk.crossNeeded = ! (groups[kMid].empty() && groups[kSide].empty());
    tk.direct.setSize (2, n);
    tk.cross.setSize (2, n);
    tk.stereo.assign ((size_t) n, 0.0f);

    auto sum = [&at] (size_t k) { return 0.5 * (at (kMid, k) + at (kSide, k)); };
    auto diff = [&at] (size_t k) { return 0.5 * (at (kMid, k) - at (kSide, k)); };

    toKernel (tk.stereo.data(), [&] (size_t k) { return at (kStereo, k); });
    if (! tk.crossNeeded && groups[kLeft].empty() && groups[kRight].empty())
    {
        tk.direct.copyFrom (0, 0, tk.stereo.data(), n);
        tk.direct.copyFrom (1, 0, tk.stereo.data(), n);
    }
    else
    {
        toKernel (tk.direct.getWritePointer (0), [&] (size_t k) { return at (kStereo, k) * at (kLeft, k) * sum (k); });
        toKernel (tk.direct.getWritePointer (1), [&] (size_t k) { return at (kStereo, k) * at (kRight, k) * sum (k); });
    }
    if (tk.crossNeeded)
    {
        // R input -> L output, and L -> R
        toKernel (tk.cross.getWritePointer (0), [&] (size_t k) { return at (kStereo, k) * at (kRight, k) * diff (k); });
        toKernel (tk.cross.getWritePointer (1), [&] (size_t k) { return at (kStereo, k) * at (kLeft, k) * diff (k); });
    }

    auto set = partition (tk, n);
    set->epoch = epoch.load();
    return set;
}

void PhaseFirEngine::KernelThread::run()
{
    while (! threadShouldExit())
    {
        if (engine.kernelUpdateRequested.exchange (false, std::memory_order_acquire))
        {
            const int request = engine.requestCounter.load();
            auto set = engine.designKernels();
            std::unique_ptr<KernelSet> toFree;

            if (set != nullptr)
            {
                set->request = request;
                const juce::SpinLock::ScopedLockType lock (engine.pendingLock);
                toFree = std::move (engine.pending);   // superseded, never installed
                engine.pending = std::move (set);
            }

            engine.designedCounter.store (request);
        }

        {
            // Free sets the audio thread has finished with.
            std::unique_ptr<KernelSet> toFree;
            {
                const juce::SpinLock::ScopedLockType lock (engine.pendingLock);
                toFree = std::move (engine.retired);
                engine.retiredWaiting.store (false);
            }
        }

        wait (engine.retiredWaiting.load() ? 5 : 50);
    }
}
