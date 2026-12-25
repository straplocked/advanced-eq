/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "CascadedFilter.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kButterworthQ = 0.70710678118654752;

    constexpr int kFlatTiltSections = 8;
    constexpr double kFlatTiltSpacingOct = 1.25;

    constexpr int kLadderSteps = 5;
    constexpr double kLadderSpacingOct = 2.0;

    /** Q of pole pair i (0 = the most resonant) of an order-n Butterworth filter. */
    double butterworthQ (int i, double n)
    {
        return 1.0 / (2.0 * std::sin (kPi * (2.0 * i + 1.0) / (2.0 * n)));
    }

    /** A Butterworth filter of any order: `numPairs` pole pairs and, for what
        is left of the order, a partial pair and a partial single pole. */
    struct Decomposition
    {
        int numPairs = 0;
        double rest = 0.0;      // 0 <= rest < 2

        explicit Decomposition (double order)
        {
            const double nearest = std::round (order);
            if (std::abs (order - nearest) < 0.003)
                order = nearest;
            numPairs = (int) (order * 0.5);
            rest = order - 2.0 * numPairs;
        }

        /** Q the partial pair reaches when it is complete. */
        double nextPairQ() const { return butterworthQ (numPairs, 2.0 * numPairs + 2.0); }
    };

    /** 14th-order elliptic low pass, 0.02 dB ripple, 100 dB rejection:
        pole frequency, pole Q, zero frequency (passband edge = 1). */
    constexpr double kBrickwallSections[][3] = {
        { 0.4060557187,  0.5614678135, 6.6847495897 },
        { 0.5869264036,  1.0057908111, 2.3740613607 },
        { 0.7636207418,  1.9221142797, 1.5931499816 },
        { 0.8839210094,  3.6716063500, 1.3088637106 },
        { 0.9549739777,  7.1463392644, 1.1834023565 },
        { 0.9927288599, 15.1687877010, 1.1255565623 },
        { 1.0088134763, 51.7994960343, 1.1024669654 },
    };

    /** The upper pole of a pair at frequency 1. */
    std::complex<double> polePosition (double q)
    {
        return { -0.5 / q, std::sqrt (std::max (0.0, 1.0 - 0.25 / (q * q))) };
    }

    /** The pole (or zero) pair that the band transform makes of `p`: one at
        `freq` times the centre and its mirror image at 1/`freq`, both with
        damping `k`. */
    struct BandPair { double freq = 1.0, k = 1.0; };

    BandPair bandTransform (std::complex<double> p)
    {
        const auto root = std::sqrt (p * p - 4.0);
        auto s = 0.5 * (p + root);
        if (std::abs (s) < 1.0)
            s = 0.5 * (p - root);
        const double freq = std::abs (s);
        return { freq, -2.0 * s.real() / freq };
    }
}

void CascadedFilter::prepare (double sr)
{
    sampleRate = sr;
    for (auto& section : sections)
        section.prepare (sr);
}

void CascadedFilter::reset()
{
    for (auto& section : sections)
        section.reset();
}

SVFFilter& CascadedFilter::nextSection()
{
    jassert (numActiveSections < kMaxSections);
    return sections[(size_t) std::min (numActiveSections++, kMaxSections - 1)];
}

