# cubevox — the stand-in pitch for Deepthroat, Formant Shift and Apraxia

Owner 2026-12-01: "A", then "let that pitch be A 440". The choice put to the owner was A, both cards
start at once on a stand-in pitch and move to the real pitch when one is read, or B, they stay as
they are. A second "A" the same day keeps the Formant engine running on drums behind a running
Autotune (rule item 9).
Status: built 2026-12-01, v2.02.26. Cause: `build/audit/report-card-warmup.md`. Build hand-back:
`build/audit/report-fix-standin-pitch.md`.

## Why
1. Deepthroat and the Formant engine (`FormantFx`, which runs Formant Shift and Apraxia) cut their
   grains on the pitch tracker's period. After a switch-on they passed their input unchanged until
   the tracker gave its first period.
2. On Adam's voice that took 9 to 12 ms. On a drum machine it took a median of 0.1 to 1 s and up to
   4 s. On hats, noisy snares and kicks under 70 Hz it never came, so the card did nothing. The owner
   met this on the box.
3. The Formant engine also stepped aside for the dry voice on every voiced frame on the edge of the
   tracker's range (70 Hz to 1 kHz) or past it. On a kick or a drum pattern that left it on for 6 to
   46 % of the time.

## What Adam hears
1. He places Deepthroat, Formant Shift or Apraxia from its SLOT row and flips the slot's toggle on.
2. With his voice in the mic the effect is there in 10 to 20 ms, as before. The first 10 ms are cut on
   the stand-in, and the card then hands over to his note.
3. With drums, noise or nothing in the mic the effect is there in 10 ms and stays on.
4. When the tracker reads a pitch later, the card moves to it over 5 ms with no click and no hole.
5. On sound with no pitch the grains are cut every 2.27 ms whatever the sound is. The owner accepted
   that the cards run on a guess there.

## The rule
1. The stand-in pitch is 440 Hz. Its period is 48,000 / 440 = 109.09 samples
   (`formant_detail::kStandInPeriod` in `engine/formant_voice.h`), one constant for the three cards.
2. A card cuts on the stand-in from its switch-on until the tracker gives it a period. Deepthroat
   takes any period the tracker gives. The Formant engine takes a period read inside the tracker's
   range.
3. The read lag on the stand-in is the grain delay alone, 1,040 samples (21.7 ms, `kStandInLag`),
   alone and behind Autotune. On a read period P the lag is the grain delay plus P, so the two lags
   sit one whole period apart.
4. Deepthroat applies no upstream shift on the stand-in, since no tracker heard the audio's pitch. Its
   growl wave's depth still follows voiced frames.
5. Through voiced frames that are clamped or out of range the Formant engine keeps the last period it
   read inside the range, and the stand-in when it has read none. It no longer steps aside for the
   dry voice there.
6. The ring rule stays. The Formant engine starts on the stand-in once its ring holds the read at the
   tracker's longest period, so the move to the first period never finds the ring short. Deepthroat's
   ring is clear at its switch-on, as before.
7. Settled off, each card's output equals its input bit for bit.
8. A chain without Deepthroat, Formant Shift or Apraxia is bit-identical to v2.02.25, and so are the
   tracker's results in every chain.
9. The grain pair on drums (owner 2026-12-01, "A"). Behind a running Autotune, item 5 leaves the
   pair's third-octave envelope 0.34 to 1.26 dB from the two cards apart on a drum pattern. The pair
   reads Autotune's tracker on Autotune's input and the card apart reads its own tracker on Autotune's
   output, so the two hold different last periods through a kick's clamped frames. The owner chose to
   keep the cards running there over holding the 1 dB of voice and noise, so the chain order rule
   allows the pair up to 1.3 dB on drums. Without item 5 the gap was 0.01 to 0.09 dB, with the card
   dry for 54 to 94 % of the pattern.

## The hand-over
| Step | What happens |
|---|---|
| Trigger | The first period after the card cut on the stand-in |
| New voice | The card's voice starts over on the new period as at a switch-on: a fresh grid, every grain that would still sound laid from the grid's past (`startWhole`), and in the Formant engine the level gain seeded from the first chunk |
| Old voice | The voice on the stand-in plays on in `StandInHandOver`, a copy of the voice with its lag |
| Crossfade | 5 ms (240 samples) on an S curve from the old output to the new, the sum held at the power the curve intends by `CrossfadeHold` at a weight of 4w(1 − w) |
| Deepthroat's dry side | Its lag takes the whole periods of the move in one step and slides the rest |
| Formant engine's rise | A switch-on on the stand-in rises over 29.3 ms, twice the 14.7 ms S curve, so the stand-in's share is still small when a sung note's period arrives 9 to 12 ms in |

Measured and ruled out:

| Alternative | Result |
|---|---|
| Change the running voice's period | The window sum dips 3 dB until the longer grains overlap |
| Keep the stand-in's lag | The level left its bound |
| Plain crossfade | A 3.5 dB dip where the two voices cancel |
| `CrossfadeHold` at full weight | A bend where its gain drops back to 1 |
| Snap on with no rise | Curvature x385 |

## Measured on the host
Time from the toggle to the effect, ms, min / median / max over 50 toggle phases in 10 ms windows:

