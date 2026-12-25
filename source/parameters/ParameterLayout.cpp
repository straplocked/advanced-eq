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

#include "ParameterLayout.h"
#include "ParameterIDs.h"
#include "../dsp/FilterTypes.h"
#include "../utils/Constants.h"
#include <pfs_core/pfs_core.h>

juce::String ParamIDs::slopeToText (double slope)
{
    if (Slope::isBrickwall (slope))
        return "Brickwall";
    const bool whole = std::abs (slope - std::round (slope)) < 0.05;
    return pfs::ValueText::fixed (juce::jmin (slope, Slope::kMax), whole ? 0 : 1) + " dB/oct";
}

double ParamIDs::slopeFromText (const juce::String& text)
{
    return text.trimStart().startsWithIgnoreCase ("b") ? Slope::kBrickwall
                                                       : juce::jlimit (0.0, Slope::kMax, text.getDoubleValue());
}

/** Hosts show this text: values without a step would come with seven decimals. */
static juce::AudioParameterFloatAttributes rounded (int decimals, const juce::String& unit = {})
{
    return juce::AudioParameterFloatAttributes()
        .withLabel (unit)
        .withStringFromValueFunction ([decimals] (float v, int)
        {
            return decimals == 0 && v >= 100.0f ? juce::String (juce::roundToInt (v)) : juce::String (v, juce::jmax (1, decimals));
        });
}

namespace ParameterLayout
{

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // ---- Per-band parameters (more of them after the global ones) ----
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        auto bandName = "Band " + juce::String (i + 1);

