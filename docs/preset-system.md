# Presets

Advanced EQ comes with 129 factory presets in 12 categories, and keeps your own next to them.
Click the preset name for the browser: search, categories, favourites, and a hint per preset
that says what to adjust first. `[` and `]` step through the list.

## Your own presets

Everything is in the menu of the save button, and most of it also on a right-click in the browser.

| To | Do this |
|---|---|
| Save | **Save as...**, type a name, pick or type a category |
| Keep a change | **Save "name"**. Saving under a name you already used replaces that preset |
| Rename, delete | right-click the preset in the browser. A deleted preset goes to the trash |
| Share one | right-click, **Export "name"...**. **Export the current settings...** needs no saving first |
| Share or back up all | **Export all my presets...** puts them in one file |
| Import | drag files or folders onto the plugin window, or **Import presets...** |

Importing and exporting never change the sound that is playing. An imported preset never
overwrites one of yours: if the name is taken by a different sound it gets a number, and if
you already have the same sound it is skipped.

The same menu copies all settings to the clipboard, pastes them into another instance, and
makes them the start settings of new instances.

### Files

| Platform | Folder |
|---|---|
| macOS | `~/Library/Application Support/Advanced EQ/User Presets/` |
| Windows | `%APPDATA%/Advanced EQ/User Presets/` |
| Linux | `~/.config/Advanced EQ/User Presets/` |

Each preset is one XML file in the format of the plugin's state. Exported files are JSON and
hold one or many presets with their names and categories. Both can be imported, and so can
older files.

## What a preset changes

A preset sets everything about the sound; what it does not name goes back to its default.
It leaves these alone: bypass, oversampling, the analyzer and the MIDI program change switch.
The phase mode changes the delay, so it stays too, unless the preset names it.


## Factory presets

### Vocals (13)

| Preset | What it is for |
|---|---|
| Vocal Clarity | Less mud, more words. A safe first try on a lead vocal. |
| Vocal Warmth | Fuller and softer, for a thin or bright voice. |
| Vocal De-Mud | For a voice recorded too close to the mic. |
| Vocal Air | Open top end. Add a de-esser if the S sounds get sharp. |
| Vocal De-Ess | Turns S and T sounds down as they come. More: pull the range of band 1 further down. |
| Vocal Tame Harshness | Finds the piercing tones between 2 and 6 kHz and turns only those down. Adds some delay. |
| Vocal Even Lows | For a singer who moves around the mic: the boom goes when they come close. |
| Vocal Booth Box Tone | Takes out the boxy sound of a small booth. Move band 2 until the box is gone. |
| Vocal Lead Up Front | Lead vocal over loud guitars and synths. Band 5 keeps the esses in check. |
| Vocal Backing Behind Lead | Thinner and softer in the middle, airy on top, so the lead stays in front. |
| Vocal Rap Forward | Dry and close. Turn band 3 up for more bite. |
| Vocal Shout And Scream | Keeps shouted parts from hurting; quiet parts stay as they are. |
| Vocal Live PA | Singing through the PA in the room: less rumble, less feedback at 250 Hz and 2.5 kHz. |

### Talk & Comedy (10)

| Preset | What it is for |
|---|---|
| Vocal Telephone | A phone call. Narrow it further for a worse line. |
| Vocal Radio | Broadcast voice: full lows, crisp highs. |
| Talk Between Songs | Clear speech from a singing mic. |
| Comedy Bit Voice | Close, warm and easy to understand, for skits and stories. |
| Podcast Voice | Full and even for longer talk. |
| Movie Trailer Voice | In a world where the lows are huge. Speak close and slowly. |
| Voice Behind A Door | Someone in the next room. Lower band 1 for a thicker door. |
| Voice Walkie-Talkie | Narrow and nasty. Add some distortion after it. |
| Voice Station Announcer | Horn speakers in a big hall. Add a long reverb after it. |
| Voice Old Gramophone | A record from the 1920s. Mono, with no lows and no highs. |

### Guitars (12)

| Preset | What it is for |
|---|---|
| Acoustic Guitar | Less boom, more strings. |
| Electric Guitar Clean | Body and a little chime. |
| Electric Guitar Crunch | Pushes the mids and rounds off the fizz. |
| Guitar DI Fix | For a guitar plugged straight in, before or after an amp simulation. |
| Guitar 1 Beside Guitar 2 | Use with "Guitar 2 Beside Guitar 1": this one owns 1 kHz and leaves 2.5 kHz free. |
| Guitar 2 Beside Guitar 1 | Use with "Guitar 1 Beside Guitar 2": this one owns 2.5 kHz and leaves 1 kHz free. |
| Guitar High Gain Rhythm | Tight lows and no fizz for heavy chords. |
| Guitar Palm Mutes | Holds the low thump of muted strings, only when it comes. |
| Guitar Solo | Lifts a solo out of the mix without turning it up. |
| Guitar Fizz Remover | For harsh amp simulations. Adds some delay. |
| Guitar Funk Clean | Thin, quick and bright for chops. |
| Acoustic Pickup Quack | Softens the plastic sound of an acoustic guitar pickup. |

