/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Linear Phase and Natural Phase parity with Zero Latency mode:
 * per-band placement (Stereo/L/R/M/S), surround layouts, dynamic EQ,
 * character and solo.
 */

#include "TestHelpers.h"
#include "PluginProcessor.h"
#include "parameters/ParameterIDs.h"

namespace
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;

    void setP (AdvancedEQProcessor& p, const juce::String& id, float plainValue)
    {
        auto* param = p.getAPVTS().getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }

    void band (AdvancedEQProcessor& p, int b, FilterType type, float freq, float gain, float q,
               StereoPlacement placement, int slopeIndex = 1)
    {
        setP (p, ParamIDs::bandParam (b, ParamIDs::kActive), 1.0f);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kType), (float) (int) type);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kFrequency), freq);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kGain), gain);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kQ), q);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kSlope), (float) slopeIndex);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kStereo), (float) (int) placement);
    }

    bool layout (AdvancedEQProcessor& p, const juce::AudioChannelSet& set)
    {
        auto l = p.getBusesLayout();
        l.inputBuses.getReference (0) = set;
        l.outputBuses.getReference (0) = set;
        if (l.inputBuses.size() > 1)
            l.inputBuses.getReference (1) = juce::AudioChannelSet::disabled();
        return p.setBusesLayout (l);
    }

    void processSilence (AdvancedEQProcessor& p, int numCh, int blocks)
    {
        juce::AudioBuffer<float> b (numCh, kBlock);
        juce::MidiBuffer midi;
        for (int i = 0; i < blocks; ++i)
        {
            b.clear();
            p.processBlock (b, midi);
        }
    }

    /** Push the parameters to the DSP and wait until the FIR kernels are
        designed, installed and crossfaded in. */
    void settle (AdvancedEQProcessor& p, int numCh)
    {
        processSilence (p, numCh, 2);
        auto& chain = p.getProcessingChain();
        chain.getLinearPhaseEngine().waitForKernels (5000);
        chain.getNaturalPhaseEngine().waitForKernels (5000);
        processSilence (p, numCh, 2);     // install -> convolver background build
        juce::Thread::sleep (250);
        processSilence (p, numCh, 20);    // finish the 50 ms crossfade
    }

    /** Sine on `inCh` only (or, with `pairSign` = +1/-1, on channel 0 and
        +/- the same on channel 1: a pure Mid or Side signal); returns the
        steady-state gain (dB) to every output channel. */
    std::vector<double> transfer (AdvancedEQProcessor& p, int numCh, int inCh, double freq,
                                  float amp = 0.1f, double seconds = 0.5, int pairSign = 0)
    {
        juce::AudioBuffer<float> b (numCh, kBlock);
        juce::MidiBuffer midi;
        const int blocks = (int) (seconds * kSr / kBlock);
        std::vector<double> outSq ((size_t) numCh, 0.0);
        double inSq = 0.0;
        int64_t n = 0;

        for (int blk = 0; blk < blocks; ++blk)
        {
            b.clear();
            for (int i = 0; i < kBlock; ++i)
            {
                const auto v = (float) (amp * std::sin (2.0 * TestHelpers::kPi * freq * (double) (n + i) / kSr));
                b.setSample (inCh, i, v);
                if (pairSign != 0)
                    b.setSample (1, i, (float) pairSign * v);
            }
            n += kBlock;

            juce::AudioBuffer<float> in;
            in.makeCopyOf (b);
            p.processBlock (b, midi);

            if (blk >= blocks / 2)
            {
                for (int i = 0; i < kBlock; ++i)
                    inSq += (double) in.getSample (inCh, i) * in.getSample (inCh, i);
                for (int ch = 0; ch < numCh; ++ch)
                    for (int i = 0; i < kBlock; ++i)
                        outSq[(size_t) ch] += (double) b.getSample (ch, i) * b.getSample (ch, i);
            }
        }

        std::vector<double> db ((size_t) numCh);
        for (int ch = 0; ch < numCh; ++ch)
            db[(size_t) ch] = 10.0 * std::log10 (std::max (outSq[(size_t) ch], 1e-30) / inSq);
        return db;
    }

    juce::String placementName (StereoPlacement p)
    {
        static const char* names[] = { "Stereo", "Left", "Right", "Mid", "Side" };
        return names[(int) p];
    }

    juce::String modeName (int m)
    {
        return m == 1 ? "Natural" : (m == 2 ? "Linear" : "Zero latency");
    }
}

class PhaseModeParityTests : public juce::UnitTest
{
public:
    PhaseModeParityTests() : juce::UnitTest ("Phase mode parity", "AdvancedEQ") {}

