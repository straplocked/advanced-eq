/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pfs_core/pfs_core.h>

using PresetMetadataEntry = pfs::PresetMetadataEntry;

/** Preset favourites for this plugin (shared pfs::PresetMetadataStore, this plugin's file). */
class PresetMetadataStore : public pfs::PresetMetadataStore
{
public:
    PresetMetadataStore() : pfs::PresetMetadataStore (defaultFile ("AdvancedEQ")) {}
};
