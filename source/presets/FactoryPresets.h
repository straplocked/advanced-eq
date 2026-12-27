/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pfs_core/pfs_core.h>

/** The presets that come with the plugin. */
namespace FactoryPresets
{
    std::vector<pfs::Preset> getAll();
}
