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

#include <juce_audio_processors/juce_audio_processors.h>
#include "../dsp/EqBand.h"
#include "../dsp/FilterTypes.h"
#include "ParameterIDs.h"

/**
 * Reads one band's parameters without locks or allocations: init() keeps the
 * pointers to their atomic values, so everything else is safe on any thread.
 */
class BandParameterAttachment
{
public:
    void init (int bandIndex, juce::AudioProcessorValueTreeState& apvts)
    {
        auto raw = [&] (const char* suffix)
        {
            auto* value = apvts.getRawParameterValue (ParamIDs::bandParam (bandIndex, suffix));
            jassert (value != nullptr);
            return value;
        };
        active          = raw (ParamIDs::kActive);
        bypass          = raw (ParamIDs::kBypass);
        type            = raw (ParamIDs::kType);
        freq            = raw (ParamIDs::kFrequency);
        gain            = raw (ParamIDs::kGain);
        q               = raw (ParamIDs::kQ);
        slope           = raw (ParamIDs::kSlope);
        stereo          = raw (ParamIDs::kStereo);
        dynEnabled      = raw (ParamIDs::kDynEnabled);
        dynAuto         = raw (ParamIDs::kDynAuto);
        dynThresh       = raw (ParamIDs::kDynThresh);
        dynRange        = raw (ParamIDs::kDynRange);
        dynAttack       = raw (ParamIDs::kDynAttack);
        dynRelease      = raw (ParamIDs::kDynRelease);
        dynSidechain    = raw (ParamIDs::kDynSidechain);
        dynTrigger      = raw (ParamIDs::kDynTrigger);
        dynLow          = raw (ParamIDs::kDynLow);
        dynHigh         = raw (ParamIDs::kDynHigh);
        spectralOn      = raw (ParamIDs::kSpectralOn);
        spectralDensity = raw (ParamIDs::kSpectralDensity);
        spectralTilt    = raw (ParamIDs::kSpectralTilt);
        gainScale       = apvts.getRawParameterValue (ParamIDs::kGainScale);
    }

    /** The settings to process: a bypassed band is not active, and the gain
        scale is included. */
    BandParameters getCurrentParameters() const
    {
        const float scale = gainScale->load() * 0.01f;

        BandParameters p;
        p.active            = isOn (active) && ! isOn (bypass);
        p.type              = static_cast<FilterType> ((int) type->load());
        p.frequency         = freq->load();
        p.gain              = juce::jlimit (-kMaxScaledGain, kMaxScaledGain, gain->load() * scale);
        p.q                 = q->load();
        p.slope             = (float) Slope::clampFor (p.type, slope->load());
        p.stereoPlacement   = static_cast<StereoPlacement> ((int) stereo->load());
        p.dynamicEnabled    = isOn (dynEnabled);
        p.autoThreshold     = isOn (dynAuto);
        p.dynamicThreshold  = dynThresh->load();
        p.dynamicRange      = juce::jlimit (-kMaxScaledGain, kMaxScaledGain, dynRange->load() * scale);
        p.dynamicAttack     = dynAttack->load();
        p.dynamicRelease    = dynRelease->load();
        p.externalSidechain = isOn (dynSidechain);
        p.freeTrigger       = isOn (dynTrigger);
        p.triggerLow        = juce::jmin (dynLow->load(), dynHigh->load());
        p.triggerHigh       = juce::jmax (dynLow->load(), dynHigh->load());
        p.spectral          = isOn (spectralOn);
        p.spectralDensity   = spectralDensity->load();
        p.spectralTilt      = isOn (spectralTilt);
        return p;
    }

    /** Spectral dynamics are the one band setting that adds delay. A band
        keeps its delay while it is bypassed, so comparing causes no gap. */
    bool isSpectral() const { return isOn (active) && isOn (dynEnabled) && isOn (spectralOn); }

private:
    using Value = std::atomic<float>*;
    static bool isOn (Value v) { return v->load() > 0.5f; }
    static constexpr float kMaxScaledGain = 36.0f;

    Value active = nullptr, bypass = nullptr, type = nullptr, freq = nullptr, gain = nullptr, q = nullptr,
          slope = nullptr, stereo = nullptr, dynEnabled = nullptr, dynAuto = nullptr, dynThresh = nullptr,
          dynRange = nullptr, dynAttack = nullptr, dynRelease = nullptr, dynSidechain = nullptr,
          dynTrigger = nullptr, dynLow = nullptr, dynHigh = nullptr, spectralOn = nullptr,
          spectralDensity = nullptr, spectralTilt = nullptr, gainScale = nullptr;
};
