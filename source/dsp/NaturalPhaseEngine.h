/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "PhaseFirEngine.h"

/**
 * Natural phase EQ: minimum-phase FIR kernels (no added latency), built per
 * placement group so the result matches the zero-latency path's magnitude
 * *and* phase, including Left/Right/Mid/Side bands and surround channels.
 * Fixed 4096-tap kernels.
 */
class NaturalPhaseEngine : public PhaseFirEngine
{
public:
    NaturalPhaseEngine() : PhaseFirEngine (Phase::Minimum) {}
};
