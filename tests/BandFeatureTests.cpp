/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Slopes, automatic and free triggers, spectral bands, gain scale, band
 * bypass, editing whole bands, and sessions from version 1.
 */

#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"
#include "presets/StateMigration.h"
#include "ui/components/GraphGestures.h"
#include "TestHelpers.h"
#include <functional>
#include <juce_core/juce_core.h>

namespace
{
    constexpr double kRate = 48000.0;
    constexpr int kBlock = 480;

    struct Eq
    {
        AdvancedEQProcessor p;
        juce::int64 time = 0;

        Eq() { p.setNonRealtime (true); }

        void set (const juce::String& id, float value)
        {
            auto* param = p.getAPVTS().getParameter (id);
            jassert (param != nullptr);
            param->setValueNotifyingHost (param->convertTo0to1 (value));
        }
        void set (int band, const char* suffix, float value) { set (ParamIDs::bandParam (band, suffix), value); }
        float get (int band, const char* suffix) { return p.getAPVTS().getRawParameterValue (ParamIDs::bandParam (band, suffix))->load(); }

        void band (int index, FilterType type, float hz, float gain, float q = 1.0f)
        {
            set (index, ParamIDs::kActive, 1.0f);
            set (index, ParamIDs::kType, (float) (int) type);
            set (index, ParamIDs::kFrequency, hz);
            set (index, ParamIDs::kGain, gain);
            set (index, ParamIDs::kQ, q);
        }
        void dynamics (int index, float range)
        {
            set (index, ParamIDs::kDynEnabled, 1.0f);
            set (index, ParamIDs::kDynRange, range);
        }
        void prepare() { p.prepareToPlay (kRate, kBlock); }

        /** Runs `signal` through the plugin and returns the last half second of the output. */
        std::vector<float> run (double seconds, const std::function<double (double)>& signal)
        {
            juce::AudioBuffer<float> b (2, kBlock);
            juce::MidiBuffer midi;
            std::vector<float> out;
            const int blocks = (int) (seconds * kRate / kBlock);
            for (int k = 0; k < blocks; ++k)
            {
                for (int i = 0; i < kBlock; ++i)
                {
                    const auto x = (float) signal ((double) time++ / kRate);
                    b.setSample (0, i, x);
                    b.setSample (1, i, x);
                }
                p.processBlock (b, midi);
                if (k >= blocks - 50)
                    out.insert (out.end(), b.getReadPointer (0), b.getReadPointer (0) + kBlock);
            }
            return out;
        }
    };

    double sine (double t, double hz) { return std::sin (2.0 * TestHelpers::kPi * hz * t); }

    /** Amplitude of one frequency, in dB. */
    double toneDb (const std::vector<float>& x, double hz)
    {
        std::complex<double> sum;
        double norm = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * TestHelpers::kPi * (double) i / (double) x.size());
            sum += w * (double) x[i] * std::polar (1.0, -2.0 * TestHelpers::kPi * hz * (double) i / kRate);
            norm += w;
        }
        return 20.0 * std::log10 (std::max (1.0e-10, 2.0 * std::abs (sum) / norm));
    }
}

class SlopeTests : public juce::UnitTest
{
public:
    SlopeTests() : juce::UnitTest ("Slopes", "AdvancedEQ") {}

