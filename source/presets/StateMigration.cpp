/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "StateMigration.h"
#include "../dsp/FilterTypes.h"
#include "../parameters/ParameterIDs.h"
#include "../utils/Constants.h"

namespace
{
    const juce::Identifier kVersion { "stateVersion" }, kParam { "PARAM" }, kId { "id" }, kValue { "value" };
}

void StateMigration::stamp (juce::ValueTree& state)
{
    state.setProperty (kVersion, currentVersion, nullptr);
}

void StateMigration::upgrade (juce::ValueTree& state)
{
    if (! state.isValid() || (int) state.getProperty (kVersion, 1) >= currentVersion)
        return;

    for (int band = 0; band < Constants::kMaxBands; ++band)
    {
        auto find = [&] (const char* suffix) { return state.getChildWithProperty (kId, ParamIDs::bandParam (band, suffix)); };
        auto get = [&] (const char* suffix, double fallback) { return (double) find (suffix).getProperty (kValue, fallback); };
        auto set = [&] (const char* suffix, double value)
        {
            auto param = find (suffix);
            if (! param.isValid())
            {
                param = juce::ValueTree (kParam);
                param.setProperty (kId, ParamIDs::bandParam (band, suffix), nullptr);
                state.appendChild (param, nullptr);
            }
            param.setProperty (kValue, value, nullptr);
        };

        const auto type = static_cast<FilterType> ((int) get (ParamIDs::kType, 0.0));
        set (ParamIDs::kSlope, Slope::wasIgnoredBefore (type) ? Slope::kDefault : Slope::fromLegacyIndex ((int) get ("slope", 1.0)));
        if (type == FilterType::HighPass || type == FilterType::LowPass)
            set (ParamIDs::kQ, 1.0);

        if (get (ParamIDs::kSpectralOn, 0.0) > 0.5)
        {
            // The new detector works differently, so the old threshold says
            // nothing; the range is what one hears
            set (ParamIDs::kDynEnabled, 1.0);
            set (ParamIDs::kDynAuto, 1.0);
            set (ParamIDs::kDynRange, get ("spectral_range", -12.0));
        }
        else if (get (ParamIDs::kDynEnabled, 0.0) > 0.5)
        {
            set (ParamIDs::kDynAuto, 0.0);
        }

        for (auto* old : { "slope", "spectral_thresh", "spectral_range", "spectral_ratio" })
            if (auto param = find (old); param.isValid())
                state.removeChild (param, nullptr);
    }
    stamp (state);
}
