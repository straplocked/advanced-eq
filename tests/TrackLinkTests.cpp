/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Track clashes: what the EQ sends to other tracks, the cuts it adds for a
 * clash, and that being linked never changes the sound. The detection itself
 * is tested in pfs-core (tools/link-check).
 */

#include "TestHelpers.h"
#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"
#include <juce_dsp/juce_dsp.h>
#include <juce_events/juce_events.h>

#if JUCE_MAC
 #include <CoreFoundation/CFRunLoop.h>
#else
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }
#endif

namespace
{
    void pump (int ms)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (juce::Time::getMillisecondCounter() < end)
        {
           #if JUCE_MAC
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.002, true);
           #else
            if (! juce::detail::dispatchNextMessageOnSystemQueue (true))
                juce::Thread::sleep (2);
           #endif
        }
    }

    float value (AdvancedEQProcessor& p, int band, const char* suffix)
    {
        return p.getAPVTS().getRawParameterValue (ParamIDs::bandParam (band, suffix))->load();
    }

    void nameTrack (AdvancedEQProcessor& p, const juce::String& trackName)
    {
        juce::AudioProcessor::TrackProperties properties;
        properties.name = trackName;
        p.updateTrackProperties (properties);
    }

    /** Noise between two frequencies. */
    struct Noise
    {
        Noise (int seed, float low, float high) : random (seed)
        {
            for (auto& f : lows)  { f.setType (juce::dsp::StateVariableTPTFilterType::highpass); f.prepare ({ 48000.0, 512, 2 }); f.setCutoffFrequency (low); }
            for (auto& f : highs) { f.setType (juce::dsp::StateVariableTPTFilterType::lowpass);  f.prepare ({ 48000.0, 512, 2 }); f.setCutoffFrequency (high); }
        }

        void fill (juce::AudioBuffer<float>& b)
        {
            b.clear();
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                float x = random.nextFloat() - 0.5f;
                for (auto& f : lows)  x = f.processSample (0, x);
                for (auto& f : highs) x = f.processSample (0, x);
                b.setSample (0, i, x);
                b.setSample (1, i, x);
            }
        }

        juce::Random random;
        std::array<juce::dsp::StateVariableTPTFilter<float>, 3> lows, highs;
    };
}

class TrackLinkTests : public juce::UnitTest
{
public:
    TrackLinkTests() : juce::UnitTest ("Track clashes", "AdvancedEQ") {}

