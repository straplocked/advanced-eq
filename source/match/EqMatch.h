/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "EQMatcher.h"
#include "../parameters/BandEditor.h"
#include <optional>

/**
 * EQ Match: makes this track sound like a reference.
 *
 * While analysing, it averages what this track sends out (after its EQ, so
 * bands that are already there count) and a reference: another part of the
 * same track, the sidechain input, another track, an audio file or a saved
 * reference. match() then adds bands for the difference, setNumBands() makes
 * the match finer or coarser while listening, and finish() keeps it. All of it
 * is one undo step.
 *
 * Lives in the processor, so the averages outlast the window. Message thread
 * only, apart from the two taps.
 */
class EqMatch
{
public:
    enum class Source { none, thisTrack, sidechain, otherTrack, stored };
    static constexpr double kMinSeconds = 1.0;      ///< audible material needed on each side

    EqMatch (juce::AudioProcessorValueTreeState& state, juce::UndoManager& undo, BandEditor& editor);
    ~EqMatch();

    /** Audio thread writes, update() reads. */
    AudioTap outputTap, sidechainTap;
    void prepare (double sampleRate);

    /** While closed nothing is heard. The averages stay. */
    void setOpen (bool shouldBeOpen);
    bool isOpen() const { return open; }

    /** Call about 10 to 30 times a second while open. otherTrack: the levels
        of the track that was chosen as the reference, if it is there. */
    void update (double secondsSinceLast, const MatchBands* otherTrack = nullptr);

    //--- This track
    void setListening (bool shouldListen);
    bool isListening() const { return listening; }
    void restart();
    const SpectrumAverager& getOwn() const { return own; }

    //--- The reference
    void setSource (Source source, const juce::String& name);
    Source getSource() const { return source; }
    const juce::String& getSourceName() const { return sourceName; }
    /** For Source::thisTrack: what plays goes to the reference instead. */
    void setRecording (bool shouldRecord);
    bool isRecording() const { return recording; }
    const SpectrumAverager& getReference() const { return reference; }

    /** Reads an audio file in the background; isLoading() until it is done. */
    void loadAudioFile (const juce::File& file);
    bool isLoading() const { return loader != nullptr; }
    juce::String getError() const { return error; }
    static bool isAudioFile (const juce::File& file);

    static juce::File getReferenceFolder();
    static constexpr const char* kReferenceExtension = ".eqref";
    bool saveReference (const juce::File& file) const;
    bool loadReference (const juce::File& file);
    /** Either of the two, by the file's extension. */
    void loadFile (const juce::File& file);

    //--- The match
    bool isReady() const { return difference.has_value(); }
    /** What the EQ has to add at a frequency, as fine as the match follows it. */
    float getTargetDb (float hz) const { return difference ? EQMatcher::at (difference->db, hz) + targetOffset : 0.0f; }

    /** Adds the bands. Returns false if nothing could be added. */
    bool match();
    bool isMatched() const { return matched; }
    const std::vector<int>& getBands() const { return bands; }

    int getNumBands() const { return numBands; }
    int getMaxBands() const;        ///< the free ones and those of the match
    void setNumBands (int count);

    void finish();
    /** Removes the bands of the match and analyses again. */
    void goBack();

private:
    class Loader;

    void updateTaps();
    void refreshDifference();
    void writeBands();
    /** False once an undo, a preset or A/B has put other settings in place. */
    bool ownsBands() const;
    void flushToTree() { apvts.copyState(); }

    juce::AudioProcessorValueTreeState& apvts;
    juce::UndoManager& undoManager;
    BandEditor& bandEditor;

    bool open = false, listening = true, recording = false, matched = false;
    SpectrumAverager own, reference;
    Source source = Source::none;
    juce::String sourceName, error;
    std::unique_ptr<Loader> loader;

    std::optional<EQMatcher::Difference> difference;
    float targetOffset = 0.0f;      // where the bands ended up, as only the shape counts
    int numBands = 8;
    std::vector<int> bands;
    std::vector<float> writtenHz;   // per band, as the parameter took it

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqMatch)
};