    void runTest() override
    {
        beginTest ("Natural/Linear magnitude matches Zero Latency for every placement (2x2 transfer)");
        {
            const StereoPlacement placements[] = { StereoPlacement::Stereo, StereoPlacement::Left,
                                                   StereoPlacement::Right, StereoPlacement::Mid,
                                                   StereoPlacement::Side };
            const double freqs[] = { 300.0, 1000.0, 3000.0, 9000.0 };

            for (auto placement : placements)
            {
                auto configure = [&] (AdvancedEQProcessor& p, int mode)
                {
                    p.prepareToPlay (kSr, kBlock);
                    band (p, 0, FilterType::Bell, 1000.0f, 9.0f, 1.0f, placement);
                    band (p, 1, FilterType::HighShelf, 6000.0f, -6.0f, 0.7071f, placement);
                    band (p, 2, FilterType::Bell, 3000.0f, -4.0f, 1.5f, StereoPlacement::Stereo);
                    setP (p, ParamIDs::kProcessMode, (float) mode);
                    settle (p, 2);
                };

                AdvancedEQProcessor ref;
                configure (ref, 0);

                for (int mode : { 1, 2 })
                {
                    AdvancedEQProcessor dut;
                    configure (dut, mode);

                    double worst = 0.0;
                    juce::String where;
                    // L/R placements: measure the 2x2 L/R transfer. M/S: measure
                    // in the M/S basis (pure Mid and pure Side input). In the
                    // L/R basis the zero latency M/S cross terms depend on the
                    // IIR phase (|H_M e^jphi - H_S|), which linear phase
                    // deliberately removes; Mid->Mid and Side->Side magnitudes
                    // must match exactly.
                    const bool msBasis = placement == StereoPlacement::Mid || placement == StereoPlacement::Side;
                    for (double f : freqs)
                    {
                        for (int inCh = 0; inCh < 2; ++inCh)
                        {
                            const int sign = msBasis ? (inCh == 0 ? 1 : -1) : 0;
                            auto a = transfer (ref, 2, msBasis ? 0 : inCh, f, 0.1f, 0.5, sign);
                            auto b = transfer (dut, 2, msBasis ? 0 : inCh, f, 0.1f, 0.5, sign);
                            for (int outCh = 0; outCh < 2; ++outCh)
                            {
                                const double ra = a[(size_t) outCh], rb = b[(size_t) outCh];
                                // Terms that are (near) zero in both: no meaningful dB error
                                if (ra < -40.0 && rb < -40.0)
                                    continue;
                                const double err = std::abs (ra - rb);
                                if (err > worst)
                                {
                                    worst = err;
                                    where = juce::String (f) + " Hz, in " + juce::String (inCh) + " -> out "
                                            + juce::String (outCh) + ": ref " + juce::String (ra, 2)
                                            + " dB, " + modeName (mode) + " " + juce::String (rb, 2) + " dB";
                                }
                            }
                        }
                    }

                    logMessage ("  " + modeName (mode) + " / " + placementName (placement)
                                + ": worst " + juce::String (worst, 3) + " dB (" + where + ")");
                    expect (worst < 0.25, modeName (mode) + " / " + placementName (placement)
                                              + " worst error " + juce::String (worst, 3) + " dB at " + where);
                }
            }
        }

        beginTest ("Mid/Side band in Linear phase produces the cross terms (L->R)");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (kSr, kBlock);
            band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Mid);
            setP (p, ParamIDs::kProcessMode, 2.0f);
            settle (p, 2);
            expect (p.getProcessingChain().getLinearPhaseEngine().isCrossPathActive());
            auto t = transfer (p, 2, 0, 1000.0);
            // Mid +6 dB (x2): L->L = (2+1)/2 = 1.5 (+3.5 dB), L->R = (2-1)/2 = 0.5 (-6 dB)
            expectWithinAbsoluteError (t[0], 20.0 * std::log10 (1.5), 0.2);
            expectWithinAbsoluteError (t[1], 20.0 * std::log10 (0.5), 0.2);
        }

        beginTest ("Surround (5.1): every channel processed and time-aligned in FIR modes");
        for (int mode : { 0, 1, 2 })
        {
            AdvancedEQProcessor p;
            expect (layout (p, juce::AudioChannelSet::create5point1()));
            p.prepareToPlay (kSr, kBlock);
            band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
            band (p, 1, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Left);
            setP (p, ParamIDs::kProcessMode, (float) mode);
            settle (p, 6);

            for (int ch = 0; ch < 6; ++ch)
            {
                auto t = transfer (p, 6, ch, 1000.0);
                const double expected = (ch == 0) ? 12.0 : 6.0;
                expectWithinAbsoluteError (t[(size_t) ch], expected, 0.3,
                                           modeName (mode) + " channel " + juce::String (ch));
            }

            // Impulse on every channel: the main peak lands at the same
            // sample on all channels (was: channels 3+ not delayed at all).
            const int latency = p.getLatencySamples();
            const int len = latency + 4 * kBlock;
            juce::AudioBuffer<float> out (6, len);
            out.clear();
            juce::AudioBuffer<float> b (6, kBlock);
            juce::MidiBuffer midi;
            processSilence (p, 6, 40);   // flush the sine
            for (int pos = 0; pos < len; pos += kBlock)
            {
                b.clear();
                if (pos == 0)
                    for (int ch = 0; ch < 6; ++ch)
                        b.setSample (ch, 0, 1.0f);
                p.processBlock (b, midi);
                for (int ch = 0; ch < 6; ++ch)
                    out.copyFrom (ch, pos, b, ch, 0, juce::jmin (kBlock, len - pos));
            }
            for (int ch = 0; ch < 6; ++ch)
            {
                int peak = 0;
                float best = 0.0f;
                for (int i = 0; i < len; ++i)
                    if (std::abs (out.getSample (ch, i)) > best) { best = std::abs (out.getSample (ch, i)); peak = i; }
                if (mode == 2)
                    expectEquals (peak, latency, modeName (mode) + " channel " + juce::String (ch) + " peak");
                else
                    expect (peak < 8, modeName (mode) + " channel " + juce::String (ch) + " peak at " + juce::String (peak));
            }
        }

        beginTest ("Dynamic EQ works in Natural and Linear phase");
        for (int mode : { 0, 1, 2 })
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (kSr, kBlock);
            band (p, 0, FilterType::Bell, 5000.0f, 0.0f, 2.0f, StereoPlacement::Stereo);
            setP (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
            setP (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), -30.0f);
            setP (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), -12.0f);
            band (p, 1, FilterType::Bell, 300.0f, 4.0f, 1.0f, StereoPlacement::Stereo);
            setP (p, ParamIDs::kProcessMode, (float) mode);
            settle (p, 2);

            auto loud = transfer (p, 2, 0, 5000.0, 0.5f, 1.0);
            auto gr = p.getProcessingChain().getBand (0)->getCurrentDynamicGainReduction();
            expect (gr < -4.0f, modeName (mode) + ": dynamic band did not react, GR " + juce::String (gr));
            expect (loud[0] < -4.0, modeName (mode) + ": 5 kHz output gain " + juce::String (loud[0]));

            // The static band (in the FIR kernel) is still there
            auto low = transfer (p, 2, 0, 300.0);
            expectWithinAbsoluteError (low[0], 4.0, 0.3, modeName (mode) + " static band");
        }

        beginTest ("Character mode applies in Natural and Linear phase");
        {
            double gains[3] {};
            for (int mode : { 0, 1, 2 })
            {
                AdvancedEQProcessor p;
                p.prepareToPlay (kSr, kBlock);
                band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
                setP (p, ParamIDs::kAnalogMode, 3.0f);   // Aggressive
                setP (p, ParamIDs::kProcessMode, (float) mode);
                settle (p, 2);
                gains[mode] = transfer (p, 2, 0, 1000.0, 0.5f)[0];
            }
            // Aggressive compresses a hot +6 dB signal well below +6 dB, the
            // same way in every mode (it used to be skipped in FIR modes).
            expect (gains[0] < 4.0, "zero latency " + juce::String (gains[0]));
            expectWithinAbsoluteError (gains[1], gains[0], 0.3);
            expectWithinAbsoluteError (gains[2], gains[0], 0.3);
        }

        beginTest ("Band solo works in Linear phase");
        {
            AdvancedEQProcessor p;
            p.prepareToPlay (kSr, kBlock);
            band (p, 0, FilterType::Bell, 1000.0f, 0.0f, 2.0f, StereoPlacement::Stereo);
            setP (p, ParamIDs::kProcessMode, 2.0f);
            settle (p, 2);
            p.setSoloBand (0);
            expectWithinAbsoluteError (transfer (p, 2, 0, 1000.0)[0], 0.0, 0.3);
            expect (transfer (p, 2, 0, 100.0)[0] < -20.0);
        }

        beginTest ("Mono layout: only Stereo-placed bands apply, in every mode");
        for (int mode : { 0, 1, 2 })
        {
            AdvancedEQProcessor p;
            expect (layout (p, juce::AudioChannelSet::mono()));
            p.prepareToPlay (kSr, kBlock);
            band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
            band (p, 1, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Mid);
            setP (p, ParamIDs::kProcessMode, (float) mode);
            settle (p, 1);
            expectWithinAbsoluteError (transfer (p, 1, 0, 1000.0)[0], 6.0, 0.3, modeName (mode));
        }
    }
};

static PhaseModeParityTests phaseModeParityTests;