        // Active (bool) - only first band active by default
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kActive), 1 },
            bandName + " Active",
            false));

        // Filter Type (choice: 0=Bell, 1=LowShelf, 2=HighShelf, ...)
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kType), 1 },
            bandName + " Type",
            ParamIDs::getFilterTypeNames(),
            0)); // Default: Bell

        // Frequency (10 Hz - 30 kHz, logarithmic)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kFrequency), 1 },
            bandName + " Frequency",
            juce::NormalisableRange<float> (
                Constants::kMinFrequency, Constants::kMaxFrequency, 0.0f, 0.3f),
            Constants::kDefaultFrequency,
            rounded (0, "Hz")));

        // Gain (-30 to +30 dB)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kGain), 1 },
            bandName + " Gain",
            juce::NormalisableRange<float> (
                Constants::kMinGain, Constants::kMaxGain, 0.01f),
            Constants::kDefaultGain));

        // Q (0.1 - 30.0, logarithmic)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kQ), 1 },
            bandName + " Q",
            juce::NormalisableRange<float> (
                Constants::kMinQ, Constants::kMaxQ, 0.0f, 0.4f),
            Constants::kDefaultQ,
            rounded (2)));

        // Slope: 0 to 96 dB/oct, and Brickwall at the top
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kSlope), 2 },
            bandName + " Slope",
            juce::NormalisableRange<float> (0.0f, (float) Slope::kBrickwall, 0.1f),
            (float) Slope::kDefault,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float v, int) { return ParamIDs::slopeToText (v); })
                .withValueFromStringFunction ([] (const juce::String& t) { return (float) ParamIDs::slopeFromText (t); })));

        // Stereo Placement
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kStereo), 1 },
            bandName + " Stereo",
            ParamIDs::getStereoPlacementNames(),
            0)); // Default: Stereo

        // Dynamic EQ: Enabled
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynEnabled), 1 },
            bandName + " Dynamic",
            false));

        // Dynamic EQ: Threshold (-60 to 0 dB)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynThresh), 1 },
            bandName + " Threshold",
            juce::NormalisableRange<float> (
                Constants::kMinThreshold, Constants::kMaxThreshold, 0.1f),
            -20.0f));

        // Dynamic EQ: Range (-30 to +30 dB)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynRange), 1 },
            bandName + " Range",
            juce::NormalisableRange<float> (
                Constants::kMinRange, Constants::kMaxRange, 0.1f),
            0.0f));

        // Dynamic EQ: Attack (0.1 - 500 ms, logarithmic)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynAttack), 1 },
            bandName + " Attack",
            juce::NormalisableRange<float> (
                Constants::kMinAttack, Constants::kMaxAttack, 0.0f, 0.35f),
            10.0f,
            rounded (1, "ms")));

        // Dynamic EQ: Release (1 - 5000 ms, logarithmic)
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynRelease), 1 },
            bandName + " Release",
            juce::NormalisableRange<float> (
                Constants::kMinRelease, Constants::kMaxRelease, 0.0f, 0.35f),
            100.0f,
            rounded (1, "ms")));
    }

    // ---- Global Parameters ----

    // Output Gain (-30 to +30 dB)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::kOutputGain, 1 },
        "Output Gain",
        juce::NormalisableRange<float> (-30.0f, 30.0f, 0.01f),
        0.0f));

    // Output Pan (-1 to +1)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::kOutputPan, 1 },
        "Output Pan",
        juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f),
        0.0f));

    // Processing Mode
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kProcessMode, 1 },
        "Processing Mode",
        ParamIDs::getProcessingModeNames(),
        0)); // Default: Zero Latency

    // Oversampling
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kOversample, 1 },
        "Oversampling",
        ParamIDs::getOversamplingNames(),
        0)); // Default: 1x

    // Auto Gain
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kAutoGain, 1 },
        "Auto Gain",
        false));

    // Analyzer On
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kAnalyzerOn, 1 },
        "Analyzer",
        true));

    // Analyzer Pre/Post
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kAnalyzerPre, 1 },
        "Analyzer Pre",
        false));

    // Analyzer Speed (smoothing: 0.0 = no smoothing, 1.0 = max smoothing)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::kAnalyzerSpd, 1 },
        "Analyzer Speed",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        Constants::kDefaultAnalyzerSmoothing));

    // Analyzer Resolution (reserved for future FFT size switching)
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kAnalyzerRes, 1 },
        "Analyzer Resolution",
        juce::StringArray { "Low", "Normal", "High", "Max" },
        2)); // Default: High

    // Character Mode (replaces Analog Mode bool - backward compat: 0=Clean, 2=Warm)
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kAnalogMode, 1 },
        "Character Mode",
        ParamIDs::getCharacterModeNames(),
        0)); // Default: Clean

    // Phase Invert
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kPhaseInvert, 1 },
        "Phase Invert",
        false));

    // MIDI Program Change enable
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kMidiProgramChange, 1 },
        "MIDI Program Change",
        false));

    // Output Stereo Width (0.0 = mono, 1.0 = normal, 2.0 = wide)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::kOutputWidth, 1 },
        "Stereo Width",
        juce::NormalisableRange<float> (0.0f, 2.0f, 0.01f),
        1.0f));

    // Linear Phase Quality
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kLinearPhaseQuality, 1 },
        "Linear Phase Quality",
        ParamIDs::getLinearPhaseQualityNames(),
        1)); // Default: Medium

    // Per-band sidechain source (24 params)
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        auto bandName = "Band " + juce::String (i + 1);
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kDynSidechain), 1 },
            bandName + " Sidechain",
            juce::StringArray { "Main", "External" },
            0)); // Default: Main
    }

    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        const auto bandName = "Band " + juce::String (i + 1);
        // Hosts that number the parameters list those with a higher version last
        auto id = [i] (const char* suffix) { return juce::ParameterID { ParamIDs::bandParam (i, suffix), 2 }; };
        const juce::NormalisableRange<float> frequencies (Constants::kMinFrequency, Constants::kMaxFrequency, 0.0f, 0.3f);

        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ParamIDs::bandParam (i, ParamIDs::kSpectralOn), 1 }, bandName + " Spectral", false));
        layout.add (std::make_unique<juce::AudioParameterFloat> (id (ParamIDs::kSpectralDensity), bandName + " Spectral Density",
                                                                 juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f));
        layout.add (std::make_unique<juce::AudioParameterBool> (id (ParamIDs::kSpectralTilt), bandName + " Spectral Tilt", true));

        layout.add (std::make_unique<juce::AudioParameterBool> (id (ParamIDs::kBypass), bandName + " Bypass", false));

        layout.add (std::make_unique<juce::AudioParameterBool> (id (ParamIDs::kDynAuto), bandName + " Auto Threshold", true));
        layout.add (std::make_unique<juce::AudioParameterChoice> (id (ParamIDs::kDynTrigger), bandName + " Trigger",
                                                                  juce::StringArray { "Band", "Free" }, 0));
        layout.add (std::make_unique<juce::AudioParameterFloat> (id (ParamIDs::kDynLow), bandName + " Trigger Low", frequencies, 200.0f, rounded (0, "Hz")));
        layout.add (std::make_unique<juce::AudioParameterFloat> (id (ParamIDs::kDynHigh), bandName + " Trigger High", frequencies, 5000.0f, rounded (0, "Hz")));
    }

    // Scales the gains and dynamic ranges of all bands
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::kGainScale, 2 }, "Gain Scale",
        juce::NormalisableRange<float> (0.0f, 200.0f, 0.1f), 100.0f));

    // Bells tighten as their gain grows
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kGainQ, 2 }, "Gain-Q Interaction", false));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::kPanMode, 2 }, "Pan Mode",
        juce::StringArray { "Left/Right", "Mid/Side" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::kPluginBypass, 2 }, "Bypass", false));

    return layout;
}

} // namespace ParameterLayout