### Bass (9)

| Preset | What it is for |
|---|---|
| Bass Finger | Round lows with some growl. |
| Bass Pick | Brings out the pick attack. |
| Bass Synth Sub | Weight below 60 Hz and enough mids to hear the notes. |
| Bass DI Clean | Even and out of the way. |
| Bass On Small Speakers | Brings up the notes a phone or laptop can play. |
| Bass Even Notes | Notes that jump out around 90 and 180 Hz are pulled back into line. |
| Bass Under The Kick | Route the kick to the sidechain input: the bass gives way at 60 Hz on every hit. |
| Bass Slap | Deep thumb, bright pop, scooped middle. |
| Bass Distorted | Keeps the low end solid and the buzz under control. |

### Drums (16)

| Preset | What it is for |
|---|---|
| Kick Drum | Weight, no cardboard, and a beater click. |
| Snare Drum | Body at 200 Hz, crack at 4 kHz. |
| Hi-Hat | Clears everything below the hat. |
| Toms | Tone and attack without the ring in the middle. |
| Overhead Mics | Cymbals and air; the close mics keep the lows. |
| Room Mics | A clearer room that blends with the close mics. |
| Drum Machine | Punch and snap for drum machine and pad sounds. |
| Percussion | Shakers, congas and claps on top of a kit. |
| E-Drums Polish | The stereo output of an electronic kit: punch, less cardboard, softer cymbals. |
| E-Drums Cymbals Softer | Takes the metallic edge off sampled cymbals and hats. Adds some delay. |
| E-Drums More Real | Less sub and shine, more shell and stick, like a kit in a room. |
| Kick Click | A kick that is heard on small speakers. |
| Kick 808 Boom | Long, deep kick. Tune band 2 to the note of the kick. |
| Snare Ring Out | Removes a ringing note. Sweep band 1 until the ring disappears. |
| Snare Fat | Deep, short snare. |
| Hand Percussion Cajon | Low thump and high slap, less box in between. |

### Keys & Synths (12)

| Preset | What it is for |
|---|---|
| Grand Piano | A little less wood, a little more hammer. |
| Electric Piano | Warm, with some bell on top. |
| Synth Pad | Light in the lows and airy, so it sits behind the band. |
| Organ | Cuts through without getting boomy. |
| Synth Lead Up Front | Cuts through two guitars. Turn band 3 down when it gets shrill. |
| Synth Pad Behind Vocals | Opens a gap in the centre for the voice and keeps the width. |
| Synth Pad Ducks For Vocals | Route the vocal to the sidechain input: the pad makes room only while someone sings. |
| Synth Wide And Clean | Lows to the centre, sparkle to the sides. |
| Synth Bass Solid | Mono below 120 Hz, less mud, audible notes. |
| Synth Arp Sparkle | Small, fast and bright, out of the way of everything else. |
| Synth Tame Resonance | Smooths a whistling filter sweep, wherever it goes. Adds some delay. |
| Piano In A Dense Mix | Leaves the lows to the bass and speaks at 2.5 kHz. |

### Strings, Brass & Folk (6)

| Preset | What it is for |
|---|---|
| Strings Ensemble | Open and smooth. |
| Violin / Viola | Eases the nasal range around 2 kHz. |
| Cello / Double Bass | Wood and bow, less honk. |
| Brass Section | Full, with the honk at 1.5 kHz turned down. |
| Harmonica | Body back, bite down. |
| Banjo / Mandolin | Pluck and sparkle. |

### Buses (17)

| Preset | What it is for |
|---|---|
| Drum Bus Punch | All drums together: punch and definition. |
| Drum Bus Thick | All drums together: heavier and rounder. |
| Vocal Bus Glue | All vocals together: gentle and even. |
| Vocal Bus Bright | All vocals together: forward and bright. |
| Guitar Bus | All guitars together: leaves room for bass and cymbals. |
| Bass Bus | Bass amp and DI together. |
| Keys Bus | All keys and synths together. |
| Strings Bus | All strings together. |
| Parallel Compression Bus | For the squashed copy of a parallel chain. |
| Room / Reverb Bus | On a reverb return: keeps the mud and hiss out. |
| Delay Bus | On a delay return: darker echoes that stay behind the source. |
| FX Bus Tame | On any effect return that takes too much room. |
| Mix Bus Gentle | Small, broad moves for the whole mix. |
| Music Ducks For Vocals | On everything but the vocal. Route the vocal to the sidechain input. |
| Vocal Bus De-Ess | One de-esser for all voices together. |
| Guitar Bus Wide | Pushes two panned guitars outward and clears the centre. |
| Synth Bus Three Synths | Several synths together: less build-up in the low mids, softer glare. |

