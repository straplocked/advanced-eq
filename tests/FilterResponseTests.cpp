/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Filter-shape correctness tests. Reference behaviour follows the analog
 * prototypes (RBJ cookbook / Simper SVF papers) and FabFilter Pro-Q
 * conventions: shelf frequency = half-gain point, band pass = 0 dB peak,
 * tilt shelf = +/- half gain either side of the pivot.
 */

#include "TestHelpers.h"
#include "dsp/CascadedFilter.h"
#include <juce_core/juce_core.h>

namespace
{
    constexpr double kSR = 48000.0;

    struct FilterFixture
    {
        CascadedFilter f;
        FilterFixture (FilterType t, double freq, double q, double gain, int slope = 12)
        {
            f.prepare (kSR);
            f.setParameters (t, freq, q, gain, slope);
        }
        double magDb (double hz) const { return f.getMagnitudeAtFrequency (hz); }
    };
}

class FilterResponseTests : public juce::UnitTest
{
public:
    FilterResponseTests() : juce::UnitTest ("Filter responses", "AdvancedEQ") {}

    void runTest() override
    {
        beginTest ("Bell: full gain at centre, unity far away");
        {
            FilterFixture b (FilterType::Bell, 1000.0, 1.0, 9.0);
            expectWithinAbsoluteError (b.magDb (1000.0), 9.0, 0.05);
            expectWithinAbsoluteError (b.magDb (20.0), 0.0, 0.1);
            expectWithinAbsoluteError (b.magDb (20000.0), 0.0, 0.3);
        }

        beginTest ("Low shelf: half gain at the corner frequency");
        for (double g : { -12.0, 6.0, 12.0 })
        {
            FilterFixture s (FilterType::LowShelf, 1000.0, 0.7071, g);
            expectWithinAbsoluteError (s.magDb (1000.0), g * 0.5, 0.25);
            expectWithinAbsoluteError (s.magDb (15.0), g, 0.2);
            expectWithinAbsoluteError (s.magDb (18000.0), 0.0, 0.2);
        }

        beginTest ("High shelf: half gain at the corner frequency");
        for (double g : { -12.0, 6.0, 12.0 })
        {
            FilterFixture s (FilterType::HighShelf, 1000.0, 0.7071, g);
            expectWithinAbsoluteError (s.magDb (1000.0), g * 0.5, 0.25);
            expectWithinAbsoluteError (s.magDb (15.0), 0.0, 0.2);
            expectWithinAbsoluteError (s.magDb (16000.0), g, 0.4);
        }

        beginTest ("First-order (6 dB/oct) shelves: half gain at the corner");
        {
            FilterFixture lo (FilterType::LowShelf, 1000.0, 0.7071, 12.0, 6);
            FilterFixture hi (FilterType::HighShelf, 1000.0, 0.7071, 12.0, 6);
            expectWithinAbsoluteError (lo.magDb (1000.0), 6.0, 0.3);
            expectWithinAbsoluteError (hi.magDb (1000.0), 6.0, 0.3);
            expectWithinAbsoluteError (lo.magDb (10.0), 12.0, 0.3);
        }

        beginTest ("Band pass: 0 dB peak regardless of Q");
        for (double q : { 0.5, 1.0, 4.0, 10.0 })
        {
            FilterFixture bp (FilterType::BandPass, 2000.0, q, 0.0);
            expectWithinAbsoluteError (bp.magDb (2000.0), 0.0, 0.05);
        }

        beginTest ("Tilt shelf: -/+ half gain either side, 0 dB at the pivot");
        {
            FilterFixture t (FilterType::TiltShelf, 1000.0, 0.7071, 12.0);
            expectWithinAbsoluteError (t.magDb (1000.0), 0.0, 0.25);
            expectWithinAbsoluteError (t.magDb (15.0), -6.0, 0.3);
            expectWithinAbsoluteError (t.magDb (16000.0), 6.0, 0.4);
        }

        beginTest ("Flat tilt: 0 dB at pivot, monotonic, opposite-sign ends");
        {
            FilterFixture t (FilterType::FlatTilt, 1000.0, 0.7071, 6.0);
            expectWithinAbsoluteError (t.magDb (1000.0), 0.0, 0.3);
            expect (t.magDb (50.0) < -1.0);
            expect (t.magDb (15000.0) > 1.0);
            double prev = -1e9;
            bool monotonic = true;
            for (double hz = 20.0; hz < 20000.0; hz *= 1.2)
            {
                auto m = t.magDb (hz);
                monotonic = monotonic && (m >= prev - 1e-6);
                prev = m;
            }
            expect (monotonic, "flat tilt should rise monotonically");
        }

        beginTest ("High pass slopes: -3 dB at cutoff, correct stopband");
        for (int slope : { 12, 24, 48 })
        {
            FilterFixture hp (FilterType::HighPass, 1000.0, 0.7071, 0.0, slope);
            expectWithinAbsoluteError (hp.magDb (1000.0), -3.01, 0.1);
            // one octave below: about -slope dB (asymptotically)
            expect (hp.magDb (250.0) < -(double) slope * 2.0 + 3.0);
        }

        beginTest ("Audio path matches the displayed response for every type");
        {
            const FilterType types[] = { FilterType::Bell, FilterType::LowShelf, FilterType::HighShelf,
                                         FilterType::HighPass, FilterType::LowPass, FilterType::Notch,
                                         FilterType::BandPass, FilterType::TiltShelf, FilterType::FlatTilt,
                                         FilterType::AllPass };
            for (auto t : types)
            {
                FilterFixture fx (t, 1000.0, 0.7071, 6.0);
                for (double hz : { 100.0, 1000.0, 5000.0 })
                {
                    if (t == FilterType::Notch && hz == 1000.0)
                        continue;
                    // Re-apply parameters every sample like the smoothing path does
                    auto measured = TestHelpers::measureSineGainDb ([&] (float x)
                    {
                        fx.f.setParameters (t, 1000.0, 0.7071, 6.0, 12);
                        return fx.f.processSample (x);
                    }, hz, kSR);
                    expectWithinAbsoluteError (measured, fx.magDb (hz), 0.2,
                                               "type " + juce::String ((int) t) + " @ " + juce::String (hz));
                }
            }
        }

        beginTest ("Switching away from Flat Tilt restores a second-order bell");
        {
            FilterFixture fx (FilterType::FlatTilt, 1000.0, 1.0, 6.0);
            fx.f.setParameters (FilterType::Bell, 1000.0, 1.0, 6.0, 12);
            expectWithinAbsoluteError (fx.magDb (1000.0), 6.0, 0.05);
            auto measured = TestHelpers::measureSineGainDb ([&] (float x) { return fx.f.processSample (x); }, 1000.0, kSR);
            expectWithinAbsoluteError (measured, 6.0, 0.1);
        }
    }
};

static FilterResponseTests filterResponseTests;
