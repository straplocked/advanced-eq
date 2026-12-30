/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <pfs_core/pfs_core.h>
#include "dsp/ProcessingChain.h"
#include "analyzer/FFTProcessor.h"
#include "link/EqLink.h"
#include "parameters/BandEditor.h"
#include "parameters/BandParameterAttachment.h"
#include "presets/PresetManager.h"
#include "midi/MidiLearnManager.h"
#include "match/EqMatch.h"
#include "utils/Constants.h"

class AdvancedEQProcessor : public juce::AudioProcessor
{
public:
    AdvancedEQProcessor();
    ~AdvancedEQProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Programs are for VST3, which has no MIDI program changes: see pfs::ProgramChange
    int getNumPrograms() override                         { return programs.getNumPrograms (wrapperType); }
    int getCurrentProgram() override                      { return programs.getCurrent(); }
    void setCurrentProgram (int index) override           { programs.receive (index); }
    const juce::String getProgramName (int index) override { return programs.getName (index); }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    void updateTrackProperties (const TrackProperties& properties) override { trackLink.setTrackProperties (properties); }

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    ProcessingChain& getProcessingChain() { return processingChain; }
    /** Editor lifetime hooks. The spectrum analyzer FFTs only run while at
        least one editor is open, so closed instances cost no analyzer CPU. */
    void editorOpened() noexcept { openEditorCount.fetch_add (1, std::memory_order_relaxed); }
    void editorClosed() noexcept { openEditorCount.fetch_sub (1, std::memory_order_relaxed); }
    bool isEditorOpen() const noexcept { return openEditorCount.load (std::memory_order_relaxed) > 0; }

    FFTProcessor& getFFTProcessorPre()  { return fftProcessorPre; }
    FFTProcessor& getFFTProcessorPost() { return fftProcessorPost; }
    FFTProcessor& getFFTProcessorSidechain() { return fftProcessorSidechain; }
    EqMatch& getEqMatch()               { return eqMatch; }
    PresetManager& getPresetManager()   { return presetManager; }
    BandEditor& getBandEditor()         { return bandEditor; }
    juce::UndoManager& getUndoManager() { return undoManager; }
    MidiLearnManager& getMidiLearnManager() { return midiLearnManager; }
    pfs::TrackLink& getTrackLink() { return trackLink; }
    pfs::SettingsPublisher& getSettingsPublisher() { return *settingsPublisher; }
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return &hostTrack; }

    /** Adds a bell cut in a free band. Returns the band, or -1 if all are used. */
    int addCut (const pfs::link::CutRequest& cut);

    /** Adds a band that only cuts while the sidechain input is loud there.
     *  keyLevelDb: how loud the sidechain normally is in that range. */
    int addDuck (const pfs::link::CutRequest& cut, float keyLevelDb);

    /** Tells the host that something outside the parameters needs saving. */
    void sessionStateChanged() { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); }

    // Band solo / audition (-1 = off). Transient: not saved with the session.
    void setSoloBand (int bandIndex) { soloBand.store (bandIndex); }
    int getSoloBand() const { return soloBand.load(); }

    /** While set, the output is what this band's dynamics listen to. */
    void setTriggerAudition (int bandIndex) { triggerAuditionBand.store (bandIndex); }

    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter (ParamIDs::kPluginBypass); }
    const BandParameterAttachment& getBandAttachment (int band) const { return bandAttachments[(size_t) band]; }

    // A/B comparison
    void toggleAB();
    void copyAtoB();
    void copyBtoA();
    bool isSlotA() const { return currentSlotIsA; }

    /** How the window shows the EQs of all tracks. Kept while the plugin runs. */
    struct OverviewSettings
    {
        bool open = false;
        int columns = 3;
        std::set<uint64_t> pinned;
    };
    OverviewSettings overview;

    /** Size of the window at 100 %, saved with the session. 0: not opened yet. */
    struct WindowSize { std::atomic<int> width { 0 }, height { 0 }; };
    WindowSize windowSize;

    /** How the analyzer looks. Saved with the session, but neither automatable
        nor part of presets, A/B or undo. Resolution and speed are parameters. */
    struct AnalyzerView
    {
        std::atomic<int> range { 90 };              // dB from top to bottom
        std::atomic<float> tilt { 0.0f };           // dB per octave around 1 kHz
        std::atomic<bool> showPre { true }, showPost { true }, showSidechain { false };
    };
    AnalyzerView& getAnalyzerView() { return analyzerView; }

    // Level metering (Phase 4D)
    float getPeakLevelL() const { return peakLevelL.load (std::memory_order_relaxed); }
    float getPeakLevelR() const { return peakLevelR.load (std::memory_order_relaxed); }
    float getRmsLevelL() const { return rmsLevelL.load (std::memory_order_relaxed); }
    float getRmsLevelR() const { return rmsLevelR.load (std::memory_order_relaxed); }

