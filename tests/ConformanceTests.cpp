/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Runs the shared conformance tests (pfs-core/test) on this plugin.
 */

#define PFS_TEST_IMPLEMENTATION 1
#include <pfs_test/pfs_test.h>
#include <pfs_test/Presets.h>
#include <pfs_test/Window.h>
#include <pfs_test/AllPlugins.h>
#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"

namespace
{
    using juce::AudioProcessor;
    using pfs::test::setParam;

    void band (AudioProcessor& p, int index, FilterType type, float freq, float gain, float q = 1.0f)
    {
        setParam (p, ParamIDs::bandParam (index, ParamIDs::kActive), 1.0f);
        setParam (p, ParamIDs::bandParam (index, ParamIDs::kType), (float) (int) type);
        setParam (p, ParamIDs::bandParam (index, ParamIDs::kFrequency), freq);
        setParam (p, ParamIDs::bandParam (index, ParamIDs::kGain), gain);
        setParam (p, ParamIDs::bandParam (index, ParamIDs::kQ), q);
    }

    void curve (AudioProcessor& p)
    {
        band (p, 0, FilterType::Bell, 300.0f, 9.0f, 2.0f);
        band (p, 1, FilterType::HighShelf, 6000.0f, -6.0f);
        band (p, 2, FilterType::HighPass, 60.0f, 0.0f);
        setParam (p, ParamIDs::bandParam (3, ParamIDs::kStereo), (float) (int) StereoPlacement::Side);
        band (p, 3, FilterType::Bell, 2000.0f, 6.0f);
    }

    void dynamics (AudioProcessor& p)
    {
        band (p, 0, FilterType::Bell, 250.0f, 3.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), -30.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), -12.0f);
    }

    void spectral (AudioProcessor& p)
    {
        dynamics (p);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kSpectralOn), 1.0f);
    }

    /** Runs the spectral stage without changing anything. */
    void idleSpectral (AudioProcessor& p)
    {
        band (p, 0, FilterType::Bell, 250.0f, 0.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), 0.0f);
        setParam (p, ParamIDs::bandParam (0, ParamIDs::kSpectralOn), 1.0f);
    }

    /** `apply` with the resolution that sets the delay. */
    pfs::test::Setup resolution (const char* name, int processMode, int quality, void (*apply) (AudioProcessor&) = nullptr)
    {
        return { name, [processMode, quality, apply] (AudioProcessor& p)
        {
            setParam (p, ParamIDs::kProcessMode, (float) processMode);
            setParam (p, ParamIDs::kLinearPhaseQuality, (float) quality);
            if (apply != nullptr)
                apply (p);
        } };
    }

    pfs::test::Setup mode (const char* name, int processMode, void (*apply) (AudioProcessor&) = nullptr)
    {
        return { name, [processMode, apply] (AudioProcessor& p)
        {
            setParam (p, ParamIDs::kProcessMode, (float) processMode);
            if (apply != nullptr)
                apply (p);
        } };
    }

    pfs::test::Config makeConfig()
    {
        pfs::test::Config c;
        c.category = "AdvancedEQ";
        c.create = [] { return std::make_unique<AdvancedEQProcessor>(); };
        c.layouts = { juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo(),
                      juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::create7point1point4() };

        c.neutral = {
            mode ("zero latency", 0),
            mode ("natural phase", 1),
            mode ("linear phase", 2),
            resolution ("linear phase, low", 2, 0),
            resolution ("linear phase, high", 2, 2),
            resolution ("linear phase, very high", 2, 3),
            resolution ("linear phase, maximum", 2, 4),
            resolution ("spectral stage, low", 0, 0, idleSpectral),
            resolution ("spectral stage", 0, 1, idleSpectral),
            resolution ("spectral stage, high", 0, 2, idleSpectral),
            resolution ("spectral stage, natural phase", 1, 1, idleSpectral),
            resolution ("spectral stage, linear phase", 2, 2, idleSpectral),
            // The EQ's oversampler is minimum-phase: its delay is not the same at every frequency.
            { "oversampling 2x", [] (AudioProcessor& p) { setParam (p, ParamIDs::kOversample, 1.0f); }, -80.0f, 1 },
            { "oversampling 4x", [] (AudioProcessor& p) { setParam (p, ParamIDs::kOversample, 2.0f); }, -80.0f, 1 },
        };
        c.busy = {
            mode ("curve", 0, curve),
            mode ("curve, natural phase", 1, curve),
            mode ("curve, linear phase", 2, curve),
            // Dynamic gain updates every 16 samples, counted from the start of each block.
            { "dynamic band", dynamics, -55.0f },
            resolution ("spectral band, low", 0, 0, spectral),
            resolution ("spectral band", 0, 1, spectral),
            resolution ("spectral band, high", 0, 2, spectral),
            resolution ("spectral band, linear phase", 2, 1, spectral),
            { "character + 4x", [] (AudioProcessor& p)
            {
                curve (p);
                setParam (p, ParamIDs::kAnalogMode, 2.0f);
                setParam (p, ParamIDs::kOversample, 2.0f);
            } },
        };

        // All 24 bands run the same code: sweep band 1 and the global controls.
        c.sweepBase = dynamics;
        c.sweepParam = [] (const juce::String& id)
        {
            return id.startsWith (ParamIDs::bandParam (0, {})) || ! id.startsWith ("band");
        };

        pfs::test::addFactoryPresets<AdvancedEQProcessor> (c);
        return c;
    }
}

static pfs::test::ConformanceTests conformanceTests (makeConfig());
static pfs::test::PresetTests<AdvancedEQProcessor> presetTests ("AdvancedEQ", "output_width");
static pfs::test::WindowTests<AdvancedEQProcessor> windowTests ("AdvancedEQ");
static pfs::test::AllPluginsTests<AdvancedEQProcessor> allPluginsTests ("AdvancedEQ");
