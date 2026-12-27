# EQ Match

Makes a track sound like a reference. Open it with **Match** in the bottom row.

![Matching a guitar to a vocal, then changing the detail](images/eq-match.gif)

## Use

1. **Reference**: choose what the track should sound like.
   - *Another part of this track*: press Record, play that part, press Record again.
   - *Sidechain input*: heard at the same time as this track.
   - *Another track* with an Advanced plugin: nothing to route, just play.
   - *An audio file*: choose it, or drop it on the panel. Of files over 20 minutes, pieces from the whole length are read.
   - *A saved reference*: Save keeps the average as a small `.eqref` file in the folder `Match References`, next to the user presets.
2. **Listen** averages this track after its EQ, so bands that are already there count. About 30 seconds is plenty; silence does not count.
3. The white line shows where the EQ curve has to go. **Match** adds the bands.
4. The slider sets the number of bands, while you listen. **Finish** keeps them, **Back** removes them. One undo takes the whole match back.

Loudness makes no difference, only the tone counts. Gains stay within 18 dB, and
ranges where this track has next to nothing are left alone.

## How it works

- `AudioTap` hands samples from the audio thread to the message thread through a
  lock-free FIFO. It costs nothing while the panel is closed. No FFT runs on the
  audio thread for this.
- `SpectrumAverager` sums the energy in the 96 bands that the track link also
  sends, so files, the sidechain and other tracks are on one scale.
- `EQMatcher::compare` smooths both spectra (wider for fewer bands), takes the
  difference and removes the weighted median, which is the difference in level.
- `EQMatcher::fit` adds the bell or shelf that explains most of what is left,
  fine-tunes all bands together (Levenberg-Marquardt, on the plugin's own filter
  curves), and repeats. It starts once from nothing and once from a shelf at each
  end, keeps the better result and drops bands that are not needed.
- `EqMatch` ties it together and lives in the processor, so the averages outlast
  the window.
