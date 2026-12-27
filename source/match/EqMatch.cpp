/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EqMatch.h"
#include "../dsp/ProcessingChain.h"
#include "../utils/Constants.h"
#include <juce_audio_formats/juce_audio_formats.h>

/** Averages an audio file on its own thread. */
class EqMatch::Loader : private juce::Thread
{
public:
    explicit Loader (const juce::File& fileToRead) : juce::Thread ("EQ Match file"), file (fileToRead) { startThread(); }
    ~Loader() override { stopThread (10000); }

    bool isDone() const { return ! isThreadRunning(); }

    // Once done
    SpectrumAverager average;
    bool couldRead = false;

    static juce::AudioFormatManager& formats()
    {
        static auto manager = []
        {
            auto m = std::make_unique<juce::AudioFormatManager>();
            m->registerBasicFormats();
            return m;
        }();
        return *manager;
    }

private:
    void run() override
    {
        const std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return;

        // At most 20 minutes, as pieces of 10 s from the whole length
        const auto piece = (juce::int64) (10.0 * reader->sampleRate);
        const auto pieces = (reader->lengthInSamples + piece - 1) / piece;
        const auto step = juce::jmax ((juce::int64) 1, (pieces + 119) / 120);

        constexpr int block = 16384;
        juce::AudioBuffer<float> buffer (2, block);
        for (juce::int64 p = 0; p < pieces; p += step)
        {
            if (step > 1)
                average.startNewPiece();
            const auto end = juce::jmin (reader->lengthInSamples, (p + 1) * piece);
            for (auto position = p * piece; position < end; position += block)
            {
                if (threadShouldExit())
                    return;
                const int count = (int) juce::jmin ((juce::int64) block, end - position);
                if (! reader->read (&buffer, 0, count, position, true, true))
                    return;
                average.push (buffer.getReadPointer (0), buffer.getReadPointer (1), count, reader->sampleRate);
            }
        }
        couldRead = true;
    }

    const juce::File file;
};

//==============================================================================
EqMatch::EqMatch (juce::AudioProcessorValueTreeState& state, juce::UndoManager& undo, BandEditor& editor)
    : apvts (state), undoManager (undo), bandEditor (editor)
{
}

EqMatch::~EqMatch() = default;

void EqMatch::prepare (double sampleRate)
{
    outputTap.setSampleRate (sampleRate);
    sidechainTap.setSampleRate (sampleRate);
}

void EqMatch::updateTaps()
{
    const bool analysing = open && ! matched;
    outputTap.setActive (analysing && (listening || recording));
    sidechainTap.setActive (analysing && source == Source::sidechain);
}

void EqMatch::setOpen (bool shouldBeOpen)
{
    open = shouldBeOpen;
    if (! open)
    {
        recording = false;
        if (matched)
            finish();
        if (source == Source::otherTrack)       // the next window numbers the tracks anew
            source = Source::stored;
    }
    updateTaps();
}

void EqMatch::update (double secondsSinceLast, const MatchBands* otherTrack)
{
    if (loader != nullptr && loader->isDone())
    {
        reference = std::move (loader->average);
        if (! loader->couldRead)
            error = "This file cannot be read";
        else if (reference.getSeconds() <= 0.0)
            error = "This file is silent";
        loader.reset();
    }

    if (matched && ! ownsBands())
        finish();

    if (open && ! matched)
    {
        auto& heard = recording ? reference : own;
        outputTap.read ([&] (const float* l, const float* r, int n) { heard.push (l, r, n, outputTap.getSampleRate()); });
        sidechainTap.read ([&] (const float* l, const float* r, int n) { reference.push (l, r, n, sidechainTap.getSampleRate()); });
        if (source == Source::otherTrack && otherTrack != nullptr)
            reference.addBands (*otherTrack, secondsSinceLast);
        refreshDifference();
    }
}

void EqMatch::refreshDifference()
{
    difference.reset();
    targetOffset = 0.0f;
    if (own.getSeconds() >= kMinSeconds && reference.getSeconds() >= kMinSeconds && ! isLoading())
        difference = EQMatcher::compare (reference.getAverage(), own.getAverage(), numBands);
}

void EqMatch::restart()
{
    if (! recording)
        outputTap.read ([] (const float*, const float*, int) {});     // heard, but not looked at yet
    own.reset();
    refreshDifference();
}

void EqMatch::setListening (bool shouldListen)
{
    listening = shouldListen;
    if (listening)
        recording = false;
    updateTaps();
}

void EqMatch::setSource (Source newSource, const juce::String& name)
{
    loader.reset();
    error.clear();
    recording = false;
    source = newSource;
    sourceName = name;
    reference.reset();
    updateTaps();
    refreshDifference();
}

void EqMatch::setRecording (bool shouldRecord)
{
    if (source != Source::thisTrack || shouldRecord == recording)
        return;
    recording = shouldRecord;
    if (recording)
    {
        // The same audio cannot be both. Listening stays off afterwards, as
        // the reference part is probably still playing.
        listening = false;
        reference.reset();
    }
    updateTaps();
}

//==============================================================================
bool EqMatch::isAudioFile (const juce::File& file)
{
    return Loader::formats().findFormatForFileExtension (file.getFileExtension()) != nullptr;
}

void EqMatch::loadAudioFile (const juce::File& file)
{
    setSource (Source::stored, file.getFileName());
    loader = std::make_unique<Loader> (file);
}

