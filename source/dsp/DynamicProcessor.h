/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <algorithm>
#include <cmath>

/**
 * Turns the level a dynamic band hears into its gain change, in dB.
 *
 * The full range is reached 20 dB above the threshold. With the automatic
 * threshold, that is 10 dB below what the band usually hears: a steady signal
 * gets half of the range, louder moments more and softer ones less.
 */
class DynamicProcessor
{
public:
    void prepare (double sampleRate)
    {
        smoothCoeff = std::exp (-1.0f / (float) (sampleRate * 0.005));
        usualCoeff = std::exp (-1.0f / (float) (sampleRate * 3.0));
        settleCoeff = std::exp (-1.0f / (float) (sampleRate * 0.05));
        settleSamples = (int) (sampleRate * 0.2);
        reset();
    }

    void reset()
    {
        smoothedGain = 0.0f;
        usualDb = kSilenceDb;
        heardSamples = 0;
    }

    void setThreshold (float db) { threshold = db; }
    void setAutoThreshold (bool shouldBeAuto) { autoThreshold = shouldBeAuto; }
    void setRange (float db) { range = db; }

    /** @param level  linear, from the EnvelopeFollower */
    float computeGainDB (float level)
    {
        const float db = 20.0f * std::log10 (std::max (level, 1.0e-10f));

        // Pauses don't count as "usual"
        if (db > kSilenceDb)
        {
            if (heardSamples == 0)
                usualDb = db;
            const bool settling = heardSamples < settleSamples;
            usualDb = db + (settling ? settleCoeff : usualCoeff) * (usualDb - db);
            if (settling)
                ++heardSamples;
        }

        const float above = db - getThreshold();
        const float target = db > kSilenceDb || ! autoThreshold ? range * std::clamp (above / 20.0f, 0.0f, 1.0f) : 0.0f;
        smoothedGain = target + smoothCoeff * (smoothedGain - target);
        return smoothedGain;
    }

    /** Glide back to no gain change after the dynamics were switched off. */
    float releaseGainDB()
    {
        smoothedGain *= smoothCoeff;
        return smoothedGain;
    }

    float getCurrentGainReduction() const { return smoothedGain; }
    float getThreshold() const { return autoThreshold ? usualDb - 10.0f : threshold; }

private:
    static constexpr float kSilenceDb = -70.0f;

    float threshold = -20.0f, range = 0.0f;
    bool autoThreshold = false;
    float smoothedGain = 0.0f, smoothCoeff = 0.0f;
    float usualDb = kSilenceDb, usualCoeff = 0.0f, settleCoeff = 0.0f;
    int settleSamples = 0, heardSamples = 0;
};
