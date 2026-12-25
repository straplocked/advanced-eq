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
#include <cmath>
#include <algorithm>
#include <cstring>
#include <memory>

static constexpr double kPi = 3.14159265358979323846;
static constexpr double kFlatTiltSpacingOct = 1.25;

void CascadedFilter::prepare (double sr)
{
    sampleRate = sr;
    for (auto& section : sections)
        section.prepare (sr);
    for (auto& section : sectionsB)
        section.prepare (sr);
}

void CascadedFilter::reset()
{
    for (auto& section : sections)
        section.reset();
    for (auto& section : sectionsB)
        section.reset();
}

void CascadedFilter::setParameters (FilterType type, double freq, double Q,
                                     double gainDB, int slopeDBPerOct)
{
    auto slopeInfo = getSlopeInfo (slopeDBPerOct);
    const int previousSections = numActiveSections;

    switch (type)
    {
        case FilterType::Bell:
        case FilterType::Notch:
        case FilterType::BandPass:
        case FilterType::TiltShelf:
        case FilterType::AllPass:
        {
            // These types always use a single section (slope doesn't apply)
            numActiveSections = 1;
            sections[0].setFirstOrder (false);
            sections[0].setParameters (type, freq, Q, gainDB);
            break;
        }

        case FilterType::FlatTilt:
        {
            // Flat tilt: a near-constant dB/oct slope through the pivot,
            // built from kMaxSections first-order tilt shelves spaced
            // kFlatTiltSpacingOct octaves apart and centred on the pivot.
            // Response runs from -gain/2 (far lows) to +gain/2 (far highs),
            // i.e. about gain / (kMaxSections * spacing) dB per octave.
            numActiveSections = kMaxSections;
            const double perSectionGain = gainDB / kMaxSections;
            for (int i = 0; i < kMaxSections; ++i)
            {
                const double octaves = kFlatTiltSpacingOct * ((double) i - 0.5 * (kMaxSections - 1));
                sections[(size_t) i].setFirstOrder (true);
                sections[(size_t) i].setParameters (FilterType::TiltShelf, freq * std::pow (2.0, octaves),
                                                    0.7071, perSectionGain);
            }
            break;
        }

        case FilterType::LowShelf:
        case FilterType::HighShelf:
        {
            numActiveSections = slopeInfo.numSections;
            if (numActiveSections <= 0)
                numActiveSections = 1;

            // Distribute gain across sections for steeper shelves
            double perSectionGain = gainDB / numActiveSections;

            for (int i = 0; i < numActiveSections; ++i)
            {
                bool isLast = (i == numActiveSections - 1);
                bool useFirstOrder = isLast && slopeInfo.lastIsFirstOrder;
                sections[i].setFirstOrder (useFirstOrder);
                sections[i].setParameters (type, freq, Q, perSectionGain);
            }
            break;
        }

        case FilterType::HighPass:
        case FilterType::LowPass:
        {
            numActiveSections = slopeInfo.numSections;
            if (numActiveSections <= 0)
                numActiveSections = 1;

            // Total filter order
            int order = (slopeDBPerOct == 0) ? 16 : slopeDBPerOct / 6;

            // Number of second-order sections (excluding first-order if present)
            int numSecondOrder = slopeInfo.lastIsFirstOrder
                                     ? numActiveSections - 1
                                     : numActiveSections;

            // Butterworth Q values for each second-order section
            // Q_k = 1 / (2 * cos(pi * (2k + 1) / (2 * N))) for k = 0..numSecondOrder-1
            for (int i = 0; i < numSecondOrder; ++i)
            {
                double angle = kPi * (2.0 * i + 1.0) / (2.0 * order);
                double butterworthQ = 1.0 / (2.0 * std::cos (angle));
                sections[i].setFirstOrder (false);
                sections[i].setParameters (type, freq, butterworthQ, 0.0);
            }

            // If odd order, the last section is a first-order filter (real pole)
            if (slopeInfo.lastIsFirstOrder)
            {
                int lastIdx = numActiveSections - 1;
                sections[lastIdx].setFirstOrder (true);
                sections[lastIdx].setParameters (type, freq, 0.707, 0.0);
            }
            break;
        }
    }

    // Sections that were idle hold whatever they last processed.
    for (int i = previousSections; i < numActiveSections; ++i)
        sections[(size_t) i].reset();
}

float CascadedFilter::processSample (float input)
{
    float output = input;
    for (int i = 0; i < numActiveSections; ++i)
        output = sections[i].processSample (output);
    return output;
}

void CascadedFilter::process (float* buffer, int numSamples)
{
    for (int s = 0; s < numActiveSections; ++s)
        sections[s].process (buffer, numSamples);
}

std::complex<double> CascadedFilter::getResponse (double freq) const
{
    std::complex<double> composite (1.0, 0.0);
    for (int i = 0; i < numActiveSections; ++i)
        composite *= sections[i].getResponse (freq);
    return composite;
}

double CascadedFilter::getMagnitudeAtFrequency (double freq) const
{
    auto response = getResponse (freq);
    return 20.0 * std::log10 (std::max (std::abs (response), 1e-10));
}

