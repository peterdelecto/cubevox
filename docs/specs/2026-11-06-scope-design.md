# Scope

The voice screen shows the chain's output as an oscilloscope trace in place of the scrolling ribbon
(owner 2026-11-06). In silence it is a thin horizontal line. The trace reads the block that leaves the
last effect slot, before POLISH COMP, the back half of VOX EQ, output trim and the soft ceiling, so it
shows what the effects made and not what the polish pass did to it. The input meter box at the left
edge stays as it is.

Supersedes the Voice section of `2026-10-24-oled-gui-design.md` items 1 (the tap moves), 2 and 3 (the
window top, the floor rule and the amplitude map go), 4, 5 and 7, its Burn-in item 2 (the rim dither), the
Timing row "the ribbon has none", the Modules rows that name the ribbon, and Tests items 2 and 9. Items
6, 8 and 9 of Voice stand.

UX audit 2026-11-06 (`build/audit/scope-ux-audit.md`, 7 findings, 3 holds) is folded in below.

## 1. Adam's walk

1. Adam switches the box on. After the splash he sees the empty meter box at the left and one 1 px line
   across the middle of the screen. Nothing moves.
2. He sings a note. The line becomes a waveform that holds still, about two to nine cycles across
   depending on the note, and its loudest peaks reach near the top and bottom of the screen. The meter
   box fills with his input.
3. He changes the note. The trace shows both notes for one frame, then holds still on the new shape.
4. He sings an "s" or breathes into the mic. The trace is a band of noise with no fixed shape, as a scope
   shows noise. A note with breath on it keeps its shape; only the edges shimmer.
5. He stops. The trace shrinks as the sound decays, and when the frame's peak falls under -54 dBFS the
   line comes back.
6. He turns a knob. The readout shows, and when it dissolves back the scope is live at once. There is no
   history to catch up on. The same when the menu closes.
7. He flips an effect toggle. The trace changes shape as the card's sound comes in, over the slot fade.
8. He flips MUTE or BYPASS. The MUTED or BYPASS screen hides the trace; the chain keeps running under
   MUTE, so the trace is live the moment the voice screen returns.
9. He swaps a card from the menu. The open menu covers the scope, so he sees no trace during the swap.
   The ring takes the chain output ahead of the 50 ms layout fade, and each frame fits its own scale, so
   the trace keeps its full height through the fade, draws the line for the silent swap blocks, and
   returns at full height. The scope is live when the menu closes.
10. He shouts into the mic. The scale rises at once, so the shout fills the height and nothing
    flattens; the frames after it draw at 70 % and up while the scale settles.
11. Goes wrong, room noise. Hiss under -54 dBFS draws the line, and a synth idling on the input or a noisy room
    between -54 and -40 dBFS draws a thin band of 1 to 5 rows, not a full-height trace (section 3
    item 4; owner 2026-10-30, the Korg Volca).
12. Goes wrong, hum. A hum rides the trace up and down and could pull the trigger. None is expected at
    the slot 8 output; the input gate and the cards sit ahead of it.
13. Goes wrong, a late block or a NaN. Every audio block writes one block into the ring: the chain output
    when the chain ran, zeros when the block was silenced or dry. The trace draws that silence as the
    line for the 8 columns it covers, and time never splices.

## 2. The picture

| Thing | Value |
|---|---|
| Scope area | columns 24 to 126, rows 10 to 54; horizon row 32, half-height 22 px |
| Blank | column 127, columns 21 to 23, as the ribbon left them |
| Time per column | 8 samples, 167 us |
| Frame | 103 columns, 824 samples, 17.2 ms |
| Columns a cycle | 6000 / f: G2 (98 Hz) 61, D3 41, A3 27, C4 23, A4 14, C5 (523 Hz) 11.5 |
| Cycles across | G2 1.7, A4 7.6, C5 9.0; Octave -12 on G2 (49 Hz) 0.84 |
| Trace | 1 px wide, solid, no rim dither |
| Silence | the horizon row alone, columns 24 to 126 |
| Refresh | every UI tick, 40 ms, only while the voice screen shows |

1. The trace is drawn column by column. A column lights the rows from the lowest to the highest of its
   8 samples, and that run is stretched to meet the last sample of the column before it, so the trace is
   one unbroken line even where the wave moves more than a row in one sample. The first column, 24,
   uses its own first sample as the one before it.
