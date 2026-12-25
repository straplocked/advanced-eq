/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Switches must not click, in every phase mode, and must end up at exactly
 * the sound of a plugin that had the new setting from the start.
 */

#include <pfs_test/pfs_test.h>
#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"

using pfs::test::Host;
using pfs::test::setParam;

class SwitchingTests : public juce::UnitTest
{
public:
    SwitchingTests() : juce::UnitTest ("Switches do not click", "AdvancedEQ") {}

    struct Change
    {
        juce::String name;
        juce::String id;
        float from, to;
        std::function<void (juce::AudioProcessor&)> extra;
    };

    static juce::String band (const char* suffix) { return ParamIDs::bandParam (0, suffix); }

    void runTest() override
    {
        const auto highPass = [] (juce::AudioProcessor& p)
        {
            setParam (p, band (ParamIDs::kType), (float) (int) FilterType::HighPass);
        };
        const auto dynamics = [] (juce::AudioProcessor& p)
        {
            setParam (p, band (ParamIDs::kDynAuto), 0.0f);
            setParam (p, band (ParamIDs::kDynThresh), -40.0f);
            setParam (p, band (ParamIDs::kDynRange), -18.0f);
        };
        const auto spectral = [] (juce::AudioProcessor& p)
        {
            setParam (p, band (ParamIDs::kDynEnabled), 1.0f);
            setParam (p, band (ParamIDs::kDynAuto), 0.0f);
            setParam (p, band (ParamIDs::kDynThresh), -40.0f);
            setParam (p, band (ParamIDs::kDynRange), -18.0f);
            setParam (p, band (ParamIDs::kSpectralOn), 1.0f);
        };

        const std::vector<Change> changes {
            { "band on", band (ParamIDs::kActive), 0, 1, {} },
            { "band off", band (ParamIDs::kActive), 1, 0, {} },
            { "bell to high shelf", band (ParamIDs::kType), (float) (int) FilterType::Bell, (float) (int) FilterType::HighShelf, {} },
            { "bell to low pass", band (ParamIDs::kType), (float) (int) FilterType::Bell, (float) (int) FilterType::LowPass, {} },
            { "steeper slope", band (ParamIDs::kSlope), 12, 72, highPass },
            { "gentler slope", band (ParamIDs::kSlope), 72, 12, highPass },
            { "to brickwall", band (ParamIDs::kSlope), 12, 100, highPass },
            { "steeper bell", band (ParamIDs::kSlope), 12, 36, {} },
            { "band bypass", band (ParamIDs::kBypass), 0, 1, {} },
            { "band back in", band (ParamIDs::kBypass), 1, 0, {} },
            { "gain scale", ParamIDs::kGainScale, 100, 0, {} },
            { "gain-Q interaction", ParamIDs::kGainQ, 0, 1, {} },
            { "spectral resolution", ParamIDs::kLinearPhaseQuality, 0, 2, spectral },
            { "stereo to mid", band (ParamIDs::kStereo), (float) (int) StereoPlacement::Stereo, (float) (int) StereoPlacement::Mid, {} },
            { "side to left", band (ParamIDs::kStereo), (float) (int) StereoPlacement::Side, (float) (int) StereoPlacement::Left, {} },
            { "dynamics on", band (ParamIDs::kDynEnabled), 0, 1, dynamics },
            { "dynamics off", band (ParamIDs::kDynEnabled), 1, 0, dynamics },
            { "spectral on", band (ParamIDs::kSpectralOn), 0, 1, spectral },
            { "spectral off", band (ParamIDs::kSpectralOn), 1, 0, spectral },
            { "spectral band off", band (ParamIDs::kActive), 1, 0, spectral },
            { "to natural phase", ParamIDs::kProcessMode, 0, 1, {} },
            { "to linear phase", ParamIDs::kProcessMode, 0, 2, {} },
            { "linear to zero latency", ParamIDs::kProcessMode, 2, 0, {} },
            { "linear phase quality", ParamIDs::kLinearPhaseQuality, 0, 2, {} },
            { "oversampling 4x", ParamIDs::kOversample, 0, 2, {} },
            { "character", ParamIDs::kAnalogMode, 0, 2, {} },
        };

        for (int mode = 0; mode < 3; ++mode)
        {
            beginTest (juce::String (mode == 0 ? "Zero latency" : mode == 1 ? "Natural phase" : "Linear phase"));
            for (const auto& change : changes)
                if (mode == 0 || change.id != ParamIDs::kProcessMode)
                    check (change, mode);
        }

        beginTest ("Switching back and forth faster than the fades");
        for (const auto& id : { band (ParamIDs::kActive), band (ParamIDs::kType), band (ParamIDs::kStereo),
                                band (ParamIDs::kDynEnabled), band (ParamIDs::kSpectralOn),
                                juce::String (ParamIDs::kProcessMode), juce::String (ParamIDs::kOversample) })
        {
            auto h = makeHost (0);
            h->prepare (kRate, 64);
            const auto in = sine (48000);
            const auto out = h->run (in, {}, [&] (int block) { setParam (*h->proc, id, (block / 3) % 2 == 0 ? 1.0f : 0.0f); });
            expect (pfs::test::allFinite (out) && out.getMagnitude (0, out.getNumSamples()) < 4.0f, id);
            expectLessThan (clickiness (out, 4800, out.getNumSamples()), 0.03f, id);
        }
    }

private:
    static constexpr double kRate = 48000.0;

