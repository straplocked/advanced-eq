/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Whole-processor tests: layouts, block sizes, state, bypass/latency,
 * phase modes, character modes and dynamic EQ behaviour.
 */

#include "TestHelpers.h"
#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"
#include <juce_events/juce_events.h>

#if JUCE_MAC
 #include <CoreFoundation/CFRunLoop.h>
#endif

#if ! JUCE_MAC
namespace juce::detail
{
    // Defined in juce_events (Linux/Windows); lets the tests pump the
    // message queue without JUCE_MODAL_LOOPS_PERMITTED.
    bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages);
}
#endif

namespace
{
    void setParam (AdvancedEQProcessor& p, const juce::String& id, float plainValue)
    {
        auto* param = p.getAPVTS().getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }

    void setBand (AdvancedEQProcessor& p, int band, FilterType type, float freq, float gain,
                  float q = 1.0f, float slope = 12.0f)
    {
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kActive), 1.0f);
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kType), (float) (int) type);
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kFrequency), freq);
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kGain), gain);
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kQ), q);
        setParam (p, ParamIDs::bandParam (band, ParamIDs::kSlope), slope);
    }

    bool setLayout (AdvancedEQProcessor& p, const juce::AudioChannelSet& set)
    {
        auto layout = p.getBusesLayout();
        layout.inputBuses.getReference (0) = set;
        layout.outputBuses.getReference (0) = set;
        if (layout.inputBuses.size() > 1)
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::disabled();
        return p.setBusesLayout (layout);
    }

    void fillSine (juce::AudioBuffer<float>& b, double freq, double sr, int64_t& phase, float amp = 0.25f)
    {
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            auto v = (float) (amp * std::sin (2.0 * TestHelpers::kPi * freq * (double) (phase + i) / sr));
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                b.setSample (ch, i, v);
        }
        phase += b.getNumSamples();
    }

    /** Run `seconds` of a sine through the processor and return the output
        RMS (dB re. input RMS) of channel 0 over the last quarter. */
    double runSine (AdvancedEQProcessor& p, double freq, double sr, int block, double seconds,
                    int numChannels = 2, float amp = 0.25f)
    {
        juce::AudioBuffer<float> buf (numChannels, block);
        juce::MidiBuffer midi;
        int64_t phase = 0;
        int numBlocks = (int) (seconds * sr / block);
        double inSq = 0.0, outSq = 0.0;
        for (int b = 0; b < numBlocks; ++b)
        {
            fillSine (buf, freq, sr, phase, amp);
            juce::AudioBuffer<float> in;
            in.makeCopyOf (buf);
            p.processBlock (buf, midi);
            if (b >= numBlocks * 3 / 4)
            {
                for (int i = 0; i < block; ++i)
                {
                    inSq += (double) in.getSample (0, i) * in.getSample (0, i);
                    outSq += (double) buf.getSample (0, i) * buf.getSample (0, i);
                }
            }
        }
        return 10.0 * std::log10 (std::max (outSq, 1e-30) / std::max (inSq, 1e-30));
    }

    void pumpMessages (int ms)
    {
        auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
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
}

class ProcessorTests : public juce::UnitTest
{
public:
    ProcessorTests() : juce::UnitTest ("Processor", "AdvancedEQ") {}

    void runTest() override
    {
        constexpr double sr = 48000.0;

        beginTest ("Default state is transparent");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            expectWithinAbsoluteError (runSine (p, 1000.0, sr, 512, 0.5), 0.0, 0.01);
        }