2. A sample at the top of the scale lands on row 10 and one at the bottom on row 54. Samples past the
   scale clip to those rows.
3. In silence every column is the one pixel on row 32.
4. The frame is drawn fresh every tick from the newest audio. Nothing scrolls.
5. The burn-in walk and the two-frame dissolve are unchanged. With the burn-in walk at +1 the trace
   reaches column 127 and row 55, as the ribbon did. The DEBUG load figure sits on rows 56 and under and
   never meets the trace.

## 3. Scale

Revised 2026-11-07 (owner: "the vertical scale should re-scale itself appropriately"). The first build
set the height against the loudest recent tick's RMS, which drew an echo tail or a quiet passage a few
rows tall. The scale now fits each frame.

1. The frame's own peak, the largest sample magnitude in its 824 samples, sets the scale, so the
   trace's loudest excursion lands on row 10 or 54 whatever the level. Loud and quiet draw the same
   size; the meter box beside the trace shows the level.
2. The scale falls, not jumps, between frames: the scale is the larger of this frame's peak and the
   last scale less 3 dB (75 dB a second at 25 frames). A quiet frame right after a loud one draws at
   70 % or more, and an echo tail 12 dB under the voice fills the height within four frames. The
   scale rises at once.
3. Silence is a fixed level, not the ribbon's floor rule (owner 2026-11-07: "the VU meter should be
   input, and the scope should be affected output"). A frame whose peak is under -54 dBFS draws the
   line. The floor rule of 2026-10-30 tracked the quietest recent tick and called anything within
   6 dB of it silence; a decaying echo tail is a run of new quietest ticks, so the rule drew the whole
   tail as the line while it was plainly audible. The rule goes, with `level::OutputMeter` and the
   output energy take that fed it.
4. The scale never fits below -40 dBFS peak. A frame between -54 and -40 dBFS draws at 1 to 5 rows,
   so hiss or an idling synth on the input shows as a thin band, not a full-height trace, and a tail
   shrinks into the line instead of snapping to it.
5. The input meter box is the input level, unchanged.

## 4. Trigger

1. The frame's left edge sits at a point that recurs once a cycle, so a steady note draws in the same
   place every tick. A plain first-rising-crossing rule fails on a vowel, which crosses zero several
   times a cycle and would flicker between alignments at about 12 Hz.
2. The search span is the samples from 824 back to 1924 back from the newest. 1100 samples is one period
   at 44 Hz, so the span holds at least one whole cycle of anything the chain can sing down to Octave
   -12 on G2.
3. In the span, find the sample with the largest value. Step back from it to the nearest rising crossing
   with hysteresis: the signal must have been under -5 % of that largest sample before it crosses up through
   zero. The frame starts at that crossing. A vowel has one strongest glottal peak a cycle, so the frame
   starts on the same feature each tick; when two cycles in the span have near-equal peaks the frame may
   shift by one whole period, which draws the same picture.
4. No crossing before the peak in the span, the frame is the newest 824 samples, free-running, which is
   what noise gives.
5. The trace lags the ear by 17 to 40 ms, about one frame.

## 5. The copy of the chain output

1. `BlockFlow::run` writes one block into the ring for every audio block: the chain output as it leaves
   `runChain`, after the NaN guard and before POLISH COMP, when the chain ran; zeros when the block was
   silenced (NaN cut, layout swap) or dry (the block after a late one). So the ring advances one block
   per audio block in every state and never shows stale audio.
2. The front half of VOX EQ runs ahead of slot 1, so its 40 Hz high-pass and de-esser, and the 70 Hz and
   6 kHz cuts at ON+CUTS, are in what the effects received and so in the trace. They cannot be taken out
   without taking the effects' own input out. The back half, POLISH COMP, output trim, the soft ceiling
   and the bypass mix are not in the trace.
3. The ring holds 2048 samples, 32 blocks, 42.7 ms: 824 for the frame, 1100 for the search, one block
   in flight, rounded up. 8 KB in D1 on the box (`block_mem.h`), plain memory on the host.
