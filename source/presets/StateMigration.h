/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_data_structures/juce_data_structures.h>

/**
 * Brings the parameters of older sessions and presets up to date, with the
 * sound they had.
 *
 * Version 1 (no version number): the slope was a menu index that only cuts
 * and shelves used, cuts ignored their Q, thresholds were always manual and
 * spectral bands had a threshold, range and ratio of their own.
 */
namespace StateMigration
{
    constexpr int currentVersion = 2;

    /** Marks a tree of parameters as written by this version. */
    void stamp (juce::ValueTree& state);

    void upgrade (juce::ValueTree& state);
}