        beginTest ("Varying block sizes, mono and stereo stay finite");
        for (auto set : { juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo() })
        {
            AdvancedEQProcessor p;
            expect (setLayout (p, set));
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::Bell, 1000.0f, 12.0f, 4.0f);
            setBand (p, 1, FilterType::HighPass, 80.0f, 0.0f, 1.0f, 96.0f);
            juce::MidiBuffer midi;
            int64_t phase = 0;
            bool finite = true;
            for (int bs : { 1, 7, 64, 512, 333, 2, 512 })
            {
                juce::AudioBuffer<float> b (set.size(), bs);
                fillSine (b, 440.0, sr, phase);
                p.processBlock (b, midi);
                finite = finite && TestHelpers::allFinite (b);
            }
            expect (finite);
        }

        beginTest ("Oversampling switch with surround layout does not crash");
        {
            AdvancedEQProcessor p;
            expect (setLayout (p, juce::AudioChannelSet::create5point1()));
            p.prepareToPlay (sr, 256);
            setBand (p, 0, FilterType::Bell, 1000.0f, 6.0f);
            juce::MidiBuffer midi;
            juce::AudioBuffer<float> b (6, 256);
            int64_t phase = 0;
            bool finite = true;
            for (int osIdx : { 1, 2, 0, 2 })
            {
                setParam (p, ParamIDs::kOversample, (float) osIdx);
                for (int k = 0; k < 4; ++k)
                {
                    fillSine (b, 1000.0, sr, phase);
                    p.processBlock (b, midi);
                    finite = finite && TestHelpers::allFinite (b);
                }
            }
            expect (finite);
        }

        beginTest ("Oversampled bell keeps its gain");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f);
            setParam (p, ParamIDs::kOversample, 1.0f);
            expectWithinAbsoluteError (runSine (p, 1000.0, sr, 512, 1.0), 6.0, 0.2);
        }

        beginTest ("State save/restore round-trip");
        {
            AdvancedEQProcessor a;
            setBand (a, 3, FilterType::HighShelf, 4321.0f, -4.5f, 0.8f);
            setParam (a, ParamIDs::kOutputGain, -2.0f);
            juce::MemoryBlock mb;
            a.getStateInformation (mb);

            AdvancedEQProcessor b;
            b.setStateInformation (mb.getData(), (int) mb.getSize());
            auto get = [&] (const juce::String& id) { return b.getAPVTS().getRawParameterValue (id)->load(); };
            expectWithinAbsoluteError (get (ParamIDs::bandParam (3, ParamIDs::kFrequency)), 4321.0f, 0.5f);
            expectWithinAbsoluteError (get (ParamIDs::bandParam (3, ParamIDs::kGain)), -4.5f, 0.01f);
            expectEquals ((int) get (ParamIDs::bandParam (3, ParamIDs::kType)), (int) FilterType::HighShelf);
            expectWithinAbsoluteError (get (ParamIDs::kOutputGain), -2.0f, 0.01f);
        }

        beginTest ("Linear phase high-pass does not blow up the pass band");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::HighPass, 100.0f, 0.0f, 1.0f, 24.0f);
            setParam (p, ParamIDs::kProcessMode, 2.0f);
            runSine (p, 1000.0, sr, 512, 0.2);
            pumpMessages (600);     // let the kernel thread + convolver swap in the IR
            auto g1k = runSine (p, 1000.0, sr, 512, 1.0);
            expectWithinAbsoluteError (g1k, 0.0, 0.5);
            auto g20 = runSine (p, 20.0, sr, 512, 1.5);
            expect (g20 < -20.0, "20 Hz should be strongly attenuated, got " + juce::String (g20));
        }

        beginTest ("Linear phase low shelf keeps its absolute gain");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::LowShelf, 200.0f, 6.0f, 0.7071f);
            setParam (p, ParamIDs::kProcessMode, 2.0f);
            runSine (p, 1000.0, sr, 512, 0.2);
            pumpMessages (600);
            expectWithinAbsoluteError (runSine (p, 5000.0, sr, 512, 1.0), 0.0, 0.3);
            expectWithinAbsoluteError (runSine (p, 40.0, sr, 512, 1.5), 6.0, 0.5);
        }

        beginTest ("Natural phase keeps the magnitude response");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f);
            setParam (p, ParamIDs::kProcessMode, 1.0f);
            runSine (p, 1000.0, sr, 512, 0.2);
            pumpMessages (600);
            expectWithinAbsoluteError (runSine (p, 1000.0, sr, 512, 1.0), 6.0, 0.5);
            expectWithinAbsoluteError (runSine (p, 10000.0, sr, 512, 1.0), 0.0, 0.5);
        }

        beginTest ("Latency is reported in prepareToPlay");
        {
            AdvancedEQProcessor p;
            setParam (p, ParamIDs::kProcessMode, 2.0f);
            p.prepareToPlay (sr, 512);
            expect (p.getLatencySamples() > 0);
        }

        beginTest ("Character modes: no level jump and no DC offset");
        for (int mode : { 1, 2, 3 })
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            for (int band = 0; band < 6; ++band)
                setBand (p, band, FilterType::Bell, 200.0f * (float) (band + 1), 0.0f);
            setParam (p, ParamIDs::kAnalogMode, (float) mode);
            auto g = runSine (p, 1000.0, sr, 512, 1.0, 2, 0.05f);
            expectWithinAbsoluteError (g, 0.0, 0.5, "mode " + juce::String (mode));

            // DC check: process a loud sine and average the output
            juce::AudioBuffer<float> b (2, 48000);
            int64_t phase = 0;
            fillSine (b, 997.0, sr, phase, 0.5f);
            juce::MidiBuffer midi;
            for (int k = 0; k < 2; ++k)   // second pass: settled
            {
                phase = 0;
                fillSine (b, 997.0, sr, phase, 0.5f);
                p.processBlock (b, midi);
            }
            double mean = 0.0;
            for (int i = 24000; i < 48000; ++i)
                mean += b.getSample (0, i);
            mean /= 24000.0;
            expect (std::abs (mean) < 1e-3, "DC offset " + juce::String (mean) + " in mode " + juce::String (mode));
        }

        beginTest ("Dynamic EQ detector is band-limited");
        {
            auto makeDyn = [&] (AdvancedEQProcessor& p)
            {
                p.prepareToPlay (sr, 512);
                setBand (p, 0, FilterType::Bell, 5000.0f, 0.0f, 2.0f);
                setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
                setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
                setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), -30.0f);
                setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), -12.0f);
            };
            {
                AdvancedEQProcessor p;
                makeDyn (p);
                // loud low-frequency content must not trigger a 5 kHz de-esser
                runSine (p, 60.0, sr, 512, 0.5, 2, 0.5f);
                auto gr = p.getProcessingChain().getBand (0)->getCurrentDynamicGainReduction();
                expect (gr > -1.0f, "60 Hz triggered 5 kHz dynamic band: " + juce::String (gr));
            }
            {
                AdvancedEQProcessor p;
                makeDyn (p);
                runSine (p, 5000.0, sr, 512, 0.5, 2, 0.5f);
                auto gr = p.getProcessingChain().getBand (0)->getCurrentDynamicGainReduction();
                expect (gr < -6.0f, "5 kHz should trigger the band: " + juce::String (gr));
            }
        }

        beginTest ("MIDI program change is not applied on the audio thread");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setParam (p, ParamIDs::kMidiProgramChange, 1.0f);
            int before = p.getPresetManager().getCurrentPresetIndex();
            juce::AudioBuffer<float> b (2, 512);
            b.clear();
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::programChange (1, 3), 0);
            p.processBlock (b, midi);
            expectEquals (p.getPresetManager().getCurrentPresetIndex(), before,
                          "preset must not be applied synchronously inside processBlock");
            pumpMessages (100);
            expectEquals (p.getPresetManager().getCurrentPresetIndex(), 3);
        }
    }
};