    void runTest() override
    {
        auto make = [] (FilterType type, double hz, double gain, double slope)
        {
            CascadedFilter f;
            f.prepare (kRate);
            f.setParameters (type, hz, 1.0, gain, slope);
            return f;
        };

        beginTest ("Cuts fall at the slope that was asked for, whole numbers or not");
        for (double slope : { 3.0, 6.0, 10.5, 12.0, 15.0, 18.0, 24.0, 40.0, 48.0 })
            for (auto type : { FilterType::HighPass, FilterType::LowPass })
            {
                const auto f = make (type, 1000.0, 0.0, slope);
                const bool high = type == FilterType::HighPass;
                const double near = f.getMagnitudeAtFrequency (high ? 200.0 : 3000.0);
                const double far = f.getMagnitudeAtFrequency (high ? 100.0 : 6000.0);
                expectWithinAbsoluteError (near - far, slope, juce::jmax (0.4, 0.05 * slope), juce::String (slope) + " dB/oct");
            }

        beginTest ("0 dB/oct is flat");
        expectWithinAbsoluteError (make (FilterType::HighPass, 1000.0, 0.0, 0.0).getMagnitudeAtFrequency (50.0), 0.0, 0.01);

        beginTest ("Brickwall: next to nothing just past the cutoff");
        expect (make (FilterType::LowPass, 1000.0, 0.0, Slope::kBrickwall).getMagnitudeAtFrequency (1200.0) < -80.0);
        expectWithinAbsoluteError (make (FilterType::LowPass, 1000.0, 0.0, Slope::kBrickwall).getMagnitudeAtFrequency (900.0), 0.0, 1.0);

        beginTest ("Steeper bells and shelves keep their gain and get steeper sides");
        for (double slope : { 24.0, 30.0, 48.0, 96.0 })
        {
            const auto bell = make (FilterType::Bell, 1000.0, 12.0, slope);
            expectWithinAbsoluteError (bell.getMagnitudeAtFrequency (1000.0), 12.0, 0.1);
            expect (bell.getMagnitudeAtFrequency (4000.0) < make (FilterType::Bell, 1000.0, 12.0, 12.0).getMagnitudeAtFrequency (4000.0));
            const auto shelf = make (FilterType::HighShelf, 1000.0, 12.0, slope);
            expectWithinAbsoluteError (shelf.getMagnitudeAtFrequency (15000.0), 12.0, 0.3);
            expectWithinAbsoluteError (shelf.getMagnitudeAtFrequency (50.0), 0.0, 0.3);
        }

        beginTest ("The sound matches the curve at every slope");
        for (auto type : { FilterType::Bell, FilterType::LowShelf, FilterType::HighShelf, FilterType::HighPass, FilterType::LowPass,
                           FilterType::Notch, FilterType::BandPass, FilterType::TiltShelf })
            for (double slope : { 15.0, 36.0, 96.0 })
                for (double hz : { 700.0, 1300.0 })
                {
                    auto f = make (type, 1000.0, 9.0, slope);
                    const double curve = f.getMagnitudeAtFrequency (hz);
                    if (curve > -60.0)
                        expectWithinAbsoluteError (TestHelpers::measureSineGainDb ([&] (float x) { return f.processSample (x); }, hz, kRate),
                                                   curve, 0.1, juce::String ((int) type) + " at " + juce::String (slope));
                }

        beginTest ("Slopes as text");
        for (double slope : { 6.0, 15.5, 96.0, Slope::kBrickwall })
            expectWithinAbsoluteError (ParamIDs::slopeFromText (ParamIDs::slopeToText (slope)), slope, 0.06);
    }
};

static SlopeTests slopeTests;

class BandDynamicsTests : public juce::UnitTest
{
public:
    BandDynamicsTests() : juce::UnitTest ("Band dynamics", "AdvancedEQ") {}

