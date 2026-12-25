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
               StereoPlacement placement, float slope = 12.0f)
    {
        setP (p, ParamIDs::bandParam (b, ParamIDs::kActive), 1.0f);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kType), (float) (int) type);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kFrequency), freq);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kGain), gain);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kQ), q);
        setP (p, ParamIDs::bandParam (b, ParamIDs::kSlope), slope);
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

    /** Push the parameters to the DSP with the FIR kernels installed.
        Deterministic: in non-realtime mode the kernels are designed and
        installed synchronously inside processBlock (no sleeps, no waiting
        on background threads); the extra blocks cover the 20 ms crossfade
        if this is a change after audio has already been processed. */
    void settle (AdvancedEQProcessor& p, int numCh)
    {
        p.setNonRealtime (true);
        processSilence (p, numCh, 4);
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
            setP (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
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

//==============================================================================
namespace
{
    bool enableSidechain (AdvancedEQProcessor& p, bool enabled)
    {
        auto l = p.getBusesLayout();
        if (l.inputBuses.size() < 2)
            return false;
        l.inputBuses.getReference (1) = enabled ? juce::AudioChannelSet::stereo()
                                                : juce::AudioChannelSet::disabled();
        return p.setBusesLayout (l);
    }

    /** Runs `seconds` with a 1 kHz sine of `mainAmp` on the main bus and of
        scAmpL / scAmpR on the sidechain bus; returns the band's GR (dB) and
        writes the main output gain (dB, channel 0) to `outGainDb`. */
    float runKeyed (AdvancedEQProcessor& p, float mainAmp, float scAmpL, float scAmpR,
                    double& outGainDb, double seconds = 0.6)
    {
        const int numCh = p.getTotalNumInputChannels();
        juce::AudioBuffer<float> b (juce::jmax (numCh, 2), kBlock);
        juce::MidiBuffer midi;
        const int blocks = (int) (seconds * kSr / kBlock);
        double inSq = 0.0, outSq = 0.0;
        int64_t n = 0;
        for (int blk = 0; blk < blocks; ++blk)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                const float v = (float) std::sin (2.0 * TestHelpers::kPi * 1000.0 * (double) (n + i) / kSr);
                b.setSample (0, i, mainAmp * v);
                b.setSample (1, i, mainAmp * v);
                if (numCh >= 4)
                {
                    b.setSample (2, i, scAmpL * v);
                    b.setSample (3, i, scAmpR * v);
                }
            }
            n += kBlock;
            p.processBlock (b, midi);
            if (blk >= blocks / 2)
                for (int i = 0; i < kBlock; ++i)
                {
                    const double x = mainAmp * std::sin (2.0 * TestHelpers::kPi * 1000.0 * (double) (n - kBlock + i) / kSr);
                    inSq += x * x;
                    outSq += (double) b.getSample (0, i) * b.getSample (0, i);
                }
        }
        outGainDb = 10.0 * std::log10 (std::max (outSq, 1e-30) / std::max (inSq, 1e-30));
        return p.getProcessingChain().getBand (0)->getCurrentDynamicGainReduction();
    }

    void keyedBand (AdvancedEQProcessor& p, bool external, StereoPlacement placement = StereoPlacement::Stereo)
    {
        band (p, 0, FilterType::Bell, 1000.0f, 0.0f, 1.0f, placement);
        setP (p, ParamIDs::bandParam (0, ParamIDs::kDynEnabled), 1.0f);
        setP (p, ParamIDs::bandParam (0, ParamIDs::kDynAuto), 0.0f);
        setP (p, ParamIDs::bandParam (0, ParamIDs::kDynThresh), -30.0f);
        setP (p, ParamIDs::bandParam (0, ParamIDs::kDynRange), -12.0f);
        setP (p, ParamIDs::bandParam (0, ParamIDs::kDynSidechain), external ? 1.0f : 0.0f);
    }
}