    void runTest() override
    {
        testBands();
        testClash();
        testState();
        testSound();
    }

private:
    void testBands()
    {
        beginTest ("A cut goes to the first free band and one undo removes it");
        AdvancedEQProcessor p;
        p.prepareToPlay (48000.0, 512);
        auto set = [&] (int band, const char* suffix, float v)
        {
            auto* param = p.getAPVTS().getParameter (ParamIDs::bandParam (band, suffix));
            param->setValueNotifyingHost (param->convertTo0to1 (v));
        };
        set (0, ParamIDs::kActive, 1.0f);
        set (0, ParamIDs::kGain, 4.0f);
        // Left over from a band that was removed
        set (1, ParamIDs::kType, (float) (int) FilterType::HighShelf);
        set (1, ParamIDs::kDynEnabled, 1.0f);

        expectEquals (p.addCut ({ 2500.0f, -3.5f, 1.4f }), 1);
        expectEquals (value (p, 1, ParamIDs::kActive), 1.0f);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kFrequency), 2500.0f, 5.0f);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kGain), -3.5f, 0.06f);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kQ), 1.4f, 0.02f);
        expectEquals ((int) value (p, 1, ParamIDs::kType), (int) FilterType::Bell, "old settings are cleared");
        expectEquals (value (p, 1, ParamIDs::kDynEnabled), 0.0f);

        expect (p.getUndoManager().undo());
        expectEquals (value (p, 1, ParamIDs::kActive), 0.0f);
        expectEquals (value (p, 0, ParamIDs::kActive), 1.0f, "earlier moves stay");
        expectWithinAbsoluteError (value (p, 0, ParamIDs::kGain), 4.0f, 0.06f);

        beginTest ("A ducking band listens to the sidechain and does nothing without it");
        expectEquals (p.addDuck ({ 1000.0f, -4.0f, 1.0f }, -30.0f), 1);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kGain), 0.0f, 0.01f);
        expectEquals (value (p, 1, ParamIDs::kDynEnabled), 1.0f);
        expectEquals (value (p, 1, ParamIDs::kDynSidechain), 1.0f);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kDynThresh), -40.0f, 0.2f);
        expectWithinAbsoluteError (value (p, 1, ParamIDs::kDynRange), -8.0f, 0.2f);

        beginTest ("With all bands in use nothing is changed");
        for (int band = 0; band < Constants::kMaxBands; ++band)
            set (band, ParamIDs::kActive, 1.0f);
        expectEquals (p.addCut ({ 500.0f, -3.0f, 1.0f }), -1);
    }

    void testClash()
    {
        beginTest ("Two tracks in the same range clash, and a cut can be sent to the other EQ");
        AdvancedEQProcessor vocal, guitar;
        nameTrack (vocal, "Lead Vocal");
        nameTrack (guitar, "Guitar");
        for (auto* p : { &vocal, &guitar })
            p->prepareToPlay (48000.0, 512);

        pfs::ClashMonitor monitor (vocal.getTrackLink());
        Noise a (1, 300.0f, 4000.0f), b (2, 1500.0f, 4000.0f);
        juce::MidiBuffer midi;
        for (int block = 0; block < 400 && monitor.getClashes().empty(); ++block)
        {
            for (auto [p, noise] : { std::pair (&vocal, &a), std::pair (&guitar, &b) })
            {
                juce::AudioBuffer<float> buffer (p->getTotalNumInputChannels(), 512);
                juce::AudioBuffer<float> main (buffer.getArrayOfWritePointers(), 2, 512);
                buffer.clear();
                noise->fill (main);
                p->processBlock (buffer, midi);
            }
            if (block % 4 == 0)
                monitor.update();
            pump (10);
        }

        expect (! monitor.getClashes().empty(), "no clash found");
        if (monitor.getClashes().empty())
            return;

        const auto clash = monitor.getClashes().front();
        const auto* giveWay = monitor.findTrack (clash.giveWay);
        expect (giveWay != nullptr && giveWay->name == "Guitar", "the vocal has priority");
        expect (clash.hz > 1200.0f && clash.hz < 5000.0f, "clash at " + juce::String (clash.hz));
        expect (monitor.sendCut (clash.giveWay, clash.cut));

        for (int i = 0; i < 100 && value (guitar, 0, ParamIDs::kActive) < 0.5f; ++i)
            pump (10);
        expectEquals (value (guitar, 0, ParamIDs::kActive), 1.0f, "the cut arrived");
        expect (value (guitar, 0, ParamIDs::kGain) < -0.5f);
        expectEquals (value (vocal, 0, ParamIDs::kActive), 0.0f, "only on the other track");
    }

    void testState()
    {
        beginTest ("Name and priority are saved with the session, not with A/B");
        AdvancedEQProcessor a, b;
        a.getTrackLink().setCustomName ("Keys left");
        a.getTrackLink().setRole (pfs::link::Role::lead);
        const auto before = a.getTrackLink().toValueTree();
        a.toggleAB();
        expect (a.getTrackLink().toValueTree().isEquivalentTo (before));

        juce::MemoryBlock state;
        a.getStateInformation (state);
        b.setStateInformation (state.getData(), (int) state.getSize());
        expect (b.getTrackLink().toValueTree().isEquivalentTo (before));
        expect (! b.getAPVTS().state.getChildWithName (pfs::TrackLink::stateType).isValid());
    }

    void testSound()
    {
        beginTest ("Watching the tracks does not change the sound");
        AdvancedEQProcessor alone, watched;
        for (auto* p : { &alone, &watched })
        {
            p->prepareToPlay (48000.0, 512);
            p->addCut ({ 800.0f, -6.0f, 1.0f });
        }
        Noise n1 (5, 100.0f, 8000.0f), n2 (5, 100.0f, 8000.0f);
        juce::MidiBuffer midi;
        pfs::ClashMonitor monitor (watched.getTrackLink());
        bool same = true;
        for (int block = 0; block < 100; ++block)
        {
            juce::AudioBuffer<float> x (alone.getTotalNumInputChannels(), 512), y (x.getNumChannels(), 512);
            x.clear(); y.clear();
            juce::AudioBuffer<float> xm (x.getArrayOfWritePointers(), 2, 512), ym (y.getArrayOfWritePointers(), 2, 512);
            n1.fill (xm);
            n2.fill (ym);
            alone.processBlock (x, midi);
            monitor.update();
            watched.processBlock (y, midi);
            for (int ch = 0; ch < 2; ++ch)
                same = same && std::memcmp (x.getReadPointer (ch), y.getReadPointer (ch), 512 * sizeof (float)) == 0;
        }
        expect (same);
    }
};

static TrackLinkTests trackLinkTests;
