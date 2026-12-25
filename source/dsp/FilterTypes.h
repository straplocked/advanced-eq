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
 * @file FilterTypes.h
 * @brief Core enumeration types and slope utility functions for the Advanced EQ DSP engine.
 *
 * This header defines the vocabulary types shared across the entire plugin:
 * filter shapes, stereo routing modes, processing latency modes, and slope
 * configuration helpers. Every DSP class and most UI classes depend on these
 * definitions.
 */

/**
 * @brief Identifies the transfer-function shape of an equalizer band.
 *
 * Each value selects a distinct second-order (or first-order, depending on
 * slope) filter topology implemented by SVFFilter and CascadedFilter.
 *
 * @see SVFFilter::setParameters, CascadedFilter::setParameters
 */
enum class FilterType
{
    Bell = 0,       ///< Parametric peaking/bell filter (constant-Q by default).
    LowShelf,       ///< Low-frequency shelving filter; boosts or cuts below the corner frequency.
    HighShelf,      ///< High-frequency shelving filter; boosts or cuts above the corner frequency.
    HighPass,       ///< High-pass (low-cut) filter; attenuates frequencies below the cutoff.
    LowPass,        ///< Low-pass (high-cut) filter; attenuates frequencies above the cutoff.
    Notch,          ///< Band-reject (notch) filter; deep null at the center frequency.
    BandPass,       ///< Band-pass filter; passes a narrow band around the center frequency.
    TiltShelf,      ///< Tilt shelf: simultaneous low-shelf cut and high-shelf boost (or vice versa) pivoted at the center frequency.
    FlatTilt,       ///< Flat tilt: gentle broadband spectral tilt across the full spectrum.
    AllPass         ///< All-pass: flat magnitude response with frequency-dependent phase rotation.
};

/**
 * @brief Stereo routing mode for an individual EQ band.
 *
 * Determines which channel(s) or encoding domain a band operates on
 * within the four-pass processing model of ProcessingChain.
 *
 * @see ProcessingChain, EqBand::processSingleChannel
 */
enum class StereoPlacement
{
    Stereo = 0,     ///< Band processes both left and right channels identically (Pass 1).
    Left,           ///< Band processes only the left channel (Pass 2).
    Right,          ///< Band processes only the right channel (Pass 3).
    Mid,            ///< Band processes the mid (sum) component after M/S encoding (Pass 4).
    Side            ///< Band processes the side (difference) component after M/S encoding (Pass 4).
};

/**
 * @brief Global processing latency mode for the plugin.
 *
 * Selects the DSP engine variant that trades latency for phase accuracy.
 */
enum class ProcessingMode
{
    ZeroLatency = 0, ///< Minimum-phase IIR processing with zero added latency.
    NaturalPhase,    ///< FIR with the magnitude and phase of the analog filters, for a short delay.
    LinearPhase      ///< FIR with no phase shift at all, for a longer delay.
};

/**
 * Filter slopes. A slope is any number of dB/oct from 0 to 96, plus Brickwall
 * for the cut filters. The parameter is one continuous range: its top end is
 * Brickwall.
 */
namespace Slope
{
    constexpr double kMax = 96.0;
    constexpr double kBrickwall = 100.0;      ///< The parameter value that means Brickwall.
    constexpr double kDefault = 12.0;

    inline bool isBrickwall (double slope) { return slope > 98.0; }

    /** The slopes offered in menus and by the wheel. */
    constexpr double kSteps[] = { 6.0, 12.0, 18.0, 24.0, 30.0, 36.0, 48.0, 72.0, 96.0, kBrickwall };
    constexpr int kNumSteps = 10;

    /** Slope of the menu index that older sessions and presets stored. */
    inline double fromLegacyIndex (int index)
    {
        constexpr double slopes[] = { 6.0, 12.0, 18.0, 24.0, 36.0, 48.0, 72.0, 96.0, kBrickwall };
        return index >= 0 && index < 9 ? slopes[index] : kDefault;
    }

    /** The slope never applied to these shapes in older versions. */
    inline bool wasIgnoredBefore (FilterType type)
    {
        return type != FilterType::HighPass && type != FilterType::LowPass
            && type != FilterType::LowShelf && type != FilterType::HighShelf;
    }

    /** Gentlest slope of a shape. */
    inline double minimumFor (FilterType type)
    {
        if (type == FilterType::Bell || type == FilterType::Notch)
            return 12.0;
        if (type == FilterType::HighPass || type == FilterType::LowPass || type == FilterType::BandPass)
            return 0.0;
        return 6.0;
    }

    /** Only the cut filters have a brickwall. */
    inline double maximumFor (FilterType type)
    {
        return type == FilterType::HighPass || type == FilterType::LowPass ? kBrickwall : kMax;
    }

    inline double clampFor (FilterType type, double slope)
    {
        const double low = minimumFor (type), high = maximumFor (type);
        if (isBrickwall (slope))
            return high;
        slope = slope > kMax ? kMax : slope;
        return slope < low ? low : slope;
    }

    /** The next menu step up or down, starting from any slope. */
    inline double step (FilterType type, double slope, int direction)
    {
        slope = clampFor (type, slope);
        if (direction > 0)
        {
            for (double s : kSteps)
                if (s > slope + 0.01)
                    return clampFor (type, s);
        }
        else if (direction < 0)
        {
            for (int i = kNumSteps; --i >= 0;)
                if (kSteps[i] < slope - 0.01)
                    return clampFor (type, kSteps[i]);
        }
        return slope;
    }

    /** False for shapes that have no use for a slope. */
    inline bool appliesTo (FilterType type) { return type != FilterType::FlatTilt; }
}
