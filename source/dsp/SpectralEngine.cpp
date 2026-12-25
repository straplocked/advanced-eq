/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "SpectralEngine.h"
#include <cmath>

namespace
{
    constexpr float kSilenceDb = -80.0f;
    constexpr float kAutoMarginDb = 3.0f;   // how far a frequency has to stick out

    constexpr int kSineBins = 3;            // a sine reaches this far to each side

    float toDb (double power) { return 10.0f * (float) std::log10 (std::max (power, 1.0e-20)); }
}

void SpectralEngine::prepare (double sr, int numChannels)
{
    sampleRate = sr;
    channels = juce::jlimit (1, kMaxChannels, numChannels);
    baseOrder = 11 + (sr > 130000.0 ? 2 : sr > 65000.0 ? 1 : 0);

    for (int r = 0; r < kNumResolutions; ++r)
        ffts[(size_t) r] = std::make_unique<juce::dsp::FFT> (baseOrder - 1 + r);

    const size_t largest = (size_t) 1 << (baseOrder + 1);
    const size_t bins = largest / 2 + 1;
    window.assign (largest, 0.0f);
    work.assign (largest * 2, 0.0f);
    input.assign ((size_t) channels + 2, std::vector<float> (largest, 0.0f));
    output.assign ((size_t) channels, std::vector<float> (largest, 0.0f));
    spectra.assign ((size_t) channels + 2, std::vector<Complex> (bins));
    power.assign (bins, 0.0f);
    powerSum.assign (bins + 1, 0.0);
    broadLow.assign (bins, 0);
    broadHigh.assign (bins, 0);
    total.assign (bins, 0.0f);
    for (auto& s : states)
    {
        s.weights.assign (bins, 0.0f);
        s.narrowLow.assign (bins, 0);
        s.narrowHigh.assign (bins, 0);
        s.usual.assign (bins, 0.0f);
        s.gainDb.assign (bins, 0.0f);
    }

    resolution = -1;
    setResolution (1);
}

void SpectralEngine::setResolution (int newResolution)
{
    newResolution = juce::jlimit (0, kNumResolutions - 1, newResolution);
    if (newResolution == resolution)
        return;

    resolution = newResolution;
    fftSize = 1 << (baseOrder - 1 + resolution);
    hop = fftSize / 4;
    numBins = fftSize / 2 + 1;

    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);
    for (int bin = 0; bin < numBins; ++bin)
    {
        broadLow[(size_t) bin] = bin / 2;
        broadHigh[(size_t) bin] = juce::jmin (numBins - 1, bin * 2 + 1);
    }

    updateAllShapes();
    reset();
}

void SpectralEngine::reset()
{
    for (auto& ring : input)
        std::fill (ring.begin(), ring.end(), 0.0f);
    for (auto& ring : output)
        std::fill (ring.begin(), ring.end(), 0.0f);
    for (auto& s : states)
    {
        std::fill (s.gainDb.begin(), s.gainDb.end(), 0.0f);
        s.idle = true;
        s.settled = false;
    }
    for (auto& g : displayGain)
        g.store (0.0f, std::memory_order_relaxed);
    for (auto& g : bandGain)
        g.store (0.0f, std::memory_order_relaxed);
    position = 0;
    untilHop = hop;
}

void SpectralEngine::setBand (int index, const Band& band)
{
    auto& current = bands[(size_t) index];
    if (band == current)
        return;

    if (band.enabled && (! current.enabled || band.placement != current.placement
                         || band.externalSidechain != current.externalSidechain))
        states[(size_t) index].settled = false;     // listens to something else now

    const bool sameShape = band.type == current.type && juce::exactlyEqual (band.frequency, current.frequency)
                        && juce::exactlyEqual (band.q, current.q) && juce::exactlyEqual (band.density, current.density);
    current = band;
    if (! sameShape && ! window.empty())
        updateShape (index);
}

void SpectralEngine::updateAllShapes()
{
    for (int i = 0; i < Constants::kMaxBands; ++i)
        updateShape (i);
}