4. The read uses a block count. The writer stores the block, then the count, with release. The reader
   loads the count with acquire, copies the 31 newest complete blocks and the energy, then loads the
   count again. If it changed, the writer may have started on the block the reader began with, so the
   reader tries again, up to three times, and keeps the last good frame after that. The samples are
   `std::atomic<float>` with relaxed order, which costs nothing on either target and keeps the host's
   two threads inside the C++ memory model. No interrupt mask on the box.
5. The ring lives in `BlockFlow`, so the box and the emulator share it and the emulator draws the same
   trace from the same code.
6. A frame is taken only while the voice screen shows. Off the voice screen the face drops the whole
   frame, so the last good frame on return is the line and a failed first read never draws a trace
   from before the readout, MUTED or the menu.

## 6. Code

| Where | What |
|---|---|
| `core/scope.h`, `scope.cpp` | the ring with its block count; `scopeFrame()` pure: samples + last scale to 103 column runs and the new scale (`int8_t lo, hi` rows about the horizon); the trigger |
| `core/block_flow.h`, `block_flow.cpp` | the write of every block into the ring |
| `core/chain_run.h` | unchanged apart from comments |
| `core/level.h`, `level.cpp` | `OutputMeter`, `OutputEnergy` and the window constants go; the input meter stays; comments |
| `ui/screens.h`, `screens.cpp` | `Ribbon` removed; `renderVoice(canvas, const ScopeFrame&, segments, walk)` |
| `ui/face.h`, `face.cpp`, `ui/gui.h` | a frame from the ring each tick on the voice screen, no output energy argument; comments |
| `board/audio.h`, `audio.cpp` | the DAC-side output tally and `audioTakeOutputEnergy` go |
| `host/box.cpp`, `audio_block.*`, `host/main.cpp` | the same read on the host; the proof scene's output figure |
| `tools/oled-proof/oled_motion.cpp`, `oled_proof.cpp`, `tools/oled_golden.py` | the voice scene draws the scope; goldens regenerated |
| `engine/dsp.h` | `dbToGain` used for the scale; no private pow |
| root `CLAUDE.md` Names | "voice ribbon" becomes "the scope" |

## 7. Tests

1. `core_scope`, trigger: a vowel built from harmonics 1 to 10 weighted around 700 Hz at 98, 147 and
   220 Hz, and a 49 Hz tone; the newest sample steps 1920 samples a tick for 100 ticks; the left edge
   lands on the same cycle feature each tick within one sample, or shifts by whole periods. Repeated
   with breath noise at -20 dB, a DC offset of 2 %, and a glide. No crossing free-runs. A crossing at
   the span's limit does not flip between locked and free.
2. `core_scope`, columns: on random, clipped and full-scale square input every neighbouring pair of
   columns shares a row or touches, the first column included. A frame of zeros gives row 32 everywhere.
   A tick under the floor gives silent.
3. `core_scope`, scale: a 150 Hz sine at -20 dBFS and at -40 dBFS each reach rows 10 and 54; a frame
   at half the previous frame's peak draws at 70 % (the 3 dB fall); a frame 12 dB under fills the
   height by the fourth frame; a sine at -48 dBFS draws at 9 rows (the -40 dBFS minimum scale); a
   frame with its peak under -54 dBFS gives the line; an echo tail decaying from -20 to -60 dBFS
   draws on every frame until it is under -54 dBFS. A constant frame draws a flat line off the horizon:
   at -30 dBFS on row 10 (its value is its peak and its scale), at -50 dBFS on row 25 (the -40 dBFS
   minimum scale). No input reaches the scope as a constant today, because the PCM1808's high-pass,
   the Input gate and Lo-fi's mid-tread rounding all leave none.
4. `core_scope`, ring: wrap-around returns the newest samples in order; a host two-thread stress where the writer
   fills each block with its block number and the reader asserts every frame is consecutive numbers.
5. `core_block_tail` or `core_chain_run`: the ring advances one block per audio block through a layout
   swap, a late block and a NaN cut, with zeros where the output was silenced; a POLISH COMP setting that
   changes the output leaves the ring the same.
6. `ui_screens`: the silence frame is the line and the meter box; a known frame draws the expected column
   runs; the burn-in walk shifts the trace with the box to column 127 and row 55 at +1.
7. `ui_face` golden `voice-scope` replaces `voice-meter-ribbon`: scene 12's scripted drive with a
   150 Hz synthetic tone, frame 79. The emulator `--check` golden is regenerated from the same scene.
