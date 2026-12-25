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
 * @file ParameterLayout.h
 * @brief APVTS parameter layout factory for the entire plugin.
 */

#include <juce_audio_processors/juce_audio_processors.h>

/**
 * @brief Namespace providing the factory function that builds the complete APVTS parameter layout.
 *
 * 21 parameters for each of the 24 bands, plus the global ones. New
 * parameters go at the end, so that hosts that count keep their automation.
 */
namespace ParameterLayout
{
    /**
     * @brief Creates the complete parameter layout for AudioProcessorValueTreeState construction.
     *
     * Builds all parameters with appropriate ranges, defaults, and string-from-value functions.
     *
     * @return Complete parameter layout ready to be passed to the APVTS constructor.
     */
    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
}
