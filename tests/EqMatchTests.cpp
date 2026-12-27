/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * EQ Match and the analyzer settings: how close the found bands come, each
 * kind of reference, undo, and what is saved with the session.
 */

#include "TestHelpers.h"
#include "PluginProcessor.h"
#include "analyzer/SpectrumAnalyzer.h"
#include "parameters/ParameterIDs.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
    constexpr double kRate = 48000.0;

    /** Noise with an even spread per octave, through an EQ if there is one. */
    struct Sound
    {
        explicit Sound (int seed, float gainDb = 0.0f, std::vector<EQMatcher::Band> eq = {})
            : random (seed), gain (juce::Decibels::decibelsToGain (gainDb)), filters (eq.size())
        {
            for (size_t i = 0; i < eq.size(); ++i)
            {
                filters[i].prepare (kRate);
                filters[i].setParameters (eq[i].type, eq[i].hz, eq[i].q, eq[i].gain, 12.0);
            }
        }

        void fill (juce::AudioBuffer<float>& b, int firstChannel = 0)
        {
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const float w = random.nextFloat() * 2.0f - 1.0f;       // Paul Kellet's filter
                p[0] = 0.99886f * p[0] + w * 0.0555179f;  p[1] = 0.99332f * p[1] + w * 0.0750759f;
                p[2] = 0.96900f * p[2] + w * 0.1538520f;  p[3] = 0.86650f * p[3] + w * 0.3104856f;
                p[4] = 0.55000f * p[4] + w * 0.5329522f;  p[5] = -0.7616f * p[5] - w * 0.0168980f;
                float x = (p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + w * 0.5362f) * 0.05f * gain;
                p[6] = w * 0.115926f;
                for (auto& f : filters)
                    x = f.processSample (x);
                b.setSample (firstChannel, i, x);
                b.setSample (firstChannel + 1, i, x);
            }
        }

        juce::Random random;
        float gain;
        std::array<float, 7> p {};
        std::vector<CascadedFilter> filters;
    };

    using Bands = std::vector<EQMatcher::Band>;

    /** Feeds audio to a processor and keeps EQ Match reading, as the window does. */
    void play (AdvancedEQProcessor& p, Sound& sound, double seconds, Sound* sidechain = nullptr, const MatchBands* track = nullptr)
    {
        juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), 512);
        juce::MidiBuffer midi;
        for (int block = 0; block < (int) (seconds * kRate / 512.0); ++block)
        {
            buffer.clear();
            sound.fill (buffer);
            if (sidechain != nullptr)
                sidechain->fill (buffer, 2);
            p.processBlock (buffer, midi);
            if (block % 8 == 7)
                p.getEqMatch().update (8 * 512.0 / kRate, track);
        }
        p.getEqMatch().update (0.0);
    }

    MatchBands average (Sound sound, double seconds)
    {
        SpectrumAverager a;
        juce::AudioBuffer<float> buffer (2, 4096);
        for (int i = 0; i < (int) (seconds * kRate / 4096.0); ++i)
        {
            sound.fill (buffer);
            a.push (buffer.getReadPointer (0), buffer.getReadPointer (1), 4096, kRate);
        }
        return a.getAverage();
    }

    /** The largest error of a curve between two frequencies, ignoring level. */
    float shapeError (const MatchBands& a, const MatchBands& b, float lowHz = 40.0f, float highHz = 16000.0f)
    {
        float lowest = 1000.0f, highest = -1000.0f;
        for (int i = 0; i < pfs::link::kNumBands; ++i)
        {
            const float hz = pfs::link::bandToHz ((float) i);
            if (hz < lowHz || hz > highHz)
                continue;
            lowest = juce::jmin (lowest, a[(size_t) i] - b[(size_t) i]);
            highest = juce::jmax (highest, a[(size_t) i] - b[(size_t) i]);
        }
        return 0.5f * (highest - lowest);
    }

    int usedBands (AdvancedEQProcessor& p)
    {
        int used = 0;
        for (int b = 0; b < Constants::kMaxBands; ++b)
            used += p.getBandEditor().isUsed (b) ? 1 : 0;
        return used;
    }

    /** The curve that the plugin's bands make now. */
    MatchBands curveOf (AdvancedEQProcessor& p)
    {
        Bands bands;
        auto& e = p.getBandEditor();
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (e.isUsed (b))
                bands.push_back ({ e.getType (b), e.get (b, ParamIDs::kFrequency), e.get (b, ParamIDs::kGain), e.get (b, ParamIDs::kQ) });
        return EQMatcher::response (bands, kRate);
    }

    const Bands& targetEq()
    {
        static const Bands eq { { FilterType::LowShelf, 150.0f, 5.0f, 1.0f },
                                { FilterType::Bell, 900.0f, -6.0f, 1.2f },
                                { FilterType::HighShelf, 6000.0f, 4.0f, 1.0f } };
        return eq;
    }
}

