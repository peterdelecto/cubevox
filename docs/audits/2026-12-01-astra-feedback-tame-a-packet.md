# Astra packet A — Feedback Tame: the two pots and the let-go test (2026-12-01)

Read no files. Everything you need is below. Answer the three questions one at a time, and
write each answer in full as soon as you finish it, before starting the next. Keep each answer
under 200 words. Say plainly when you are guessing. Do not propose anything on the ruled-out list.

## Facts

1. cubevox is a live vocal effects box (STM32H7, 48 kHz, 64-sample blocks, float). One singer,
   SM58, small loud rooms, PA close to the mic. Eight effect slots in series. Slot 6 is
   Distortion, slot 7 is the card in question, slot 8 is a reverb.
2. The owner's finding: the mic feeds back when the singer is NOT singing (between songs,
   talking), rarely while he sings. So the card acts only in pauses.
3. The card multiplies slot 7's input by one broadband gain, never over 0 dB, no latency. The gain
   is the product of two parts.
4. Part 1, the ring dip. A detector on the raw mic (2048-point FFT at 24 kHz, 42.7 ms hop, peak
   tracks) calls a ring only when a tone stands alone: the tone is 0.5 s old and the rest of the
   band, less the tone and its 2nd to 5th harmonics, has sat 10 dB under the band's 2 s peak for
   0.5 s. First call: a ceiling of −4 dB and a dip to −8 dB in 20 ms. Each later call (every
   0.3 s while the tone holds) puts the ceiling 2 dB lower, to a floor of −12 dB. In a pause the
   ceiling creeps back up at 0.1 dB/s.
5. A faster call fires when the mic's RMS (512 samples, read each block) climbs on a straight line
   in dB over 32 ms (40 to 1,500 dB/s, residual ≤ 0.75 dB), with the level between −50 and
   −25 dBFS, after 0.6 s under −40 dBFS. The detector must confirm a tone within 0.35 s or the dip
   is undone.
6. Letting go: singing has returned when the mic's 64-sample RMS, through Q 1 notches at the
   called tone and 2× and 3× its frequency, is over −35 dBFS while the mic's block peak is under
   0.9 of full scale, at least 0.25 s after the last call. The gain then returns to 0 dB at
   600 dB/s. The ceiling reached is remembered for the next pause and forgotten at 0.1 dB/s.
7. Part 2, the gap expander: a downward expander on slot 7's input keyed from slot 6's input
   (threshold −30 dBFS peak, ratio 4, knee 6 dB, range 12 dB). Its range is scaled by how much
   slot 6 lifts quiet sound over loud sound (0 at 3 dB of measured lift, full at 8 dB), so it only
   works behind a hard-driven Distortion.
8. Every level line above was tuned in a simulation with the singer at −22 dBFS RMS at the mic.
   The box's screen has a mark that shows the singer where to set his input gain to sit there.
9. Simulation results at these settings: a ring sounds for 1 to 6 % of a pause; the singer's voice
   is untouched before any pause; his first 0.2 s back is 0.6 to 1.5 dB low on average, 10 to
   13 dB low in the worst single runs.
10. Ruled out already, do not propose: narrow notch filters, frequency shifting, adaptive
    cancellation, neural suppressors, a test dip to tell a ring from a note, any call on a tone
    while singing is present, real-room testing.

## The proposal under question (never simulated)

The slot has two pots. Proposed:
- Upper pot THRESHOLD, −50 to −20 dB, noon −35 dB. Every dBFS line in the card moves together by
  (THRESHOLD + 35) dB: the let-go line, the faster call's quiet line and level window, the
  expander's threshold and its reference windows, the detector's −70 dBFS peak floor. Only the
  0.9 clip line stays. The idea is that the pot tells the card where the singer's level sits.
- Lower pot DEPTH, 0 to 24 dB, noon 12 dB. It sets the ring dip's floor and the expander's range.
  First ceiling = max(−4 dB, −DEPTH); extra dip under the ceiling = min(4 dB, DEPTH / 3); step
  2 dB. At 0 the card is a plain copy.

## Questions

1. THRESHOLD. Is moving every level line together the right meaning for this pot? Name the
   failure you would expect at each end of its travel, and say whether a narrower range or a
   different single meaning (for example moving only the let-go line) would serve a singer better.
2. DEPTH. Is one pot for both the ring dip's floor and the expander's range sound, and is the
   scaling of the first steps reasonable? Say what you would expect to go wrong above 12 dB, given
   that the remembered ceiling is applied at once on the next pause's first call.
3. The let-go test (fact 6). Name the two most likely ways it fails on a real stage that a
   simulation with a fixed room and −80 dBFS white noise would not show, and one cheap change for
   each that adds no latency.