    void runTest() override
    {
        auto change = [] (Eq& eq) { return eq.p.getProcessingChain().getBand (0)->getCurrentDynamicGainReduction(); };

        beginTest ("Automatic threshold: half the range at the usual level, whatever that level is");
        for (double level : { 0.5, 0.005 })
        {
            Eq eq;
            eq.band (0, FilterType::Bell, 1000.0f, 0.0f);
            eq.dynamics (0, -12.0f);
            eq.prepare();
            eq.run (2.0, [&] (double t) { return level * sine (t, 1000.0); });
            expectWithinAbsoluteError (change (eq), -6.0f, 1.0f, "level " + juce::String (level));
            eq.run (0.2, [&] (double t) { return 1.9 * level * sine (t, 1000.0); });
            expect (change (eq) < -8.0f, "louder: " + juce::String (change (eq)));
            eq.run (0.5, [&] (double t) { return 0.3 * level * sine (t, 1000.0); });
            expect (change (eq) > -4.0f, "softer: " + juce::String (change (eq)));
        }

        beginTest ("Hosts show rounded values");
        {
            Eq eq;
            eq.set (0, ParamIDs::kFrequency, 3199.99927f);
            eq.set (0, ParamIDs::kQ, 1.2f);
            auto text = [&] (const char* suffix) { return eq.p.getAPVTS().getParameter (ParamIDs::bandParam (0, suffix))->getCurrentValueAsText(); };
            expectEquals (text (ParamIDs::kFrequency), juce::String ("3200"));
            expectEquals (text (ParamIDs::kQ), juce::String ("1.20"));
        }

        beginTest ("Free trigger: a band listens to the range it was given");
        for (bool free : { false, true })
        {
            Eq eq;
            eq.band (0, FilterType::Bell, 5000.0f, 0.0f, 2.0f);
            eq.dynamics (0, -12.0f);
            eq.set (0, ParamIDs::kDynAuto, 0.0f);
            eq.set (0, ParamIDs::kDynThresh, -40.0f);
            eq.set (0, ParamIDs::kDynTrigger, free ? 1.0f : 0.0f);
            eq.set (0, ParamIDs::kDynLow, 60.0f);
            eq.set (0, ParamIDs::kDynHigh, 200.0f);
            eq.prepare();
            eq.run (0.5, [] (double t) { return 0.5 * sine (t, 100.0); });
            if (free)
                expectWithinAbsoluteError (change (eq), -12.0f, 0.5f);
            else
                expect (change (eq) > -1.0f, "band trigger: " + juce::String (change (eq)));

            if (free)
            {
                beginTest ("Listening to the trigger");
                eq.p.setTriggerAudition (0);
                const auto out = eq.run (1.0, [] (double t) { return 0.25 * sine (t, 100.0) + 0.25 * sine (t, 5000.0); });
                expectWithinAbsoluteError (toneDb (out, 100.0), -12.0, 1.5);
                expect (toneDb (out, 5000.0) < -40.0);
                eq.p.setTriggerAudition (-1);
                expectWithinAbsoluteError (toneDb (eq.run (1.0, [] (double t) { return 0.25 * sine (t, 3000.0); }), 3000.0), -13.0, 1.5);
            }
        }

        for (int resolution : { 0, 1, 2 })
        {
            beginTest ("Spectral band turns down what sticks out and leaves the rest, resolution " + juce::String (resolution));
            Eq eq;
            eq.set (ParamIDs::kLinearPhaseQuality, (float) resolution);
            eq.band (0, FilterType::Bell, 2000.0f, 0.0f, 0.5f);
            eq.dynamics (0, -12.0f);
            eq.set (0, ParamIDs::kSpectralOn, 1.0f);
            eq.prepare();
            // Even partials with a whistle on top
            auto signal = [] (double t)
            {
                double x = 0.25 * sine (t, 2300.0);
                for (double hz = 500.0; hz < 9000.0; hz *= 1.12)
                    x += 0.01 * sine (t, hz);
                return x;
            };
            const auto out = eq.run (2.0, signal);
            expect (toneDb (out, 2300.0) < -20.0, "whistle, from -12 to " + juce::String (toneDb (out, 2300.0)));
            const double quiet = 500.0 * std::pow (1.12, 5);
            expectWithinAbsoluteError (toneDb (out, quiet), -40.0, 1.5, "a partial away from it");
        }

        beginTest ("Gain scale: 0 % is flat, 200 % doubles, dynamics included");
        for (float scale : { 0.0f, 100.0f, 200.0f })
        {
            Eq eq;
            eq.band (0, FilterType::Bell, 1000.0f, 6.0f);
            eq.set (ParamIDs::kGainScale, scale);
            eq.prepare();
            const auto out = eq.run (1.0, [] (double t) { return 0.1 * sine (t, 1000.0); });
            expectWithinAbsoluteError (toneDb (out, 1000.0), -20.0 + 6.0 * scale / 100.0, 0.1);
        }

        beginTest ("A bypassed band does nothing and keeps its settings");
        {
            Eq eq;
            eq.band (0, FilterType::Bell, 1000.0f, 6.0f);
            eq.set (0, ParamIDs::kBypass, 1.0f);
            eq.prepare();
            expectWithinAbsoluteError (toneDb (eq.run (1.0, [] (double t) { return 0.1 * sine (t, 1000.0); }), 1000.0), -20.0, 0.01);
            expectWithinAbsoluteError (eq.get (0, ParamIDs::kGain), 6.0f, 0.01f);
            expectEquals (eq.p.getBandEditor().findFree(), 1, "still in use");
        }

        beginTest ("Solo of a cut plays what it removes");
        {
            Eq eq;
            eq.band (0, FilterType::HighPass, 1000.0f, 0.0f);
            eq.prepare();
            eq.p.setSoloBand (0);
            const auto out = eq.run (1.0, [] (double t) { return 0.1 * sine (t, 100.0) + 0.1 * sine (t, 8000.0); });
            expectWithinAbsoluteError (toneDb (out, 100.0), -20.0, 0.5);
            expect (toneDb (out, 8000.0) < -50.0);
        }
    }
};

static BandDynamicsTests bandDynamicsTests;

class NaturalPhaseTests : public juce::UnitTest
{
public:
    NaturalPhaseTests() : juce::UnitTest ("Natural phase", "AdvancedEQ") {}