class ExternalSidechainTests : public juce::UnitTest
{
public:
    ExternalSidechainTests() : juce::UnitTest ("External sidechain", "AdvancedEQ") {}

    void runTest() override
    {
        struct Case { int mode; int oversample; };
        const Case cases[] = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 1, 0 }, { 2, 0 } };

        beginTest ("External sidechain keys the dynamic band (every mode, oversampling)");
        for (auto c : cases)
        {
            const auto label = modeName (c.mode) + " os " + juce::String (c.oversample);
            double out = 0.0;

            {   // loud key, quiet programme: band ducks the programme
                AdvancedEQProcessor p;
                expect (enableSidechain (p, true));
                p.prepareToPlay (kSr, kBlock);
                keyedBand (p, true);
                setP (p, ParamIDs::kProcessMode, (float) c.mode);
                setP (p, ParamIDs::kOversample, (float) c.oversample);
                settle (p, 4);
                const float gr = runKeyed (p, 0.01f, 0.5f, 0.5f, out);
                expect (gr < -6.0f, label + ": loud key, GR " + juce::String (gr));
                expect (out < -6.0, label + ": programme not ducked, " + juce::String (out) + " dB");
            }
            {   // silent key, loud programme: nothing happens
                AdvancedEQProcessor p;
                expect (enableSidechain (p, true));
                p.prepareToPlay (kSr, kBlock);
                keyedBand (p, true);
                setP (p, ParamIDs::kProcessMode, (float) c.mode);
                setP (p, ParamIDs::kOversample, (float) c.oversample);
                settle (p, 4);
                const float gr = runKeyed (p, 0.5f, 0.0f, 0.0f, out);
                expect (gr > -0.5f, label + ": silent key, GR " + juce::String (gr));
                expectWithinAbsoluteError (out, 0.0, 0.3, label + ": silent key output");
            }
        }

        beginTest ("Main source ignores the sidechain bus");
        {
            AdvancedEQProcessor p;
            expect (enableSidechain (p, true));
            p.prepareToPlay (kSr, kBlock);
            keyedBand (p, false);
            settle (p, 4);
            double out = 0.0;
            const float gr = runKeyed (p, 0.01f, 0.5f, 0.5f, out);
            expect (gr > -0.5f, "GR " + juce::String (gr));
        }

        beginTest ("Left band is keyed by the sidechain's left channel; Side band by its side");
        {
            AdvancedEQProcessor p;
            expect (enableSidechain (p, true));
            p.prepareToPlay (kSr, kBlock);
            keyedBand (p, true, StereoPlacement::Left);
            settle (p, 4);
            double out = 0.0;
            expect (runKeyed (p, 0.01f, 0.0f, 0.5f, out) > -0.5f, "right-only key must not trigger a Left band");
            expect (runKeyed (p, 0.01f, 0.5f, 0.0f, out) < -6.0f, "left key must trigger a Left band");

            AdvancedEQProcessor q;
            expect (enableSidechain (q, true));
            q.prepareToPlay (kSr, kBlock);
            keyedBand (q, true, StereoPlacement::Side);
            settle (q, 4);
            expect (runKeyed (q, 0.01f, 0.5f, 0.5f, out) > -0.5f, "mono (mid-only) key must not trigger a Side band");
            expect (runKeyed (q, 0.01f, 0.5f, -0.5f, out) < -6.0f, "side key must trigger a Side band");
        }

        beginTest ("External with no sidechain bus falls back to the band's own signal");
        {
            AdvancedEQProcessor p;
            expect (enableSidechain (p, false));
            p.prepareToPlay (kSr, kBlock);
            keyedBand (p, true);
            settle (p, 2);
            double out = 0.0;
            expect (runKeyed (p, 0.5f, 0.0f, 0.0f, out) < -6.0f);
        }
    }
};

static ExternalSidechainTests externalSidechainTests;