void SpectralEngine::updateShape (int index)
{
    const auto& band = bands[(size_t) index];
    auto& state = states[(size_t) index];

    const double q = juce::jlimit (0.3, 10.0, (double) band.q);
    // Smoothing from half an octave down to 1/24
    const double halfWidth = std::exp2 (0.25 * std::pow (1.0 / 12.0, band.density * 0.01));

    for (int bin = 0; bin < numBins; ++bin)
    {
        const double r = juce::jmax (0.25, (double) bin) * sampleRate / fftSize / juce::jmax (1.0, (double) band.frequency);
        double w = 1.0;
        switch (band.type)
        {
            case FilterType::LowShelf:
            case FilterType::HighPass:  w = 1.0 / std::sqrt (1.0 + r * r * r * r); break;
            case FilterType::HighShelf:
            case FilterType::LowPass:   w = 1.0 / std::sqrt (1.0 + 1.0 / (r * r * r * r)); break;
            case FilterType::TiltShelf:
            case FilterType::FlatTilt:  break;
            default:                    w = 1.0 / std::sqrt (1.0 + q * q * (r - 1.0 / r) * (r - 1.0 / r)); break;
        }
        state.weights[(size_t) bin] = (float) w;
        // Never narrower than one sine: the bins around it would get different
        // gains and make it flutter
        state.narrowLow[(size_t) bin] = juce::jmax (0, juce::jmin (bin - kSineBins, (int) std::round (bin / halfWidth)));
        state.narrowHigh[(size_t) bin] = juce::jmin (numBins - 1, juce::jmax (bin + kSineBins, (int) std::round (bin * halfWidth)));
    }
}

void SpectralEngine::process (juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain)
{
    const int numCh = juce::jmin (channels, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    hasSidechain = sidechain != nullptr && sidechain->getNumChannels() > 0 && sidechain->getNumSamples() == numSamples;

    for (int done = 0; done < numSamples;)
    {
        // Up to the next frame, or the end of the ring
        const int n = juce::jmin (numSamples - done, untilHop, fftSize - position);

        for (int ch = 0; ch < numCh; ++ch)
        {
            float* data = buffer.getWritePointer (ch, done);
            float* in = input[(size_t) ch].data() + position;
            float* out = output[(size_t) ch].data() + position;
            for (int i = 0; i < n; ++i)
            {
                in[i] = data[i];
                data[i] = out[i];
                out[i] = 0.0f;
            }
        }
        for (int c = 0; c < 2; ++c)
        {
            float* in = input[(size_t) (channels + c)].data() + position;
            if (hasSidechain)
                std::copy_n (sidechain->getReadPointer (juce::jmin (c, sidechain->getNumChannels() - 1), done), n, in);
            else
                std::fill_n (in, n, 0.0f);
        }

        position = (position + n) & (fftSize - 1);
        done += n;
        untilHop -= n;
        if (untilHop == 0)
        {
            processFrame();
            untilHop = hop;
        }
    }
}

void SpectralEngine::transform (const std::vector<float>& ring, Complex* spectrum)
{
    for (int i = 0; i < fftSize; ++i)
        work[(size_t) i] = ring[(size_t) ((position + i) & (fftSize - 1))] * window[(size_t) i];
    std::fill (work.begin() + fftSize, work.begin() + 2 * fftSize, 0.0f);
    ffts[(size_t) resolution]->performRealOnlyForwardTransform (work.data(), true);
    std::copy_n (reinterpret_cast<const Complex*> (work.data()), numBins, spectrum);
}

void SpectralEngine::processFrame()
{
    for (int ch = 0; ch < channels; ++ch)
        transform (input[(size_t) ch], spectra[(size_t) ch].data());

    bool needsKey = false;
    for (const auto& band : bands)
        needsKey = needsKey || (band.enabled && band.externalSidechain && hasSidechain);
    if (needsKey)
        for (int c = 0; c < 2; ++c)
            transform (input[(size_t) (channels + c)], spectra[(size_t) (channels + c)].data());

    std::fill_n (total.begin(), numBins, 0.0f);
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (bands[(size_t) b].enabled || ! states[(size_t) b].idle)
            computeGains (b);
    publish();

    // The first sample of this frame leaves the ring next
    const float scale = 2.0f / 3.0f;
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* spectrum = reinterpret_cast<Complex*> (work.data());
        std::copy_n (spectra[(size_t) ch].data(), numBins, spectrum);
        std::fill (work.begin() + 2 * numBins, work.begin() + 2 * fftSize, 0.0f);
        ffts[(size_t) resolution]->performRealOnlyInverseTransform (work.data());

        auto& ring = output[(size_t) ch];
        for (int i = 0; i < fftSize; ++i)
            ring[(size_t) ((position + i) & (fftSize - 1))] += work[(size_t) i] * window[(size_t) i] * scale;
    }
}