    void runTest() override
    {
        beginTest ("Follows the analog filter in level and phase, with hardly any pre-ringing");
        struct Case { FilterType type; float hz, gain, q; };
        for (auto c : { Case { FilterType::Bell, 100.0f, 12.0f, 2.0f }, Case { FilterType::Bell, 10000.0f, 12.0f, 1.0f },
                        Case { FilterType::HighShelf, 8000.0f, -9.0f, 1.0f }, Case { FilterType::LowPass, 9000.0f, 0.0f, 1.0f } })
        {
            const auto name = juce::String ((int) c.type) + " at " + juce::String (c.hz);
            Eq eq;
            eq.set (ParamIDs::kProcessMode, 1.0f);
            eq.band (0, c.type, c.hz, c.gain, c.q);
            eq.prepare();
            const int latency = eq.p.getLatencySamples();

            std::vector<float> impulse;
            juce::AudioBuffer<float> b (2, kBlock);
            juce::MidiBuffer midi;
            for (int k = 0; k < 40; ++k)
            {
                b.clear();
                if (k == 0)
                    b.setSample (0, 0, 1.0f);
                eq.p.processBlock (b, midi);
                impulse.insert (impulse.end(), b.getReadPointer (0), b.getReadPointer (0) + kBlock);
            }

            CascadedFilter analog;
            analog.prepare (kRate);
            analog.setParameters (c.type, c.hz, c.q, c.gain, 12.0);
            double worst = 0.0, worstHz = 0.0;
            for (double hz = 30.0; hz < 15000.0; hz *= 1.15)
            {
                std::complex<double> sum;
                for (size_t i = 0; i < impulse.size(); ++i)
                    sum += (double) impulse[i] * std::polar (1.0, -2.0 * TestHelpers::kPi * hz * ((double) i - latency) / kRate);
                const double error = std::abs (sum - analog.getAnalogResponse (hz)) / juce::jmax (0.5, std::abs (analog.getAnalogResponse (hz)));
                if (error > worst) { worst = error; worstHz = hz; }
            }
            double before = 0.0, all = 0.0;
            for (size_t i = 0; i < impulse.size(); ++i)
            {
                all += (double) impulse[i] * impulse[i];
                if ((int) i < latency - 24)     // half a millisecond
                    before += (double) impulse[i] * impulse[i];
            }
            const double preDb = 10.0 * std::log10 (juce::jmax (1.0e-12, before / all));
            logMessage ("  " + name + ": worst error " + juce::String (100.0 * worst, 2) + " % at " + juce::String (worstHz, 0)
                        + " Hz, before the impulse " + juce::String (preDb, 1) + " dB");
            expect (worst < 0.03, name + ": " + juce::String (100.0 * worst, 2) + " % off at " + juce::String (worstHz) + " Hz");
            expect (preDb < -50.0, name + ": pre-ringing " + juce::String (preDb, 1) + " dB");
        }
    }
};

static NaturalPhaseTests naturalPhaseTests;

class BandEditingTests : public juce::UnitTest
{
public:
    BandEditingTests() : juce::UnitTest ("Band editing", "AdvancedEQ") {}

