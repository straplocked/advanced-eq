/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * High-frequency accuracy ("decramping") of bells and shelves in zero
 * latency mode: the digital response must follow the analog prototype up
 * to 20 kHz instead of being squeezed towards Nyquist by the bilinear
 * transform.
 */

#include "TestHelpers.h"
#include "dsp/SVFFilter.h"
#include "dsp/CascadedFilter.h"
#include <juce_core/juce_core.h>

namespace
{
    /** What the old (bilinear, prewarped at the pole frequency) design gave:
        the analog prototype read at the warped frequency. */
    struct Proto
    {
        double n0, n1, n2, k, wp;
        double magDb (double w, bool bilinear) const
        {
            const double x = bilinear ? std::tan (0.5 * w) / std::tan (0.5 * wp) : w / wp;
            const double nr = n0 - n2 * x * x, ni = n1 * x, dr = 1.0 - x * x, di = k * x;
            return 10.0 * std::log10 ((nr * nr + ni * ni) / (dr * dr + di * di));
        }
    };

    Proto protoFor (FilterType t, double f, double q, double gainDb, double sr)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = 2.0 * TestHelpers::kPi * f / sr;
        switch (t)
        {
            case FilterType::Bell:      { const double k = 1.0 / (q * A); return { 1.0, k * A * A, 1.0, k, w }; }
            case FilterType::LowShelf:  return { A * A, A / q, 1.0, 1.0 / q, w / std::sqrt (A) };
            case FilterType::HighShelf: return { 1.0, A / q, A * A, 1.0 / q, w * std::sqrt (A) };
            default:                    return { 1.0 / A, 1.0 / q, A, 1.0 / q, w * std::sqrt (A) };
        }
    }
}

class DecrampTests : public juce::UnitTest
{
public:
    DecrampTests() : juce::UnitTest ("Decramping", "AdvancedEQ") {}

    void runTest() override
    {
        struct TypeCase { FilterType type; const char* name; std::vector<double> freqs; std::vector<double> qs; };
        const TypeCase cases[] = {
            { FilterType::Bell,      "Bell",       { 1000.0, 5000.0, 10000.0, 15000.0, 18000.0 }, { 0.5, 1.0, 3.0, 8.0 } },
            { FilterType::LowShelf,  "Low shelf",  { 1000.0, 4000.0, 8000.0, 12000.0, 16000.0 }, { 0.5, 0.7071, 1.5 } },
            { FilterType::HighShelf, "High shelf", { 1000.0, 4000.0, 8000.0, 12000.0, 16000.0 }, { 0.5, 0.7071, 1.5 } },
            { FilterType::TiltShelf, "Tilt shelf", { 1000.0, 4000.0, 8000.0, 12000.0 },          { 0.5, 0.7071 } },
        };

        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            for (const auto& tc : cases)
            {
                beginTest (juce::String (tc.name) + " follows the analog prototype to 20 kHz at "
                           + juce::String (sr / 1000.0, 1) + " kHz");

                double worstNew = 0.0, worstOld = 0.0;
                juce::String where;

                for (double f : tc.freqs)
                    for (double q : tc.qs)
                        for (double gain : { -12.0, -6.0, 6.0, 12.0 })
                        {
                            SVFFilter svf;
                            svf.prepare (sr);
                            svf.setParameters (tc.type, f, q, gain);
                            const auto proto = protoFor (tc.type, f, q, gain, sr);

                            for (int i = 0; i <= 200; ++i)
                            {
                                const double hz = 20.0 * std::pow (1000.0, i / 200.0);   // 20 Hz .. 20 kHz
                                if (hz >= sr * 0.5)
                                    break;
                                const double w = 2.0 * TestHelpers::kPi * hz / sr;
                                const double analog = proto.magDb (w, false);
                                const double errNew = std::abs (svf.getMagnitudeAtFrequency (hz) - analog);
                                const double errOld = std::abs (proto.magDb (w, true) - analog);
                                // The test's analog model must be the filter's own prototype
                                expectWithinAbsoluteError (svf.getAnalogMagnitudeDb (hz), analog, 1.0e-6);
                                worstOld = std::max (worstOld, errOld);
                                if (errNew > worstNew)
                                {
                                    worstNew = errNew;
                                    where = juce::String (f) + " Hz Q " + juce::String (q) + " " + juce::String (gain)
                                            + " dB @ " + juce::String (hz, 0) + " Hz";
                                }
                            }
                        }

                logMessage ("  worst |digital - analog|: bilinear (before) " + juce::String (worstOld, 2)
                            + " dB, matched (now) " + juce::String (worstNew, 2) + " dB (" + where + ")");
                expect (worstNew < 1.0, "worst error " + juce::String (worstNew, 3) + " dB at " + where);
                expect (worstNew < worstOld, "decramping must improve on the bilinear design");
            }
        }

        beginTest ("Decramped bell: exact gain at the centre, unity at DC; audio path matches the curve");
        {
            constexpr double sr = 48000.0;
            for (double f : { 8000.0, 15000.0, 20000.0 })
            {
                CascadedFilter c;
                c.prepare (sr);
                c.setParameters (FilterType::Bell, f, 2.0, 12.0, 12);
                expectWithinAbsoluteError (c.getMagnitudeAtFrequency (f), 12.0, 0.01);
                expectWithinAbsoluteError (c.getMagnitudeAtFrequency (20.0), 0.0, 0.01);

                const double measured = TestHelpers::measureSineGainDb ([&] (float x) { return c.processSample (x); },
                                                                       f, sr);
                expectWithinAbsoluteError (measured, c.getMagnitudeAtFrequency (f), 0.1);
            }
        }

        beginTest ("Decramped filters stay stable and finite under fast modulation");
        {
            constexpr double sr = 44100.0;
            SVFFilter svf;
            svf.prepare (sr);
            juce::Random rng (1234);
            bool finite = true;
            double peak = 0.0;
            for (int n = 0; n < 200000; ++n)
            {
                if (n % 4 == 0)
                {
                    const auto type = (n / 4000) % 2 == 0 ? FilterType::Bell : FilterType::HighShelf;
                    const double f = 20.0 * std::pow (1100.0, 0.5 + 0.5 * std::sin (n * 0.0007));
                    svf.setParameters (type, f, 0.3 + 5.0 * (0.5 + 0.5 * std::sin (n * 0.0003)),
                                       24.0 * std::sin (n * 0.0011));
                }
                const float y = svf.processSample (rng.nextFloat() * 2.0f - 1.0f);
                finite = finite && std::isfinite (y);
                peak = std::max (peak, (double) std::abs (y));
            }
            expect (finite);
            expect (peak < 100.0, "peak " + juce::String (peak));
        }
    }
};

static DecrampTests decrampTests;