8. The ribbon cases in `ui_screens`, `ui_face`, `core_level` and `core_canvas` are removed or rewritten.
   `level_test` and the engine tests are untouched. `ctest` runs in full.

## 8. Budget

| Item | Cost |
|---|---|
| Ring, D1 | 8,192 B |
| Write, per block | 64 stores |
| Read and frame, main loop per tick | one 8 KB copy, a 1100-sample peak search, 824 multiplies, 103 min/max pairs |
| DTCM | none |

## 9. Decisions

1. 8 samples a column (17 ms across) over 16 (34 ms): at 16 a 440 Hz cycle is 7 columns wide and reads
   as hash; at 8 it is 14 columns and the shape shows. The lowest sung notes show under two cycles, which
   a scope on a 20 ms sweep also shows.
2. A trigger over free-running: a free-running trace on a held note swims across the screen every tick
   and looks broken. The peak-anchored crossing over the first crossing: a vowel crosses zero several
   times a cycle (audit finding 3).
3. The scale fits each frame (owner 2026-11-07) over the ribbon's recent-peak rule, which drew an echo
   tail a few rows tall. A fixed dBFS silence level, not a tracked floor, hides noise. A fixed dBFS scale was never
   in play: it draws Adam's working level, around -20 dBFS, two pixels tall.
4. No rim dither: a scope trace is a sharp line.
5. The copy sits in `BlockFlow::run`, not `runChain`, so every audio block writes a block and the ring
   never freezes on a swap, a late block or a NaN cut (audit finding 7). The DAC-side energy tally goes
   with it, because the scale must read the signal the trace draws.
6. A block count with retry over a masked copy: the same code runs on the box and the host, and the
   host has two real threads (audit finding 8).

## 10. As built

Built 2026-11-06 at v2.01.66 with a crest-based scale, rebuilt 2026-11-07 to fit each frame, and
rebuilt again 2026-11-07 to a fixed silence level. The four gates pass: `ctest` 39 of 39,
`cubevox-emulator --check`, the firmware build with `-Wstack-usage=1152`, and `go test ./...`.

The scale fits each frame. `scopeFrame(samples, lastScale)` returns the frame with its new scale in
`ScopeFrame::scale`. A frame whose peak magnitude over its 824 samples is under `kScopeSilencePeak`
(-54 dBFS, 1.9952623e-3) gives the horizon alone and a scale of 0. Any other frame has the scale
that is the largest of that peak, `lastScale` times `dbToGain(-3)` and `kScopeMinScale` (-40 dBFS,
0.01), so the frame's loudest sample lands on row 10 or 54 unless it is under -40 dBFS. `Face` keeps the
scale in its last frame (`scope_.scale`) and passes it back on the next tick. A `lastScale` of 0,
negative or not a number starts the scale afresh, and the minimum scale replaces the old 1e-6 guard.
`kScopeCrest` is gone. The output meter is gone with it: `level::OutputMeter`, `OutputEnergy`, the
window constants, `BlockFlow::Report::outputEnergy`, `ScopeRing::takeEnergy`, `audioTakeOutputEnergy`,
`AudioBlock::takeOutputEnergy` and the output energy argument of `Face::tick`. The ring keeps samples
and a block count only. The input meter and its tally are unchanged.

Where the build differs from the design:

1. `runChain` takes an optional `tap(block)` that it calls after the NaN guard and ahead of POLISH
   COMP. POLISH COMP and the back half of VOX EQ run inside `runChain`, so `BlockFlow::run` cannot see
   the block before them without it. `BlockFlow::run` passes a lambda that writes the ring.
2. The face takes the ring as a `const ScopeRing&`, and the board and the host add `audioScope()` and
   `AudioBlock::scope()`.
3. The trigger's crossing search may pass the old end of the span. The peak still has to lie inside the
   span, but its rising crossing is searched down to the second sample of the read. With the crossing
   confined to the span, a peak in the first 30 samples of the span had no crossing and the frame
   free-ran (a 125 sample jump at 49 Hz on 1 tick in about 30).
4. The hysteresis is 5 % of the largest sample in the search span, the peak the trigger anchors on,
   since the frame's scale is not known until the frame's start is.