void CascadedFilter::setParametersFractional (FilterType type, double freq, double Q,
                                                double gainDB, double slopeDBPerOct)
{
    // Standard slope values
    static const int standardSlopes[] = { 6, 12, 18, 24, 36, 48, 72, 96 };
    static const int numStandard = 8;

    // Only HP/LP/Shelf types support fractional slopes
    if (type != FilterType::HighPass && type != FilterType::LowPass
        && type != FilterType::LowShelf && type != FilterType::HighShelf)
    {
        fractionalMode = false;
        setParameters (type, freq, Q, gainDB, 12);
        return;
    }

    // Clamp to range
    double slope = std::max (6.0, std::min (slopeDBPerOct, 96.0));

    // Find bracketing standard slopes
    int lowerSlope = 6;
    int upperSlope = 12;

    for (int i = 0; i < numStandard - 1; ++i)
    {
        if (slope >= standardSlopes[i] && slope <= standardSlopes[i + 1])
        {
            lowerSlope = standardSlopes[i];
            upperSlope = standardSlopes[i + 1];
            break;
        }
    }

    // Snap to nearest standard if close (within 0.5 dB/oct)
    double distToLower = std::abs (slope - lowerSlope);
    double distToUpper = std::abs (slope - upperSlope);

    if (distToLower <= 0.5)
    {
        fractionalMode = false;
        setParameters (type, freq, Q, gainDB, lowerSlope);
        return;
    }

    if (distToUpper <= 0.5)
    {
        fractionalMode = false;
        setParameters (type, freq, Q, gainDB, upperSlope);
        return;
    }

    // Fractional mode: crossfade between lower and upper
    fractionalMode = true;
    fractionalMix = (float) ((slope - lowerSlope) / (double) (upperSlope - lowerSlope));

    // Configure primary cascade (lower slope)
    setParameters (type, freq, Q, gainDB, lowerSlope);

    // Configure secondary cascade (upper slope)
    auto slopeInfoB = getSlopeInfo (upperSlope);
    numActiveSectionsB = slopeInfoB.numSections;

    if (type == FilterType::HighPass || type == FilterType::LowPass)
    {
        int orderB = upperSlope / 6;
        int numSecondOrderB = slopeInfoB.lastIsFirstOrder
                                  ? numActiveSectionsB - 1
                                  : numActiveSectionsB;

        for (int i = 0; i < numSecondOrderB; ++i)
        {
            double angle = kPi * (2.0 * i + 1.0) / (2.0 * orderB);
            double butterworthQ = 1.0 / (2.0 * std::cos (angle));
            sectionsB[i].setFirstOrder (false);
            sectionsB[i].setParameters (type, freq, butterworthQ, 0.0);
        }

        if (slopeInfoB.lastIsFirstOrder)
        {
            int lastIdx = numActiveSectionsB - 1;
            sectionsB[lastIdx].setFirstOrder (true);
            sectionsB[lastIdx].setParameters (type, freq, 0.707, 0.0);
        }
    }
    else // Shelves
    {
        double perSectionGain = gainDB / numActiveSectionsB;
        for (int i = 0; i < numActiveSectionsB; ++i)
        {
            bool isLast = (i == numActiveSectionsB - 1);
            bool useFirstOrder = isLast && slopeInfoB.lastIsFirstOrder;
            sectionsB[i].setFirstOrder (useFirstOrder);
            sectionsB[i].setParameters (type, freq, Q, perSectionGain);
        }
    }
}

void CascadedFilter::processFractional (float* buffer, int numSamples)
{
    if (! fractionalMode)
    {
        process (buffer, numSamples);
        return;
    }

    // Process through both cascades and crossfade, in chunks that fit a
    // stack buffer so large blocks (offline renders) never allocate on the
    // audio thread. Filters are stateful, so chunking is sample-exact.
    constexpr int kChunk = 1024;
    float bufferB[kChunk];
    const float mixB = fractionalMix;
    const float mixA = 1.0f - mixB;

    for (int start = 0; start < numSamples; start += kChunk)
    {
        float* a = buffer + start;
        const int n = std::min (kChunk, numSamples - start);
        std::memcpy (bufferB, a, sizeof (float) * (size_t) n);

        for (int s = 0; s < numActiveSections; ++s)
            sections[s].process (a, n);

        for (int s = 0; s < numActiveSectionsB; ++s)
            sectionsB[s].process (bufferB, n);

        for (int i = 0; i < n; ++i)
            a[i] = a[i] * mixA + bufferB[i] * mixB;
    }
}

float CascadedFilter::processSampleFractional (float input)
{
    if (! fractionalMode)
        return processSample (input);

    // Process through both cascades
    float outputA = input;
    for (int i = 0; i < numActiveSections; ++i)
        outputA = sections[i].processSample (outputA);

    float outputB = input;
    for (int i = 0; i < numActiveSectionsB; ++i)
        outputB = sectionsB[i].processSample (outputB);

    return outputA * (1.0f - fractionalMix) + outputB * fractionalMix;
}