    static juce::AudioBuffer<float> sine (int numSamples)
    {
        juce::AudioBuffer<float> b (2, numSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            const float s = (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / kRate));
            b.setSample (0, i, s);
            b.setSample (1, i, 0.6f * s);
        }
        return b;
    }

    static std::unique_ptr<Host> makeHost (int mode)
    {
        auto h = std::make_unique<Host> (std::make_unique<AdvancedEQProcessor>());
        h->proc->setNonRealtime (true);
        auto& p = *h->proc;
        setParam (p, ParamIDs::kProcessMode, (float) mode);
        setParam (p, band (ParamIDs::kActive), 1.0f);
        setParam (p, band (ParamIDs::kFrequency), 300.0f);
        setParam (p, band (ParamIDs::kGain), 12.0f);
        return h;
    }

    /** Largest jump, relative to the peak. */
    static float clickiness (const juce::AudioBuffer<float>& b, int from, int to)
    {
        float worst = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            worst = std::max (worst, pfs::test::maxSecondDifference (b, ch, from, to));
        return worst / std::max (1.0e-6f, b.getMagnitude (0, b.getNumSamples()));
    }

    void check (const Change& change, int mode)
    {
        auto render = [&] (bool switched)
        {
            auto h = makeHost (mode);
            if (change.extra)
                change.extra (*h->proc);
            setParam (*h->proc, change.id, switched ? change.from : change.to);
            h->prepare (kRate, 128);
            return h->run (sine (128 * 300), {}, [&] (int block)
            {
                if (switched && block == 100)
                    setParam (*h->proc, change.id, change.to);
            });
        };

        const auto out = render (true);
        const auto expected = render (false);
        const float click = clickiness (out, 128 * 90, out.getNumSamples());
        expect (click < 0.03f, change.name + ": click, " + juce::String (pfs::test::toDb (click), 1) + " dB re. peak");

        if (change.id == ParamIDs::kAnalogMode)
            return;     // adds noise

        float worst = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 128 * 290; i < out.getNumSamples(); ++i)
                worst = std::max (worst, std::abs (out.getSample (ch, i) - expected.getSample (ch, i)));
        // Spectral frames are counted from the switch: they fall elsewhere than in the fresh plugin
        const bool frames = change.name.startsWith ("spectral");
        expect (worst < (frames ? 2.5e-3f : 1.0e-3f), change.name + ": settles " + juce::String (pfs::test::toDb (worst), 1)
                                     + " dB away from a fresh plugin with the same settings");
    }
};

static SwitchingTests switchingTests;