class EqMatchTests : public juce::UnitTest
{
public:
    EqMatchTests() : juce::UnitTest ("EQ match", "AdvancedEQ") {}

    void runTest() override
    {
        testMatcher();
        testThisTrack();
        testOtherReferences();
        testFiles();
        testState();
        testAnalyzerView();
    }

private:
    void testMatcher()
    {
        const auto wanted = EQMatcher::response (targetEq(), kRate);
        MatchBands current;
        for (int b = 0; b < pfs::link::kNumBands; ++b)
            current[(size_t) b] = -30.0f - 0.1f * (float) b;

        const auto referenceFor = [&] (float level)
        {
            auto r = current;
            for (size_t b = 0; b < r.size(); ++b)
                r[b] += wanted[b] + level;
            return r;
        };

        beginTest ("Finds the EQ between two spectra, however loud they are");
        for (float level : { 0.0f, 25.0f, -40.0f })
        {
            const auto bands = EQMatcher::fit (EQMatcher::compare (referenceFor (level), current, 6), 6, kRate);
            expect ((int) bands.size() <= 4, "three bands made it, about three are enough");
            const float error = shapeError (EQMatcher::response (bands, kRate), wanted);
            expectLessThan (error, 0.8f, "level " + juce::String (level));
            for (const auto& b : bands)
            {
                logMessage (juce::String (b.hz, 0) + " Hz, " + juce::String (b.gain, 1) + " dB, Q " + juce::String (b.q, 2));
                expect (std::abs (b.gain) < 9.0f, "no two bands fight each other");
            }
        }

        beginTest ("Equal spectra need no bands");
        expectEquals ((int) EQMatcher::fit (EQMatcher::compare (current, current, 12), 12, kRate).size(), 0);

        beginTest ("More bands follow the difference more closely, and it stays quick");
        {
            juce::Random random (5);
            Bands busy;
            for (int i = 0; i < 14; ++i)
                busy.push_back ({ FilterType::Bell, 40.0f * std::pow (2.0f, 0.62f * (float) i), random.nextFloat() * 14.0f - 7.0f, 3.0f });
            const auto shape = EQMatcher::response (busy, kRate);
            auto reference = current;
            for (size_t b = 0; b < reference.size(); ++b)
                reference[b] += shape[b];

            float last = 1000.0f;
            for (int count : { 1, 4, 12, 24 })
            {
                const auto start = juce::Time::getMillisecondCounterHiRes();
                const auto bands = EQMatcher::fit (EQMatcher::compare (reference, current, count), count, kRate);
                const double ms = juce::Time::getMillisecondCounterHiRes() - start;
                const float error = shapeError (EQMatcher::response (bands, kRate), shape);
                logMessage (juce::String (count) + " bands: " + juce::String ((int) bands.size()) + " used, error " + juce::String (error, 2) + " dB, " + juce::String (ms, 1) + " ms");
                expect ((int) bands.size() <= count);
                expect (error < last + 0.3f);
                last = error;
               #if ! JUCE_DEBUG
                expectLessThan (ms, 1000.0);
               #endif
            }
            expectLessThan (last, 1.5f);
        }

        beginTest ("Where this track has nothing, nothing is boosted, and the range above does not suffer");
        {
            auto quietLows = current;
            for (int b = 0; b < 25; ++b)
                quietLows[(size_t) b] = -115.0f;
            const auto bands = EQMatcher::fit (EQMatcher::compare (current, quietLows, 8), 8, kRate);
            const auto response = EQMatcher::response (bands, kRate);
            for (int b = 0; b < pfs::link::kNumBands; ++b)
                if (b < 15 || b > 25)
                    expectWithinAbsoluteError (response[(size_t) b], 0.0f, 3.0f, juce::String (b));
        }
    }

    void prepare (AdvancedEQProcessor& p)
    {
        p.enableAllBuses();
        p.setRateAndBufferSizeDetails (kRate, 512);
        p.prepareToPlay (kRate, 512);
    }

