/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>
#include <functional>

namespace TestHelpers
{
    constexpr double kPi = 3.14159265358979323846;

    /** Feed a sine through `process` (one sample at a time) and return the
        steady-state output/input RMS ratio in dB. */
    inline double measureSineGainDb (const std::function<float (float)>& process,
                                     double freq, double sampleRate,
                                     int settleSamples = 0, int measureSamples = 0)
    {
        if (settleSamples <= 0)
            settleSamples = (int) std::max (sampleRate * 0.5, 40.0 * sampleRate / freq);
        if (measureSamples <= 0)
            measureSamples = (int) std::max (sampleRate * 0.25, 20.0 * sampleRate / freq);

        double inSq = 0.0, outSq = 0.0;
        for (int n = 0; n < settleSamples + measureSamples; ++n)
        {
            auto x = (float) (0.25 * std::sin (2.0 * kPi * freq * n / sampleRate));
            auto y = process (x);
            if (n >= settleSamples)
            {
                inSq += (double) x * x;
                outSq += (double) y * y;
            }
        }
        return 10.0 * std::log10 (std::max (outSq, 1e-30) / inSq);
    }

    inline double rmsDb (const float* data, int numSamples)
    {
        double sq = 0.0;
        for (int i = 0; i < numSamples; ++i)
            sq += (double) data[i] * data[i];
        return 10.0 * std::log10 (std::max (sq / std::max (numSamples, 1), 1e-30));
    }

    inline bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getReadPointer (ch)[i]))
                    return false;
        return true;
    }
}
