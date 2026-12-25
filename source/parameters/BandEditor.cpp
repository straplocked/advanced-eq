/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "BandEditor.h"
#include "../utils/Constants.h"

namespace
{
    const char* const kTextPrefix = "AdvancedEQ_Bands_v2:";

    juce::Array<juce::var> parseBands (const juce::String& text)
    {
        if (! BandEditor::isBandText (text))
            return {};
        const auto parsed = juce::JSON::parse (text.substring ((int) std::strlen (kTextPrefix)));
        const auto* bands = parsed.getArray();
        return bands != nullptr ? *bands : juce::Array<juce::var>();
    }
}

const std::vector<const char*>& BandEditor::allSuffixes()
{
    using namespace ParamIDs;
    static const std::vector<const char*> suffixes {
        kActive, kType, kFrequency, kGain, kQ, kSlope, kStereo, kBypass,
        kDynEnabled, kDynAuto, kDynThresh, kDynRange, kDynAttack, kDynRelease,
        kDynSidechain, kDynTrigger, kDynLow, kDynHigh,
        kSpectralOn, kSpectralDensity, kSpectralTilt };
    return suffixes;
}

float BandEditor::get (int band, const char* suffix) const
{
    auto* raw = apvts.getRawParameterValue (ParamIDs::bandParam (band, suffix));
    return raw != nullptr ? raw->load() : 0.0f;
}

void BandEditor::set (int band, const char* suffix, float value)
{
    if (auto* p = find (band, suffix))
        if (const float normalised = p->convertTo0to1 (value); ! juce::exactlyEqual (normalised, p->getValue()))
            p->setValueNotifyingHost (normalised);
}

int BandEditor::findFree() const
{
    for (int b = 0; b < Constants::kMaxBands; ++b)
        if (! isUsed (b))
            return b;
    return -1;
}

void BandEditor::reset (int band)
{
    for (const auto* suffix : allSuffixes())
        if (auto* p = find (band, suffix); p != nullptr && suffix != ParamIDs::kActive)
            set (band, suffix, p->convertFrom0to1 (p->getDefaultValue()));
}

int BandEditor::add (float hz, float gainDb, FilterType type, float q)
{
    const int band = findFree();
    if (band < 0)
        return -1;

    reset (band);       // an unused band may still hold old settings
    set (band, ParamIDs::kType, (float) type);
    set (band, ParamIDs::kFrequency, hz);
    set (band, ParamIDs::kGain, gainDb);
    set (band, ParamIDs::kQ, q);
    set (band, ParamIDs::kActive, 1.0f);
    return band;
}

int BandEditor::split (int band, StereoPlacement first, StereoPlacement second)
{
    const int other = findFree();
    if (other < 0)
        return -1;

    for (const auto* suffix : allSuffixes())
        if (suffix != ParamIDs::kActive)
            set (other, suffix, get (band, suffix));
    set (other, ParamIDs::kStereo, (float) second);
    set (band, ParamIDs::kStereo, (float) first);
    set (other, ParamIDs::kActive, 1.0f);
    return other;
}

void BandEditor::invertGain (int band)
{
    set (band, ParamIDs::kGain, -get (band, ParamIDs::kGain));
    set (band, ParamIDs::kDynRange, -get (band, ParamIDs::kDynRange));
}

void BandEditor::stepSlope (int band, int direction)
{
    set (band, ParamIDs::kSlope, (float) Slope::step (getType (band), get (band, ParamIDs::kSlope), direction));
}

void BandEditor::nextSlope (int band)
{
    const auto type = getType (band);
    const double slope = Slope::clampFor (type, get (band, ParamIDs::kSlope));
    const bool atTop = slope > Slope::maximumFor (type) - 0.01;
    // Starts over at the first step of the menu, not at 0 dB/oct
    set (band, ParamIDs::kSlope, (float) Slope::step (type, atTop ? 0.0 : slope, atTop && Slope::minimumFor (type) > 0.0 ? 0 : 1));
}

juce::String BandEditor::toText (const std::vector<int>& bands) const
{
    juce::Array<juce::var> list;
    for (int band : bands)
    {
        auto* settings = new juce::DynamicObject();
        for (const auto* suffix : allSuffixes())
            if (suffix != ParamIDs::kActive)
                settings->setProperty (suffix, get (band, suffix));
        list.add (juce::var (settings));
    }
    return kTextPrefix + juce::JSON::toString (list, true);
}

bool BandEditor::isBandText (const juce::String& text)
{
    return text.startsWith (kTextPrefix);
}

std::vector<int> BandEditor::addFromText (const juce::String& text)
{
    std::vector<int> added;
    for (const auto& settings : parseBands (text))
    {
        const int band = findFree();
        if (band < 0)
            break;
        reset (band);
        apply (band, settings);
        set (band, ParamIDs::kActive, 1.0f);
        added.push_back (band);
    }
    return added;
}

bool BandEditor::replaceFromText (int band, const juce::String& text)
{
    const auto bands = parseBands (text);
    if (bands.isEmpty())
        return false;
    apply (band, bands.getFirst());
    return true;
}

void BandEditor::apply (int band, const juce::var& settings)
{
    for (const auto* suffix : allSuffixes())
        if (suffix != ParamIDs::kActive && settings.hasProperty (suffix))
            set (band, suffix, (float) settings[suffix]);
}