    void testThisTrack()
    {
        beginTest ("Records a part of this track and matches another to it; bands already there count");
        AdvancedEQProcessor p;
        prepare (p);
        auto& match = p.getEqMatch();
        const int before = p.getBandEditor().add (3000.0f, 6.0f, FilterType::Bell, 1.0f);
        p.getAPVTS().copyState();
        p.getUndoManager().beginNewTransaction();

        match.setOpen (true);
        match.setSource (EqMatch::Source::thisTrack, "This track");
        match.setRecording (true);
        expect (! match.isListening(), "one sound cannot be both");
        p.getBandEditor().set (before, ParamIDs::kGain, 0.0f);
        Sound reference (1, -12.0f, targetEq());
        play (p, reference, 15.0);
        match.setRecording (false);
        expect (! match.isReady());

        p.getBandEditor().set (before, ParamIDs::kGain, 6.0f);
        Sound own (2);
        play (p, own, 1.0);                 // let the gain settle
        match.setListening (true);
        play (p, own, 15.0);
        expect (match.isReady());

        expectEquals (usedBands (p), 1);
        expect (match.match());
        expect (usedBands (p) > 1 && usedBands (p) <= 9);
        const float error = shapeError (curveOf (p), EQMatcher::response (targetEq(), kRate));
        logMessage ("error " + juce::String (error, 2) + " dB");
        expectLessThan (error, 1.2f, "the old band and the new ones together make the target");

        beginTest ("The sound itself comes close to the reference");
        {
            juce::AudioBuffer<float> b (p.getTotalNumInputChannels(), 512);
            juce::MidiBuffer midi;
            SpectrumAverager heard;
            for (int i = 0; i < 1400; ++i)
            {
                b.clear();
                own.fill (b);
                p.processBlock (b, midi);
                if (i > 100)
                    heard.push (b.getReadPointer (0), b.getReadPointer (1), 512, kRate);
            }
            expectLessThan (shapeError (heard.getAverage(), average (Sound (3, 0.0f, targetEq()), 15.0), 60.0f), 2.0f);
        }

        beginTest ("The slider changes the number of bands; it is all one undo step");
        match.setNumBands (2);
        expectEquals (usedBands (p), 3);
        match.setNumBands (6);
        expect (usedBands (p) > 3);
        match.finish();
        expect (! match.isMatched());
        expect (p.getUndoManager().undo());
        expectEquals (usedBands (p), 1);
        expect (p.getBandEditor().isUsed (before));
        expect (p.getUndoManager().redo());
        expect (usedBands (p) > 3);
        expect (p.getUndoManager().undo());

        beginTest ("Back removes the bands and keeps what was heard");
        match.restart();
        match.setListening (true);
        play (p, own, 3.0);
        expect (match.match());
        expect (usedBands (p) > 1);
        const double seconds = match.getOwn().getSeconds();
        match.goBack();
        expectEquals (usedBands (p), 1);
        expect (match.isReady());
        expectWithinAbsoluteError (match.getOwn().getSeconds(), seconds, 1.0e-9);

        beginTest ("After an undo or other settings the slider leaves the bands alone");
        expect (match.match());
        expect (p.getUndoManager().undo());
        match.setNumBands (10);
        expect (! match.isMatched());
        expectEquals (usedBands (p), 1);

        beginTest ("With all bands in use there is no match");
        while (p.getBandEditor().add (1000.0f, 0.0f) >= 0) {}
        match.setListening (true);
        play (p, own, 3.0);
        expectEquals (match.getMaxBands(), 0);
        expect (! match.match());

        beginTest ("Silence does not count, and a closed window hears nothing");
        Sound silence (4, -200.0f);
        play (p, silence, 1.0);             // let the filters ring out
        match.restart();
        play (p, silence, 2.0);
        expectEquals (match.getOwn().getSeconds(), 0.0);
        match.setOpen (false);
        expect (! match.outputTap.isActive());
        play (p, own, 2.0);
        expectEquals (match.getOwn().getSeconds(), 0.0);
    }

