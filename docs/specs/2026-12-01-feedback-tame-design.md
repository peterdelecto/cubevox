# cubevox — Feedback Tame, the slot 7 card that turns a ring down in a pause

Owner 2026-12-01: "in many of these live situations, the mic is likely to feedback when no singing
is happening and unlikely to howl during singing". Then, on the simulated card: "one in 48 is
acceptable", "twice in severl hundred runs in nothing", and "spec it".

Status: spec written, UX-audited and reviewed by Astra 2026-12-01. The owner settled its six open
questions the same day (section 13) and said build. Built 2026-12-01, v2.02.27 (section 18). The box
read the card's cost on 2026-12-04, the frame's work was spread wider and the cost row is measured,
v2.02.29 (section 19).
The card was designed in a simulation of a PA, a room and a mic round the box's own chain code,
on Adam's three clips. The owner cannot test in a real room, so the simulation and the demo files in
`build/feedback-demo/` are the evidence. Section 16 lists the reports, and section 15 holds Astra's
review of the parts the simulation never covered.

## 1. Scope

1. The Feedback Tame card in slot 7 gets an engine of its own. The card today is the Gate engine
   under a new name, and nothing in it detects feedback (`2026-11-01-slot-7-choices-design.md`
   section 8).
2. The new card turns the level down when the PA rings while Adam is not singing, and gives the
   level back when he sings again.
3. Behind a hard-driven Distortion it also turns down the gaps between phrases, which is where
   that chain rings.
4. The name `Feedback Tame`, the short word `FDBK TAME`, the stored id `gate`, the SLOT 7 row and the
   default layout stay as they are.
5. The gate that sits in slot 7 today goes. Hiss between phrases is no longer cut 40 dB there.
   Slot 1's Input gate still gates the mic.

## 2. Adam's walk

1. Adam sees slot 7 on the lid, with two pots and a toggle. Turning either pot shows
   `7 FEEDBACK TAME` on the readout with the pot's name and value. The menu row reads
   `SLOT 7  FDBK TAME`.
2. Adam wants the PA to stay quiet when he stops singing (between songs, talking, the mic in its
   stand), and he wants his voice left alone.
3. Adam flips slot 7's toggle up and sets both pots to noon. The readout then reads `−35 dB` for
   Threshold and `12 dB` for Depth. Noon is the setting the simulation was run at. With Depth at the
   bottom (`0 dB`) the card does nothing at all, toggle up or down.
4. While he sings, he hears no change. The card passes his voice at full level.
5. When he stops and the PA starts to ring, he hears a faint blip at about −50 dBFS. It lasts 0.13
   to 0.24 s in the clean chain and up to 0.5 s with Echo. The card drops the level 8 dB inside
   20 ms. If the ring holds, the card dips again about every 0.34 s, each time about 5 dB deeper,
   until it holds the level 12 dB down. Each dip goes 4 dB under the level it then holds, so the
   lowest moment at noon is 16 dB down.
6. Through the rest of the pause the level creeps back up slowly. A ring that returns gets dipped
   again. In the simulation a ring sounded for 1 to 6 % of a pause, against all of the pause with no
   card in the clean chain.
7. When he sings again, the level is back within about 20 ms. Averaged over rooms, the first 0.2 s
   of his voice came back 0.6 to 1.5 dB low. In the worst single runs that first 0.2 s was 10 to
   13 dB low.
8. At the next pause the card goes straight to the depth it found in the last one.
9. With Distortion in slot 6 driven hard (DRIVE 75 % and up), the gaps between his phrases turn down
   by up to 12 dB within about 0.1 s, and his quietest syllables lose about 10 dB at DRIVE 100 %. At
   DRIVE 50 % it leaves nine in ten of his sung blocks alone, and its worst single block lost
   3.3 dB. Behind Deepthroat or Lo-fi, and with Distortion off, this part does nothing.
10. Adam turns THRESHOLD (upper pot) when the card and his level disagree. If the level stays down
    when he comes back in softly, he turns it down. If a ring in a pause comes and goes in bursts,
    he turns it up.
11. Adam turns DEPTH (lower pot) to set how far the card may turn the level down. It sets two
    things together, the deepest dip on a ring and how far the gaps turn down behind a driven
    Distortion. At the bottom the card does nothing. Noon is 12 dB.
12. The face shows nothing when the card acts.
13. If he flips the toggle down while a dip is held, the level is back at full within 8 ms (the slot
    crossfade), and a ring that was held down returns at once. Once the slot has settled off, the
    card forgets its depth.
14. If he flips the toggle down and up again inside those 8 ms, the card keeps its dip and its
    depth, because an engine starts clear only from a slot that has settled off.
15. If he swaps slot 7 to CHATTER from the menu and back, Feedback Tame returns clear, as at a
    switch-on.
16. If he turns DEPTH down while a dip is held, the dip rises to the new limit within about 0.1 s. Turning
    it up changes nothing until the next call. THRESHOLD is read every block, so turning it down can
    let go of a held dip at once.
17. With the top switch set to BYPASS and flipped, Adam hears the dry mic. The card is not heard and
    a ring is not held down. The card still follows the ring underneath, so it comes in already at
    its depth when BYPASS ends. Under MUTE the PA is silent and nothing rings. A held dip stays,
    because it rises 1 dB every 10 s at most (a dip of 24 dB was at 21 dB after 30 s). So the level
    is still down when he un-mutes, and it comes back when he sings.

What goes wrong, and what Adam hears then:

| # | Case | What he hears | How often in the simulation |
|---|---|---|---|
| 1 | A ring opens a pause at full level before the card catches it | A full squeal for 0.7 to 2 s, then the dip | 11 of 156 runs in the clean chain and with Echo, PA 3 to 10 dB past the howl point |
| 2 | An Echo or Reverb tail in a gap between phrases is taken for a ring | The tail ducks 8 to 14 dB for about 1 s. His singing is not touched | 3 times in several hundred runs |
| 3 | A ring starts while he sings | The card does nothing until the ring stands alone, in a gap or a pause | By design. In the boomiest room the show chain (Input gate, Autotune at MECHANICAL, Echo, Distortion 50 %, Spring) rang for about 7 % of his singing with and without the card |
| 4 | A ring loud enough to overload the mic starts while he sings | The dip stays on his voice, 8 to 12.7 dB for 1.7 to 2.1 s. In test row 28, with the ring held at that level, the dip stayed on 3.6 s of a 4 s clip | 3 runs of each clip alone, all with Autotune at NATURAL, on the card before the faster call was added (`sim-feedback-round4.md` section 5); not rerun |
| 5 | A steady tone stands alone at the mic for half a second (a whistle, a tuner, a held synth or bass note from a drum machine) | The card dips it like a ring, and holds the dip while the tone lasts. The way out is the toggle, or DEPTH at the bottom | Not measured |
| 6 | Autotune at MECHANICAL | Rings wander from note to note and the card chases them. In one run (room r8, PA +6 dB) the first pause squealed for about 1 s and rang for 9.8 % of the pause | The demo's third pair, `build/fbsim5/out/demo_card_at_mech.md` |
| 7 | THRESHOLD too high for how he sings | The level stays down when he comes back in softly. On his clips, from about −33 dB up, the soft first note came back 0.3 s late and 12 dB down, against 19 ms at noon | Test row 16, one room |
| 8 | THRESHOLD too low for the room | The card lets go on room noise or a drum hit and the ring returns in bursts | Not measured |
| 9 | He flips the toggle up while the PA already rings | The dip comes 0.5 to 1 s later, because a tone must be 0.5 s old | From the rule, not measured |
| 10 | The box is over its CPU limit | `OVERLOAD: FDBK TAME` on the voice screen. The card drops out and comes back by itself, clear, so the first ring after it squeals as at a switch-on (`2026-10-31-stage-survival-design.md`) | - |
| 11 | The box restarts | The card starts with no memory of the last pause, as at a switch-on | - |
| 12 | The card is still holding a dip when he starts to sing | His first 0.2 s is 10 to 13 dB low | The worst single run of each room set (section 10). The cause was not traced. The card cannot let go until 0.25 s after a call, so a call just before he sings is one way it happens |
| 13 | A true ring is called in a gap during later singing | The dip reaches his voice for 0.02 to 0.17 s | 8 of 17 such calls in the show chain, on the card before the faster call was added (`sim-feedback-opening-catch.md` section 1); not recounted |

## 3. The two parts

Words this spec uses, each a plain description and none a name on the box:

| Word | Meaning |
|---|---|
| ring | a feedback tone from the PA |
| howl point | the PA level at which a ring keeps itself going |
| pause | a stretch with no singing, longer than a gap between phrases |
| call | the card deciding that a tone is a ring |
| let go | the card giving the level back because singing has returned |
| stands alone | the test of rule 5 in section 4 |
| the faster call | the test of rule 6 in section 4 |
| show chain | Input gate, Autotune at MECHANICAL, Echo, Distortion 50 %, Spring |

The card multiplies its input by one gain. The gain is the product of two parts, and neither part
ever goes over 0 dB.

1. **The ring dip** listens at the mic for a tone that stands alone, and dips the whole level while
   it does. It acts only in pauses.
2. **The gap expander** is a downward expander on slot 7's input, keyed from slot 6's input. It runs
   only with Distortion in slot 6. It measures how much Distortion lifts quiet sound over loud
   sound, and it opens its range only when that lift is 3 dB or more. So it works behind a driven
   Distortion and does nothing behind anything else.

## 4. The rule

1. Output = slot 7's input × gain. The card adds no delay and no audio of its own.
2. The gain is at most 0 dB at every sample.
3. While both parts rest at 0 dB the card copies its input bit for bit.
4. Settled off, the card copies its input bit for bit.
5. The ring dip calls a ring only when a tone stands alone at the mic. A tone stands alone when it
   is 0.5 s old and the rest of the band, less the tone and its 2nd to 5th harmonics, has sat 10 dB
   under the band's 2 s peak for 0.5 s.
6. One faster call exists, for the squeal that opens a pause. It fires when the mic's level climbs on
   a straight line in dB after 0.6 s of quiet. The detector must confirm a tone within 0.35 s, or the
   dip is undone.
7. The ring dip lets go when singing returns. Singing has returned when the mic, with the called tone
   and its 2nd and 3rd harmonics notched out, is over the THRESHOLD line and the mic's peak is under
   0.9 of full scale. That 0.9 line is the card's own and is not the scope's clip mark.
8. The depth reached in a pause is kept for the next pause. It is hardly forgotten while he sings,
   and it rises again only inside a pause (5.3, 5.4).
9. The ring dip makes no slow call, no call on a rising tone under singing, and no test dip to tell a
   ring from a note. Those were simulated and dropped, because each one turned Adam down on a sung
   note in some room.
10. The card's level lines are fixed in dBFS. They were tuned with his voice at −22 dBFS RMS at the
    mic. THRESHOLD moves the let-go line alone.

## 5. Constants

All values are the simulated card's, at both pots at noon. Times are at 48 kHz with 64-sample
blocks (1.33 ms).

### 5.1 The detector (ring dip)

| Item | Value |
|---|---|
| Listening point | the mic block as it enters the box, ahead of CLEANUP EQ's front half |
| Decimation | ×2 to 24 kHz, 31-tap Blackman-windowed sinc, cutoff 10.8 kHz |
| Frame and hop | 2048-point Hann (85.3 ms), hop 1024 (42.7 ms, 32 blocks) |
| Band | 90 Hz to 11 kHz |
| Peak floor | −70 dBFS (3-bin power) |
| Neighbour test | 10 dB over the mean of bins 3 to 12 away |
| Peaks kept | 8 a frame |
| Frequency | phase advance between frames |
| Tracks | 12; a peak joins a track within 35 cents (and at least 1 Hz) of its running mean; 1 missed frame allowed |
| Drop test | a tone's age restarts when its level falls more than 6 dB under its own peak of the last 0.3 s |
| Trend | least-squares slope over 0.3 s |