void SpectralEngine::computeGains (int index)
{
    const auto& band = bands[(size_t) index];
    auto& state = states[(size_t) index];
    const bool stereo = channels >= 2;
    const auto placement = band.placement;
    if (! stereo && placement != StereoPlacement::Stereo)
        return;

    // What the band listens to
    const bool external = band.externalSidechain && hasSidechain;
    const auto* left = spectra[(size_t) (external ? channels : 0)].data();
    const auto* right = external ? spectra[(size_t) channels + 1].data() : stereo ? spectra[1].data() : left;
    const float level = 16.0f / 1.5f / ((float) fftSize * (float) fftSize);   // a sine reads its amplitude squared

    powerSum[0] = 0.0;
    for (int bin = 0; bin < numBins; ++bin)
    {
        const size_t i = (size_t) bin;
        float p = 0.0f;
        switch (placement)
        {
            case StereoPlacement::Left:   p = std::norm (left[i]); break;
            case StereoPlacement::Right:  p = std::norm (right[i]); break;
            case StereoPlacement::Mid:    p = 0.25f * std::norm (left[i] + right[i]); break;
            case StereoPlacement::Side:   p = 0.25f * std::norm (left[i] - right[i]); break;
            case StereoPlacement::Stereo: p = 0.5f * (std::norm (left[i]) + std::norm (right[i])); break;
        }
        p *= level;
        if (band.tilt)
            p *= (float) (bin * sampleRate / fftSize * 0.001);    // 3 dB/oct around 1 kHz
        powerSum[i + 1] = powerSum[i] + p;
    }

    const float hopSeconds = (float) hop / (float) sampleRate;
    const float attack = 1.0f - std::exp (-hopSeconds / (band.attackMs * 0.001f));
    const float release = 1.0f - std::exp (-hopSeconds / (band.releaseMs * 0.001f));
    const bool audible = toDb (powerSum[(size_t) numBins]) > kSilenceDb;
    const float follow = ! audible ? 0.0f : state.settled ? 1.0f - std::exp (-hopSeconds) : 1.0f;
    state.settled = state.settled || audible;

    float largest = 0.0f;
    for (int bin = 0; bin < numBins; ++bin)
    {
        const size_t i = (size_t) bin;
        float target = 0.0f;

        // Bins the band does not reach are not worth the work
        if (band.enabled && state.weights[i] > 0.01f)
        {
            const int low = state.narrowLow[i], high = state.narrowHigh[i];
            const double energy = powerSum[(size_t) high + 1] - powerSum[(size_t) low];
            float excess;
            if (band.autoThreshold)
            {
                const int wideLow = broadLow[i], wideHigh = broadHigh[i];
                const float around = (float) ((powerSum[(size_t) wideHigh + 1] - powerSum[(size_t) wideLow]) / (wideHigh - wideLow + 1));
                state.usual[i] += follow * (around - state.usual[i]);
                excess = toDb (energy / (high - low + 1)) - toDb (state.usual[i]) - kAutoMarginDb;
            }
            else
            {
                excess = toDb (energy) - band.threshold;
            }
            if (audible && toDb (energy) > kSilenceDb)
                target = band.range * juce::jlimit (0.0f, 1.0f, excess / kFullRangeDb) * state.weights[i];
        }

        float& gain = state.gainDb[i];
        gain += (std::abs (target) > std::abs (gain) ? attack : release) * (target - gain);
        if (std::abs (gain) < 0.001f)
        {
            gain = 0.0f;
            continue;
        }

        if (std::abs (gain) > std::abs (largest))
            largest = gain;
        total[i] += gain;
        const float g = juce::Decibels::decibelsToGain (gain, -200.0f);

        if (placement == StereoPlacement::Stereo)
        {
            for (int ch = 0; ch < channels; ++ch)
                spectra[(size_t) ch][i] *= g;
        }
        else if (placement == StereoPlacement::Left)
        {
            spectra[0][i] *= g;
        }
        else if (placement == StereoPlacement::Right)
        {
            spectra[1][i] *= g;
        }
        else
        {
            const auto mid = 0.5f * (spectra[0][i] + spectra[1][i]) * (placement == StereoPlacement::Mid ? g : 1.0f);
            const auto side = 0.5f * (spectra[0][i] - spectra[1][i]) * (placement == StereoPlacement::Side ? g : 1.0f);
            spectra[0][i] = mid + side;
            spectra[1][i] = mid - side;
        }
    }

    state.idle = ! band.enabled && juce::exactlyEqual (largest, 0.0f);
    bandGain[(size_t) index].store (largest, std::memory_order_relaxed);
}

float SpectralEngine::displayFrequency (int point)
{
    return 20.0f * std::pow (1000.0f, (float) point / (float) (kDisplayPoints - 1));
}

void SpectralEngine::publish()
{
    for (int p = 0; p < kDisplayPoints; ++p)
    {
        const float bin = displayFrequency (p) * (float) fftSize / (float) sampleRate;
        const int i = juce::jlimit (0, numBins - 2, (int) bin);
        const float t = juce::jlimit (0.0f, 1.0f, bin - (float) i);
        displayGain[(size_t) p].store (total[(size_t) i] + t * (total[(size_t) i + 1] - total[(size_t) i]),
                                       std::memory_order_relaxed);
    }
}