    void testOtherReferences()
    {
        const auto target = EQMatcher::response (targetEq(), kRate);

        beginTest ("The sidechain input as the reference, heard at the same time");
        {
            AdvancedEQProcessor p;
            prepare (p);
            expectEquals (p.getTotalNumInputChannels(), 4);
            auto& match = p.getEqMatch();
            match.setOpen (true);
            match.setSource (EqMatch::Source::sidechain, "Sidechain");
            Sound own (2), side (1, 6.0f, targetEq());
            play (p, own, 15.0, &side);
            expect (match.isReady());
            expect (match.match());
            expectLessThan (shapeError (curveOf (p), target), 1.2f);
        }

        beginTest ("The levels of another track as the reference");
        {
            AdvancedEQProcessor p;
            prepare (p);
            auto& match = p.getEqMatch();
            match.setOpen (true);
            match.setSource (EqMatch::Source::otherTrack, "Guitar");
            Sound own (2);
            const auto levels = average (Sound (1, 0.0f, targetEq()), 15.0);
            play (p, own, 15.0, nullptr, &levels);
            expect (match.match());
            expectLessThan (shapeError (curveOf (p), target), 1.2f);
        }

        beginTest ("Characters that tighten bells are allowed for");
        {
            AdvancedEQProcessor p;
            prepare (p);
            auto* character = p.getAPVTS().getParameter (ParamIDs::kAnalogMode);
            character->setValueNotifyingHost (1.0f);
            auto& match = p.getEqMatch();
            match.setOpen (true);
            match.setSource (EqMatch::Source::otherTrack, "Guitar");
            Sound own (2);
            const auto levels = average (Sound (1, 0.0f, targetEq()), 10.0);
            play (p, own, 10.0, nullptr, &levels);
            expect (match.match());
            const float tightening = ProcessingChain::proportionalQFor ((int) p.getAPVTS().getRawParameterValue (ParamIDs::kAnalogMode)->load(), false);
            expect (tightening > 0.0f);
            Bands heard;
            auto& e = p.getBandEditor();
            for (int b : match.getBands())
            {
                const float gain = e.get (b, ParamIDs::kGain), q = e.get (b, ParamIDs::kQ);
                heard.push_back ({ e.getType (b), e.get (b, ParamIDs::kFrequency), gain,
                                   e.getType (b) == FilterType::Bell ? EqBand::tightenQ (q, gain, tightening) : q });
            }
            expectLessThan (shapeError (EQMatcher::response (heard, kRate), target), 1.4f);
        }
    }

    void testFiles()
    {
        const auto folder = juce::File::createTempFile ("eqmatch");
        folder.createDirectory();
        const auto target = EQMatcher::response (targetEq(), kRate);

        const auto waitForFile = [] (EqMatch& match)
        {
            for (int i = 0; i < 1000 && match.isLoading(); ++i)
            {
                juce::Thread::sleep (10);
                match.update (0.01);
            }
        };

        beginTest ("An audio file as the reference");
        const auto wav = folder.getChildFile ("reference.wav");
        {
            juce::AudioBuffer<float> audio (2, (int) kRate * 15);
            Sound (1, -6.0f, targetEq()).fill (audio);
            juce::WavAudioFormat format;
            std::unique_ptr<juce::OutputStream> stream = wav.createOutputStream();
            const auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (kRate).withNumChannels (2).withBitsPerSample (24));
            expect (writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        }
        expect (EqMatch::isAudioFile (wav));
        expect (! EqMatch::isAudioFile (folder.getChildFile ("notes.txt")));
        const auto saved = folder.getChildFile (juce::String ("My sound") + EqMatch::kReferenceExtension);
        {
            AdvancedEQProcessor p;
            p.setRateAndBufferSizeDetails (kRate, 512);
            p.prepareToPlay (kRate, 512);
            auto& match = p.getEqMatch();
            match.setOpen (true);
            match.loadFile (wav);
            waitForFile (match);
            expect (match.getError().isEmpty());
            expectWithinAbsoluteError (match.getReference().getSeconds(), 15.0, 0.2);
            Sound own (2);
            play (p, own, 15.0);
            expect (match.saveReference (saved));
            expect (match.match());
            expectLessThan (shapeError (curveOf (p), target), 1.2f);
        }

        beginTest ("A saved reference comes back as it was");
        {
            AdvancedEQProcessor p;
            auto& match = p.getEqMatch();
            match.loadFile (saved);
            expect (match.getSource() == EqMatch::Source::stored);
            expectEquals (match.getSourceName(), juce::String ("My sound"));
            SpectrumAverager fromWav;
            juce::AudioBuffer<float> audio (2, (int) kRate * 15);
            Sound (1, -6.0f, targetEq()).fill (audio);
            fromWav.push (audio.getReadPointer (0), audio.getReadPointer (1), audio.getNumSamples(), kRate);
            expectLessThan (shapeError (match.getReference().getAverage(), fromWav.getAverage()), 0.02f);
        }

        beginTest ("Files that cannot be used say so");
        {
            AdvancedEQProcessor p;
            auto& match = p.getEqMatch();
            const auto broken = folder.getChildFile ("broken.wav");
            broken.replaceWithText ("this is no audio");
            match.loadFile (broken);
            waitForFile (match);
            expect (match.getError().isNotEmpty() && ! match.isLoading());

            for (const char* text : { "", "{}", "{\"advancedEqReference\":1,\"levelsDb\":[1,2,3]}", "[1]" })
            {
                saved.replaceWithText (text);
                match.loadFile (saved);
                expect (match.getError().isNotEmpty());
                expectEquals (match.getReference().getSeconds(), 0.0);
            }
        }

        beginTest ("The plugin can go away while a file is being read");
        {
            AdvancedEQProcessor p;
            p.getEqMatch().loadFile (wav);
        }
        folder.deleteRecursively();
    }

