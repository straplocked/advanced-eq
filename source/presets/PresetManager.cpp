/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "PresetManager.h"
#include "FactoryPresets.h"
#include "StateMigration.h"
#include "../parameters/ParameterIDs.h"

static pfs::PresetLibrary::Info makeInfo()
{
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    folder = folder.getChildFile ("Application Support");
   #endif
    return { "Advanced EQ", "AdvancedEQ", folder.getChildFile ("Advanced EQ").getChildFile ("User Presets"),
             "stateVersion", StateMigration::currentVersion };
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& state)
    : pfs::PresetLibrary (state, makeInfo(), FactoryPresets::getAll())
{
}

bool PresetManager::isGlobal (const juce::String& id) const
{
    for (const auto* global : { ParamIDs::kOversample, ParamIDs::kAnalyzerOn, ParamIDs::kAnalyzerPre, ParamIDs::kAnalyzerRes,
                                ParamIDs::kAnalyzerSpd, ParamIDs::kMidiProgramChange, ParamIDs::kPluginBypass })
        if (id == global)
            return true;
    return false;
}

/** The phase mode changes the delay, so a preset only sets it when it says so. */
bool PresetManager::keepsUnlessNamed (const juce::String& id) const
{
    return id == ParamIDs::kProcessMode || id == ParamIDs::kLinearPhaseQuality;
}

void PresetManager::upgrade (juce::ValueTree& state) const { StateMigration::upgrade (state); }
