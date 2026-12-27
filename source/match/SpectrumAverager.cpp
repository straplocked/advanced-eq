/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "SpectrumAverager.h"

using namespace pfs::link;

void AudioTap::setActive (bool shouldBeActive)
{
    if (shouldBeActive && ! active.load())
    {
        if (left.empty())
        {
            left.resize ((size_t) kSize);
            right.resize ((size_t) kSize);
        }
        fifo.read (fifo.getNumReady());     // what is left from last time
    }
    active.store (shouldBeActive, std::memory_order_release);
}

void AudioTap::push (const juce::AudioBuffer<float>& buffer) noexcept
{
    const int channels = buffer.getNumChannels();
    if (! isActive() || channels == 0)
        return;

    const auto scope = fifo.write (juce::jmin (buffer.getNumSamples(), fifo.getFreeSpace()));
    const auto copy = [&] (std::vector<float>& to, int channel)
    {
        const float* from = buffer.getReadPointer (juce::jmin (channel, channels - 1));
        std::copy_n (from, scope.blockSize1, to.begin() + scope.startIndex1);
        std::copy_n (from + scope.blockSize1, scope.blockSize2, to.begin() + scope.startIndex2);
    };
    copy (left, 0);
    copy (right, 1);
}

//==============================================================================
void SpectrumAverager::reset()
{
    sum.fill (0.0);
    seconds = 0.0;
    fill = 0;
    hearing = false;
}

void SpectrumAverager::plan (double sampleRate)
{
    // About 12 Hz per FFT bin at every sample rate, like the track link
    plannedRate = sampleRate;
    const int order = sampleRate < 50000.0 ? 12 : sampleRate < 100000.0 ? 13 : 14;
    fft = std::make_unique<juce::dsp::FFT> (order);
    const auto size = (size_t) fft->getSize();
    window.resize (size);
    juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), size, juce::dsp::WindowingFunction<float>::hann, false);
    input.resize (size);
    timeData.resize (size);
    freqData.resize (size);
    power.resize (size / 2 + 1);
    fill = 0;
}

void SpectrumAverager::push (const float* left, const float* right, int numSamples, double sampleRate)
{
    if (sampleRate <= 0.0)
        return;
    if (! juce::exactlyEqual (sampleRate, plannedRate))
        plan (sampleRate);

    const int size = fft->getSize();
    for (int i = 0; i < numSamples; ++i)
    {
        input[(size_t) fill] = { left[i], right[i] };
        if (++fill == size)
        {
            analyse();
            std::copy (input.begin() + size / 2, input.end(), input.begin());
            fill = size / 2;
        }
    }
}

void SpectrumAverager::analyse()
{
    // Left is the real part and right the imaginary part: one transform gives
    // |L|^2 + |R|^2, so wide sounds count in full.
    const int size = fft->getSize();
    double energy = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
    {
        energy += std::norm (input[i]);
        timeData[i] = input[i] * window[i];
    }
    energy /= 2.0 * size;
    hearing = std::isfinite (energy) && energy > std::pow (10.0, 0.1 * kGateDb);
    if (! hearing)
        return;

    fft->perform (timeData.data(), freqData.data(), false);

    // The bins of a sine add up to its mean square, as in the track link
    const double scale = 1.0 / (2.0 * size * size * 0.375);
    for (int k = 0; k <= size / 2; ++k)
        power[(size_t) k] = scale * (std::norm (freqData[(size_t) k]) + std::norm (freqData[(size_t) ((size - k) % size)]));

    const double frameSeconds = 0.5 * size / plannedRate;
    const float binHz = (float) plannedRate / (float) size;
    for (int b = 0; b < kNumBands; ++b)
    {
        // Each bin is a flat strip one bin wide; add up the overlap
        const float lo = bandToHz ((float) b - 0.5f) / binHz;
        const float hi = bandToHz ((float) b + 0.5f) / binHz;
        double band = 0.0;
        for (int k = juce::roundToInt (lo); k <= juce::jmin (size / 2, juce::roundToInt (hi)); ++k)
            band += power[(size_t) k] * juce::jmax (0.0f, juce::jmin (hi, (float) k + 0.5f) - juce::jmax (lo, (float) k - 0.5f));
        sum[(size_t) b] += band * frameSeconds;
    }
    seconds += frameSeconds;
}

void SpectrumAverager::addBands (const MatchBands& levelsDb, double duration)
{
    std::array<double, kNumBands> energy;
    double total = 0.0;
    for (size_t b = 0; b < energy.size(); ++b)
        total += energy[b] = std::pow (10.0, 0.1 * levelsDb[b]);
    hearing = total > std::pow (10.0, 0.1 * kGateDb);
    if (! hearing)
        return;
    for (size_t b = 0; b < energy.size(); ++b)
        sum[b] += energy[b] * duration;
    seconds += duration;
}

MatchBands SpectrumAverager::getAverage() const
{
    MatchBands out;
    for (size_t b = 0; b < out.size(); ++b)
        out[b] = seconds > 0.0 ? juce::jmax (kFloorDb, (float) (10.0 * std::log10 (sum[b] / seconds + 1.0e-13))) : kFloorDb;
    return out;
}
