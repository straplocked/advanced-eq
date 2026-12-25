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

#include "PresetManager.h"
#include "FactoryPresets.h"
#include "StateMigration.h"
#include "../parameters/ParameterIDs.h"
#include "../utils/Constants.h"

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& vts)
    : apvts (vts)
{
    rebuildPresetList();
}

void PresetManager::rebuildPresetList()
{
    allPresets = FactoryPresets::getAll();

    auto userPresets = loadUserPresetsFromDisk();
    allPresets.insert (allPresets.end(), userPresets.begin(), userPresets.end());
}

std::vector<Preset> PresetManager::loadUserPresetsFromDisk() const
{
    std::vector<Preset> userPresets;
    auto dir = getUserPresetsDirectory();

    if (! dir.isDirectory())
        return userPresets;

    for (auto& file : dir.findChildFiles (juce::File::findFiles, false, "*.xml"))
    {
        Preset p;
        p.name = file.getFileNameWithoutExtension();
        p.category = "User";
        p.isFactory = false;
        p.sourceFile = file;

        // Check for new wrapper format to extract category
        if (auto xml = juce::XmlDocument::parse (file))
        {
            if (xml->getTagName() == "AdvancedEQPreset")
            {
                auto cat = xml->getStringAttribute ("category", "User");
                if (cat.isNotEmpty())
                    p.category = cat;

                auto nameAttr = xml->getStringAttribute ("name", "");
                if (nameAttr.isNotEmpty())
                    p.name = nameAttr;
            }
        }

        userPresets.push_back (std::move (p));
    }

    std::sort (userPresets.begin(), userPresets.end(),
        [] (const Preset& a, const Preset& b) { return a.name.compareIgnoreCase (b.name) < 0; });

    return userPresets;
}

juce::File PresetManager::getUserPresetsDirectory() const
{
    auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#if JUCE_MAC
    auto dir = appData.getChildFile ("Application Support").getChildFile ("Advanced EQ").getChildFile ("User Presets");
#else
    auto dir = appData.getChildFile ("Advanced EQ").getChildFile ("User Presets");
#endif
    return dir;
}

std::vector<juce::String> PresetManager::getCategories() const
{
    std::vector<juce::String> cats;
    for (auto& p : allPresets)
    {
        if (std::find (cats.begin(), cats.end(), p.category) == cats.end())
            cats.push_back (p.category);
    }
    return cats;
}

std::vector<const Preset*> PresetManager::getPresetsInCategory (const juce::String& category) const
{
    std::vector<const Preset*> result;
    for (auto& p : allPresets)
    {
        if (p.category == category)
            result.push_back (&p);
    }
    return result;
}

void PresetManager::applyPreset (int presetIndex)
{
    if (presetIndex < 0 || presetIndex >= (int) allPresets.size())
        return;

    auto& preset = allPresets[(size_t) presetIndex];

    if (! preset.isFactory && preset.sourceFile.existsAsFile())
    {
        applyUserPresetFromFile (preset.sourceFile);
    }
    else
    {
        resetAllBands();

        for (auto& bp : preset.bands)
            setBandFromPreset (bp);

        if (auto* p = apvts.getParameter (ParamIDs::kOutputGain))
            p->setValueNotifyingHost (p->convertTo0to1 (preset.outputGain));
    }

    currentIndex = presetIndex;
    notifyListeners();
}

void PresetManager::applyUserPresetFromFile (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr) return;

    // The parameters are a child called ParameterState; the oldest files hold only them
    const auto* paramXml = xml->getTagName() == "AdvancedEQPreset" ? xml->getChildByName ("ParameterState") : xml.get();
    if (paramXml != nullptr)
        applyState (juce::ValueTree::fromXml (*paramXml));
}

void PresetManager::applyState (juce::ValueTree newState)
{
    if (! newState.isValid())
        return;

    StateMigration::upgrade (newState);
    apvts.replaceState (newState);
}

bool PresetManager::saveCurrentAsPreset (const juce::String& name, const juce::String& category)
{
    if (name.isEmpty()) return false;

    auto dir = getUserPresetsDirectory();
    dir.createDirectory();

    auto safeName = juce::File::createLegalFileName (name);
    auto file = dir.getChildFile (safeName + ".xml");

    auto state = apvts.copyState();
    StateMigration::stamp (state);
    auto paramXml = state.createXml();
    if (paramXml == nullptr) return false;

    // Wrap in AdvancedEQPreset root element with name and category
    juce::XmlElement wrapper ("AdvancedEQPreset");
    wrapper.setAttribute ("name", name);
    wrapper.setAttribute ("category", category.isEmpty() ? "User" : category);
    wrapper.addChildElement (new juce::XmlElement (*paramXml));
    wrapper.getChildElement (0)->setTagName ("ParameterState");

    if (! wrapper.writeTo (file))
        return false;

    rebuildPresetList();

    // Select the newly saved preset
    for (int i = 0; i < (int) allPresets.size(); ++i)
    {
        if (! allPresets[(size_t) i].isFactory && allPresets[(size_t) i].name == name)
        {
            currentIndex = i;
            break;
        }
    }

    notifyListeners();
    return true;
}