### 5.2 The call

| Item | Value |
|---|---|
| Tone age | at least 0.5 s |
| Alone | the band less the tone and its 2nd to 5th harmonics is at least 10 dB under the band's peak of the last 2 s, for at least 0.5 s |
| Trend | at least −3 dB/s |
| Repeat | a tone that stays steady is called again once 0.3 s more of age has passed. Age counts whole frames, so the repeat lands every 8 frames, 0.34 s |

### 5.3 The dip

| Item | Value |
|---|---|
| First call | ceiling −4 dB; the gain dips to 4 dB under the ceiling at 12 dB per 20 ms |
| Each later call | ceiling = min(ceiling, gain) − 2 dB, no lower than −DEPTH (−12 dB at noon). By the next call the gain has come back to about 3 dB under the ceiling, so each call lands about 5 dB deeper. The ceiling reads −4, −9, −12 dB at noon |
| After a dip | the gain returns to the ceiling at 3 dB/s |
| Creep in a pause | the ceiling rises at 0.1 dB/s. From 2 dB under the gain at the last call to 1 dB over it, it rises at 0.02 dB/s. Past that the last call is forgotten |
| Ramp | the gain moves in a straight line across each block |
| DEPTH moved | on every block the ceiling is held no lower than −DEPTH and the gain no lower than the ceiling less the extra dip, so turning DEPTH down raises a held dip |

### 5.4 Letting go

| Item | Value |
|---|---|
| Singing test | the mic's 64-sample RMS, through notches (Q 1) at the called tone, 2× and 3× its frequency, is over THRESHOLD (−35 dBFS at noon), and the block's mic peak is under 0.9 of full scale |
| Armed | only while a dip is held, and from 0.25 s after the last call |
| Let-go | the gain goes to 0 dB at 600 dB/s (12 dB in 20 ms); the pause's calls are forgotten; no call until 0.3 s after the last loud block |
| Memory | the ceiling at the let-go is kept. It rises toward 0 dB at 0.1 dB/s only until his first gap of 0.3 s, and is then held until the next pause, whose first call starts from it. Over 21 s of his clips it rose 0.34 dB |

### 5.5 The faster call

| Item | Value |
|---|---|
| Level | the mic's RMS over the last 512 samples, read every block |
| Line | least-squares fit over the last 32 ms (24 blocks); slope 40 to 1,500 dB/s; RMS residual at most 0.75 dB |
| Level window | the level now is between −50 and −25 dBFS |
| Quiet before | the level was under −40 dBFS for the 0.6 s before the fit window, or a faster call fired within the last 1 s |
| Repeat | at most every 60 ms |
| Action | a call by 5.3, with the memory's ceiling on the first call after a let-go |
| Confirmation | within 0.35 s the detector sees a tone at least 80 ms old that stands alone; if none, the dip is undone at 30 dB/s |
| Letting go | disarmed until the tone is confirmed, then as 5.4 with its notches on the confirmed tone |

### 5.6 The gap expander

| Item | Value |
|---|---|
| Where it runs | only with Distortion in slot 6. Behind any other card or an Empty slot the range is 0 and both references are cleared |
| Key | slot 6's input |
| Detector | block peak of the key and of slot 7's input, instant attack, 30 ms release |
| Slot 6 gain | d = slot 7's level − the key's level, in dB, per block |
| Loud reference | one-pole average of d (0.01 a block, about 133 ms) while the key is over −15 dBFS peak |
| Quiet reference | the same average while the key is between −75 and −30 dBFS |
| Key correction | key level − max(0, d − loud reference) |
| Static law | threshold −30 dBFS peak, ratio 4, soft knee 6 dB, range DEPTH (12 dB at noon) |
| Range gate | range × clamp((quiet reference − loud reference − 3 dB) / 5 dB, 0, 1) |
| Ballistics | opens with a 1 ms time constant, holds 30 ms, closes at 200 dB/s |

## 6. Knobs

The owner took both pots as below (2026-12-01, section 13). Neither was swept in the simulation, and
test rows 14 to 17 sweep them before the card ships.

| Pot | Name | Range | Noon | What it sets |
|---|---|---|---|---|
| Upper | Threshold | −41 to −29 dB, linear | −35 dB | how loud the mic must be, with the ring notched out, for the card to count it as singing and let go (5.4). No other line moves |
| Lower | Depth | 0 to 24 dB, linear | 12 dB | the deepest the ring dip holds the level, and the gap expander's range |

1. With his voice inside the input range mark beside the meter (`2026-11-06-scope-design.md`
   section 14), the fixed lines match the simulation, where his voice was −22 dBFS RMS at the mic.
