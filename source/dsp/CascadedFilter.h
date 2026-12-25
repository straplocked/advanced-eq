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
#pragma once

/**
 * @file CascadedFilter.h
 * @brief One EQ curve of any shape and slope, as a chain of filter sections.
 *
 * Every shape starts from the same list of analog building blocks, a
 * Butterworth filter whose order may be fractional:
 *
 *  - Cuts use it directly. The part of the order that does not fill a whole
 *    section is a ladder of alternating poles and zeros two octaves apart,
 *    which falls at any slope between 0 and 6 dB/oct.
 *  - Shelves and tilts give each block its share of the gain.
 *  - Bells, band passes and notches bend the block around the centre
 *    frequency, so a steeper slope gives a flatter top and steeper sides at
 *    the same bandwidth.
 *
 * All steps between two slopes are continuous. Brickwall is a 14th-order
 * elliptic filter: 0.02 dB ripple, -100 dB from 1.1 times the frequency.
 *
 * @see SVFFilter
 */

#include "SVFFilter.h"
#include "FilterTypes.h"
#include <array>
#include <complex>

class CascadedFilter
{
public:
    static constexpr int kMaxSections = 14;

    CascadedFilter() = default;

    /** Sets the sample rate and clears the signal state. */
    void prepare (double sampleRate);
    void reset();

    /** @param q      bandwidth; for cuts the resonance, where 1 is none
        @param slope  dB per octave, see Slope */
    void setParameters (FilterType type, double freq, double q, double gainDb, double slope);

    /** Takes over the response of another filter, for the other channels of
        the same band: much cheaper than setParameters(). */
    void copyCoefficientsFrom (const CascadedFilter& other);

    void process (float* buffer, int numSamples);
    float processSample (float input);

    std::complex<double> getResponse (double freq) const;
    double getMagnitudeAtFrequency (double freq) const;     ///< dB

    /** The analog filter this one stands for, phase included. */
    std::complex<double> getAnalogResponse (double freq) const;

    int getNumSections() const { return numActiveSections; }

private:
    SVFFilter& nextSection();
    void setCut (bool highPass, double freq, double q, double order);
    void setBrickwall (bool highPass, double freq);
    void setGainShape (FilterType type, double freq, double q, double gainDb, double order);
    void setBandShape (FilterType type, double freq, double q, double order);

    /** Adds a section of a shape that sits around a centre. `make (q)` gives
        the analog section, with poleHz relative to the centre. The edges of
        the band end up in their place, or the centre with `keepCentre`. */
    template <typename MakeSection>
    void addBandSection (double freq, double q, bool keepCentre, MakeSection&& make);

    std::array<SVFFilter, kMaxSections> sections;
    int numActiveSections = 1;
    double sampleRate = 44100.0;
};