    void testState()
    {
        beginTest ("The look of the analyzer is saved with the session; older sessions get the defaults");
        AdvancedEQProcessor p;
        auto& view = p.getAnalyzerView();
        juce::MemoryBlock old;
        {
            AdvancedEQProcessor fresh;
            fresh.getStateInformation (old);
            auto xml = juce::AudioProcessor::getXmlFromBinary (old.getData(), (int) old.getSize());
            xml->removeChildElement (xml->getChildByName ("AnalyzerView"), true);
            juce::AudioProcessor::copyXmlToBinary (*xml, old);
        }
        view.range = 120;
        view.tilt = 4.5f;
        view.showPre = false;
        view.showSidechain = true;
        juce::MemoryBlock state;
        p.getStateInformation (state);

        AdvancedEQProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        expectEquals (q.getAnalyzerView().range.load(), 120);
        expectEquals (q.getAnalyzerView().tilt.load(), 4.5f);
        expect (! q.getAnalyzerView().showPre && q.getAnalyzerView().showPost && q.getAnalyzerView().showSidechain);
        expect (! q.getAPVTS().copyState().getChildWithName ("AnalyzerView").isValid(), "not part of A/B and undo");

        q.setStateInformation (old.getData(), (int) old.getSize());
        expectEquals (q.getAnalyzerView().range.load(), 90);
        expectEquals (q.getAnalyzerView().tilt.load(), 0.0f);
        expect (q.getAnalyzerView().showPre && ! q.getAnalyzerView().showSidechain);
    }

    void testAnalyzerView()
    {
        beginTest ("The sidechain spectrum shows the sidechain, and only while it is wanted");
        AdvancedEQProcessor p;
        prepare (p);
        p.editorOpened();
        juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), 512);
        juce::MidiBuffer midi;
        const auto run = [&]
        {
            for (int block = 0; block < 40; ++block)
            {
                buffer.clear();
                for (int i = 0; i < 512; ++i)
                    buffer.setSample (2, i, (float) std::sin (2.0 * TestHelpers::kPi * 1000.0 * (block * 512 + i) / kRate));
                p.processBlock (buffer, midi);
            }
        };
        auto& magnitudes = p.getFFTProcessorSidechain().getMagnitudeBuffer();
        run();
        expect (! magnitudes.swapRead());
        p.getAnalyzerView().showSidechain = true;
        run();
        expect (magnitudes.swapRead());
        const auto* data = magnitudes.getReadPointer();
        const int loudest = (int) (std::max_element (data, data + p.getFFTProcessorSidechain().getNumBins()) - data);
        expectWithinAbsoluteError (loudest * kRate / p.getFFTProcessorSidechain().getCurrentFFTSize(), 1000.0, 12.0);

        beginTest ("A tilt leaves 1 kHz where it is and lifts the highs");
        const auto levelAt = [&] (float tilt, int point)
        {
            SpectrumAnalyzer analyzer;
            analyzer.prepare (Constants::kCurveResolution);
            analyzer.setSmoothing (0.0f);
            analyzer.setTiltSlope (tilt);
            run();
            analyzer.update (p.getFFTProcessorSidechain(), 100.0f, 100.0f);
            return analyzer.getSmoothedMagnitudes()[(size_t) point];
        };
        const auto pointAt = [] (float hz) { return juce::roundToInt (MathUtils::frequencyToNormalized (hz) * (float) (Constants::kCurveResolution - 1)); };
        expectWithinAbsoluteError (levelAt (4.5f, pointAt (1000.0f)) - levelAt (0.0f, pointAt (1000.0f)), 0.0f, 0.3f);
        expectWithinAbsoluteError (levelAt (4.5f, pointAt (8000.0f)) - levelAt (0.0f, pointAt (8000.0f)), 13.5f, 1.5f);
        p.editorClosed();
    }
};

static EqMatchTests eqMatchTests;
