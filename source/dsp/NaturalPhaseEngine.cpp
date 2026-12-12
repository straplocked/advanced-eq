/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "NaturalPhaseEngine.h"
#include <cmath>

NaturalPhaseEngine::NaturalPhaseEngine() = default;

NaturalPhaseEngine::~NaturalPhaseEngine()
{
    if (kernelThread)
    {
        kernelThread->stopThread (2000);
        kernelThread.reset();
    }
}

void NaturalPhaseEngine::prepare (double sr, int maxBlock, int numCh)
{
    sampleRate = sr;
    maxBlockSize = maxBlock;
    numChannels = numCh;

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sr;
    spec.maximumBlockSize = (juce::uint32) maxBlock;
    spec.numChannels = (juce::uint32) numCh;
    convolver.prepare (spec);

    if (! kernelThread)
    {
        kernelThread = std::make_unique<KernelThread> (*this);
        kernelThread->startThread (juce::Thread::Priority::low);
    }

    prepared = true;
    requestKernelUpdate();
}

void NaturalPhaseEngine::reset()
{
    convolver.reset();
}

void NaturalPhaseEngine::process (juce::AudioBuffer<float>& buffer)
{
    if (! prepared)
        return;

    juce::dsp::AudioBlock<float> block (buffer);
    juce::dsp::ProcessContextReplacing<float> context (block);
    convolver.process (context);
}

void NaturalPhaseEngine::setMagnitudeCallback (MagnitudeCallback callback)
{
    std::lock_guard<std::mutex> lock (kernelMutex);
    magnitudeCallback = std::move (callback);
}

void NaturalPhaseEngine::requestKernelUpdate()
{
    kernelUpdateRequested.store (true, std::memory_order_release);
    if (kernelThread)
        kernelThread->notify();
}

void NaturalPhaseEngine::computeMinimumPhase (const std::vector<double>& magnitudesLinear,
                                              std::vector<float>& impulseResponse)
{
    // Homomorphic (real-cepstrum) minimum-phase reconstruction.
    // magnitudesLinear holds |H| at fftSize/2 + 1 uniformly spaced bins.
    const int numBins = (int) magnitudesLinear.size();
    const int fftSize = (numBins - 1) * 2;
    const int fftOrder = (int) std::round (std::log2 ((double) fftSize));
    juce::dsp::FFT fft (fftOrder);

    using C = juce::dsp::Complex<float>;
    std::vector<C> a ((size_t) fftSize), b ((size_t) fftSize);

    // 1. log|H| over the full (mirrored) spectrum
    for (int k = 0; k < fftSize; ++k)
    {
        const int bin = (k <= fftSize / 2) ? k : fftSize - k;
        a[(size_t) k] = C ((float) std::log (std::max (magnitudesLinear[(size_t) bin], 1.0e-8)), 0.0f);
    }

    // 2. real cepstrum
    fft.perform (a.data(), b.data(), true);

    // 3. fold the cepstrum onto positive quefrencies (causal)
    for (int n = 0; n < fftSize; ++n)
    {
        float w = 0.0f;
        if (n == 0 || n == fftSize / 2) w = 1.0f;
        else if (n < fftSize / 2)       w = 2.0f;
        a[(size_t) n] = C (b[(size_t) n].real() * w, 0.0f);
    }

    // 4. back to the log spectrum, exponentiate
    fft.perform (a.data(), b.data(), false);
    for (int k = 0; k < fftSize; ++k)
        a[(size_t) k] = std::exp (b[(size_t) k]);

    // 5. minimum-phase impulse response
    fft.perform (a.data(), b.data(), true);

    const int n = (int) impulseResponse.size();
    for (int i = 0; i < n; ++i)
        impulseResponse[(size_t) i] = (i < fftSize) ? b[(size_t) i].real() : 0.0f;

    // Fade out the last quarter of the truncated response (half Hann)
    const int fadeLen = n / 4;
    for (int i = 0; i < fadeLen; ++i)
    {
        const float w = 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * (float) (i + 1) / (float) fadeLen));
        impulseResponse[(size_t) (n - fadeLen + i)] *= w;
    }
}

void NaturalPhaseEngine::generateKernel()
{
    MagnitudeCallback callback;
    {
        std::lock_guard<std::mutex> lock (kernelMutex);
        callback = magnitudeCallback;
    }

    if (! callback || sampleRate <= 0)
        return;

    // Evaluate the response on a finer grid than the kernel length so the
    // low-frequency shape survives, then truncate the min-phase response.
    // Previously this blended a linear-phase IR (centred at N/2) with a
    // min-phase IR (at 0) sample-by-sample, which comb-filtered the result,
    // and the min-phase step read the FFT output with the wrong layout.
    const int fftSize = kernelSize * 4;
    const int numBins = fftSize / 2 + 1;

    std::vector<double> frequencies ((size_t) numBins);
    std::vector<double> magnitudesDb ((size_t) numBins);

    for (int i = 0; i < numBins; ++i)
        frequencies[(size_t) i] = (double) i * sampleRate / (double) fftSize;

    callback (frequencies.data(), magnitudesDb.data(), numBins);

    std::vector<double> magnitudesLinear ((size_t) numBins);
    for (int i = 0; i < numBins; ++i)
        magnitudesLinear[(size_t) i] = std::pow (10.0, magnitudesDb[(size_t) i] / 20.0);

    std::vector<float> ir ((size_t) kernelSize, 0.0f);
    computeMinimumPhase (magnitudesLinear, ir);

    juce::AudioBuffer<float> kernelBuffer (1, kernelSize);
    kernelBuffer.copyFrom (0, 0, ir.data(), kernelSize);

    convolver.loadImpulseResponse (std::move (kernelBuffer),
                                    sampleRate, juce::dsp::Convolution::Stereo::yes,
                                    juce::dsp::Convolution::Trim::no,
                                    juce::dsp::Convolution::Normalise::no);
}

void NaturalPhaseEngine::KernelThread::run()
{
    while (! threadShouldExit())
    {
        if (engine.kernelUpdateRequested.exchange (false, std::memory_order_acquire))
        {
            engine.generateKernel();
        }

        wait (100);
    }
}
