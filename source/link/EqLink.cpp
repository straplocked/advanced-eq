/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EqLink.h"

namespace EqLink
{

using pfs::link::LinkMemory;
using pfs::link::nowMs;

namespace
{
    constexpr int kIdleIntervalMs = 250, kWatchedIntervalMs = 33;
    constexpr int64_t kWatchedForMs = 1000;
    constexpr int64_t kStaleMs = 5000;
    constexpr int64_t kGestureTimeoutMs = 3000;     // the other window was closed in the middle of a movement

    bool isAlive (const Slot& slot, int64_t now)
    {
        return slot.owner.load() != 0 && slot.processId.load() == LinkMemory::currentProcessId()
            && std::abs (now - slot.heartbeatMs.load()) <= kStaleMs;
    }
}

int indexOf (const char* suffix)
{
    const auto& all = BandEditor::allSuffixes();
    jassert ((int) all.size() == kNumValues);
    for (int i = 0; i < kNumValues; ++i)
        if (std::strcmp (all[(size_t) i], suffix) == 0)
            return i;
    jassertfalse;
    return 0;
}

float State::get (int band, const char* suffix) const
{
    return bands[(size_t) band][(size_t) indexOf (suffix)];
}

int State::findFree() const
{
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (! isUsed (b))
            return b;
    return -1;
}

//==============================================================================
Publisher::Publisher (uint64_t instance, BandEditor& editor, juce::AudioProcessorValueTreeState& state,
                      juce::UndoManager& undo, Source s)
    : id (instance), bands (editor), apvts (state), undoManager (undo), source (std::move (s))
{
    startTimer (kIdleIntervalMs);
}

Publisher::~Publisher()
{
    stopTimer();
    endGestures();
    if (slotIndex >= 0)
    {
        auto expected = id;
        memory->get().slots[(size_t) slotIndex].owner.compare_exchange_strong (expected, 0);
    }
}

bool Publisher::ensureSlot (int64_t now)
{
    auto& slots = memory->get().slots;
    if (slotIndex >= 0 && slots[(size_t) slotIndex].owner.load() == id)
        return true;

    slotIndex = -1;
    for (size_t i = 0; i < slots.size(); ++i)
    {
        auto& slot = slots[i];
        auto current = slot.owner.load();
        if (current != 0 && std::abs (now - slot.heartbeatMs.load()) < kStaleMs)
            continue;
        if (! slot.owner.compare_exchange_strong (current, id))
            continue;

        // Others skip slots without a process id, so it goes in last
        slot.processId.store (0);
        slot.heartbeatMs.store (now);
        slot.read.store (0);
        slot.written.store (0);
        slotIndex = (int) i;
        return true;
    }
    return false;       // all taken: this instance simply isn't seen
}

void Publisher::timerCallback()
{
    const auto now = nowMs();
    const bool watched = now - memory->get().lastWatchedMs.load() <= kWatchedForMs;
    if (const int interval = watched ? kWatchedIntervalMs : kIdleIntervalMs; getTimerInterval() != interval)
        startTimer (interval);

    if (! ensureSlot (now))
        return;
    auto& slot = memory->get().slots[(size_t) slotIndex];
    slot.heartbeatMs.store (now);

    const auto written = slot.written.load (std::memory_order_acquire);
    auto read = slot.read.load();
    if (read != written)
    {
        // Edits come in groups, so that none of them is heard half done
        for (; read != written; ++read)
        {
            const auto& command = slot.queue[read % Slot::kQueueSize];
            if (command.type != Command::applySettings && command.type != Command::loadPreset)
                execute (command);
            else if (Mail mail; slot.mail.read (mail))
                open (mail, command.type);
        }
        slot.read.store (read, std::memory_order_release);
        lastEditMs = now;
    }
    else if (! moving.empty() && now - lastEditMs > kGestureTimeoutMs)
    {
        endGestures();
    }

    if (watched || slot.processId.load() == 0)
    {
        State state;
        const auto& suffixes = BandEditor::allSuffixes();
        for (int b = 0; b < Constants::kMaxBands; ++b)
            for (int v = 0; v < kNumValues; ++v)
                state.bands[(size_t) b][(size_t) v] = bands.get (b, suffixes[(size_t) v]);
        for (size_t i = 0; i < state.globals.size(); ++i)
            state.globals[i] = apvts.getRawParameterValue (kGlobalIds[i])->load();
        source.describe (state);
        slot.state.write (state);
        slot.processId.store (LinkMemory::currentProcessId());
    }
}

void Publisher::setParameter (const juce::String& parameterId, float value)
{
    auto* p = apvts.getParameter (parameterId);
    if (p == nullptr || ! std::isfinite (value))
        return;
    const float normalised = p->convertTo0to1 (p->getNormalisableRange().snapToLegalValue (value));
    if (juce::exactlyEqual (normalised, p->getValue()))
        return;
    if (moving.empty())
        source.startUndoStep();
    if (moving.insert (p).second)
        p->beginChangeGesture();
    p->setValueNotifyingHost (normalised);
}

void Publisher::endGestures()
{
    for (auto* p : moving)
        p->endChangeGesture();
    if (! moving.empty())
        source.startUndoStep();
    moving.clear();
}

void Publisher::execute (const Command& command)
{
    // Another plugin binary wrote this: trust nothing
    const int band = (int) juce::jmin (command.band, (uint32_t) Constants::kMaxBands - 1);
    const auto* suffix = BandEditor::allSuffixes()[juce::jmin (command.value, (uint32_t) kNumValues - 1)];

    switch (command.type)
    {
        case Command::setValue:      setParameter (ParamIDs::bandParam (band, suffix), command.amount); break;
        case Command::setBypass:     setParameter (ParamIDs::kPluginBypass, command.amount); break;
        case Command::setOutputGain: setParameter (ParamIDs::kOutputGain, command.amount); break;
        case Command::endGesture:    endGestures(); break;
        case Command::undo:          endGestures(); undoManager.undo(); break;
        case Command::redo:          endGestures(); undoManager.redo(); break;
        case Command::resetBand:
            for (const auto* s : BandEditor::allSuffixes())
                if (auto* p = apvts.getParameter (ParamIDs::bandParam (band, s)); s != ParamIDs::kActive && p != nullptr)
                    setParameter (ParamIDs::bandParam (band, s), p->convertFrom0to1 (p->getDefaultValue()));
            break;
        default: break;
    }
}

void Publisher::open (Mail& mail, uint32_t type)
{
    endGestures();
    if (type == Command::loadPreset)
    {
        mail.presetName.back() = 0;
        source.loadPreset (juce::String::fromUTF8 (mail.presetName.data()), mail.isFactoryPreset != 0);
        return;
    }

    pfs::PresetLibrary::Values values;
    const auto add = [&] (const juce::String& parameterId, float value)
    {
        if (const auto* p = apvts.getParameter (parameterId); p != nullptr && std::isfinite (value))
            values.emplace_back (parameterId, p->getNormalisableRange().snapToLegalValue (value));
    };
    const auto& suffixes = BandEditor::allSuffixes();
    for (int b = 0; b < Constants::kMaxBands; ++b)
        for (int v = 0; v < kNumValues; ++v)
            add (ParamIDs::bandParam (b, suffixes[(size_t) v]), mail.bands[(size_t) b][(size_t) v]);
    for (size_t i = 0; i < mail.globals.size(); ++i)
        add (kGlobalIds[i], mail.globals[i]);
    source.applySettings (values);
}

//==============================================================================
void Session::update()
{
    const auto now = nowMs();
    auto& block = memory->get();
    block.lastWatchedMs.store (now);

    std::vector<Instance> next;
    for (auto& slot : block.slots)
    {
        if (! isAlive (slot, now))
            continue;
        Instance i;
        i.id = slot.owner.load();
        if (slot.state.read (i.state))
            next.push_back (i);
        else if (const auto* old = find (i.id))
            next.push_back (*old);      // caught in the middle of a write
    }
    instances = std::move (next);
}

const Session::Instance* Session::find (uint64_t id) const
{
    for (const auto& i : instances)
        if (i.id == id)
            return &i;
    return nullptr;
}

Slot* Session::findSlot (uint64_t id)
{
    const auto now = nowMs();
    for (auto& slot : memory->get().slots)
        if (slot.owner.load() == id && isAlive (slot, now))
            return &slot;
    return nullptr;
}

bool Session::send (uint64_t id, const Command& command)
{
    auto* slot = findSlot (id);
    if (slot == nullptr)
        return false;
    const auto written = slot->written.load();
    if (written - slot->read.load (std::memory_order_acquire) >= Slot::kQueueSize)
        return false;
    slot->queue[written % Slot::kQueueSize] = command;
    slot->written.store (written + 1, std::memory_order_release);
    return true;
}

bool Session::setValue (uint64_t id, int band, const char* suffix, float value)
{
    return send (id, { Command::setValue, (uint32_t) band, (uint32_t) indexOf (suffix), value });
}

bool Session::setBypass (uint64_t id, bool bypassed) { return send (id, { Command::setBypass, 0, 0, bypassed ? 1.0f : 0.0f }); }
bool Session::setOutputGain (uint64_t id, float db)  { return send (id, { Command::setOutputGain, 0, 0, db }); }
bool Session::endGesture (uint64_t id)               { return send (id, { Command::endGesture, 0, 0, 0.0f }); }
bool Session::undo (uint64_t id)                     { return send (id, { Command::undo, 0, 0, 0.0f }); }
bool Session::redo (uint64_t id)                     { return send (id, { Command::redo, 0, 0, 0.0f }); }

bool Session::sendMail (uint64_t id, Command::Type type, const Mail& mail)
{
    auto* slot = findSlot (id);
    if (slot == nullptr)
        return false;
    slot->mail.write (mail);
    return send (id, { type, 0, 0, 0.0f });
}

pfs::PresetLibrary::Values Session::getSettings (uint64_t id) const
{
    pfs::PresetLibrary::Values values;
    const auto* instance = find (id);
    if (instance == nullptr)
        return values;
    const auto& suffixes = BandEditor::allSuffixes();
    for (int b = 0; b < Constants::kMaxBands; ++b)
        for (int v = 0; v < kNumValues; ++v)
            values.emplace_back (ParamIDs::bandParam (b, suffixes[(size_t) v]), instance->state.bands[(size_t) b][(size_t) v]);
    for (size_t i = 0; i < instance->state.globals.size(); ++i)
        values.emplace_back (kGlobalIds[i], instance->state.globals[i]);
    return values;
}

bool Session::applySettings (uint64_t id, const pfs::PresetLibrary::Values& values)
{
    std::map<juce::String, float> byId;
    for (const auto& [parameterId, value] : getSettings (id))
        byId[parameterId] = value;
    for (const auto& [parameterId, value] : values)
        byId[parameterId] = value;
    Mail mail;
    const auto& suffixes = BandEditor::allSuffixes();
    for (int b = 0; b < Constants::kMaxBands; ++b)
        for (int v = 0; v < kNumValues; ++v)
            mail.bands[(size_t) b][(size_t) v] = byId[ParamIDs::bandParam (b, suffixes[(size_t) v])];
    for (size_t i = 0; i < mail.globals.size(); ++i)
        mail.globals[i] = byId[kGlobalIds[i]];
    return sendMail (id, Command::applySettings, mail);
}

bool Session::loadPreset (uint64_t id, const juce::String& name, bool isFactory)
{
    Mail mail;
    name.copyToUTF8 (mail.presetName.data(), mail.presetName.size());
    mail.isFactoryPreset = isFactory ? 1u : 0u;
    return sendMail (id, Command::loadPreset, mail);
}

int Session::addBand (uint64_t id, float hz, float gainDb, FilterType type)
{
    const auto* instance = find (id);
    const int band = instance != nullptr ? instance->state.findFree() : -1;
    if (band < 0 || ! send (id, { Command::resetBand, (uint32_t) band, 0, 0.0f }))
        return -1;
    setValue (id, band, ParamIDs::kType, (float) (int) type);
    setValue (id, band, ParamIDs::kFrequency, hz);
    setValue (id, band, ParamIDs::kGain, gainDb);
    setValue (id, band, ParamIDs::kActive, 1.0f);
    return band;
}

} // namespace EqLink