    void runTest() override
    {
        beginTest ("Splitting a band gives two with the same settings");
        {
            Eq eq;
            auto& edit = eq.p.getBandEditor();
            eq.band (0, FilterType::HighShelf, 3000.0f, 4.0f, 0.7f);
            expectEquals (edit.split (0, StereoPlacement::Left, StereoPlacement::Right), 1);
            expectEquals ((int) eq.get (0, ParamIDs::kStereo), (int) StereoPlacement::Left);
            expectEquals ((int) eq.get (1, ParamIDs::kStereo), (int) StereoPlacement::Right);
            for (auto* s : { ParamIDs::kActive, ParamIDs::kType, ParamIDs::kFrequency, ParamIDs::kGain, ParamIDs::kQ })
                expectEquals (eq.get (1, s), eq.get (0, s), s);
        }

        beginTest ("Copy and paste of several bands, also into another EQ");
        {
            Eq a, b;
            a.band (0, FilterType::Bell, 200.0f, 3.0f, 2.0f);
            a.band (2, FilterType::LowPass, 9000.0f, 0.0f);
            a.set (2, ParamIDs::kSlope, 30.0f);
            a.dynamics (0, -7.0f);
            const auto text = a.p.getBandEditor().toText ({ 0, 2 });
            expect (BandEditor::isBandText (text) && ! BandEditor::isBandText ("hello"));

            b.band (0, FilterType::Bell, 50.0f, 1.0f);
            const auto added = b.p.getBandEditor().addFromText (text);
            expectEquals ((int) added.size(), 2);
            for (int k = 0; k < 2; ++k)
                for (auto* s : BandEditor::allSuffixes())
                    expectWithinAbsoluteError (b.get (added[(size_t) k], s), a.get (2 * k, s), 0.001f, s);
            expectWithinAbsoluteError (b.get (0, ParamIDs::kFrequency), 50.0f, 0.01f);
            expect (b.p.getBandEditor().addFromText ("AdvancedEQ_Bands_v2:{broken").empty());
        }

        beginTest ("The wheel steps through the slopes and stops at the ends");
        {
            Eq eq;
            auto& edit = eq.p.getBandEditor();
            eq.band (0, FilterType::HighPass, 100.0f, 0.0f);
            edit.stepSlope (0, 1);
            expectWithinAbsoluteError (eq.get (0, ParamIDs::kSlope), 18.0f, 0.01f);
            for (int i = 0; i < 20; ++i)
                edit.stepSlope (0, 1);
            expect (Slope::isBrickwall (eq.get (0, ParamIDs::kSlope)));
            eq.set (0, ParamIDs::kType, (float) (int) FilterType::Bell);
            for (int i = 0; i < 20; ++i)
                edit.stepSlope (0, -1);
            expectWithinAbsoluteError (eq.get (0, ParamIDs::kSlope), 12.0f, 0.01f);
        }

        beginTest ("Zoom keeps the frequency under the mouse, and stays inside the graph");
        {
            const GraphGestures::View all;
            const auto in = all.zoomed (0.5f, 0.3f);
            expectWithinAbsoluteError (in.fromScreen (0.3f), 0.3f, 1.0e-5f);
            expectWithinAbsoluteError (in.toScreen (in.fromScreen (0.8f)), 0.8f, 1.0e-5f);
            expect (in.moved (100.0f).start >= 0.0f && in.moved (-100.0f).start <= 1.0f - in.span + 1.0e-5f);
            expect (! in.zoomed (100.0f, 0.9f).isZoomed());
        }

        beginTest ("Sessions from version 1 keep their sound");
        {
            juce::ValueTree old ("Parameters");
            auto add = [&] (int band, const char* suffix, double value)
            {
                juce::ValueTree param ("PARAM");
                param.setProperty ("id", ParamIDs::bandParam (band, suffix), nullptr);
                param.setProperty ("value", value, nullptr);
                old.appendChild (param, nullptr);
            };
            auto read = [&] (int band, const char* suffix)
            {
                return (double) old.getChildWithProperty ("id", ParamIDs::bandParam (band, suffix)).getProperty ("value", -999.0);
            };
            add (0, ParamIDs::kType, (int) FilterType::HighPass);
            add (0, ParamIDs::kQ, 4.0);
            add (0, "slope", 3);
            add (1, ParamIDs::kType, (int) FilterType::Bell);
            add (1, ParamIDs::kQ, 4.0);
            add (1, "slope", 6);
            add (1, ParamIDs::kDynEnabled, 1);
            add (2, ParamIDs::kSpectralOn, 1);
            add (2, "spectral_range", -9.0);
            StateMigration::upgrade (old);

            expectEquals (read (0, ParamIDs::kSlope), 24.0);
            expectEquals (read (0, ParamIDs::kQ), 1.0, "cuts had no resonance");
            expectEquals (read (1, ParamIDs::kSlope), 12.0, "bells had no slope");
            expectEquals (read (1, ParamIDs::kQ), 4.0);
            expectEquals (read (1, ParamIDs::kDynAuto), 0.0, "thresholds were set by hand");
            expectEquals (read (2, ParamIDs::kDynEnabled), 1.0);
            expectEquals (read (2, ParamIDs::kDynRange), -9.0);
            expect (! old.getChildWithProperty ("id", ParamIDs::bandParam (0, "slope")).isValid());

            const auto once = old.createCopy();
            StateMigration::upgrade (old);
            expect (old.isEquivalentTo (once), "only once");
        }

        beginTest ("Every factory preset loads with the slope it names");
        {
            Eq eq;
            auto& presets = eq.p.getPresetManager();
            for (int i = 0; i < (int) presets.getAllPresets().size(); ++i)
            {
                presets.applyPreset (i);
                for (int band = 0; band < Constants::kMaxBands; ++band)
                    if (eq.p.getBandEditor().isUsed (band))
                    {
                        const auto type = eq.p.getBandEditor().getType (band);
                        const double slope = eq.get (band, ParamIDs::kSlope);
                        expect (slope >= 6.0 && std::abs (Slope::clampFor (type, slope) - slope) < 0.01,
                                "preset " + juce::String (i) + " band " + juce::String (band) + ": " + juce::String (slope));
                    }
            }
        }
    }
};

static BandEditingTests bandEditingTests;
