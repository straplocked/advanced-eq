/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "../dsp/FilterTypes.h"
#include "ParameterIDs.h"
#include <vector>

/** Edits whole bands: add, copy, split, invert, clipboard. Message thread. */
class BandEditor
{
public:
    explicit BandEditor (juce::AudioProcessorValueTreeState& state) : apvts (state) {}

    /** Every parameter of a band. */
    static const std::vector<const char*>& allSuffixes();

    float get (int band, const char* suffix) const;
    void set (int band, const char* suffix, float value);
    bool isOn (int band, const char* suffix) const { return get (band, suffix) >= 0.5f; }
    void toggle (int band, const char* suffix) { set (band, suffix, isOn (band, suffix) ? 0.0f : 1.0f); }
    FilterType getType (int band) const { return static_cast<FilterType> ((int) get (band, ParamIDs::kType)); }

    bool isUsed (int band) const { return isOn (band, ParamIDs::kActive); }
    int findFree() const;                   ///< -1 if all bands are in use

    /** All parameters to their defaults, except whether the band is in use. */
    void reset (int band);

    /** Uses a free band, starting from the defaults. Returns -1 if there is none. */
    int add (float hz, float gainDb, FilterType type = FilterType::Bell, float q = 1.0f);

    /** Turns a band into two with the same settings and these placements.
        Returns the second one, or -1 if there is no free band. */
    int split (int band, StereoPlacement first, StereoPlacement second);

    void invertGain (int band);
    void stepSlope (int band, int direction);
    void nextSlope (int band);

    juce::String toText (const std::vector<int>& bands) const;
    static bool isBandText (const juce::String& text);
    /** Adds the bands that toText() wrote, and returns them. */
    std::vector<int> addFromText (const juce::String& text);
    /** Replaces the settings of a band by the first one of the text. */
    bool replaceFromText (int band, const juce::String& text);

private:
    void apply (int band, const juce::var& settings);
    juce::RangedAudioParameter* find (int band, const char* suffix) const { return apvts.getParameter (ParamIDs::bandParam (band, suffix)); }

    juce::AudioProcessorValueTreeState& apvts;
};