5. The face sets the scale to 0 on every tick that is not on the voice screen, so the scope has no
   history to catch up on when the voice returns (walk item 6).
6. The board checks at start that the ring sits in RAM_D1 (`checkMemoryAndClock`).
7. A second golden, `voice-scope-loud`, is frame 76 of scene 12, where the tone is at its loudest and the
   trace fills rows 10 to 54. Frame 79 (`voice-scope`) is three frames later, on a tone 18 dB quieter
   whose scale has fallen 9 dB from the loud peak, so the trace spans rows 24 to 40. `voice-meter-ribbon`
   is gone. Both goldens came out byte for byte as before the silence change, because no frame of the
   scripted drive near them sits under -54 dBFS.
8. The emulator's `--check` has no golden of its own. The golden for the scene is in `firmware_test`.
9. The proof renderer (`tools/oled-proof/oled_motion.cpp`) draws the scope from the spec's words and
   draws the real clips' samples on its voice scenes. It needs 48 kHz clips. It replays the scale over
   the 120 frames before each frame, which leaves the scale within 1e-18 of the box's. Its output
   window model is gone; the captions' voice level is the frame RMS.
10. The tail test (`core_scope`, `checkTail`) synthesises a 150 Hz tail falling from -20 to -60 dBFS over
    2 s and steps it 1920 samples a tick. It draws for 42 ticks, the last at 1.68 s where the newest
    824 samples peak at -53.3 dBFS, and goes to the line once.

Replay on Adam's clip with Echo on (`build/cubevox-emulator --proof out.ppm --on 5`): at 4400 and
4600 ms the tail draws as a trace, at 4800 and 5000 ms it draws as a thin band at the minimum scale
(about 7 rows), and at 5400 ms, once the output is under -54 dBFS, it is the line.

Measured on the host (`firmware_test`, ASan and UBSan), worst start drift over 100 ticks of a synthetic
vowel, shifts by whole periods not counted: 0.84 samples at 98 Hz, 0.69 at 147 Hz, 0.91 at 220 Hz and
0.53 at 49 Hz; 0.35 with a 2 % offset; 1.59 with breath at -20 dB; 0.78 with a glide from 98 to 110 Hz;
1.63 for a falling glide at 147 Hz with breath and offset. The tests allow 1.0, 1.0, 3.0, 1.5 and 3.0.
The test vowels peak at 1, so these figures hold for a hysteresis of 5 % of the peak.
The two-thread stress passes with no torn block.

## 11. Scope levels and the clip mark (owner 2026-11-19)

Built at v2.02.09. The -54 and -40 dBFS figures in sections 1, 3, 7 and 10 are superseded here.

### 11.1 Adam's walk

1. Nothing is plugged in, or the mic is live and nobody sings. Adam sees the flat line. He saw
   static before, because the trace zoomed in on the noise of the open input (owner 2026-11-19:
   "when there is no input connected, static is seen rather than a resting line").
2. He sings quietly. The trace draws smaller than a loud note does. From -26 dBFS peak up it fills
   the height, as before.
3. He sings too loud for the Input Gain setting. A small solid block lights above the meter box and
   stays lit, steady, until 2 s after the last clip. He turns Input Gain down and the block goes
   out.
4. Goes wrong, clipping on every phrase. The block stays lit all the time. Nothing blinks or
   inverts (owner 2026-11-19: "we dont want it flashing at him all the time").
5. Goes wrong, loud singing short of clipping. The block stays dark. The meter's top segments show
   how close he is.

### 11.2 Scope levels

| Level | Value | Constant |
|---|---|---|
| Flat line under | -46 dBFS peak (was -54) | `kScopeSilencePeak` 5.0118723e-3 |
| Scale never fits below | -26 dBFS peak (was -40) | `kScopeMinScale` 5.0118723e-2 |

A frame between the two reaches 2 to 22 rows above and below the horizon. A frame peaking at
-30 dBFS reaches 14 rows, and one at -36 dBFS reaches 7 rows. An echo tail from -20 dBFS still draws
on every frame until it is under -46 dBFS, about 1.3 s.

### 11.3 Clip mark

