/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../parameters/BandEditor.h"
#include "../utils/Constants.h"
#include <pfs_core/pfs_core.h>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <vector>

/**
 * Lets the window of one EQ show and edit the EQs on all other tracks.
 *
 * Every instance publishes its settings in shared memory (see
 * pfs/link/LinkMemory.h for why) and carries out the edits other windows send
 * it, on the message thread and through its own parameters, so the host saves
 * and automates them as if they were made in its own window. Nothing changes
 * without somebody moving a control.
 */
namespace EqLink
{

/** How many values a band has: BandEditor::allSuffixes(), in that order. */
constexpr int kNumValues = 21;

/** The settings outside the bands that make up the sound: what a preset may
 *  hold, so neither bypass nor oversampling or the look of the analyzer. */
constexpr const char* kGlobalIds[] = {
    ParamIDs::kOutputGain, ParamIDs::kOutputPan, ParamIDs::kPanMode, ParamIDs::kOutputWidth, ParamIDs::kAutoGain,
    ParamIDs::kGainScale, ParamIDs::kGainQ, ParamIDs::kAnalogMode, ParamIDs::kPhaseInvert,
    ParamIDs::kProcessMode, ParamIDs::kLinearPhaseQuality };

/** The settings of one EQ. Plain data: it is copied as bytes. */
struct State
{
    std::array<std::array<float, kNumValues>, Constants::kMaxBands> bands {};
    std::array<float, std::size (kGlobalIds)> globals {};
    std::array<float, Constants::kMaxBands> dynamicGainDb {};   // what the dynamics add right now
    float outputGainDb = 0.0f;
    float gainScale = 1.0f;
    float proportionalQ = 0.0f;
    float sampleRate = 48000.0f;
    uint32_t bypassed = 0;

    float get (int band, const char* suffix) const;
    bool isUsed (int band) const { return get (band, ParamIDs::kActive) >= 0.5f; }
    bool isOn (int band, const char* suffix) const { return get (band, suffix) >= 0.5f; }
    FilterType getType (int band) const { return static_cast<FilterType> ((int) get (band, ParamIDs::kType)); }
    int findFree() const;       ///< -1 if all bands are in use
};

/** The place of a value in State::bands. */
int indexOf (const char* suffix);

struct Command
{
    enum Type : uint32_t { none = 0, setValue, resetBand, setBypass, setOutputGain, endGesture, undo, redo,
                          applySettings, loadPreset };      // what is in Slot::mail
    uint32_t type = none;
    uint32_t band = 0;
    uint32_t value = 0;         // index, for setValue
    float amount = 0.0f;
};

/** What is too large for a command. */
struct Mail
{
    std::array<std::array<float, kNumValues>, Constants::kMaxBands> bands {};
    std::array<float, std::size (kGlobalIds)> globals {};
    std::array<char, 256> presetName {};    // UTF-8, terminated; empty: the settings of a fresh EQ
    uint32_t isFactoryPreset = 0;
};

/** Written by whoever owns it, except for the queue and the mail: those are filled by other
 *  windows. All of them live on the host's one message thread. */
struct Slot
{
    static constexpr uint32_t kQueueSize = 256;

    std::atomic<uint64_t> owner;        // 0 = free
    std::atomic<int64_t> heartbeatMs;
    std::atomic<uint32_t> processId;
    std::atomic<uint32_t> written, read;    // commands so far
    pfs::link::SeqLocked<State> state;
    std::array<Command, kQueueSize> queue;
    pfs::link::SeqLocked<Mail> mail;
};

struct Block
{
    // The number changes with the layout, and with the meaning of the values
    static constexpr const char* name = "pfs-eq-2";

    std::atomic<int64_t> lastWatchedMs;
    std::array<Slot, pfs::link::kMaxSlots> slots;
};

/** An instance's own side. Message thread. */
class Publisher : private juce::Timer
{
public:
    struct Source
    {
        std::function<void (State&)> describe;      ///< fills in everything but the parameters
        std::function<void()> startUndoStep;        ///< what follows is undone on its own
        std::function<void (const pfs::PresetLibrary::Values&)> applySettings;      ///< each of these is one undo step
        std::function<void (const juce::String& name, bool isFactory)> loadPreset;
    };

    /** @param instance  TrackLink::getId() */
    Publisher (uint64_t instance, BandEditor& bands, juce::AudioProcessorValueTreeState& state,
               juce::UndoManager& undo, Source source);
    ~Publisher() override;

private:
    void timerCallback() override;
    bool ensureSlot (int64_t now);
    void execute (const Command& command);
    void open (Mail& mail, uint32_t type);
    void setParameter (const juce::String& id, float value);
    void endGestures();

    const uint64_t id;
    BandEditor& bands;
    juce::AudioProcessorValueTreeState& apvts;
    juce::UndoManager& undoManager;
    const Source source;
    juce::SharedResourcePointer<pfs::link::SharedBlock<Block>> memory;
    int slotIndex = -1;
    std::set<juce::RangedAudioParameter*> moving;   // gestures the host was told about
    int64_t lastEditMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Publisher)
};

/** A window's view of all EQs in this session. Message thread. */
class Session
{
public:
    struct Instance
    {
        uint64_t id = 0;
        State state;
    };

    /** Call 10 to 30 times a second while the EQs are on screen. */
    void update();
    const std::vector<Instance>& getInstances() const { return instances; }
    const Instance* find (uint64_t id) const;

    // Each of these returns false if the EQ is gone or too busy.
    bool setValue (uint64_t id, int band, const char* suffix, float value);
    bool setBypass (uint64_t id, bool bypassed);
    bool setOutputGain (uint64_t id, float db);
    /** Ends a movement: one undo step, and one pass of automation. */
    bool endGesture (uint64_t id);
    bool undo (uint64_t id);
    bool redo (uint64_t id);

    /** The whole sound of an EQ, for PresetLibrary::toClipboardText(). Empty if it is gone. */
    pfs::PresetLibrary::Values getSettings (uint64_t id) const;
    /** One undo step there. Settings that are left out stay as they are. */
    bool applySettings (uint64_t id, const pfs::PresetLibrary::Values&);
    /** The other EQ loads it from its own list. No name: the settings of a fresh EQ. */
    bool loadPreset (uint64_t id, const juce::String& name, bool isFactory);

    /** Uses a free band. Returns -1 if there is none. */
    int addBand (uint64_t id, float hz, float gainDb, FilterType type);

private:
    bool send (uint64_t id, const Command& command);
    bool sendMail (uint64_t id, Command::Type, const Mail&);
    Slot* findSlot (uint64_t id);

    juce::SharedResourcePointer<pfs::link::SharedBlock<Block>> memory;
    std::vector<Instance> instances;
};

} // namespace EqLink