void EqMatch::loadFile (const juce::File& file)
{
    if (! file.hasFileExtension (kReferenceExtension))
        loadAudioFile (file);
    else if (! loadReference (file))
    {
        setSource (Source::none, {});
        error = "This reference cannot be read";
    }
}

juce::File EqMatch::getReferenceFolder()
{
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    folder = folder.getChildFile ("Application Support");
   #endif
    return folder.getChildFile ("Advanced EQ").getChildFile ("Match References");
}

bool EqMatch::saveReference (const juce::File& file) const
{
    if (reference.getSeconds() <= 0.0)
        return false;
    juce::Array<juce::var> levels;
    for (float db : reference.getAverage())
        levels.add (juce::roundToInt (db * 100.0f) / 100.0);
    auto* object = new juce::DynamicObject();
    const juce::var json (object);
    object->setProperty ("advancedEqReference", 1);
    object->setProperty ("lowestHz", pfs::link::kMinHz);
    object->setProperty ("highestHz", pfs::link::kMaxHz);
    object->setProperty ("levelsDb", levels);
    return file.getParentDirectory().createDirectory().wasOk() && file.replaceWithText (juce::JSON::toString (json));
}

bool EqMatch::loadReference (const juce::File& file)
{
    const auto json = juce::JSON::parse (file);
    const auto* levels = json["levelsDb"].getArray();
    if (levels == nullptr || levels->size() != pfs::link::kNumBands || (int) json["advancedEqReference"] != 1)
        return false;

    MatchBands db;
    for (int b = 0; b < levels->size(); ++b)
    {
        db[(size_t) b] = (float) (double) levels->getReference (b);
        if (! std::isfinite (db[(size_t) b]) || std::abs (db[(size_t) b]) > 200.0f)
            return false;
    }
    setSource (Source::stored, file.getFileNameWithoutExtension());
    reference.addBands (db, 60.0);
    refreshDifference();
    return true;
}

//==============================================================================
int EqMatch::getMaxBands() const
{
    int available = 0;
    for (int band = 0; band < Constants::kMaxBands; ++band)
        if (! bandEditor.isUsed (band) || std::find (bands.begin(), bands.end(), band) != bands.end())
            ++available;
    return available;
}

bool EqMatch::match()
{
    if (matched || ! difference || getMaxBands() == 0)
        return false;

    // Everything from here to finish() is one undo step
    flushToTree();
    undoManager.beginNewTransaction ("EQ Match");
    recording = false;
    matched = true;
    updateTaps();
    writeBands();
    return true;
}

void EqMatch::setNumBands (int count)
{
    numBands = juce::jlimit (1, Constants::kMaxBands, count);
    if (matched && ! ownsBands())
        finish();
    refreshDifference();
    if (matched)
        writeBands();
}

bool EqMatch::ownsBands() const
{
    if (bands.empty())
        return true;
    for (size_t i = 0; i < bands.size(); ++i)
        if (bandEditor.isUsed (bands[i]) && juce::approximatelyEqual (bandEditor.get (bands[i], ParamIDs::kFrequency), writtenHz[i]))
            return true;
    return false;
}

void EqMatch::writeBands()
{
    const double rate = outputTap.getSampleRate() > 0.0 ? outputTap.getSampleRate() : 44100.0;
    auto wanted = EQMatcher::fit (*difference, juce::jmin (numBands, getMaxBands()), rate);

    targetOffset = EQMatcher::levelAbove (*difference, wanted, rate);

    // Some characters make bells narrower as their gain grows
    const float tightening = ProcessingChain::proportionalQFor ((int) apvts.getRawParameterValue (ParamIDs::kAnalogMode)->load(),
                                                                apvts.getRawParameterValue (ParamIDs::kGainQ)->load() >= 0.5f);
    for (auto& w : wanted)
        if (w.type == FilterType::Bell)
            w.q /= EqBand::tightenQ (1.0f, w.gain, tightening);

    // Moves the bands that are there, so nothing drops out while the slider moves
    for (size_t i = 0; i < wanted.size(); ++i)
    {
        const auto& w = wanted[i];
        if (i < bands.size())
        {
            const int band = bands[i];
            bandEditor.set (band, ParamIDs::kType, (float) w.type);
            bandEditor.set (band, ParamIDs::kFrequency, w.hz);
            bandEditor.set (band, ParamIDs::kGain, w.gain);
            bandEditor.set (band, ParamIDs::kQ, w.q);
            bandEditor.set (band, ParamIDs::kActive, 1.0f);
        }
        else if (const int band = bandEditor.add (w.hz, w.gain, w.type, w.q); band >= 0)
            bands.push_back (band);
    }
    while (bands.size() > wanted.size())
    {
        bandEditor.set (bands.back(), ParamIDs::kActive, 0.0f);
        bands.pop_back();
    }
    writtenHz.clear();
    for (int band : bands)
        writtenHz.push_back (bandEditor.get (band, ParamIDs::kFrequency));
    flushToTree();
}

void EqMatch::finish()
{
    if (! matched)
        return;
    flushToTree();
    undoManager.beginNewTransaction();
    matched = false;
    bands.clear();
    // The next match starts from the new sound
    own.reset();
    refreshDifference();
    updateTaps();
}

void EqMatch::goBack()
{
    if (! matched)
        return;
    if (ownsBands())
        for (int band : bands)
            bandEditor.set (band, ParamIDs::kActive, 0.0f);
    bands.clear();
    flushToTree();
    undoManager.beginNewTransaction();
    matched = false;
    updateTaps();
    refreshDifference();
}
