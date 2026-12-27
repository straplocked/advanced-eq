/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "FactoryPresets.h"
#include "../dsp/FilterTypes.h"
#include "../parameters/ParameterIDs.h"

namespace
{

using Setting = std::pair<juce::String, float>;

struct Band
{
    FilterType type;
    float frequency, gain = 0.0f, q = 1.0f, slope = (float) Slope::kDefault;
    std::vector<std::pair<const char*, float>> more {};

    Band with (std::initializer_list<std::pair<const char*, float>> settings) const
    {
        auto copy = *this;
        copy.more.insert (copy.more.end(), settings);
        return copy;
    }

    Band mid() const  { return with ({ { ParamIDs::kStereo, (float) (int) StereoPlacement::Mid } }); }
    Band side() const { return with ({ { ParamIDs::kStereo, (float) (int) StereoPlacement::Side } }); }

    /** Moves by up to `range` dB when the band gets loud. With the automatic
        threshold, the usual level gets half of it. */
    Band dynamic (float range, float attackMs, float releaseMs) const
    {
        return with ({ { ParamIDs::kDynEnabled, 1.0f }, { ParamIDs::kDynRange, range },
                       { ParamIDs::kDynAttack, attackMs }, { ParamIDs::kDynRelease, releaseMs } });
    }

    /** Only the frequencies that stick out inside the band. */
    Band spectral (float range, float density) const
    {
        return dynamic (range, 5.0f, 80.0f).with ({ { ParamIDs::kSpectralOn, 1.0f }, { ParamIDs::kSpectralDensity, density } });
    }

    /** Listens to another track, which has no "usual level" while it pauses. */
    Band fromSidechain (float threshold) const
    {
        return with ({ { ParamIDs::kDynSidechain, 1.0f }, { ParamIDs::kDynAuto, 0.0f }, { ParamIDs::kDynThresh, threshold } });
    }
};

Band bell (float frequency, float gain, float q) { return { FilterType::Bell, frequency, gain, q }; }
Band notch (float frequency, float q)            { return { FilterType::Notch, frequency, 0.0f, q }; }
Band lowShelf (float frequency, float gain)      { return { FilterType::LowShelf, frequency, gain, 0.71f }; }
Band highShelf (float frequency, float gain)     { return { FilterType::HighShelf, frequency, gain, 0.71f }; }
Band lowCut (float frequency, float slope)       { return { FilterType::HighPass, frequency, 0.0f, 1.0f, slope }; }
Band highCut (float frequency, float slope)      { return { FilterType::LowPass, frequency, 0.0f, 1.0f, slope }; }

} // namespace

