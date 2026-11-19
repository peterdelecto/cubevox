# cubevox — Echo stage (card id `slapback`)

Date 2026-10-01, rewritten to the code after the 2026-11-02 audit fix pass. Owner 2026-10-01:
"slapback should be 30ms - 120ms. it should have a variable lowpass filter". The card was
Slapback until owner 2026-11-01 named it Echo; code and protocol keep the id `slapback`.

## Panel

1. Upper pot TIME, 30 to 500 ms on a log law, default 100 ms (see "TIME range, 2026-11-19").
   `Slapback::kTimeMinMs` and `kTimeMaxMs` hold the range; the registry and the tests read it
   from there.
2. Lower pot AMOUNT, default 25 % (owner 2026-10-31 named it). It sets the echo level and the
   repeat gain together. Feedback = min(0.5, tuned feedback × sqrt(AMOUNT / 0.25)): the
   owner's 0.35 (about 2.5 repeats) lands at 25 %, grows with the knob and caps at 0.5 from
   about 51 %.
3. A TIME move glides the delay (50 ms time constant, superseded 2026-11-19 by the 75 ms log
   glide below), so a repeat bends in pitch while
   the knob moves, as most delays do (owner 2026-11-01: "dont change the bending behavior").
   The glide lands exactly on the knob's value.

## Engine (`engine/slapback.h`)

1. `SlapbackTuning`: `timeMs` 100, `lowpassHz` 4000, `feedback` 0.35, `wetMaxDb` +4.9 dB (echo
   level at AMOUNT 1, before the trim), `trimDb` −5.3 dB. `SlapbackParams`: `on`, `amount`
   (0..1), `tuning`. The engine clamps the cutoff to 500..12000 Hz, feedback to 0..0.5 and both
   levels to ±24 dB; `cubevox-render` refuses a key outside those ranges.
2. Signal: the delay read → two-pole RBJ low-pass (Q 0.7071, direct form I, two samples a pass)
   → back into the line × feedback, plus the input. Output = input + echo × wet gain × trim. The
   dry passes at unity at every AMOUNT (owner 2026-11-01: the dry never drops); the trim is one
   constant on the echo alone.
3. The line holds 500 ms (was 250 ms, superseded 2026-11-19) plus one block plus four read taps and three guard
   samples, so a block reads in whole segments. While TIME sits still the read is a whole
   sample; while it glides it is a Catmull-Rom read. Taps behind the first recording read zero,
   so an enable needs no clear.
4. AMOUNT 0 copies the input and keeps recording, so the echo is there when AMOUNT comes back.
   Wet gain, feedback and trim follow AMOUNT at the block edges and are interpolated between,
   so no libm runs per sample.
5. No heap, no I/O, float only, `-Werror` clean.

## Level

`level_test` judges the row at AMOUNT 25 % on the mean of Adam's three clips, power-summed over
TIME 60..250 ms in 10 ms steps (sweep superseded 2026-11-19: now 30..500 ms; a single TIME is a coin flip, because a tone adds or cancels with
its own echo): +0.25 dB (figures at 60..250 ms, superseded by the 2026-11-19 section). The dry stays at unity, so the echo adds on top and the output rises with
AMOUNT: +1.10 dB at 50 % and +3.38 dB at 100 %. Those rows print as notes; the level rule binds
the default (`2026-10-01-level-rule.md`).

## Cost

Host bench 2026-11-02 on Adam's clips, ns a sample, clang / gcc, before → after the fix pass:
settled 7.98 / 8.84 → 2.03 / 1.93; AMOUNT moving 9.51 / 12.32 → 3.13 / 3.11; TIME moving
8.31 / 8.89 → 3.87 / 3.55; AMOUNT 0 8.11 / 8.78 → 0.24 / 0.23. `costs.h` carries
`kSlapback {1, 2, false}` from Echo's own host ratio (25.9k board cycles a host µs) and the M7
inner loops; the board measured the earlier engine at 13.1k to 13.4k mean in the 2026-11-01
stress run. A stress run of this engine replaces the row; `firmware/stress.py` sweeps both knobs
and flips the toggle.

## Render CLI

`--slap <0..1>` enables the stage at that AMOUNT. Tuning keys: `slapTimeMs`, `slapLowpassHz`,
`slapFeedback`, `slapWetMaxDb`, `slapTrimDb`.

## Tests (`test/slapback_test.cpp`, ctest `slapback`)

Settled off is a bit-exact copy; TIME peaks at 30 / 100 / 180 / 500 ms (was 60 / 100 / 180 / 250 ms, superseded 2026-11-19) and its clamps; the TIME
glide lands on the knob; the low-pass slope; feedback at 6 / 25 / 100 % against the law and its
cap; level clamps; the dry at exact unity at every AMOUNT and the echo trim; chunk sizes; reset;
no allocation. `knob_step_test` holds the TIME bend to a glide (a click fails it), and
`level_test` carries the row above.

## TIME range, 2026-11-19

Owner 2026-11-19: "perhaps 30ms would be a better minimum time", then "ok 500ms it is".

1. TIME runs 30 ms to 500 ms. The engine's default time stays 100 ms.
2. The pot law is log: equal travel is an equal ratio of time. 30 ms at the bottom, about 122 ms at
   noon (the geometric mean), 500 ms at the top. The law was linear over 60 to 250 ms.
3. The delay line holds 500 ms (24,000 samples at 48 kHz, about 96 kB as 32-bit floats) plus one
   block and the read taps, in the same RAM region as before. The per-sample work is unchanged.
4. AMOUNT, the 4 kHz low-pass, the unity dry and the trim on the echo alone are unchanged.
   `level_test` reads the default AMOUNT inside the rule's band, with its TIME sweep now 30 to
   500 ms in 10 ms steps. The sections above give the 60 to 250 ms figures, superseded here.
5. The readout shows `30 ms` to `500 ms`; the value field takes three digits and the unit, as before.
6. The glide runs on the log of the delay with a 75 ms time constant (was 50 ms on the delay in
   samples). The knob filter's touch is 0.005 of travel (owner 2026-11-19); `knob_step_test` steps
   0.015 of travel, which on the log law moves the delay by about 4 % of its value,
   so the move in ms grows with the time. At 50 ms the repeats' level swelled to x1.15 to x1.22 of
   steady state in `knob_step_test` at noon, 75 % and the top. At 75 ms the worst reading at
   a full touch is x0.97. The repeats keep bending 1.5 times as long after a turn.