| Item | Value |
|---|---|
| Where | columns 6 to 19 (the meter's interior width), rows 4 to 6; row 7 stays blank above the box top |
| A clip | 3 input samples in a row at the converter's full scale, `kClipRun` |
| Full scale | magnitude of 1 - 2^-22 or more, 1 code under the converter's largest positive code, `kClipLevel` |
| Hold | lit from the clipped tick until 2,000 ms after the last one, `kClipHoldMs` |
| Motion | none; the block walks with the meter box and nothing else changes |

The input is the converter's samples ahead of every effect. `level::ClipDetector` scans each block
in the audio interrupt and carries a run across blocks. The flag rides on `level::InputEnergy` to the
UI tick, where `level::ClipHold` in the face keeps the block lit. The emulator shows the block the
same way. The bench image's clip source reads 0.99997 and does not light it.

### 11.4 Tests

1. `core_level`: 2 samples in a row are no clip, 3 are, a run split across two blocks counts, NaN is
   no clip; the hold is lit at once, lit at 1,999 ms, out at 2,000 ms, and a new clip restarts it.
2. `core_scope`: a frame peaking at -48 dBFS draws the line, and one at -30 dBFS reaches 14 rows.
3. `ui_screens` and `ui_face`: golden `voice-clip`; `voice-scope` and `voice-scope-loud` are
   unchanged with the block dark.

### 11.5 Owed on the box

1. The noise of the open input at the top of Input Gain, against the -46 dBFS line.
2. Whether the analog input reaches the converter's full scale before it clips. If the preamp clips
   first, `kClipLevel` comes down to where it does.

## 12. BYPASS as a banner (owner 2026-11-19)

Built at v2.02.10. Owner: "display BYPASS just as a banner rather than a full-screen so that the
scope can still be seen", "scope and vu meter". This supersedes the full-screen BYPASS word of
`2026-10-24-oled-gui-design.md`. MUTED stays a full screen.

### 12.1 Adam's walk

1. The top switch is set to BYPASS in the menu. Adam flips it on. The voice screen stays, and a dark
   bar with the word BYPASS in lit letters comes in across the top of the scope through the usual dissolve.
2. He sings. The meter shows his input, the clip mark still lights on a clip, and the trace draws
   his dry voice, which is what the output plays.
3. He turns a knob. The readout covers the screen as always and falls back to the voice screen with
   the banner.
4. He flips the switch off. The banner leaves through the dissolve and the trace draws the effects
   again.
5. Goes wrong, a card is held for overload while bypass is on. The OVERLOAD row stays at the top
   left and the banner sits one row under it, so both read in full and the meter box is whole.
6. Goes wrong, a very loud note. The bar hides the tips of the tallest peaks. The rest of the trace
   and the meter show the level.

### 12.2 The banner

| Item | Value |
|---|---|
| Bar | dark, columns 24 to 126 (the scope's columns), 14 rows (owner 2026-11-19, "invert the bypass bar and text within it", v2.02.11) |
| Word | `BYPASS`, Myrtle 7X12, lit, centred in the bar, 1 row of bar above and below it |
| Rows | bar on rows 1 to 14, one dark row on row 15 (`kBannerTopY`) |
| Rows with the OVERLOAD row showing | bar on rows 9 to 22, dark row 23, row 8 blank under the OVERLOAD row (`kBannerLoweredTopY`) |
| Draw order | trace, banner, OVERLOAD row, DEBUG load figure |
| Motion | steady; in and out by the 2-frame dissolve; walks with the voice screen |

The trace reaches rows 10 to 54, so the bar and its dark row cover its top 6 rows, and its top 14
rows while the OVERLOAD row shows. The meter box, its segments and the clip mark are never touched
by the bar. The OVERLOAD row covers the clip mark's rows while it shows, with or without the banner.

### 12.3 The scope under bypass

`BlockFlow::run` writes the dry input block into the scope's ring when bypass is on and the chain
output otherwise, one write per block. The chain still runs under bypass.

### 12.4 Code and tests

1. `ui/gui`: the screen id carries a `banner` flag, and a change in it starts the dissolve.
   `Screen::Muted` is picked only for the MUTE role.
2. `ui/screens`: `drawBypassBanner(canvas, walk, topY)`.
3. Goldens `voice-bypass` and `voice-bypass-overload`. `ui_face` and `ui_screens` check the
   dissolve in and out, the pixels outside the bar, the live meter, clip mark and trace, the return
   from a readout, MUTED unchanged, and every walk step. `core_block_tail` checks the ring under
   bypass.

## 13. MUTED as a banner (owner 2026-11-20)

Owner: "we dont want full-screen MUTE and BYPASS", and yes to MUTED as the same kind of banner over
the scope. This supersedes the full-screen MUTED word of `2026-10-24-oled-gui-design.md` and the
last line of section 12's opening. The box has no full-screen word left.

### 13.1 Adam's walk

1. The top switch is set to MUTE in the menu. Adam flips it on. The output goes silent. The voice
   screen stays, and a dark bar with the word MUTED in lit letters comes in across the top of the
   scope through the usual dissolve.
2. He sings. The meter shows his input, the clip mark still lights on a clip, and the trace draws
   the chain's output, which is what the output plays once he unmutes. He can check his sound with
   the output silent.
3. He turns a knob. The readout covers the screen as always and falls back to the voice screen with
   the banner.
4. He opens the menu. It covers the screen as always and closes back to the voice screen with the
   banner.
5. He flips the switch off. The banner leaves through the dissolve and the output plays.
6. Goes wrong, a card is held for overload while muted. The OVERLOAD row stays at the top left and
   the banner sits one row under it, as under bypass.
7. Goes wrong, the box mutes itself for a fault. Whatever showed the full-screen MUTED before shows
   the banner now, over the voice screen.
8. At power-on the splash covers the wait for the relay, so the banner never shows for that wait.

### 13.2 The banner

The bar, font, rows, lowered rows, draw order and motion are those of section 12.2. The word is
`MUTED`. The top switch has one role at a time, so the two words never show together.

### 13.3 What changes from the full screen

| Item | Before | Now |
|---|---|---|
| Resting screen while muted | the MUTED word alone | the voice screen with the banner |
| Burn-in walk | MUTED did not walk | the banner walks with the voice screen |
| Dimming | as every screen | unchanged |
| Trace while muted | not shown | the chain's output |

### 13.4 Code and tests

1. `ui/gui`: `Screen::Muted` is gone. `Banner` (None, Muted, Bypass) replaces the banner flag, and
   `bannerFor(role, engaged)` picks it from the top switch. `Gui::tick(nowMs, banner, menuOpen)`.
2. `ui/screens`: `renderMuted` is gone. `drawTopSwitchBanner(canvas, role, walk, topY)` draws either
   word, taken from `topSwitchWord(role)`.
3. Goldens `voice-muted` and `voice-muted-overload` join `voice-bypass` and `voice-bypass-overload`.
   The checks of section 12.4 item 3 run for both words (`checkTopSwitchBanner`,
   `checkLoweredBanner` in `ui_screens`; `checkFaceBanner`, `checkBannerUnderReadout` in `ui_face`).
   `muted-1` to `muted-3` stay for the canvas dissolve check in `core_canvas`.

## 14. Input range mark (owner 2026-12-01)

Owner: "it would be useful for the vu meter to show an optimal input volume range", then "lets add
that". The meter says how close the input is to clipping and nothing says "loud enough". Input Gain
is the one control that sets the level every level-driven card sees (Deepthroat, Apraxia, Distortion,
the two gates), so the meter gets a steady mark beside the segments that shows where the level
belongs. Built at v2.02.23.

### 14.1 Adam's walk

1. He plugs in and looks at the voice screen. The meter box stands at the left as before. A small
   mark stands beside it, part of the way up. He wants to know where to set Input Gain.
2. He sets Input Gain once, on his loudest normal passage. He sings it and the lit segments rise
   and fall. He wants their top to bounce inside the mark on most of that passage.
3. The top sits under the mark on that passage. He turns Input Gain up until it bounces inside. A
   quiet verse that sits under the mark afterwards needs nothing.
4. The top sits over the mark on most of that passage. He turns Input Gain down. A loud note that
   passes over the mark for a moment needs nothing.
5. The clip mark lights. He turns Input Gain down, as in section 11, wherever the segments sit. The
   clip mark outranks the range mark, because a short peak can clip while the segments read low.
6. He stops singing. The segments fall away. The mark stays, steady, as the box does.
7. He turns a knob or opens the menu. The readout or the menu covers the screen as always, and the
   voice screen comes back with the mark.
8. The MUTED or BYPASS banner shows. The banner lies over the scope's columns only, so the meter,
   the clip mark and the range mark stay as they are. The meter reads the input under both.
9. Goes wrong, a quiet voice does not reach the mark with Input Gain at its top. The box plays as
   before. The cards that follow the level react less. Nothing on the screen changes or warns.
10. Goes wrong, a line source through the pad (a drum machine, a keyboard). The meter reads the
    converter after the pad and Input Gain, so a held sound reads against the mark as a voice does.
    Short hits read low, because the meter shows the level of each 40 ms and falls between hits.
    For hits the mark is a loose guide and the clip mark decides.
11. Nothing about the mark lights, blinks or inverts, at any level (owner 2026-11-19: "we dont want
    it flashing at him all the time").

### 14.2 The range

| Item | Value | Constant |
|---|---|---|
| Lowest segment in the range | 8 of 16 | `kMeterRangeLow` |
| Highest segment in the range | 12 of 16 | `kMeterRangeHigh` |
| Level that lights segment 8 | -26.6 dBFS RMS of a UI tick | from `meterSegments` |
| Level that lights segment 13, the first over the range | -10.9 dBFS RMS of a UI tick | from `meterSegments` |

The range comes from Adam's three clips in `samples/`, run through the meter's own law
(`level::InputMeter`, 40 ms ticks). On the ticks with a segment lit, the clips sit at 8 to 10
segments (50th and 90th percentile 9 and 10, 9 and 10, 8 and 10) and reach 11, 12 and 11 at the
most. Their sample peaks are 3.2 to 5.4 dB under full scale, so a voice that tops the range still
clears the converter. Every card's trim was set on these clips, so the range is the level the cards
sound as tuned at.

### 14.3 The mark

The owner picked A2 (2026-12-01) from a proof sheet of three (`tools/oled-proof/range-mark-proof.png`),
where A0 is the meter as it was. The box draws A2. Rows 21 to 34 are the rows of segments 12 down to 8: segment
12 is rows 21 and 22, segment 8 is rows 33 and 34.

| Name | Mark | Cells at walk 0 |
|---|---|---|
| A0 | none, the meter as it is | none |
| A1 | a 1 px bracket in the blank columns left of the box | column 2, rows 21 to 34, and column 3 on rows 21 and 34 |
| A2 | the box's side walls 2 px thick over the range | columns 4 and 21, rows 21 to 34 |

1. A1 keeps column 4 blank between the bracket and the box, and columns 0 and 1 blank to the screen
   edge, so the walk's 1 px shift left still leaves column 0 blank.
2. A2 thickens the walls outward. The interior stays 14 columns wide, and columns 22 and 23 stay
   blank before the trace.
3. The mark is drawn on the voice screen only, in silence too, and shifts with the walk as the box
   does.
4. The segments, the clip mark, the trace and the banners are unchanged.

### 14.4 Code and tests

1. `ui/screens.h`: `kMeterRangeLow`, `kMeterRangeHigh`, the mark's columns, and static asserts that
   the mark's rows are the rows of those segments and that the blank columns of 14.3 hold.
2. `ui/screens.cpp`: `drawMeterRange(canvas, walk)`, called by `renderVoice` after `drawMeterBox`.
   The emulator draws the same screen, since it runs `ui/`.
3. `ui_screens`: `checkMeterRange` holds the mark's cells lit at walk 0 and at each of the walk's 8
   outer shifts, with segments 0, 7, 10 and 16 lit and with the clip mark on, and holds every other
   pixel equal to the frame without the mark. The voice goldens are re-rendered with the mark.
4. `VERSION.txt` is bumped in the same commit.

### 14.5 Open

1. On the box: whether the 1 px thickening reads from 60 to 100 cm, dimmed and in bright light. The
   pick was made on a 4x sheet (`build/audit/ux-range-mark.md`, finding 6).
2. Deepthroat's throat drops are most frequent 6 to 12 dB under the clips' level (20 drops a pass of
   clip 2 at the clips' level, 33 at -6 dB, 37 at -12 dB, 6 at -18 dB, 0 at -24 dB), so inside the
   range the card fires fewer than it could. Moving its fixed window is a tuning change of its own
   and needs the owner's ear.