void CascadedFilter::setParameters (FilterType type, double freq, double q, double gainDb, double slope)
{
    const int previousSections = numActiveSections;
    numActiveSections = 0;

    freq = std::clamp (freq, 10.0, sampleRate * 0.49);
    q = std::max (q, 0.1);
    slope = Slope::clampFor (type, slope);
    const double order = slope / 6.0;

    switch (type)
    {
        case FilterType::HighPass:
        case FilterType::LowPass:
            if (Slope::isBrickwall (slope))
                setBrickwall (type == FilterType::HighPass, freq);
            else
                setCut (type == FilterType::HighPass, freq, q, order);
            break;

        case FilterType::Bell:
        case FilterType::LowShelf:
        case FilterType::HighShelf:
        case FilterType::TiltShelf:
            setGainShape (type, freq, q, gainDb, order);
            break;

        case FilterType::BandPass:
        case FilterType::Notch:
            setBandShape (type, freq, q, order);
            break;

        case FilterType::FlatTilt:
        {
            // A near-constant dB/oct slope through the pivot: first-order tilt
            // shelves spread evenly around it. Runs from -gain/2 (far lows) to
            // +gain/2 (far highs), about gain/10 dB per octave.
            const double step = std::pow (10.0, gainDb / kFlatTiltSections / 20.0);
            for (int i = 0; i < kFlatTiltSections; ++i)
            {
                const double octaves = kFlatTiltSpacingOct * (i - 0.5 * (kFlatTiltSections - 1));
                nextSection().setFirstOrderSection (1.0 / std::sqrt (step), std::sqrt (step),
                                                    freq * std::exp2 (octaves) * std::sqrt (step));
            }
            break;
        }

        case FilterType::AllPass:
        {
            // Phase turns in whole steps of 6 dB/oct worth of order
            const int whole = (int) std::round (order);
            for (int i = 0; i < whole / 2; ++i)
                nextSection().setSection ({ 1.0, -1.0 / q, 1.0, 1.0 / q, freq, freq, false, false });
            if (whole % 2 != 0)
                nextSection().setFirstOrderSection (1.0, -1.0, freq);
            break;
        }
    }

    // Sections that were idle hold whatever they last processed.
    for (int i = previousSections; i < numActiveSections; ++i)
        sections[(size_t) i].reset();
}

void CascadedFilter::setCut (bool highPass, double freq, double q, double order)
{
    const Decomposition parts (order);

    auto addPair = [&] (double pairQ)
    {
        nextSection().setSection ({ highPass ? 0.0 : 1.0, 0.0, highPass ? 1.0 : 0.0, 1.0 / pairQ, freq, freq });
    };

    for (int i = 0; i < parts.numPairs; ++i)
        addPair (butterworthQ (i, order) * (i == 0 ? q : 1.0));

    // Between one and two orders, a pair that is too steep is lifted back by
    // the ladder; below one, the ladder does it all.
    double ladder = parts.rest;
    if (parts.rest > 1.0)
    {
        const double amount = parts.rest - 1.0;
        addPair ((0.5 + (parts.nextPairQ() - 0.5) * amount) * (parts.numPairs == 0 ? std::pow (q, amount) : 1.0));
        ladder = parts.rest - 2.0;
    }

    if (juce::exactlyEqual (parts.rest, 1.0))
    {
        nextSection().setFirstOrderSection (highPass ? 0.0 : 1.0, highPass ? 1.0 : 0.0, freq);
    }
    else if (! juce::exactlyEqual (parts.rest, 0.0))
    {
        for (int i = 0; i < kLadderSteps; ++i)
        {
            const double pole = std::exp2 (kLadderSpacingOct * (i + 0.5 * (1.0 - ladder)));
            const double zero = std::exp2 (kLadderSpacingOct * (i + 0.5 * (1.0 + ladder)));
            if (highPass)
                nextSection().setFirstOrderSection (pole / zero, 1.0, freq / pole);
            else
                nextSection().setFirstOrderSection (1.0, pole / zero, freq * pole);
        }
    }
}

void CascadedFilter::setBrickwall (bool highPass, double freq)
{
    for (const auto& [poleFreq, poleQ, zeroFreq] : kBrickwallSections)
    {
        const double ratio = zeroFreq / poleFreq;
        SVFFilter::Section s;
        s.k = 1.0 / poleQ;
        s.n1 = 0.0;
        s.n0 = highPass ? 1.0 / (ratio * ratio) : 1.0;
        s.n2 = highPass ? 1.0 : 1.0 / (ratio * ratio);
        s.poleHz = highPass ? freq / poleFreq : freq * poleFreq;
        s.centreHz = freq;
        s.matched = false;      // keeps the zeros, and with them the rejection
        nextSection().setSection (s);
    }
}