static ProcessorTests processorTests;

class OutputStageTests : public juce::UnitTest
{
public:
    OutputStageTests() : juce::UnitTest ("Output stage", "AdvancedEQ") {}

    void runTest() override
    {
        constexpr double sr = 48000.0;

        beginTest ("Output pan is applied (was a dead parameter)");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setParam (p, ParamIDs::kOutputPan, 0.5f);
            juce::AudioBuffer<float> b (2, 512);
            juce::MidiBuffer midi;
            int64_t phase = 0;
            for (int k = 0; k < 20; ++k)
            {
                fillSine (b, 1000.0, sr, phase);
                p.processBlock (b, midi);
            }
            auto l = TestHelpers::rmsDb (b.getReadPointer (0), 512);
            auto r = TestHelpers::rmsDb (b.getReadPointer (1), 512);
            expectWithinAbsoluteError (r - l, 6.02, 0.1);
        }

        beginTest ("Width / polarity changes are smoothed (no step discontinuity)");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 256);
            juce::AudioBuffer<float> b (2, 256);
            juce::MidiBuffer midi;
            // DC-ish input: constant 0.5 on L, 0 on R
            auto run = [&]
            {
                for (int i = 0; i < 256; ++i) { b.setSample (0, i, 0.5f); b.setSample (1, i, 0.0f); }
                p.processBlock (b, midi);
            };
            run();
            float last = b.getSample (0, 255);
            setParam (p, ParamIDs::kPhaseInvert, 1.0f);
            run();
            float maxStep = std::abs (b.getSample (0, 0) - last);
            for (int i = 1; i < 256; ++i)
                maxStep = std::max (maxStep, std::abs (b.getSample (0, i) - b.getSample (0, i - 1)));
            expect (maxStep < 0.05f, "polarity flip step " + juce::String (maxStep));
        }

        beginTest ("Activating a band does not sweep from stale settings");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            // Configure while inactive, then activate: after the 10 ms fade-in
            // the band has its full gain at 100 Hz (no sweep from 1 kHz).
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kFrequency), 100.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kGain), 12.0f);
            juce::AudioBuffer<float> warm (2, 512);
            juce::MidiBuffer midi;
            warm.clear();
            p.processBlock (warm, midi);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kActive), 1.0f);
            juce::AudioBuffer<float> b (2, 512);
            int64_t phase = 0;
            fillSine (b, 100.0, sr, phase);
            juce::AudioBuffer<float> ref;
            ref.makeCopyOf (b);
            p.processBlock (b, midi);

            CascadedFilter f;
            f.prepare (sr);
            f.setParameters (FilterType::Bell, 100.0, 1.0, 12.0, 12);
            float maxErr = 0.0f;
            for (int i = 0; i < 512; ++i)
            {
                const float expected = f.processSample (ref.getSample (0, i));
                if (i > (int) (0.0101 * sr))
                    maxErr = std::max (maxErr, std::abs (expected - b.getSample (0, i)));
            }
            expect (maxErr < 1.0e-3f, "first block after activation deviates by " + juce::String (maxErr));
        }
    }
};

