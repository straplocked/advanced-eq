/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../dsp/CascadedFilter.h"
#include "SpectrumAverager.h"

/**
 * Turns the difference between two average spectra into a few EQ bands.
 *
 * Only the shape counts: how loud the two are makes no difference. Where the
 * sound to be changed has next to nothing, for example below a bass drum, the
 * difference says nothing either and is left out.
 *
 * The bands are found one by one, each time the bell or shelf that explains
 * most of what is left, and after each one all of them are fine-tuned together
 * against the plugin's own filter curves.
 */
class EQMatcher
{
public:
    static constexpr float kMaxGain = 18.0f;

    struct Band
    {
        FilterType type = FilterType::Bell;
        float hz = 1000.0f, gain = 0.0f, q = 1.0f;
    };

    struct Difference
    {
        MatchBands db {};           ///< what the EQ has to add, dB
        MatchBands weight {};       ///< 0..1: how much each band can be trusted
    };

    /** As fine as a match with this many bands can follow: both spectra are
        smoothed first, so that the notes that were played matter less than the
        tone. */
    static Difference compare (const MatchBands& reference, const MatchBands& current, int numBands);

    /** At most numBands bands, sorted by frequency. Fewer if more would not help. */
    static std::vector<Band> fit (const Difference& difference, int numBands, double sampleRate);

    /** The sum of the bands' curves at the centre of each spectrum band. */
    static MatchBands response (const std::vector<Band>& bands, double sampleRate);

    /** How far the bands' curve lies above the difference overall. */
    static float levelAbove (const Difference& difference, const std::vector<Band>& bands, double sampleRate);

    /** Reads a value between the spectrum bands. */
    static float at (const MatchBands& bands, float hz);
};
