/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "PhaseFirEngine.h"

/**
 * Linear phase EQ: zero-phase FIR kernels (latency = kernel size / 2),
 * one per placement path (see PhaseFirEngine), so Left/Right/Mid/Side bands
 * and surround channels are handled exactly like the zero-latency mode.
 */
class LinearPhaseEngine : public PhaseFirEngine
{
public:
    LinearPhaseEngine() : PhaseFirEngine (Phase::Linear) {}
};