bool PresetManager::deleteUserPreset (int presetIndex)
{
    if (presetIndex < 0 || presetIndex >= (int) allPresets.size())
        return false;

    auto& preset = allPresets[(size_t) presetIndex];
    if (preset.isFactory) return false;

    if (! preset.sourceFile.deleteFile())
        return false;

    if (currentIndex == presetIndex)
        currentIndex = -1;
    else if (currentIndex > presetIndex)
        --currentIndex;

    rebuildPresetList();
    notifyListeners();
    return true;
}

void PresetManager::rescanUserPresets()
{
    auto currentName = getCurrentPresetName();
    rebuildPresetList();

    currentIndex = -1;
    for (int i = 0; i < (int) allPresets.size(); ++i)
    {
        if (allPresets[(size_t) i].name == currentName)
        {
            currentIndex = i;
            break;
        }
    }

    notifyListeners();
}

void PresetManager::nextPreset()
{
    if (allPresets.empty()) return;

    int next = currentIndex + 1;
    if (next >= (int) allPresets.size())
        next = 0;
    applyPreset (next);
}

void PresetManager::previousPreset()
{
    if (allPresets.empty()) return;

    int prev = currentIndex - 1;
    if (prev < 0)
        prev = (int) allPresets.size() - 1;
    applyPreset (prev);
}

juce::String PresetManager::getCurrentPresetName() const
{
    if (currentIndex >= 0 && currentIndex < (int) allPresets.size())
        return allPresets[(size_t) currentIndex].name;
    return "Init";
}

void PresetManager::resetAllBands()
{
    for (auto* param : apvts.processor.getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (p->getParameterID().startsWith ("band_") && ! juce::exactlyEqual (p->getValue(), p->getDefaultValue()))
                p->setValueNotifyingHost (p->getDefaultValue());
}

void PresetManager::setBandFromPreset (const BandPreset& bp)
{
    if (bp.bandIndex < 0 || bp.bandIndex >= Constants::kMaxBands)
        return;

    auto set = [&] (const char* suffix, float value)
    {
        if (auto* p = apvts.getParameter (ParamIDs::bandParam (bp.bandIndex, suffix)))
            p->setValueNotifyingHost (p->convertTo0to1 (value));
    };

    const bool cut = bp.type == FilterType::HighPass || bp.type == FilterType::LowPass;
    set (ParamIDs::kType, (float) bp.type);
    set (ParamIDs::kFrequency, bp.frequency);
    set (ParamIDs::kGain, bp.gain);
    set (ParamIDs::kQ, cut ? 1.0f : bp.q);     // the presets were made when cuts had no resonance
    set (ParamIDs::kSlope, (float) (Slope::wasIgnoredBefore (bp.type) ? Slope::kDefault : Slope::fromLegacyIndex (bp.slopeIndex)));
    set (ParamIDs::kStereo, (float) bp.stereoIndex);
    set (ParamIDs::kActive, 1.0f);
}

bool PresetManager::exportPresetToJSON (int presetIndex, const juce::File& file)
{
    if (presetIndex < 0 || presetIndex >= (int) allPresets.size())
        return false;

    auto& preset = allPresets[(size_t) presetIndex];

    // If it's a user preset, load it first so APVTS has the right state
    if (! preset.isFactory && preset.sourceFile.existsAsFile())
        applyUserPresetFromFile (preset.sourceFile);

    auto* obj = new juce::DynamicObject();
    obj->setProperty ("format", "AdvancedEQ");
    obj->setProperty ("version", StateMigration::currentVersion);
    obj->setProperty ("name", preset.name);
    obj->setProperty ("category", preset.category);

    auto* params = new juce::DynamicObject();
    for (auto* param : apvts.processor.getParameters())
    {
        if (auto* rparam = dynamic_cast<juce::RangedAudioParameter*> (param))
        {
            auto id = rparam->getParameterID();
            params->setProperty (juce::Identifier (id), (double) rparam->convertFrom0to1 (rparam->getValue()));
        }
    }

    obj->setProperty ("parameters", juce::var (params));

    auto jsonText = juce::JSON::toString (juce::var (obj));
    return file.replaceWithText (jsonText);
}

bool PresetManager::importPresetFromJSON (const juce::File& file)
{
    auto jsonText = file.loadFileAsString();
    auto parsed = juce::JSON::parse (jsonText);

    if (! parsed.isObject())
        return false;

    auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
        return false;

    if (obj->getProperty ("format").toString() != "AdvancedEQ")
        return false;

    auto name = obj->getProperty ("name").toString();
    auto category = obj->getProperty ("category").toString();

    if (name.isEmpty())
        name = file.getFileNameWithoutExtension();

    if (category.isEmpty())
        category = "User";

    auto paramsVar = obj->getProperty ("parameters");
    if (! paramsVar.isObject())
        return false;

    auto* paramsObj = paramsVar.getDynamicObject();
    if (paramsObj == nullptr)
        return false;

    // Same layout as a saved session, so that old files are brought up to date
    juce::ValueTree newState (apvts.state.getType());
    newState.setProperty ("stateVersion", (int) obj->getProperty ("version"), nullptr);
    for (auto& prop : paramsObj->getProperties())
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", prop.name.toString(), nullptr);
        param.setProperty ("value", (double) prop.value, nullptr);
        newState.appendChild (param, nullptr);
    }
    applyState (newState);

    // Save as user preset with the imported name and category
    return saveCurrentAsPreset (name, category);
}

void PresetManager::notifyListeners()
{
    listeners.call ([] (Listener& l) { l.presetChanged(); });
}