//==============================================================================
namespace
{
    /** Renders a 1 kHz sine (amp 0.1) on both channels of a stereo processor
        in a tight loop with the given block sizes; returns channel 0. */
    std::vector<float> renderSine (AdvancedEQProcessor& p, int totalSamples,
                                   const std::function<int (int)>& blockSizeAt,
                                   const std::function<void (int)>& beforeBlock = {})
    {
        std::vector<float> out ((size_t) totalSamples);
        juce::AudioBuffer<float> b (2, 4096);
        juce::MidiBuffer midi;

        for (int pos = 0, blk = 0; pos < totalSamples; ++blk)
        {
            const int n = juce::jmin (blockSizeAt (blk), totalSamples - pos);
            if (beforeBlock)
                beforeBlock (pos);

            b.setSize (2, n, false, false, true);
            for (int i = 0; i < n; ++i)
            {
                const auto v = (float) (0.1 * std::sin (2.0 * TestHelpers::kPi * 1000.0 * (double) (pos + i) / kSr));
                b.setSample (0, i, v);
                b.setSample (1, i, v);
            }
            p.processBlock (b, midi);
            std::copy (b.getReadPointer (0), b.getReadPointer (0) + n, out.begin() + pos);
            pos += n;
        }
        return out;
    }

    double windowGainDb (const std::vector<float>& y, int start, int len, int latency)
    {
        double outSq = 0.0, inSq = 0.0;
        for (int i = start; i < start + len; ++i)
        {
            const double x = 0.1 * std::sin (2.0 * TestHelpers::kPi * 1000.0 * (double) (i - latency) / kSr);
            inSq += x * x;
            outSq += (double) y[(size_t) i] * y[(size_t) i];
        }
        return 10.0 * std::log10 (std::max (outSq, 1e-30) / std::max (inSq, 1e-30));
    }

    float maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b, int from, int to)
    {
        float m = 0.0f;
        for (int i = from; i < to; ++i)
            m = std::max (m, std::abs (a[(size_t) i] - b[(size_t) i]));
        return m;
    }
}

/** Offline (non-realtime) renders in Natural/Linear Phase: a bounce calls
    processBlock as fast as it can, so nothing may depend on background
    threads catching up. Previously the first 2.5-10 s of a fast bounce on an
    M3 passed unprocessed audio. */
class OfflineRenderTests : public juce::UnitTest
{
public:
    OfflineRenderTests() : juce::UnitTest ("Offline render", "AdvancedEQ") {}