### Mastering (17)

| Preset | What it is for |
|---|---|
| Mastering Gentle Smile | Slightly more lows and highs. |
| Mastering Air | Opens the top of a dull mix. |
| Mastering Warmth | Fuller lows, softer top. |
| Mastering Mid Scoop | For a boxy mix. |
| Mastering Presence | Brings vocals and guitars forward. |
| Mastering Low-End Tighten | Trims rumble and mud, keeps the kick. |
| Mastering Rock | Weight, bite and air. |
| Mastering Pop | Clean and bright. |
| Mastering Hip-Hop | Big lows, clear voice. |
| Mastering Acoustic / Folk | Natural, with a little more presence. |
| Mastering EDM | Deep lows, open top. |
| Mastering Classical | Barely there. |
| Mastering Mono Lows | Everything below 120 Hz moves to the centre. Good for clubs and vinyl. |
| Mastering Wide Air | Brightens the sides, leaves the centre alone. |
| Mastering Soften Glare | Takes the edge off loud, harsh moments only. Adds some delay. |
| Mastering Even Low End | Holds the bass steady from part to part. |
| Mastering Jam Release | A live-sounding jam on its way to streaming: tight, clear, not harsh. |

### Jams (4)

| Preset | What it is for |
|---|---|
| Jam Quick Clean-Up | First stop for a rough mix: less rumble and mud, softer peaks at 3 kHz. |
| Jam Loud Room | Everything at once in one room: holds the boom and the cymbal wash. |
| Jam Phone Recording Rescue | Makes a phone recording fuller and less harsh. Adds some delay. |
| Jam Riff Finder | Only the middle, to hear who played what. Not for the final mix. |

### Fixes (8)

| Preset | What it is for |
|---|---|
| Fix Rumble | Stage noise, traffic and mic bumps. |
| Fix Mains Hum 60 Hz | Hum in North America: the hum and its overtones. |
| Fix Mains Hum 50 Hz | Hum in Europe and most of the world: the hum and its overtones. |
| Fix Harsh Resonances | Finds and turns down whatever sticks out from 500 Hz up. Adds some delay. |
| Fix Feedback Start | Three narrow cuts. Move each one onto a note that rings. |
| Fix Muddy Track | The usual suspects between 200 and 500 Hz. |
| Fix Dull Track | Opens the top in two gentle steps. |
| Fix Hiss | Turns the top down softly. Lower band 1 for more. |

### Creative (5)

| Preset | What it is for |
|---|---|
| Creative Underwater | Automate band 1 up to surface. |
| Creative Lo-Fi | Cassette left in the car. |
| Creative Megaphone | Loud and pointed. For vocals, drums or a whole break. |
| Creative Sweep Low To High | Automate band 1 up through the build and jump back on the drop. |
| Creative Tiny Radio | For an intro that opens into the full mix. |

## Switching presets by MIDI

Switch on **MIDI PC** at the bottom of the window. The preset browser then shows a number next to each preset that has one, and a MIDI program
change loads it. In Live, that is **Pgm** in a MIDI clip.

- Without your own list, programs 1 to 128 are the first 128 presets, factory presets first.
- To choose what is where, save presets in a category called `Programs`. Program 1 is then the
  first of them by name, so names such as `1 Intro` and `2 Verse` fix the order.
- The change comes a few milliseconds after the message, not on the exact sample, and it is one
  undo step. Bank select is not used.
- It works in VST3 and CLAP. Hosts do not send MIDI to the AU version, because it is registered as
  a plain audio effect. In VST3 the program is a parameter, so sending the same program twice in a
  row does nothing the second time.

## Adding a factory preset

Add it to `source/presets/FactoryPresets.cpp` with a name, a category and a hint, and only the
settings that differ from the defaults:

```cpp
add ("Vocal De-Mud", "Vocals", "For a voice recorded too close to the mic.",
     { lowCut (60, 24), bell (200, -4, 1.2f), bell (400, -2, 1) });
```

MIDI program changes pick a preset by its position, so add new ones at the end.

The tests load every factory preset, check that its values are in range and that it survives
saving and loading, and measure how much louder or quieter it makes a signal.
`PFS_LIST_PRESETS=1` prints those level changes.

## Code

`PresetManager` derives from `pfs::PresetLibrary` in `libs/pfs-core`, which does the files,
lists, import and export for all plugins. The plugin only says which parameters belong to the
instance (`isGlobal`) and how old states are upgraded. The menu is `pfs::PresetActions`, the
browser `pfs::PresetBrowserPanel`.