template <typename MakeSection>
void CascadedFilter::addBandSection (double freq, double q, bool keepCentre, MakeSection&& make)
{
    // Warp the two edges of the band instead of its centre: they are what one
    // hears of a steep band, and near Nyquist they would end up too close.
    // A notch must keep its centre, so only its lower edge is exact.
    auto warp = [this] (double hz) { return std::tan (kPi * std::min (hz / sampleRate, 0.4995)); };
    const double half = 0.5 / q, root = std::sqrt (1.0 + half * half);
    const double low = warp (freq * (root - half));
    const double centre = keepCentre ? warp (freq) : std::sqrt (low * warp (freq * (root + half)));
    const double width = centre / low - low / centre;

    auto analog = make (q);
    const auto warped = make (1.0 / std::max (width, 1.0e-9));
    const double warpedG = centre * warped.poleHz;
    analog.poleHz *= freq;
    nextSection().setSection (analog, warped, warpedG);
}

void CascadedFilter::setGainShape (FilterType type, double freq, double q, double gainDb, double order)
{
    const bool bell = type == FilterType::Bell;
    if (bell)
        order *= 0.5;   // each block becomes a section on both sides
    const Decomposition parts (order);
    const double gainPerOrder = gainDb / order;

    auto addPair = [&] (double pairQ, double pairGain)
    {
        const double a = std::pow (10.0, pairGain / 40.0), rootA = std::sqrt (a);

        if (bell)
        {
            for (bool upper : { true, false })
                addBandSection (freq, q, false, [&] (double bandQ)
                {
                    const auto pole = bandTransform (polePosition (pairQ) / (rootA * bandQ));
                    const auto zero = bandTransform (polePosition (pairQ) * rootA / bandQ);
                    const double poleFreq = upper ? pole.freq : 1.0 / pole.freq;
                    const double ratio = (upper ? zero.freq : 1.0 / zero.freq) / poleFreq;
                    return SVFFilter::Section { ratio * ratio, zero.k * ratio, 1.0, pole.k, poleFreq };
                });
            return;
        }

        const double k = 1.0 / pairQ;
        if (type == FilterType::LowShelf)
            nextSection().setSection ({ a * a, k * a, 1.0, k, freq / rootA, freq });
        else if (type == FilterType::HighShelf)
            nextSection().setSection ({ 1.0, k * a, a * a, k, freq * rootA, freq });
        else
            nextSection().setSection ({ 1.0 / a, k, a, k, freq * rootA, freq });
    };

    auto addSingle = [&] (double singleGain)
    {
        const double a = std::pow (10.0, singleGain / 20.0), rootA = std::sqrt (a);
        if (bell && numActiveSections == 0)
            nextSection().setSection ({ 1.0, rootA / q, 1.0, 1.0 / (rootA * q), freq, freq, true });
        else if (bell)
            addBandSection (freq, q, false, [&] (double bandQ)
            {
                return SVFFilter::Section { 1.0, rootA / bandQ, 1.0, 1.0 / (rootA * bandQ), 1.0 };
            });
        else if (type == FilterType::LowShelf)
            nextSection().setFirstOrderSection (a, 1.0, freq / rootA);
        else if (type == FilterType::HighShelf)
            nextSection().setFirstOrderSection (1.0, a, freq * rootA);
        else
            nextSection().setFirstOrderSection (1.0 / rootA, rootA, freq * rootA);
    };

    // Q is the bandwidth of a bell, and the overshoot of a shelf
    const double overshoot = bell ? 1.0 : q / kButterworthQ;

    for (int i = 0; i < parts.numPairs; ++i)
        addPair (butterworthQ (i, order) * (i == 0 ? overshoot : 1.0), 2.0 * gainPerOrder);

    // The rest of the order moves from a single section to a pair
    double single = parts.rest;
    if (parts.rest > 1.0)
    {
        addPair (parts.nextPairQ() * (parts.numPairs == 0 ? std::pow (overshoot, parts.rest - 1.0) : 1.0), 2.0 * (parts.rest - 1.0) * gainPerOrder);
        single = 2.0 - parts.rest;
    }
    if (single > 0.0)
        addSingle (single * gainPerOrder);
}