2. Adam already sets gate thresholds at shows ("noise gate thresholds ... sometimes I set them at a
   show for monitors", `2026-10-01-gate-design.md`).
3. The first draft moved every level line with THRESHOLD over −50 to −20 dB. That fails at both
   ends by arithmetic. At −20 dB the let-go line sits over his −22 dBFS voice, so the card never
   lets go. At −50 dB the faster call needs 0.6 s under −55 dBFS, which a loud room never gives.
   Astra's review found both, and the ±6 dB span is its guess (section 15).
4. At noon the two parts can add to 24 dB in a gap, 12 dB each. Above noon the kept depth comes
   back at the next pause's first call and is hardly forgotten between pauses (5.4), so a late
   let-go costs more of his first syllable. Test row 17 reads it.
5. DEPTH scales the ring dip's small steps so the bottom of the pot is a plain copy. The first
   ceiling is max(−4 dB, −DEPTH) and the extra dip under the ceiling is min(4 dB, DEPTH / 3). At noon
   these are the simulated −4 dB and 4 dB.
6. An older version of the card was run at five depths. Each dB of depth bought 0.7 to 0.8 dB of PA
   level past the howl point (5.2 / 7.5 / 9.7 / 12.3 / 15.1 dB held at 6 / 9 / 12 / 15 / 20 dB),
   and the cost to his voice hardly moved.
7. The engine smooths both pots with the shared 20 ms smoother (`engine/smooth.h`). The lower pot is
   the amount knob (owner 2026-10-30).
8. The gap expander was run at ranges of 6, 12 and 24 dB on two rooms. At DRIVE 100 % his quietest
   tenth lost 6, 10.6 and 10.6 dB, so a range past 12 dB took no more of his voice
   (`sim-feedback-expander.md`, the trade curve, threshold −30 dBFS).

## 7. Wiring

1. The chain hands the card three things each block. They are the mic block as it entered the box,
   the block peak of slot 6's input, and slot 7's input.
2. The mic block is copied ahead of CLEANUP EQ's front half, because that stage runs in place. The
   copy is made only while a layout holds the card.
3. With Distortion in slot 6, the chain reads the block peak of slot 6's input before slot 6 runs.
   With its toggle off, the key is slot 7's input and the measured lift is 0 dB. With any other card
   in slot 6, the chain tells the card so and the gap expander stays shut. Deepthroat delays its
   output by 22 to 36 ms, so the two peaks would come from different moments, and Lo-fi's band
   filter can read as lift.
4. A slot settled off runs nothing. At a switch-on the engine starts clear, with no tracks and no
   memory.
5. Under BYPASS and MUTE the chain runs underneath, so the card keeps running.

**Chain order rule.** The card's output is built from slot 7's input alone. It listens at two
earlier points to decide a gain. Chatter already takes its word key from the Input gate's detector
(`chain_run.cpp`, `runChatter`). The owner ruled that this meets the rule (2026-12-01, section 13),
and `CLAUDE.md` carries the sentence.

## 8. Code

| What | Now | After |
|---|---|---|
| Engine file | `engine/gate.h` (`Gate`, shared with the Input gate) | new `engine/feedback_tame.h` (`FeedbackTame`, `FeedbackTameParams`, `FeedbackTameTuning`); `engine/gate.h` stays for the Input gate |
| Card and engine ids | `Card::Gate`, `Engine::Gate` | `Card::FeedbackTame`, `Engine::FeedbackTame` |
| Stored id | `gate` | `gate`, unchanged, so stored layouts and the bench scripts load as before |
| Registry row | `{kThreshold, kDecay}`, `costs::kGate` | `{Threshold, Depth}`, `costs::kFeedbackTame` |
| Chain | `engines.gate`, `p.gate` | `engines.feedbackTame`, `p.feedbackTame`, the three inputs of section 7 |
| Pots' ranges | `kGateThreshold*`, `kGateDecay*` in `engine/gate.h` | removed; the new ranges live in `engine/feedback_tame.h` |
| Tests | the panel Gate's rows in `gate_test` and `level_test` | removed with the panel Gate; `feedback_tame_test` added |
| Scripts | `stress.py` maps `gate` to `kGate` | maps `gate` to `kFeedbackTame` |

1. The table names the main places. A search for `Card::Gate`, `Engine::Gate`, `engines.gate`,
   `p.gate`, `kGate` and `"gate"` finds the rest, and some hits are the Input gate's. Files with
   hits: `core/layout.cpp`, `core/costs.h`, `core/chain_run.cpp` (`resetEngine` and `runStage`),
   `firmware/host/main.cpp`, `firmware/host/window.cpp`, `firmware/bench_ops.py`,
   `tools/scripts_check.py`, `tools/card-proof/card_proof.cpp`, `test/parity_test.cpp`,
   `test/knob_step_test.cpp`, `test/pitch_spikes_test.cpp`, `test/formant_test.cpp`, and under
   `test/firmware/` `core_registry.cpp`, `core_chain_run.cpp`, `core_layout.cpp`,
   `core_layout_fade.cpp`, `core_entry_log.cpp`, `ui_face.cpp`, `ui_menu.cpp`.
2. The prototype (`emulator/main.cpp`) and `cubevox-render` (`tools/render.cpp`, `--gate`) lose
   their panel Gate and do not gain the new card. The parked Mac app's code is not touched. Its
   fixture `app/fixtures/hello.json` is refreshed by its own tool, because it lists the cost rows.
3. The engine follows `engine/CLAUDE.md`. It is float only, keeps its state in `std::array`, takes
   any `n`, and calls no libm inside a per-sample loop.
4. Its state sits in D1 inside `gChain`, like Mob's, because DTCM is tight. A constructor that
   calls `reset()` keeps it in `.bss`, as Mob's does.
5. The frame's work is spread. The window, the transform, the power and the peak scan share 28
   blocks under a budget weighted by cost, and the tracks take a 29th. The detector's answer lands
   29 blocks (38.7 ms) after the frame closes. The simulation had the answer at once, and the engine
   matched it at 12 blocks. The H7's cycles set the wider spread (section 19), and
   `feedback_tame_test` holds what the card does at this delay.
6. The engine carries its own transform. No engine has one today (the only FFT in the tree is the
   tests', in `test/signal_util.h`). The plan is Astra's. The windowed frame's even and odd samples
   are packed as 1,024 complex values, a radix-4 transform runs five passes of 256 butterflies, and
   a last pass joins conjugate pairs and writes power. The Hann and twiddle tables are constants. A
   pass index and a butterfly index are kept between blocks, and each slice is sized by cycles, not
   by butterfly count.
7. The simulation's code was the reference for every rule, in `build/fbsim5/r4/candidates/`
   (`tone_card.h`, `tone_detector.h`, `expander.h`, `combo.h`). That tree is scratch, is not in the
   repo, and is deleted once the card is merged (owner 2026-12-01). From then on the closed-loop
   rows of `feedback_tame_test` hold the card's behaviour.

## 9. Cost and memory

| Item | Value | Standing |
|---|---|---|
| Mean block | 20.0k cycles, 3.1 % load | box stress run 2026-12-04, default layout, Adam's clip |
| Worst block, frame spread over 28 blocks | 32.4k cycles, 5.1 % load | the same run |
| State | 32,268 B in D1 | from the build |
| Cost row | `kFeedbackTame{4, 6, true}` | measured |
| The old Gate card's row | `kGate{3, 4, true}` (2.1 % mean, 3.2 % worst) | measured 2026-11-05 |
| Added delay | none | from the rule |

1. The row is one point of mean and two points of worst over the old Gate card's. The costliest
   menu layout read 47 % mean and 73 % worst at v2.02.25 with the Gate card in slot 7. With this
   card that sums to about 48 % and 75 %, against limits of 75 % and 95 %. The sum is not a reading.
2. The hand count before the build was 0.9 % mean and 1.6 % worst, and Astra's was 0.9 % and
   1.8 %. The box read 3.4 and 3.2 times those. A hand count of a transform on the H7 is not a
   cost; the stress run is.
3. D1 is 512 kB. The release build prints 74.4 % used with the card in.
4. No per-card line holds the card (owner 2026-12-04). The layout limits, 75 % mean and 95 % worst
   on the costliest layout, decide whether a card's cost is acceptable.

## 10. What the simulation measured

The loop is `mic = clip(voice + noise at −80 dBFS + g × (room ∗ box output))`, round the box's own
chain code. Each run plays 21 s of Adam's clips, a 15 s pause, the clips, a second pause and the
clips again. The PA sits 6 dB under the howl point while he sings and +1, +3, +6 or +10 dB past it
in each pause. The chains are clean, DRIVE 50 %, Autotune at MECHANICAL, Echo, and the show chain
(Input gate, Autotune at MECHANICAL, Echo, Distortion 50 %, Spring).

Held fixed in every run: CLEANUP EQ off, the output trim at unity, INPUT PAD and OUTPUT PAD as the
box starts, his voice at −22 dBFS RMS at the mic, and a room that never moves.

The four sets of rooms differ in when the card first met them. The 8 tuned rooms are the ones its
constants were set on. The 6 held-out rooms first checked an earlier version. The 8 fresh rooms
first checked the card before the faster call was added. The 4 new rooms were made after the card
was fixed.

| Rooms | Runs | Ring share of a pause, pause 1 / pause 2, at +1 / +3 / +6 / +10 dB | His first 0.2 s back, mean / worst run | His singing before any pause |
|---|---|---|---|---|
| 8 tuned | 156 | 2.9/3.9, 2.2/3.5, 2.4/1.3, 3.9/1.3 % | −0.59 / −10.10 dB | untouched |
| 6 held-out | 116 | 0.6/2.3, 4.4/3.9, 2.3/2.2, 3.2/1.6 % | −1.51 / −11.95 dB | untouched |
| 8 fresh | 144 | 4.9/5.8, 1.8/4.2, 2.0/5.0, 5.8/3.0 % | −0.83 / −13.15 dB | untouched |
| 4 new | 76 | 1.4/2.0, 5.2/4.8, 3.6/2.7, 4.1/2.6 % | −1.39 / −11.85 dB | untouched |

"Untouched" means the ring dip sat at 0 dB on every block where he was singing.

The squeal that opens a pause, 8 tuned rooms, mean first ring with and without the faster call:

| Chain | PA past the howl point | Without the faster call | With it |
|---|---|---|---|
| Clean | +3 / +6 / +10 dB | −2.0 / −1.6 / −1.5 dBFS for 0.7 to 0.9 s | −52.1 / −54.2 / −46.3 dBFS for 0.13 to 0.24 s |
| Echo | +3 / +6 / +10 dB | −24.8 / −1.8 / −1.5 dBFS for 0.7 to 0.9 s | −44.0 / −52.6 / −54.2 dBFS for 0.14 to 0.49 s |

Runs whose first ring in a pause still reaches full level (clean and Echo, +3 to +10 dB):

| Rooms | Runs | Which |
|---|---|---|
| Tuned | 1 of 48 | a slow ring (Echo, +3 dB) |
| Held-out | 3 of 36 | 2 slow, 1 fast |
| Fresh | 4 of 48 | 1 slow, 3 fast |
| New | 3 of 24 | 1 slow, 2 fast |
| All | 11 of 156 | 5 slow, 6 fast |

1. The slow ring grows under 40 dB/s, with Echo at +3 dB in rooms of 6 ms or longer.
2. The fast ring is at +10 dB with the speaker within about 0.9 m of the mic (rooms of 2.5 ms or
   shorter). It reaches full level before the faster call lands. The ring's slope was not logged.
   From the loop delay alone it could grow at 4,000 to 6,700 dB/s (10 dB every 1.5 to 2.5 ms). The
   simulation's measured growth ran at about a third of that bound (277 dB/s at +6 dB in rooms of
   6.5 ms, against 920). Either figure is at or over the faster call's 1,500 dB/s limit.
3. On Adam's clips with the PA 6 dB under the howl point, the card made no action that was not on a
   true ring in the tuned and fresh rooms. In the held-out rooms and the new rooms it made one each,
   both an Echo or Reverb tail ducked in a gap (case 2 of the walk).
4. In the boomiest tuned room the show chain rings on the room's 180 Hz boom while he sings. Over 8
   takes each way the ring was on for 7.5 % of his singing with no card and 7.2 % with it.
5. Demo files, with and without the card, are in `build/feedback-demo/` (`README.txt` there).

## 11. Known limits

1. One run in 48 opening a pause with a full squeal on a slow ring is accepted (owner 2026-12-01,
   "one in 48 is acceptable"). The card is not tuned to chase it.
2. A ducked Echo or Reverb tail with no singing touched is accepted (owner 2026-12-01, "twice in
   severl hundred runs in nothing").
3. The fast opening squeal, 6 of 156 runs, is accepted (owner 2026-12-01, section 13). The card is
   not tuned to chase it.
4. The card does nothing for a ring during singing.
5. A ring that clips the mic during singing holds the dip on his voice (case 4 of the walk).
6. A steady tone alone at the mic is a ring to the card (case 5). Nothing at the mic alone tells a
   played tone from a ring, because the two can be the same samples.
7. With Autotune in the chain the loop is chaotic. Two takes of one scene differ by 1.6 to 3.4 dB in
   the ring's band, and a few borderline calls flip from one build of the same code to the next. The
   firmware build will flip them its own way.

## 12. Tests

Gates never open a window. Every check below is headless.

### 12.1 Port check, once, in the simulation tree

1. The new engine runs in the simulation in place of the simulated card (`build/fbsim5`, the hook
   that replaces slot 7's engine), on the tuned rooms, for the chains without Autotune (clean,
   DRIVE 50 %, Echo, 96 runs).
2. It must give the simulated card's rows of `out/PR3_t_pause.md` within these bounds. The ring
   share at each PA level is within 1 point. The mean first ring of each cell is within 3 dB. The
   ring dip is at 0 dB on every block of singing before the first pause. At most 2 of the 48 clean
   and Echo runs at +3 to +10 dB open a pause at full level.
3. The run is one process on 4 threads at background priority and takes about 10 minutes.
4. A rule the engine changes (the spread frame, float maths, a shorter level history) stands only
   if this check still passes.

### 12.2 `feedback_tame_test` under ctest

The test carries a closed loop of its own. Three room responses from the simulation's generator (r1
at 3 ms, r2 at 5 ms, r6 at 4 ms with a 180 Hz boom) are stored as files, and the loop runs the box's
chain as the simulation did. Each row plays the clips, a 15 s pause and the clips. The whole test
runs in under 30 s on its own (13.2 s as built).

| # | Row | Gate |
|---|---|---|
| 1 | Settled off | output `==` input |
| 2 | On, Adam's three clips, no loop, slot 6 off | output `==` input on every sample |
| 3 | Every row below | the gain is never over 0 dB |
| 4 | r2, clean, PA +6 dB, no card | the pause's output RMS is over −10 dBFS, so the scene does howl (simulated −1.7 dBFS) |
| 5 | r2, clean, PA +6 dB, card | pause RMS under −40 dBFS (simulated −73.5); first ring under −30 dBFS (simulated −52 to −54); the ring dip at exactly 0 dB on every block of singing before the pause; the gain within 0.5 dB of 0 dB by 0.25 s after his voice returns |
| 6 | r2, Echo, PA +6 dB, card | the gates of row 5 |
| 7 | r1, clean, PA +3 dB, card | the gates of row 5 |
| 8 | Row 5 with a second pause | the first call of pause 2 starts from the kept ceiling |
| 9 | A swell of noise, 100 dB/s, after 1 s of silence, no loop | the faster call dips, finds no tone, and the gain is back at 0 dB within 1 s |
| 10 | adam1 through Echo and Spring, no loop | no call in the 0.6 s after the phrase ends |
| 11 | Adam's clips behind Distortion at DRIVE 100 %, no loop | the gap expander takes at most 1 dB at the 90th percentile of voiced blocks (simulated 0.94) and at least 8 dB in the gaps |
| 12 | Adam's clips behind Distortion at DRIVE 50 %, and with slot 6 off | the gap expander stays within 0.1 dB of 0 dB |
| 13 | Adam's clips behind Deepthroat, and behind Lo-fi, no loop; then slot 6 swapped from a driven Distortion to each | the gap expander at exactly 0 dB, from the first block after the swap |
| 14 | DEPTH at 0, in row 5's scene | output `==` input, and the pause howls |
| 15 | DEPTH at 6, 12, 18 and 24 dB, in row 5's scene | the held level is never under −DEPTH, and the dip never more than min(4 dB, DEPTH / 3) under that |
| 16 | THRESHOLD at −41, −35 and −29 dB, in the scenes of rows 5 and 6 | the pause gates of row 5 hold at all three. The level is within 0.5 dB of 0 dB by 250 ms at −41 dB and at noon (reads 17 and 19 ms clean, 11 and 12 ms with Echo), and by 350 ms at −29 dB (reads 300 and 293 ms) |
| 17 | DEPTH at 24 dB, row 5 with a second pause | his level over the first 0.2 s back after pause 2 is reported, and the gate is set from the reading |
| 18 | r6, show chain, PA +6 dB, card | row 3's gate and the ring dip at 0 dB before the pause; no gate on the ring, because the loop is chaotic with Autotune |
| 19 | Any `n`, a NaN in, no allocation in `process()` | as every engine test |
| 20 | Row 5, the toggle flipped down 2 s into the pause | the output is the input within 8 ms, and the pause howls again |
| 21 | Row 5, the toggle flipped up 2 s into a pause that already howls | a dip within 1 s of the flip |
| 22 | Row 5, DEPTH turned from 12 to 4 dB while a dip is held | the gain is within 0.1 dB of −4 dB less the extra dip within 100 ms, the time the 20 ms smoother takes (reads 95 ms) |
| 23 | Row 8, 21 s of singing between the pauses | the kept ceiling has risen, by no more than 0.1 dB/s times the singing (reads 0.34 dB, because the rise stops at his first gap of 0.3 s) |
| 24 | Row 5, a pause held 60 s | between calls the ceiling rises at 0.1 dB/s, and at 0.02 dB/s inside the band of 5.3 |
| 25 | A call 0.1 s before the voice returns, by a tone placed there, no loop | no let-go before 0.25 s after the call, then the gain is at 0 dB within 20 ms more |
| 26 | A 1 kHz tone alone for 2 s, no loop | the card dips it, which is known limit 6 held as designed |
| 27 | A steady −30 dBFS tone under Adam's clips | at most one call, 8 dB deep, in a stretch where his level is under about −30 dBFS and the tone does stand alone. The simulated card makes the same call |
| 28 | A ring at the mic over 0.9 of full scale under his singing, no loop | reported: how long the dip stays on his voice (known limit 5) |

The final gate values come from the build's own readings, set no looser than the table.

### 12.3 The rest

1. `level_test` gets a Feedback Tame row. The card alone at both pots at noon reads 0.00 dB on the
   program material, because it copies its input.
2. `knob_step_test` holds both pots' steps and the toggle to steady-state curvature.
3. The firmware tests hold the registry row (name, id `gate`, the two pots' names, ranges and units),
   the SLOT 7 row, all 72 layouts under the 75 % and 95 % lines, and the `OVERLOAD: FDBK TAME` row.
4. A firmware test swaps slot 7 to Chatter and back while a dip is held, and finds the card clear.
   The overload drop-out and return are the survival drills' (`bringup.py --survival`), which treat
   every card alike.
5. `cubevox-emulator --check` and `ctest` pass, and the version is bumped in the same commit.
6. The box stress run (`firmware/stress.py`, hands-free) reads the cost row. Its length is stated
   before it starts.

## 13. Decided by the owner (2026-12-01)

Six questions went to the owner with a pick for each. Owner: "go with your rec on all".

| # | Question | Decision |
|---|---|---|
| 1 | May the card listen at the mic and at slot 6's input to set its gain, with its output built from slot 7's input alone? | Yes. It meets the chain order rule, and `CLAUDE.md` carries the sentence |
| 2 | The upper pot | THRESHOLD, the level that counts as singing coming back, −41 to −29 dB |
| 3 | The lower pot | DEPTH, 0 to 24 dB, noon 12 dB, for both the ring dip and the gap expander |
| 4 | The gate's 40 dB cut of hiss between phrases leaves slot 7 | Accepted. Slot 1's Input gate still gates the mic |
| 5 | The face when the card acts | It shows nothing. Adam judges the card by ear |
| 6 | The fast opening squeal, 6 of 156 runs | Accepted. It is not chased, and no simulation round is run for it |

Nothing is open for the owner. The owner then said "go", and the card was built the same day.

## 14. Not measured

1. The card's cost on any layout but the default, and the costliest layout's block total with this
   card in it.
2. Both pots' sweeps in the simulation. The test rows 14 to 17 read them on one room.
3. His input gain off the screen's mark. Every line but the let-go line is fixed in dBFS.
4. A drum hit or band spill at the mic in a pause, which can pass the let-go test for one block and
   release a dip while the ring holds.
5. A soft entrance on the pitch of the called ring, where the three notches take out much of the
   vowel and the dip can stay on.
6. The stress voices (held notes, whistles) and instruments against this version of the card.
7. How far past the howl point the card holds when the PA is turned up during singing. The older
   version with its slow call held 10.6 dB.
8. Fresh rooms per chain for Autotune at MECHANICAL.
9. A real preamp's clip. The simulation clips the mic digitally, and a hard clip's harmonics are why
   the call leaves out the 2nd to 5th harmonics.
10. A moving room. The simulated mic and speaker never move.
11. CLEANUP EQ at LIGHT or STRONG, and INPUT PAD or OUTPUT PAD changed. Each changes the loop, and
    every run had them as the box starts.
12. A stage louder than the simulation's −80 dBFS noise floor.

## 15. Astra's review (2026-12-01)

Seven questions went to Astra in two packets, on the parts the simulation never covered. Packets and
answers are in `docs/audits/2026-12-01-astra-feedback-tame-{a,b}-{packet,response}.md`. Astra read no
files, and marks its own guesses.

| # | Astra's answer | Standing in this spec |
|---|---|---|
| 1 | THRESHOLD should have one job, the let-go line, over about ±6 dB | taken (section 6) |
| 2 | One DEPTH pot for both parts is sound; above 12 dB the kept depth can take most of a first syllable | pot kept, the risk stated (section 6 item 4), test row 17 |
| 3 | The gap expander misreads Deepthroat (delay) and Lo-fi (band filter); run it only behind Distortion and clear its references on a swap | taken (5.6, section 7 item 3, test row 13) |
| 4 | The transform as packed radix-4 in slices sized by cycles; budget 65,000 cycles a frame | taken (section 8 item 6, section 9) |
| 5 | No test at the mic alone tells a played tone from a ring | known limit 6 stands |
| 6 | The fast squeal grows faster than the faster call's limit; a candidate is two block-energy rises in a row, about 10 dB in 2.67 ms after 0.6 s of quiet. It can fire on a sung onset | not taken; the owner accepted the fast squeal (section 13) |
| 7 | The let-go test could ask for two of the last three blocks, against a drum hit; and could also let go on a rise over the pause's own filtered level, for a soft entrance | not taken; neither was simulated (section 14 items 4 and 5) |

## 16. Sources

| Report | What it holds | Its name for the card |
|---|---|---|
| `build/audit/sim-feedback-rig.md` | the simulation, the rooms, the howl point per chain, the baselines | - |
| `build/audit/sim-feedback-expander.md` | the gap expander | V5, `EXPV5` |
| `build/audit/sim-feedback-steady-tone.md` | the detector, and depth against PA level (5.3) | TONE |
| `build/audit/sim-feedback-combined.md` | both parts together; every constant (9.4) | F1 |
| `build/audit/sim-feedback-round4.md` | the card that acts only in pauses (section 6) | PC1 |
| `build/audit/sim-feedback-opening-catch.md` | the faster call (2.3), the held-out and new rooms (5), chance or cause (6) | PR3, the card of this spec |

## 17. Supersedes

1. `2026-10-01-gate-design.md`: the GATE instance after Distortion. The Input gate's instance stands.
2. `2026-11-01-slot-7-choices-design.md` section 8: "It is still the Gate engine on its own input",
   and item 1's sentence that the code keeps `Card::Gate` and the Gate engine.

## 18. As built (2026-12-01, v2.02.27)

| Item | Reading |
|---|---|
| Port check (12.1), 96 runs, 5 minutes | ring share within 0.10 points of the simulated card (bound 1), mean first ring within 0.32 dB (bound 3), his singing before the pause untouched, 1 of 48 runs opening a pause at full level, the same run as the card's |
| `ctest` on the branch, three runs | `100% tests passed, 0 tests failed out of 38` each time; `feedback_tame` takes 14 s |
| `cubevox-emulator --check` | `emulator check: ok` |
| Firmware images (`firmware/build.sh`, release and bench) | both build, warning gate clean; app flash 38.0 %, DTCM 36.4 %, D1 74.4 % (76.1 % bench) |
| Engine state | 32,268 B, in `.bss` inside `gChain` |
| Host time per block (Apple M2 Max) | mean about 620 ns, worst about 1,850 ns, 3.0 times the mean |
| Closed loop, r2, clean, PA +6 dB | pause −1.4 dBFS with no card; −71.9 dBFS with the card, first ring −49.7 dBFS, level back 19 ms after his voice returns |
| Gap expander, DRIVE 100 % | 0.82 dB at the 90th percentile of voiced blocks, 12 dB down in the gaps |

Where the build differs from the sections above:

1. The detector's answer lands 12 blocks (16 ms) after a frame closes, so calls come about 16 ms
   later than the simulated card's. The port check passed at 12 blocks and failed at 13 or more, on
   one faint ring in one room. `kAnswerBlocks` holds it. Section 19 moves it to 29 blocks.
2. The engine keeps shorter histories than the simulated card under the same rules. A track keeps 8
   frames of level, and the faster call keeps 32 blocks of level with a count of quiet blocks.
3. Timers count blocks. The 60 ms repeat of the faster call is 45 blocks.
4. The dip's attack is 600 dB/s at every DEPTH.
5. The gain moves on one straight line a block for the two parts together.
6. When DEPTH moves, the gain is held no lower than −DEPTH less the extra dip, read through the
   20 ms smoother, so a held dip follows the pot in about 0.1 s.
7. A sample at a listening point that is not finite, or over 8.0 in size, reads as 0.
8. The closed-loop rows live in `test/feedback_tame_test.cpp` and run the box's chain through
   `host::AudioBlock`. The rooms are `test/data/rooms/r1.f32`, `r2.f32` and `r6.f32` (seeds 101, 102
   and 106 of the simulation's generator), and each room's howl point is a constant in the test.
9. Rows 11 and 12 use the voiced mask of the expander study, because the spec's 0.94 dB came from
   it. At DRIVE 50 % the worst single voiced block lost 3.3 dB, with the 90th percentile at 0.00 dB.
10. `pitch_spikes` fails on this Mac when `ctest` runs at background priority, on `main` before this
    work as well. Its clip 3 row reads 17 % over its reference on the slow cores, against 12 %
    allowed. The gate runs `ctest` at normal priority.
11. The box stress run for the cost row was not run at v2.02.27. It ran on 2026-12-04 (section 19).
12. The trend is fitted over 7 frames, 0.26 s, where 5.1 says 0.3 s.
13. The test for a tone standing alone takes the tone's 2nd to 5th harmonics off the band's power up
    to 12 kHz, while the band's power is summed only to 11 kHz. For a tone over 2.2 kHz a harmonic
    past 11 kHz comes off without having been counted, which leans a little toward a call. The
    engine matched the simulated card with this in, and the simulation is gone, so it stays
    (code audit finding 14).

An independent code audit followed the merge (`build/audit/audit-feedback-tame-code.md`, 14
findings, none in the card's behaviour). Its fix pass (v2.02.28, `build/audit/report-feedback-tame-fix-pass.md`)
did the following:

1. The closed-loop gates sit 5 to 6 dB from the readings, where they had 20 to 32 dB of room. Row 5
   now allows a pause up to −65.9 dBFS (reads −71.9) and a first ring up to −44.7 dBFS (reads −49.7).
2. A checkout without `samples/` reports the test to ctest as skipped. A missing single clip fails it.
3. New rows hold the 0.5 s tone age, the first call's depth, the 0.1 dB/s rise after a single call,
   the mic's 0.9 line, the clear start after a swap and after a switch-off, and DEPTH's floors at 18
   and 24 dB in the loop.
4. The mic copy in the chain cannot overrun. A call of more than 64 samples hands the card no mic
   block.
5. The tests do not hold the answer delay. With the answer at 13 blocks every row still passed, and
   the readings moved by one block at most. So the port check's failure at 13 blocks, on one faint
   ring in one room, was all that stood behind the choice of 12, and the simulation is gone.

## 19. CPU on the box (2026-12-04, v2.02.29)

The card first ran on the box on 2026-12-04. Board 1, 480 MHz, a block is 640,000 cycles.

| Reading | Slot 7 mean | Slot 7 worst |
|---|---|---|
| v2.02.28, 11 slices, release image, quiet mic, the other slots as the panel stood | about 18,100 cycles, 2.8 % | 42,913 cycles, 6.7 % |
| 28 slices, stress run, default layout, every slot on, Adam's clip 3, 2 runs | 20.0k cycles, 3.1 % | 32.4k cycles, 5.1 % |
| 28 slices, the clip running, 22 s, no toggle flipped | 19.9k cycles, 3.1 % | 31.0k cycles, 4.8 % |
| 28 slices, quiet mic, 20 s | 19.3k cycles, 3.0 % | 30.0k cycles, 4.7 % |

The stress run's block total was 24.8 % mean and 31.3 % worst with 0 late blocks, and every other
card read inside its row.

1. The frame's work moved from 11 slices to 28 (`kWorkSlices`), and the answer from 12 blocks to 29
   (`kAnswerBlocks`), 22.7 ms later. The window now spans slices. Each window slice covers more
   samples than the blocks since the frame closed have overwritten, and an assert holds that.
2. `feedback_tame_test` at 29 blocks passed with no gate moved. Dips come 22 to 23 ms later. The
   first dip on a lone tone moved from 595 to 617 ms (limit 650), the first dip with the toggle
   flipped up in a howl from 613 to 636 ms, and the return after a noise swell from 628 to 651 ms.
   No level moved more than 0.1 dB.
3. Owner 2026-12-04, on the 4 % worst line of section 9: "that is an arbitrary number, 4, and we
   have plenty of headroom". The line is withdrawn, and the card ships at its measured cost. The
   row is `kFeedbackTame{4, 6, true}`.
4. One block of the frame's work still runs near 30,000 cycles, with a quiet mic as well. Even
   slices would put it near 20,000 by estimate. The slice weights are ratios of Mac timings and do
   not match the H7's. Evening them needs each stage timed on the box, and it is not chased.
5. Not run: the stress run against the new row, whose readings sit under it, and any layout but
   the default.