    void runTest() override
    {
        const int total = (int) (0.5 * kSr);

        for (int mode : { 1, 2 })
        {
            beginTest (modeName (mode) + ": fast offline render is boosted from the first post-latency sample");
            {
                // Reference: same settings, kernels in place long before the signal
                AdvancedEQProcessor ref;
                ref.prepareToPlay (kSr, kBlock);
                setP (ref, ParamIDs::kProcessMode, (float) mode);
                band (ref, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
                settle (ref, 2);
                ref.reset();
                ref.prepareToPlay (kSr, kBlock);   // clean state, same (installed) kernels
                const auto expected = renderSine (ref, total, [] (int) { return kBlock; });

                // Device under test: prepared, settings arrive, then a tight loop
                AdvancedEQProcessor p;
                p.setNonRealtime (true);
                p.prepareToPlay (kSr, kBlock);
                setP (p, ParamIDs::kProcessMode, (float) mode);
                band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
                const auto y = renderSine (p, total, [] (int) { return kBlock; });
                const int latency = p.getLatencySamples();

                expectLessThan (maxAbsDiff (y, expected, 0, total), 1.0e-4f,
                                "output matches the settled reference from sample 0");
                // 1 kHz is the bell centre: +6 dB right after the latency
                // (first 20 ms window, after a 5 ms onset), and later.
                expectWithinAbsoluteError (windowGainDb (y, latency + 240, 960, latency), 6.0, 0.5,
                                           "boost in the first 20 ms");
                expectWithinAbsoluteError (windowGainDb (y, total - 4800, 4800, latency), 6.0, 0.2,
                                           "boost at the end");
            }

            beginTest (modeName (mode) + ": parameter change mid-render applies deterministically");
            {
                const int changeAt = 12 * kBlock;   // between blocks, like host automation

                AdvancedEQProcessor p;
                p.setNonRealtime (true);
                p.prepareToPlay (kSr, kBlock);
                setP (p, ParamIDs::kProcessMode, (float) mode);
                band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
                const auto y = renderSine (p, total, [] (int) { return kBlock; },
                                           [&] (int pos)
                                           {
                                               if (pos == changeAt)
                                                   setP (p, ParamIDs::bandParam (0, ParamIDs::kGain), -6.0f);
                                           });

                AdvancedEQProcessor ref;
                ref.setNonRealtime (true);
                ref.prepareToPlay (kSr, kBlock);
                setP (ref, ParamIDs::kProcessMode, (float) mode);
                band (ref, 0, FilterType::Bell, 1000.0f, -6.0f, 1.0f, StereoPlacement::Stereo);
                const auto expected = renderSine (ref, total, [] (int) { return kBlock; });

                // The new kernel convolves the existing input history, so once
                // the crossfade is over the output equals a render that had
                // -6 dB from the start, sample for sample.
                const int xfade = mode == 1 ? p.getProcessingChain().getNaturalPhaseEngine().getCrossfadeLength()
                                            : p.getProcessingChain().getLinearPhaseEngine().getCrossfadeLength();
                expectLessThan (maxAbsDiff (y, expected, changeAt + xfade, total), 1.0e-4f,
                                "matches -6 dB reference after the crossfade");
                const int latency = p.getLatencySamples();
                expectWithinAbsoluteError (windowGainDb (y, changeAt - 2400, 2400, latency), 6.0, 0.3,
                                           "+6 dB before the change");
                expectWithinAbsoluteError (windowGainDb (y, changeAt + xfade + latency + 480, 1920, latency),
                                           -6.0, 0.3, "-6 dB right after the change");
            }

            beginTest (modeName (mode) + ": any host block sizes give the same output");
            {
                auto run = [&] (const std::function<int (int)>& sizes)
                {
                    AdvancedEQProcessor p;
                    p.setNonRealtime (true);
                    p.prepareToPlay (kSr, kBlock);
                    setP (p, ParamIDs::kProcessMode, (float) mode);
                    band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
                    band (p, 1, FilterType::HighShelf, 5000.0f, -3.0f, 0.7f, StereoPlacement::Mid);
                    return renderSine (p, total / 2, sizes);
                };

                const auto fixed = run ([] (int) { return kBlock; });
                juce::Random rng (1234);
                std::vector<int> sizes;
                for (int i = 0; i < 2000; ++i)
                    sizes.push_back (1 + rng.nextInt (kBlock));
                const auto varied = run ([&] (int blk) { return sizes[(size_t) blk % sizes.size()]; });
                expectLessThan (maxAbsDiff (fixed, varied, 0, total / 2), 1.0e-5f);
            }
        }

        beginTest ("Real time: prepareToPlay installs kernels before the first block");
        {
            AdvancedEQProcessor p;
            setP (p, ParamIDs::kProcessMode, 2.0f);
            band (p, 0, FilterType::Bell, 1000.0f, 6.0f, 1.0f, StereoPlacement::Stereo);
            p.prepareToPlay (kSr, kBlock);   // realtime (default)
            const auto y = renderSine (p, total, [] (int) { return kBlock; });
            const int latency = p.getLatencySamples();
            expectWithinAbsoluteError (windowGainDb (y, latency + 240, 960, latency), 6.0, 0.5);
        }
    }
};

static OfflineRenderTests offlineRenderTests;