void CascadedFilter::setBandShape (FilterType type, double freq, double q, double order)
{
    const bool bandPass = type == FilterType::BandPass;
    order *= 0.5;
    const Decomposition parts (order);

    auto addPair = [&] (double pairQ)
    {
        for (bool upper : { true, false })
            addBandSection (freq, q, ! bandPass, [&] (double bandQ)
            {
                const auto pole = bandTransform (polePosition (pairQ) / bandQ);
                const double poleFreq = upper ? pole.freq : 1.0 / pole.freq;
                return bandPass ? SVFFilter::Section { 0.0, 1.0 / (bandQ * poleFreq), 0.0, pole.k, poleFreq }
                                : SVFFilter::Section { 1.0 / (poleFreq * poleFreq), 0.0, 1.0, pole.k, poleFreq };
            });
    };

    // One pole and one zero of the low-pass ladder; no zero = infinity
    auto addSingle = [&] (double pole, double zeroInverse)
    {
        auto make = [&] (double bandQ)
        {
            return bandPass ? SVFFilter::Section { pole * zeroInverse, pole / bandQ, pole * zeroInverse, pole / bandQ, 1.0 }
                            : SVFFilter::Section { 1.0, zeroInverse / bandQ, 1.0, 1.0 / (bandQ * pole), 1.0 };
        };

        if (bandPass && order <= 1.0)
        {
            auto section = make (q);
            section.poleHz = section.centreHz = freq;
            section.peak = true;
            nextSection().setSection (section);
        }
        else
            addBandSection (freq, q, ! bandPass, make);
    };

    for (int i = 0; i < parts.numPairs; ++i)
        addPair (butterworthQ (i, order));

    double ladder = parts.rest;
    if (parts.rest > 1.0)
    {
        addPair (0.5 + (parts.nextPairQ() - 0.5) * (parts.rest - 1.0));
        ladder = parts.rest - 2.0;
    }

    if (juce::exactlyEqual (parts.rest, 1.0))
    {
        addSingle (1.0, 0.0);
    }
    else if (! juce::exactlyEqual (parts.rest, 0.0))
    {
        for (int i = 0; i < kLadderSteps; ++i)
            addSingle (std::exp2 (kLadderSpacingOct * (i + 0.5 * (1.0 - ladder))),
                       std::exp2 (-kLadderSpacingOct * (i + 0.5 * (1.0 + ladder))));
    }
}

void CascadedFilter::copyCoefficientsFrom (const CascadedFilter& other)
{
    const int previousSections = numActiveSections;
    numActiveSections = other.numActiveSections;
    for (int i = 0; i < numActiveSections; ++i)
        sections[(size_t) i].copyCoefficientsFrom (other.sections[(size_t) i]);
    for (int i = previousSections; i < numActiveSections; ++i)
        sections[(size_t) i].reset();
}

float CascadedFilter::processSample (float input)
{
    for (int i = 0; i < numActiveSections; ++i)
        input = sections[(size_t) i].processSample (input);
    return input;
}

void CascadedFilter::process (float* buffer, int numSamples)
{
    for (int i = 0; i < numActiveSections; ++i)
        sections[(size_t) i].process (buffer, numSamples);
}

std::complex<double> CascadedFilter::getResponse (double freq) const
{
    std::complex<double> response (1.0, 0.0);
    for (int i = 0; i < numActiveSections; ++i)
        response *= sections[(size_t) i].getResponse (freq);
    return response;
}

double CascadedFilter::getMagnitudeAtFrequency (double freq) const
{
    return 20.0 * std::log10 (std::max (std::abs (getResponse (freq)), 1e-10));
}

std::complex<double> CascadedFilter::getAnalogResponse (double freq) const
{
    std::complex<double> response (1.0, 0.0);
    for (int i = 0; i < numActiveSections; ++i)
        response *= sections[(size_t) i].getAnalogResponse (freq);
    return response;
}
