/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "PhaseFirEngine.h"

/**
 * Natural phase EQ: FIR kernels with the magnitude and the phase of the
 * analog filters, up to the top of the spectrum, for a delay of
 * PhaseFirEngine::kNaturalLatency samples.
 */
class NaturalPhaseEngine : public PhaseFirEngine
{
public:
    NaturalPhaseEngine() : PhaseFirEngine (Phase::Natural) {}
};