| Card, input | v2.02.25 | v2.02.26 |
|---|---|---|
| Formant Shift, 808 pattern, 0 dB | 20 / 790 / 2,000 | 10 / 10 / 30 |
| Formant Shift, pattern with a 45 Hz kick, 0 dB | 20 / 830 / 3,790 | 10 / 10 / 30 |
| Deepthroat, 808 kick | 10 / 530 / 1,490 | 0 / 10 / 10 |
| Apraxia, pattern with a 45 Hz kick, -36 dB | 30 / 1,030 / 3,990 | 10 / 80 / 220 |
| All three, Adam's clip 2 | 10 / 20 / 250 | 0 to 10 / 10 / 10 to 20 |

At -36 dB the longest times are the gaps between hits.

Share of the time Formant Shift is on, median (Apraxia reads the same):

| Input | v2.02.25 | Rule items 1 to 4 only | With rule item 5 |
|---|---|---|---|
| Drum pattern, 0 dB | 45 % | 46 % | 100 % |
| 808 pattern | 44 % | 44 % | 100 % |
| Pattern with a 45 Hz kick | 31 % | 33 % | 100 % |
| 65 Hz kick | 6 % | 6 to 7 % | 100 % |

Peak curvature at a switch-on on Adam's clips, over the settled card's (0.1 s between toggle points):

| Card | v2.02.25 | v2.02.26 |
|---|---|---|
| Formant Shift | x1.171 | x1.129 |
| Apraxia | x1.000 | x1.109 |
| Deepthroat | x54.17 | x54.17 |

Deepthroat reads part silence from its cleared ring at a switch-on, in both versions. At toggle points
28 blocks apart Formant Shift reads x1.23 (was x1.115) and Apraxia x1.39 (was x1.074). No test holds
that stride.

## Cost
Host medians per 64-sample block, 3 rounds of 7 interleaved passes:

| Card | Clips, v2.02.25 | Clips, v2.02.26 | Noise, v2.02.25 | Noise, v2.02.26 |
|---|---|---|---|---|
| Deepthroat | 1.11 to 1.13 us | 1.17 to 1.22 us | 0.03 us | 0.99 to 1.05 us |
| Formant Shift | 0.53 to 0.54 us | 0.59 to 0.60 us | 0.03 us | 0.61 to 0.63 us |
| Apraxia | 0.64 to 0.65 us | 0.67 to 0.71 us | 0.13 us | 0.66 to 0.70 us |

1. On voice the mean rises 5 % (Deepthroat), 9 % (Formant Shift) and 7 % (Apraxia).
2. Noise and tones past the range now cost what voice costs, because the voice runs there.
3. Estimate from the board's last stress readings scaled by those rises: Deepthroat 3.8 % to 4.0 % of
   a block (row 5), Formant Shift 2.5 % to 2.7 % (row 4), Apraxia 2.8 % to 3.0 % (row 5). The rows in
   `costs.h` are unchanged.
4. Not measured on the box: the block of a hand-over, which restarts the voice while a second one
   plays. The next stress run reads the three rows again.
5. Firmware, release image against v2.02.25: flash +4,416 B (321,108 B, 35.0 % of the application
   area), D1 +1,572 B for the two hand-over voices (`gChain` 302,116 B; D1 68.1 % used, 167,432 B
   free). DTCM is unchanged at 47,584 B (36.4 %).

## Tests
1. `formant_test`, `formant_follower_test`, `deepthroat_test`: a switch-on over white noise and a drum
   pattern shows the effect within 30 ms (Formant Shift, Apraxia) and 40 ms (Deepthroat), on the
   card's own tracker and behind Autotune off and on. All read 10 ms.
2. The hand-over on a tone after noise stays inside the toggle bound of 1.01 (Formant Shift x1.0038,
   Deepthroat x0.50 with a 0.58 dB dip).
3. `pitch_split_test`: a switch-on at every voiced point of Adam's clips, grouped behind a settled-off
   Autotune, holds a curvature of x1.2 worst and x1.0 median.
4. `formant_test` range rows: 50, 70, 1,000 and 1,500 Hz and a kick gliding from 150 to 50 Hz, on the
   card's own tracker and placed behind Autotune, stay on. A row holds the voice's reach.
5. `pitch_split_test`: on white noise the pair matches the cards apart within 1 dB (reads 0.00 dB),
   and on a drum pattern within 1.3 dB (reads 0.34 to 1.26 dB over SHIFT and RANGE of 0, -7 and +4).
6. Settled-off bit-exact rows on noise for the three cards.
7. Changed pins: `deepthroat_test` `kFullMixHash` and the three GROWL 0 hashes, because the first
   10 ms now play on the stand-in (200 ms on, the output sits within -88 dB of v2.02.25's);
   `formant_follower_test` up-sweep bound 10.5 to 10.25 st, a tightening.
8. Unchanged and passing: `level_test` (moves of 0.09 dB at most), `knob_step_test`, the Formant toggle
   bound, "pair matches the cards apart" on the clips and `checkGrainPairRule`.

## Open
1. The board stress run for the three cost rows and the hand-over's block.

## What this supersedes
1. `2026-11-05-pitch-split-design.md`, for these three cards: section 1 items 6 and 7 (the Formant
   engine's ring wait of its lag, two periods and the chunk, the wait for the tracker's replay of
   10.7 ms and the 14.7 ms rise after it), and section 3 item 3 at the hand-over, where the dry lag
   takes the whole periods of the move in one step.
2. `2026-11-05-grain-group-design.md`, "Switch-on, MIX 0, range return and the rule", items 1 and 3:
   the wait for the replay behind a settled-off Autotune, and the step aside on a range flag with its
   "range return".
