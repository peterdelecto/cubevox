# Astra packet B — Feedback Tame: the fast squeal, the transform, slot 6's lift, played tones (2026-12-01)

Read no files. Everything you need is below. Answer the four questions one at a time, and
write each answer in full as soon as you finish it, before starting the next. Keep each answer
under 200 words. Say plainly when you are guessing. Do not propose anything on the ruled-out list.

## Facts

1. cubevox is a live vocal effects box: STM32H7 at 480 MHz (Cortex-M7, single-precision FPU),
   48 kHz, 64-sample blocks (1.33 ms, 640,000 cycles a block), float only, no heap in the audio
   path. The engine headers also build on a Mac for host tests, so they are portable C++17 with no
   CMSIS-DSP calls.
2. One singer, SM58, small loud rooms. The mic feeds back when he is NOT singing. The card sits in
   slot 7, behind Distortion in slot 6, and multiplies its input by one broadband gain that is
   never over 0 dB, with no latency.
3. The ring detector listens at the raw mic: ×2 decimation to 24 kHz (31-tap FIR), 2048-point
   Hann frames, hop 1024 (42.7 ms = 32 blocks), band 90 Hz to 11 kHz, 8 peaks a frame, 12 tracks.
   It calls a ring when a tone is 0.5 s old and stands alone (the rest of the band, less the tone
   and its 2nd to 5th harmonics, 10 dB under the band's 2 s peak for 0.5 s).
4. A faster call exists for the squeal that opens a pause: the mic's RMS over 512 samples, read
   every block; a least-squares line over the last 32 ms (24 readings); slope 40 to 1,500 dB/s;
   RMS residual ≤ 0.75 dB; level between −50 and −25 dBFS; after 0.6 s under −40 dBFS. It dips
   8 dB in 20 ms and may fire again every 60 ms. The frame detector must confirm a tone within
   0.35 s or the dip is undone.
5. In simulation the faster call takes the opening squeal from about −1.5 dBFS for 0.7 to 1 s
   down to about −50 dBFS for 0.15 s. It misses 6 of 156 runs: PA 10 dB past the howl point,
   speaker within about 0.9 m of the mic (loop delay 1.5 to 2.5 ms). There the ring is at full
   scale before the call lands. The ring's slope in those runs was not logged. An earlier version
   with a 48 ms window and a 500 dB/s ceiling missed more of them.
6. Earlier versions of the faster call that allowed only 0.3 s of quiet before the rise
   false-called on Echo repeats and reverb tails returning through the room after a phrase.
7. The gap expander, the card's second part, measures slot 6's gain each block as
   d = (block peak of slot 7's input) − (block peak of slot 6's input) in dB, both through an
   instant-attack, 30 ms release follower. It averages d while the key is loud (over −15 dBFS) and
   while it is quiet (−75 to −30 dBFS), and opens its range in proportion to (quiet − loud − 3 dB)
   / 5 dB. Simulated only with Distortion in slot 6. Slot 6 can also hold a pitch-synchronous
   grain effect with 22 to 36 ms of latency, or a lo-fi card (band-pass, drive, sample-and-hold
   down to 6 kHz, 5 bits).
8. Cost by hand count, not measured: window + 2048-point real FFT + power about 55,000 cycles a
   frame, to be spread in 8 stages over 8 blocks; the whole card about 5,650 cycles a block mean.
9. Ruled out already, do not propose: narrow notch filters, frequency shifting, adaptive
   cancellation, neural suppressors, a test dip to tell a ring from a note, any call on a tone
   while singing is present, real-room testing, a 1024-point FFT (too coarse at the low end).

## Questions

1. The fast squeal (fact 5). With a loop delay of 1.5 to 2.5 ms and 10 dB of excess loop gain,
   roughly how fast does the ring grow in dB/s, and is a 32 ms fit with a 1,500 dB/s ceiling
   able to see it at all? Name one cheap block-rate test that would catch it sooner and still
   not fire on a vocal onset or on the Echo and reverb tails of fact 6.
2. The transform (facts 1, 3, 8). What structure would you use for a 2048-point real FFT in
   portable float C++ that can be run in equal slices over 8 blocks, and is 55,000 cycles for
   window + transform + power believable on a Cortex-M7? Give your own rough cycle count.
3. Slot 6's lift (fact 7). Will the block-peak ratio give a wrong lift when slot 6 delays its
   output by 22 to 36 ms, or when it is the lo-fi card? If so, name the cheapest fix that keeps
   the measure honest behind Distortion.
4. Played tones. A whistle, a tuner or a held synth note alone at the mic for 0.5 s meets the
   ring call of fact 3. Is there a cheap feature of a real acoustic feedback tone in a pause that
   a played tone lacks, which the detector could require without the ruled-out test dip?