std::vector<pfs::Preset> FactoryPresets::getAll()
{
    std::vector<pfs::Preset> presets;
    auto add = [&presets] (const char* name, const char* category, const char* hint, const std::vector<Band>& bands,
                           float outputGain = 0.0f, const std::vector<Setting>& more = {})
    {
        pfs::Preset preset { name, category, hint, true, {}, more };
        for (int i = 0; i < (int) bands.size(); ++i)
        {
            const auto& band = bands[(size_t) i];
            auto set = [&] (const char* suffix, float value) { preset.values.emplace_back (ParamIDs::bandParam (i, suffix), value); };
            set (ParamIDs::kActive, 1.0f);
            set (ParamIDs::kType, (float) (int) band.type);
            set (ParamIDs::kFrequency, band.frequency);
            set (ParamIDs::kGain, band.gain);
            set (ParamIDs::kQ, band.q);
            set (ParamIDs::kSlope, band.slope);
            for (const auto& [suffix, value] : band.more)
                set (suffix, value);
        }
        preset.values.emplace_back (ParamIDs::kOutputGain, outputGain);
        presets.push_back (std::move (preset));
    };

    // MIDI program changes pick a preset by its position: add new ones at the end
    add ("Vocal Clarity", "Vocals", "Less mud, more words. A safe first try on a lead vocal.",
         { lowCut (80, 24), bell (250, -2.5f, 1.5f), bell (3000, 3, 1.2f), highShelf (10000, 2) });
    add ("Vocal Warmth", "Vocals", "Fuller and softer, for a thin or bright voice.",
         { lowCut (100, 24), bell (200, 2, 0.8f), bell (800, -1.5f, 1), bell (5000, -1, 1.5f) });
    add ("Vocal De-Mud", "Vocals", "For a voice recorded too close to the mic.",
         { lowCut (60, 24), bell (200, -4, 1.2f), bell (400, -2, 1) });
    add ("Vocal Air", "Vocals", "Open top end. Add a de-esser if the S sounds get sharp.",
         { lowCut (80, 18), bell (6000, 2, 0.8f), highShelf (12000, 4) });
    add ("Vocal Telephone", "Talk & Comedy", "A phone call. Narrow it further for a worse line.",
         { lowCut (400, 36), bell (1500, 4, 0.7f), highCut (3500, 36) });
    add ("Vocal Radio", "Talk & Comedy", "Broadcast voice: full lows, crisp highs.",
         { lowCut (80, 24), lowShelf (200, 1.5f), bell (2500, 2.5f, 1), highShelf (8000, 3), highCut (16000, 18) });
    add ("Acoustic Guitar", "Guitars", "Less boom, more strings.",
         { lowCut (80, 18), bell (200, -2, 1.2f), bell (2000, 2, 1), highShelf (8000, 2.5f) });
    add ("Electric Guitar Clean", "Guitars", "Body and a little chime.",
         { lowCut (100, 18), bell (400, 1.5f, 0.8f), bell (1500, -1.5f, 1.5f), bell (3500, 2, 1) });
    add ("Electric Guitar Crunch", "Guitars", "Pushes the mids and rounds off the fizz.",
         { lowCut (80, 24), bell (800, 2.5f, 0.7f), bell (2500, 1.5f, 1.2f), highCut (10000, 12) });
    add ("Guitar DI Fix", "Guitars", "For a guitar plugged straight in, before or after an amp simulation.",
         { lowCut (60, 24), bell (150, -3, 1), bell (1000, 2, 0.8f), bell (4000, 1.5f, 1.2f), highShelf (8000, 2) });
    add ("Bass Finger", "Bass", "Round lows with some growl.",
         { lowCut (30, 24), bell (80, 2, 1), bell (500, -2.5f, 1.2f), bell (1200, 2, 1.5f) });
    add ("Bass Pick", "Bass", "Brings out the pick attack.",
         { lowCut (35, 24), bell (100, 1.5f, 0.8f), bell (700, -2, 1), bell (2500, 3, 1.5f) });
    add ("Bass Synth Sub", "Bass", "Weight below 60 Hz and enough mids to hear the notes.",
         { lowCut (25, 24), lowShelf (60, 3), bell (200, -2, 1), bell (1000, 1.5f, 1.2f) });
    add ("Bass DI Clean", "Bass", "Even and out of the way.",
         { lowCut (30, 24), bell (60, 1, 1), bell (250, -2, 1.5f), bell (800, 1, 1), highCut (6000, 12) });
    add ("Kick Drum", "Drums", "Weight, no cardboard, and a beater click.",
         { lowCut (25, 24), bell (60, 3, 1.5f), bell (350, -4, 1.5f), bell (3500, 3.5f, 2) });
    add ("Snare Drum", "Drums", "Body at 200 Hz, crack at 4 kHz.",
         { lowCut (80, 18), bell (200, 2, 1), bell (800, -2, 1.5f), bell (4000, 3, 1.5f), highShelf (10000, 1.5f) });
    add ("Hi-Hat", "Drums", "Clears everything below the hat.",
         { lowCut (300, 24), bell (800, -2, 1), bell (6000, 2, 1.2f), highShelf (12000, 1.5f) });
    add ("Toms", "Drums", "Tone and attack without the ring in the middle.",
         { lowCut (50, 18), bell (100, 2, 0.8f), bell (400, -3, 1.5f), bell (3000, 2, 1), highCut (10000, 12) });
    add ("Overhead Mics", "Drums", "Cymbals and air; the close mics keep the lows.",
         { lowCut (200, 18), bell (500, -1.5f, 0.8f), bell (3000, 1.5f, 0.7f), highShelf (10000, 2.5f) });
    add ("Room Mics", "Drums", "A clearer room that blends with the close mics.",
         { lowCut (100, 18), bell (300, -2, 0.7f), bell (2000, 1.5f, 0.5f), highShelf (8000, 2) });
    add ("Grand Piano", "Keys & Synths", "A little less wood, a little more hammer.",
         { lowCut (30, 18), bell (200, -1.5f, 0.8f), bell (2500, 2, 0.7f), highShelf (8000, 1.5f) });
    add ("Electric Piano", "Keys & Synths", "Warm, with some bell on top.",
         { lowCut (60, 18), bell (300, 1.5f, 0.8f), bell (1000, -1, 1), bell (3000, 1.5f, 1) });
    add ("Synth Pad", "Keys & Synths", "Light in the lows and airy, so it sits behind the band.",
         { lowCut (50, 18), lowShelf (150, -2), bell (2000, 1, 0.5f), highShelf (10000, 3) });
    add ("Strings Ensemble", "Strings, Brass & Folk", "Open and smooth.",
         { lowCut (80, 18), bell (300, -1.5f, 0.8f), bell (3000, 2, 0.7f), highShelf (10000, 2) });
    add ("Violin / Viola", "Strings, Brass & Folk", "Eases the nasal range around 2 kHz.",
         { lowCut (150, 18), bell (500, 1.5f, 0.8f), bell (2000, -1.5f, 1.5f), bell (5000, 2, 1) });
    add ("Cello / Double Bass", "Strings, Brass & Folk", "Wood and bow, less honk.",
         { lowCut (35, 18), bell (150, 1.5f, 0.7f), bell (600, -2, 1.2f), bell (2500, 1.5f, 0.8f) });
    add ("Brass Section", "Strings, Brass & Folk", "Full, with the honk at 1.5 kHz turned down.",
         { lowCut (80, 18), bell (300, 1.5f, 0.7f), bell (1500, -2, 1.5f), bell (5000, 2, 1), highCut (12000, 12) });
    add ("Drum Machine", "Drums", "Punch and snap for drum machine and pad sounds.",
         { lowCut (30, 24), bell (100, 2.5f, 1), bell (1000, -1.5f, 0.8f), bell (5000, 2.5f, 1), highShelf (12000, 1.5f) });
    add ("Percussion", "Drums", "Shakers, congas and claps on top of a kit.",
         { lowCut (150, 18), bell (400, -1.5f, 1), bell (2500, 2, 0.8f), highShelf (8000, 3) });
    add ("Organ", "Keys & Synths", "Cuts through without getting boomy.",
         { lowCut (40, 18), bell (250, -1.5f, 0.8f), bell (1200, 2, 0.7f), bell (4000, 1.5f, 1) });
    add ("Harmonica", "Strings, Brass & Folk", "Body back, bite down.",
         { lowCut (200, 18), bell (500, 2, 0.8f), bell (2000, -2, 1.5f), bell (5000, 1.5f, 1) });
    add ("Banjo / Mandolin", "Strings, Brass & Folk", "Pluck and sparkle.",
         { lowCut (100, 18), bell (400, 1, 0.8f), bell (2000, 2, 1), highShelf (7000, 2.5f) });
    add ("Drum Bus Punch", "Buses", "All drums together: punch and definition.",
         { lowCut (30, 24), bell (80, 2, 1), bell (400, -2.5f, 0.8f), bell (3500, 2, 0.8f), highShelf (10000, 1.5f) });
    add ("Drum Bus Thick", "Buses", "All drums together: heavier and rounder.",
         { lowCut (25, 24), lowShelf (100, 3), bell (300, -2, 1), bell (5000, 1.5f, 0.7f) });
    add ("Vocal Bus Glue", "Buses", "All vocals together: gentle and even.",
         { lowCut (100, 24), bell (250, -1.5f, 0.8f), bell (2000, 1.5f, 0.7f), highShelf (12000, 2) });
    add ("Vocal Bus Bright", "Buses", "All vocals together: forward and bright.",
         { lowCut (80, 24), bell (300, -2, 1), bell (3500, 3, 0.8f), highShelf (10000, 3) });
    add ("Guitar Bus", "Buses", "All guitars together: leaves room for bass and cymbals.",
         { lowCut (80, 24), bell (400, -1.5f, 0.7f), bell (2000, 1.5f, 0.8f), highCut (12000, 12) });
    add ("Bass Bus", "Buses", "Bass amp and DI together.",
         { lowCut (25, 24), bell (60, 1.5f, 1), bell (300, -2, 1), bell (1500, 1.5f, 0.8f) });
    add ("Keys Bus", "Buses", "All keys and synths together.",
         { lowCut (60, 18), bell (300, -1.5f, 0.7f), bell (2500, 1.5f, 0.7f), highShelf (10000, 2) });
    add ("Strings Bus", "Buses", "All strings together.",
         { lowCut (60, 18), bell (250, -1.5f, 0.7f), bell (3000, 1.5f, 0.5f), highShelf (12000, 2) });
    add ("Parallel Compression Bus", "Buses", "For the squashed copy of a parallel chain.",
         { lowCut (40, 18), lowShelf (150, 3), bell (500, -2, 0.8f), bell (4000, 2.5f, 0.7f) });
    add ("Room / Reverb Bus", "Buses", "On a reverb return: keeps the mud and hiss out.",
         { lowCut (200, 24), bell (500, -1.5f, 0.7f), bell (3000, 1, 0.5f), highCut (10000, 12) });
    add ("Delay Bus", "Buses", "On a delay return: darker echoes that stay behind the source.",
         { lowCut (250, 18), bell (1000, 1, 0.5f), highCut (6000, 18) });
    add ("FX Bus Tame", "Buses", "On any effect return that takes too much room.",
         { lowCut (150, 24), bell (400, -2, 0.7f), bell (3000, 1, 0.5f), highCut (12000, 12) });
    add ("Mix Bus Gentle", "Buses", "Small, broad moves for the whole mix.",
         { lowCut (20, 24), lowShelf (80, 1), bell (600, -1, 0.5f), bell (3000, 0.5f, 0.5f), highShelf (12000, 1.5f) });
    add ("Mastering Gentle Smile", "Mastering", "Slightly more lows and highs.",
         { lowCut (20, 36), lowShelf (60, 1), bell (600, -0.5f, 0.5f), highShelf (10000, 1) });
    add ("Mastering Air", "Mastering", "Opens the top of a dull mix.",
         { lowCut (20, 36), highShelf (8000, 1.5f), bell (16000, 1, 0.7f) });
    add ("Mastering Warmth", "Mastering", "Fuller lows, softer top.",
         { lowCut (20, 36), lowShelf (80, 1.5f), bell (200, 0.5f, 0.5f), highCut (18000, 12) });
    add ("Mastering Mid Scoop", "Mastering", "For a boxy mix.",
         { lowCut (20, 36), bell (400, -1, 0.4f), bell (2500, 0.5f, 0.5f), highShelf (10000, 1) });
    add ("Mastering Presence", "Mastering", "Brings vocals and guitars forward.",
         { lowCut (20, 36), bell (2500, 1, 0.5f), bell (5000, 0.5f, 0.7f), highShelf (12000, 1) });
    add ("Mastering Low-End Tighten", "Mastering", "Trims rumble and mud, keeps the kick.",
         { lowCut (25, 48), bell (60, 1, 1.5f), bell (200, -1, 0.7f), bell (400, -0.5f, 0.5f) });
    add ("Mastering Rock", "Mastering", "Weight, bite and air.",
         { lowCut (25, 36), lowShelf (80, 1.5f), bell (500, -1, 0.5f), bell (3000, 1, 0.7f), highShelf (10000, 1.5f) });
    add ("Mastering Pop", "Mastering", "Clean and bright.",
         { lowCut (20, 36), lowShelf (60, 0.5f), bell (300, -0.5f, 0.4f), bell (4000, 1, 0.5f), highShelf (12000, 1.5f) });
    add ("Mastering Hip-Hop", "Mastering", "Big lows, clear voice.",
         { lowCut (20, 48), lowShelf (60, 2), bell (250, -1, 0.7f), bell (3000, 0.5f, 0.5f), highShelf (10000, 1) });
    add ("Mastering Acoustic / Folk", "Mastering", "Natural, with a little more presence.",
         { lowCut (25, 24), bell (150, 0.5f, 0.5f), bell (2500, 1, 0.4f), highShelf (10000, 1.5f) });
    add ("Mastering EDM", "Mastering", "Deep lows, open top.",
         { lowCut (20, 48), lowShelf (50, 2), bell (300, -1.5f, 0.5f), bell (4000, 1, 0.7f), highShelf (12000, 2) });
    add ("Mastering Classical", "Mastering", "Barely there.",
         { lowCut (20, 24), bell (200, -0.5f, 0.4f), bell (3000, 0.5f, 0.3f), highShelf (12000, 0.5f) });

    //==========================================================================
    // Vocals
    add ("Vocal De-Ess", "Vocals", "Turns S and T sounds down as they come. More: pull the range of band 1 further down.",
         { bell (7000, 1, 1.2f).dynamic (-8, 1, 60) });
    add ("Vocal Tame Harshness", "Vocals", "Finds the piercing tones between 2 and 6 kHz and turns only those down. Adds some delay.",
         { bell (3500, 1, 0.8f).spectral (-8, 60) });
    add ("Vocal Even Lows", "Vocals", "For a singer who moves around the mic: the boom goes when they come close.",
         { lowCut (70, 24), bell (180, 1, 1).dynamic (-7, 15, 150) });
    add ("Vocal Booth Box Tone", "Vocals", "Takes out the boxy sound of a small booth. Move band 2 until the box is gone.",
         { lowCut (80, 24), bell (450, -3.5f, 1.8f), bell (220, -2, 1.2f), highShelf (9000, 2) });
    add ("Vocal Lead Up Front", "Vocals", "Lead vocal over loud guitars and synths. Band 5 keeps the esses in check.",
         { lowCut (100, 24), bell (300, -2.5f, 1.2f), bell (2800, 3, 0.9f), highShelf (10000, 2.5f), bell (7000, 1, 1.4f).dynamic (-6, 1, 60) });
    add ("Vocal Backing Behind Lead", "Vocals", "Thinner and softer in the middle, airy on top, so the lead stays in front.",
         { lowCut (180, 24), bell (350, -2, 1), bell (2500, -3, 0.8f), highShelf (9000, 3) });
    add ("Vocal Rap Forward", "Vocals", "Dry and close. Turn band 3 up for more bite.",
         { lowCut (90, 24), bell (260, -3, 1.3f), bell (3200, 2.5f, 1), bell (900, -1.5f, 1.4f), bell (7500, 1, 1.4f).dynamic (-7, 1, 50) });
    add ("Vocal Shout And Scream", "Vocals", "Keeps shouted parts from hurting; quiet parts stay as they are.",
         { lowCut (110, 24), bell (250, 1.5f, 1), bell (2800, 1, 0.8f).dynamic (-7, 5, 100), highShelf (8000, 1.5f) });
    add ("Vocal Live PA", "Vocals", "Singing through the PA in the room: less rumble, less feedback at 250 Hz and 2.5 kHz.",
         { lowCut (120, 24), bell (250, -3, 1.4f), bell (2500, -2, 2), bell (4500, 2, 1.2f) });

    //==========================================================================
    // Drums
    add ("E-Drums Polish", "Drums", "The stereo output of an electronic kit: punch, less cardboard, softer cymbals.",
         { lowCut (30, 24), bell (65, 2.5f, 1.2f), bell (420, -3, 1), bell (4500, 2, 1), bell (9000, 1, 0.8f).dynamic (-5, 2, 80) });
    add ("E-Drums Cymbals Softer", "Drums", "Takes the metallic edge off sampled cymbals and hats. Adds some delay.",
         { bell (7500, 0, 0.7f).spectral (-10, 65) });
    add ("E-Drums More Real", "Drums", "Less sub and shine, more shell and stick, like a kit in a room.",
         { lowCut (40, 18), bell (200, 2, 0.8f), bell (900, 1.5f, 0.7f), highShelf (9000, -2.5f), highCut (15000, 12) });
    add ("Kick Click", "Drums", "A kick that is heard on small speakers.",
         { lowCut (30, 24), bell (300, -4, 1.2f), bell (2500, 3, 1.5f), bell (5500, 3, 1.5f) });
    add ("Kick 808 Boom", "Drums", "Long, deep kick. Tune band 2 to the note of the kick.",
         { lowCut (22, 24), bell (50, 3, 1.4f), bell (250, -3, 1), highShelf (5000, -2) });
    add ("Snare Ring Out", "Drums", "Removes a ringing note. Sweep band 1 until the ring disappears.",
         { bell (850, -9, 8), bell (200, 1.5f, 1), bell (5000, 2, 1) });
    add ("Snare Fat", "Drums", "Deep, short snare.",
         { lowCut (90, 18), bell (180, 3.5f, 1.2f), bell (600, -2.5f, 1.4f), bell (3500, 1.5f, 1), highShelf (9000, -1) });
    add ("Hand Percussion Cajon", "Drums", "Low thump and high slap, less box in between.",
         { lowCut (45, 18), bell (90, 2.5f, 1.2f), bell (400, -3, 1), bell (4000, 2.5f, 1) });

    //==========================================================================
    // Guitars
    add ("Guitar 1 Beside Guitar 2", "Guitars", "Use with \"Guitar 2 Beside Guitar 1\": this one owns 1 kHz and leaves 2.5 kHz free.",
         { lowCut (90, 18), bell (300, -1.5f, 1), bell (1000, 2, 1), bell (2600, -2.5f, 1.2f) });
    add ("Guitar 2 Beside Guitar 1", "Guitars", "Use with \"Guitar 1 Beside Guitar 2\": this one owns 2.5 kHz and leaves 1 kHz free.",
         { lowCut (110, 18), bell (300, -1.5f, 1), bell (1000, -2.5f, 1.2f), bell (2600, 2, 1) });
    add ("Guitar High Gain Rhythm", "Guitars", "Tight lows and no fizz for heavy chords.",
         { lowCut (85, 24), bell (450, -2, 1), bell (1600, 1.5f, 1), bell (3800, -1.5f, 2), highCut (9500, 24) });
    add ("Guitar Palm Mutes", "Guitars", "Holds the low thump of muted strings, only when it comes.",
         { lowCut (75, 24), bell (150, 1, 1.2f).dynamic (-8, 5, 90), bell (2200, 1.5f, 1) });
    add ("Guitar Solo", "Guitars", "Lifts a solo out of the mix without turning it up.",
         { lowCut (120, 18), bell (900, 2, 0.8f), bell (2500, 2.5f, 1), highCut (10000, 12) });
    add ("Guitar Fizz Remover", "Guitars", "For harsh amp simulations. Adds some delay.",
         { bell (5500, 0, 0.8f).spectral (-10, 65), highCut (11000, 18) });
    add ("Guitar Funk Clean", "Guitars", "Thin, quick and bright for chops.",
         { lowCut (160, 18), bell (500, -2.5f, 1), bell (2000, 1.5f, 1), highShelf (6000, 3) });
    add ("Acoustic Pickup Quack", "Guitars", "Softens the plastic sound of an acoustic guitar pickup.",
         { lowCut (80, 18), bell (1800, 0, 1).dynamic (-7, 3, 80), bell (200, -1.5f, 1), highShelf (8000, 2) });

    //==========================================================================
    // Bass
    add ("Bass On Small Speakers", "Bass", "Brings up the notes a phone or laptop can play.",
         { lowCut (35, 24), bell (250, 1.5f, 1), bell (800, 3, 0.9f), bell (2000, 1.5f, 1) });
    add ("Bass Even Notes", "Bass", "Notes that jump out around 90 and 180 Hz are pulled back into line.",
         { lowCut (30, 24), bell (90, 2, 1.4f).dynamic (-8, 20, 200), bell (180, 1, 1.4f).dynamic (-6, 15, 150) });
    add ("Bass Under The Kick", "Bass", "Route the kick to the sidechain input: the bass gives way at 60 Hz on every hit.",
         { lowCut (30, 24), bell (60, 0, 1.2f).dynamic (-9, 1, 90).fromSidechain (-30) });
    add ("Bass Slap", "Bass", "Deep thumb, bright pop, scooped middle.",
         { lowCut (35, 24), bell (80, 2, 1), bell (500, -3, 0.8f), bell (3000, 2.5f, 1), highShelf (7000, 1.5f) });
    add ("Bass Distorted", "Bass", "Keeps the low end solid and the buzz under control.",
         { lowCut (30, 24), lowShelf (90, 2), bell (400, -2, 1), bell (1200, 2, 1), highCut (6000, 18) });

    //==========================================================================
    // Keys and synths
    add ("Synth Lead Up Front", "Keys & Synths", "Cuts through two guitars. Turn band 3 down when it gets shrill.",
         { lowCut (150, 18), bell (400, -2, 1), bell (2200, 2.5f, 1), highShelf (8000, 1.5f) });
    add ("Synth Pad Behind Vocals", "Keys & Synths", "Opens a gap in the centre for the voice and keeps the width.",
         { lowCut (120, 18), bell (2500, -3.5f, 0.7f).mid(), bell (300, -2, 0.8f), highShelf (9000, 2).side() });
    add ("Synth Pad Ducks For Vocals", "Keys & Synths", "Route the vocal to the sidechain input: the pad makes room only while someone sings.",
         { lowCut (100, 18), bell (2000, 0, 0.5f).dynamic (-6, 10, 250).fromSidechain (-40) });
    add ("Synth Wide And Clean", "Keys & Synths", "Lows to the centre, sparkle to the sides.",
         { lowCut (150, 24).side(), lowCut (40, 18), highShelf (5000, 2.5f).side(), bell (350, -1.5f, 1) });
    add ("Synth Bass Solid", "Keys & Synths", "Mono below 120 Hz, less mud, audible notes.",
         { lowCut (120, 24).side(), lowCut (25, 24), bell (70, 2, 1), bell (280, -2.5f, 1.2f), bell (1200, 2, 1) });
    add ("Synth Arp Sparkle", "Keys & Synths", "Small, fast and bright, out of the way of everything else.",
         { lowCut (250, 18), bell (900, -1.5f, 1), bell (5000, 2, 0.9f), highShelf (10000, 2) });
    add ("Synth Tame Resonance", "Keys & Synths", "Smooths a whistling filter sweep, wherever it goes. Adds some delay.",
         { bell (2500, 0, 0.3f).spectral (-10, 70) });
    add ("Piano In A Dense Mix", "Keys & Synths", "Leaves the lows to the bass and speaks at 2.5 kHz.",
         { lowCut (140, 12), bell (350, -2.5f, 0.9f), bell (2500, 2.5f, 1), highShelf (9000, 1) });

    //==========================================================================
    // Jams: a whole recording at once
    add ("Jam Quick Clean-Up", "Jams", "First stop for a rough mix: less rumble and mud, softer peaks at 3 kHz.",
         { lowCut (30, 24), bell (280, -2, 0.8f), bell (3200, 1, 0.8f).dynamic (-4, 10, 150), highShelf (10000, 1.5f) });
    add ("Jam Loud Room", "Jams", "Everything at once in one room: holds the boom and the cymbal wash.",
         { lowCut (40, 24), bell (140, 0.5f, 1).dynamic (-5, 20, 200), bell (400, -2, 0.9f), bell (6500, 0.5f, 0.7f).dynamic (-6, 3, 120) });
    add ("Jam Phone Recording Rescue", "Jams", "Makes a phone recording fuller and less harsh. Adds some delay.",
         { lowCut (45, 24), lowShelf (140, 4), bell (3500, 0, 0.6f).spectral (-7, 55), highShelf (9000, 2) });
    add ("Jam Riff Finder", "Jams", "Only the middle, to hear who played what. Not for the final mix.",
         { lowCut (200, 24), bell (1200, 3, 0.5f), highCut (5000, 24) });

    //==========================================================================
    // Talk and comedy
    add ("Talk Between Songs", "Talk & Comedy", "Clear speech from a singing mic.",
         { lowCut (120, 24), bell (300, -3, 1), bell (3000, 2.5f, 0.9f), bell (7000, 0.5f, 1.4f).dynamic (-6, 1, 60) });
    add ("Comedy Bit Voice", "Talk & Comedy", "Close, warm and easy to understand, for skits and stories.",
         { lowCut (75, 24), lowShelf (160, 1.5f), bell (400, -2.5f, 1.2f), bell (3500, 2, 1), bell (7000, 0.5f, 1.4f).dynamic (-6, 1, 60) });
    add ("Podcast Voice", "Talk & Comedy", "Full and even for longer talk.",
         { lowCut (80, 24), bell (140, 1.5f, 1), bell (350, -2, 1), bell (4500, 1.5f, 0.8f), bell (7000, 0.5f, 1.4f).dynamic (-6, 1, 60) });
    add ("Movie Trailer Voice", "Talk & Comedy", "In a world where the lows are huge. Speak close and slowly.",
         { lowCut (40, 18), lowShelf (150, 6), bell (450, -4, 1), bell (3500, 2.5f, 1), highShelf (9000, 2) }, -3);
    add ("Voice Behind A Door", "Talk & Comedy", "Someone in the next room. Lower band 1 for a thicker door.",
         { highCut (500, 18), bell (180, 3, 1), lowCut (80, 18) });
    add ("Voice Walkie-Talkie", "Talk & Comedy", "Narrow and nasty. Add some distortion after it.",
         { lowCut (600, 48), bell (1800, 6, 1.5f), highCut (2800, 48) });
    add ("Voice Station Announcer", "Talk & Comedy", "Horn speakers in a big hall. Add a long reverb after it.",
         { lowCut (350, 36), bell (900, 4, 1.4f), bell (2300, 3, 2), highCut (4500, 24) });
    add ("Voice Old Gramophone", "Talk & Comedy", "A record from the 1920s. Mono, with no lows and no highs.",
         { lowCut (300, 24), bell (1100, 5, 0.9f), bell (2600, 2, 2), highCut (4000, 36) }, -1, { { ParamIDs::kOutputWidth, 0.0f } });

    //==========================================================================
    // Buses
    add ("Music Ducks For Vocals", "Buses", "On everything but the vocal. Route the vocal to the sidechain input.",
         { bell (2500, 0, 0.6f).dynamic (-4, 10, 200).fromSidechain (-40) });
    add ("Vocal Bus De-Ess", "Buses", "One de-esser for all voices together.",
         { lowCut (90, 18), bell (7000, 0.5f, 1.1f).dynamic (-6, 1, 60), highShelf (11000, 1.5f) });
    add ("Guitar Bus Wide", "Buses", "Pushes two panned guitars outward and clears the centre.",
         { lowCut (80, 24), bell (2500, -2, 0.8f).mid(), bell (3000, 1.5f, 0.8f).side() });
    add ("Synth Bus Three Synths", "Buses", "Several synths together: less build-up in the low mids, softer glare.",
         { lowCut (60, 18), bell (300, 0.5f, 0.8f).dynamic (-5, 20, 200), bell (3000, 0.5f, 0.8f).dynamic (-4, 5, 120), highShelf (10000, 1) });

    //==========================================================================
    // Mastering
    add ("Mastering Mono Lows", "Mastering", "Everything below 120 Hz moves to the centre. Good for clubs and vinyl.",
         { lowCut (120, 24).side(), lowCut (22, 24) });
    add ("Mastering Wide Air", "Mastering", "Brightens the sides, leaves the centre alone.",
         { highShelf (8000, 2).side(), bell (300, -1, 0.7f).mid() });
    add ("Mastering Soften Glare", "Mastering", "Takes the edge off loud, harsh moments only. Adds some delay.",
         { bell (3500, 0, 0.6f).spectral (-4, 45) });
    add ("Mastering Even Low End", "Mastering", "Holds the bass steady from part to part.",
         { lowCut (22, 24), bell (75, 1, 1).dynamic (-3, 40, 250), bell (200, -0.5f, 0.8f) });
    add ("Mastering Jam Release", "Mastering", "A live-sounding jam on its way to streaming: tight, clear, not harsh.",
         { lowCut (28, 24), lowCut (100, 12).side(), bell (300, -1.2f, 0.8f), bell (3000, 0.5f, 0.7f).dynamic (-2.5f, 10, 150), highShelf (10000, 1.2f) });

    //==========================================================================
    // Fixes
    add ("Fix Rumble", "Fixes", "Stage noise, traffic and mic bumps.", { lowCut (60, 48) });
    add ("Fix Mains Hum 60 Hz", "Fixes", "Hum in North America: the hum and its overtones.",
         { notch (60, 20), notch (120, 25), notch (180, 30), notch (240, 30), notch (300, 30) });
    add ("Fix Mains Hum 50 Hz", "Fixes", "Hum in Europe and most of the world: the hum and its overtones.",
         { notch (50, 20), notch (100, 25), notch (150, 30), notch (200, 30), notch (250, 30) });
    add ("Fix Harsh Resonances", "Fixes", "Finds and turns down whatever sticks out from 500 Hz up. Adds some delay.",
         { bell (3000, 0, 0.3f).spectral (-8, 60) });
    add ("Fix Feedback Start", "Fixes", "Three narrow cuts. Move each one onto a note that rings.",
         { bell (250, -6, 10), bell (1000, -6, 10), bell (2500, -6, 10) });
    add ("Fix Muddy Track", "Fixes", "The usual suspects between 200 and 500 Hz.",
         { bell (250, -3, 1), bell (450, -2, 1.2f) });
    add ("Fix Dull Track", "Fixes", "Opens the top in two gentle steps.",
         { bell (4000, 1.5f, 0.7f), highShelf (9000, 3) });
    add ("Fix Hiss", "Fixes", "Turns the top down softly. Lower band 1 for more.",
         { highCut (12000, 12), highShelf (7000, -2) });

    //==========================================================================
    // Creative
    add ("Creative Underwater", "Creative", "Automate band 1 up to surface.",
         { highCut (450, 48), bell (300, 4, 2) });
    add ("Creative Lo-Fi", "Creative", "Cassette left in the car.",
         { lowCut (90, 24), bell (700, 2, 0.8f), highCut (6000, 24), bell (3000, 2, 2) }, 0, { { ParamIDs::kAnalogMode, 2.0f } });
    add ("Creative Megaphone", "Creative", "Loud and pointed. For vocals, drums or a whole break.",
         { lowCut (500, 36), bell (1600, 7, 1), highCut (4500, 36) }, -3, { { ParamIDs::kAnalogMode, 3.0f } });
    add ("Creative Sweep Low To High", "Creative", "Automate band 1 up through the build and jump back on the drop.",
         { lowCut (30, 48) });
    add ("Creative Tiny Radio", "Creative", "For an intro that opens into the full mix.",
         { lowCut (450, 48), bell (1500, 3, 0.8f), highCut (3800, 48) }, 0, { { ParamIDs::kOutputWidth, 0.0f } });

    return presets;
}
