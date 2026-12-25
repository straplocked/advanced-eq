/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <pfs_core/pfs_core.h>
#include "../LookAndFeel/ColourPalette.h"
#include "HelpTextDatabase.h"

/** Contextual help overlay: the shared pfs::HelpOverlay with this plugin's help text and colours. */
class HelpOverlay : public pfs::HelpOverlay
{
public:
    HelpOverlay() : pfs::HelpOverlay (&HelpText::getHelpText, makeStyle()) {}

private:
    static Style makeStyle()
    {
        Style s;
        s.text       = ColourPalette::textBright();
        s.fillTop    = ColourPalette::controlBar().withAlpha (0.92f);
        s.fillBottom = ColourPalette::panelBottom().withAlpha (0.88f);
        s.bevelLight = ColourPalette::bevelLight();
        s.bevelDark  = ColourPalette::bevelDark();
        s.outline    = ColourPalette::gridLine().withAlpha (0.5f);
        s.skipIDs.add ("curve.display"); // the curve has its own tooltips
        return s;
    }
};