private:
    void process (juce::AudioBuffer<float>&, juce::MidiBuffer&, bool bypassed);
    void render (juce::AudioBuffer<float>&, juce::MidiBuffer&);
    void pushBandParameters();
    ProcessingChain::Structure getWantedStructure() const;
    void describeForOthers (EqLink::State& state);
    void describeCard (pfs::link::InstanceState& state);
    void loadPresetByName (const juce::String& name, bool isFactory);
    int addBand (const pfs::link::CutRequest& cut, const std::function<void (int)>& extra);

    /** Hands all parameters to the DSP (lock-free atomic reads). A change of
        phase mode, oversampling or delay waits for a short fade-out. */
    void applyParameters();

    // MIDI program change received on the audio thread, applied on the
    // message thread (-1 = none pending)
    std::atomic<int> soloBand { -1 };
    std::atomic<int> triggerAuditionBand { -1 };

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;
    BandEditor bandEditor;
    PresetManager presetManager;
    pfs::ProgramChange& programs = presetManager.offerProgramChange (ParamIDs::kMidiProgramChange);

    // A/B comparison (guarded: hosts may call get/setStateInformation off
    // the message thread)
    static inline const juce::Identifier kABStateId { "ABCompare" };
    juce::CriticalSection abLock;
    juce::ValueTree stateSlotA;
    juce::ValueTree stateSlotB;
    bool currentSlotIsA = true;
    MidiLearnManager midiLearnManager;
    pfs::TrackLink trackLink { pfs::link::PluginKind::eq };
    std::unique_ptr<EqLink::Publisher> eqPublisher;
    ProcessingChain processingChain;
    pfs::HostBypass hostBypass;
    std::array<BandParameterAttachment, Constants::kMaxBands> bandAttachments;

    // Spectrum analyzer FFT engines (pre and post EQ)
    std::atomic<int> openEditorCount { 0 };
    FFTProcessor fftProcessorPre;
    FFTProcessor fftProcessorPost;
    FFTProcessor fftProcessorSidechain;
    AnalyzerView analyzerView;
    static inline const juce::Identifier kAnalyzerViewId { "AnalyzerView" };

    EqMatch eqMatch { apvts, undoManager, bandEditor };

    // Cached raw parameter pointers for global params
    std::atomic<float>* rawOutputGain  = nullptr;
    std::atomic<float>* rawAnalyzerOn  = nullptr;
    std::atomic<float>* rawAnalyzerPre = nullptr;
    std::atomic<float>* rawAnalogMode  = nullptr;
    std::atomic<float>* rawOversample  = nullptr;
    std::atomic<float>* rawAutoGain    = nullptr;
    std::atomic<float>* rawPhaseInvert = nullptr;
    std::atomic<float>* rawAnalyzerRes = nullptr;
    std::atomic<float>* rawProcessMode = nullptr;
    std::atomic<float>* rawOutputWidth = nullptr;
    std::atomic<float>* rawLPQuality   = nullptr;
    std::atomic<float>* rawOutputPan   = nullptr;
    std::atomic<float>* rawGainQ       = nullptr;
    std::atomic<float>* rawPanMode     = nullptr;
    std::atomic<float>* rawBypass      = nullptr;

    juce::SmoothedValue<float> smoothedWidth { 1.0f };
    juce::SmoothedValue<float> smoothedPan { 0.0f };
    bool panSides = false;
    juce::SmoothedValue<float> smoothedPolarity { 1.0f };

    int preparedBlockSize = 512;

    // Output level metering
    std::atomic<float> peakLevelL { -100.0f };
    std::atomic<float> peakLevelR { -100.0f };
    std::atomic<float> rmsLevelL  { -100.0f };
    std::atomic<float> rmsLevelR  { -100.0f };

    // RMS window accumulators
    float rmsAccumL = 0.0f;
    float rmsAccumR = 0.0f;
    int rmsSampleCount = 0;
    int rmsWindowSamples = 0; // computed in prepare

    // Peak decay
    float peakHoldL = 0.0f;
    float peakHoldR = 0.0f;
    float peakDecayCoeff = 0.0f;

    // The curve as other windows show it. Only computed again after a change.
    EqLink::State cardState;
    std::array<float, pfs::link::kNumBands> cardCurve {};
    CascadedFilter cardFilter;

    // Lets the windows of the other Advanced plugins show and change the settings
    // of this one. Goes first, because it uses everything above.
    pfs::HostTrack hostTrack;
    std::unique_ptr<pfs::SettingsPublisher> settingsPublisher;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AdvancedEQProcessor)
};