static OutputStageTests outputStageTests;

class SpectralDynamicsTests : public juce::UnitTest
{
public:
    SpectralDynamicsTests() : juce::UnitTest ("Spectral dynamics", "AdvancedEQ") {}

    void runTest() override
    {
        constexpr double sr = 48000.0;

        auto makeSpectral = [] (AdvancedEQProcessor& p)
        {
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::Bell, 5000.0f, 0.0f, 2.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kSpectralOn), 1.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), -40.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), -12.0f);
        };

        beginTest ("Spectral band only acts in its own region");
        {
            AdvancedEQProcessor p;
            makeSpectral (p);
            auto low = runSine (p, 100.0, sr, 512, 1.0, 2, 0.5f);
            expectWithinAbsoluteError (low, 0.0, 0.5, "100 Hz must pass a 5 kHz spectral band");
        }
        {
            AdvancedEQProcessor p;
            makeSpectral (p);
            auto hi = runSine (p, 5000.0, sr, 512, 1.0, 2, 0.5f);
            expect (hi < -6.0, "5 kHz should be reduced, got " + juce::String (hi));
        }

        beginTest ("Spectral band latency is reported and matches the audio");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (sr, 512);
            setBand (p, 0, FilterType::Bell, 5000.0f, 0.0f, 2.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kSpectralOn), 1.0f);
            setParam (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), 0.0f);
            juce::AudioBuffer<float> b (2, 512);
            juce::MidiBuffer midi;
            b.clear();
            p.processBlock (b, midi);   // apply params
            const int lat = p.getLatencySamples();
            expect (lat > 0, "spectral latency should be reported");

            int peakAt = -1;
            float peak = 0.0f;
            for (int blk = 0; blk < 12; ++blk)
            {
                b.clear();
                if (blk == 0)
                    b.setSample (0, 0, 0.5f);
                p.processBlock (b, midi);
                for (int i = 0; i < 512; ++i)
                    if (std::abs (b.getSample (0, i)) > peak)
                    {
                        peak = std::abs (b.getSample (0, i));
                        peakAt = blk * 512 + i;
                    }
            }
            expectEquals (peakAt, lat);
            expectWithinAbsoluteError (peak, 0.5f, 0.05f);
        }
    }
};

static SpectralDynamicsTests spectralDynamicsTests;

class ABStateTests : public juce::UnitTest
{
public:
    ABStateTests() : juce::UnitTest ("A/B state", "AdvancedEQ") {}

    void runTest() override
    {
        beginTest ("A/B slots survive a session save/restore");
        AdvancedEQProcessor a;
        auto gainId = ParamIDs::bandParam (0, ParamIDs::kGain);
        setParam (a, gainId, 3.0f);         // slot A: +3
        a.toggleAB();                       // -> B (copy of defaults: B empty, stays +3)
        setParam (a, gainId, -5.0f);        // slot B: -5
        expect (! a.isSlotA());

        juce::MemoryBlock mb;
        a.getStateInformation (mb);

        AdvancedEQProcessor b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        auto gain = [&] { return b.getAPVTS().getRawParameterValue (gainId)->load(); };
        expect (! b.isSlotA(), "active slot B should be restored");
        expectWithinAbsoluteError (gain(), -5.0f, 0.01f);
        b.toggleAB();
        expect (b.isSlotA());
        expectWithinAbsoluteError (gain(), 3.0f, 0.01f, "slot A contents should be restored");
    }
};

static ABStateTests abStateTests;

class SoloTests : public juce::UnitTest
{
public:
    SoloTests() : juce::UnitTest ("Band solo", "AdvancedEQ") {}

    void runTest() override
    {
        constexpr double sr = 48000.0;
        beginTest ("Solo passes the band region at unity and removes the rest");
        AdvancedEQProcessor p;
        p.prepareToPlay (sr, 512);
        setBand (p, 0, FilterType::Bell, 1000.0f, 0.0f, 2.0f);
        p.setSoloBand (0);
        expectWithinAbsoluteError (runSine (p, 1000.0, sr, 512, 0.5), 0.0, 0.3);
        expect (runSine (p, 100.0, sr, 512, 0.5) < -20.0);
        p.setSoloBand (-1);
        expectWithinAbsoluteError (runSine (p, 100.0, sr, 512, 0.5), 0.0, 0.1);
    }
};

static SoloTests soloTests;
