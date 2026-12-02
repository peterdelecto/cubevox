# cubevox

Live vocal effects box for Adam Keith. Tabletop, SM58 in, one knob per parameter.
Final target: STM32H7 (H7 VIT6 board). Hardware spec: `docs/specs/2026-10-02-hardware-design.md`;
the schematic follows ClaudeRouter's board recipe and canon §XIV. Effects are prototyped one
at a time in a Mac emulator that plays a loaded loop through the effect while the knob is tweaked.

## Rules
- Engine and emulator rules live in `engine/CLAUDE.md` and `emulator/CLAUDE.md`.
- Chain order (owner 2026-11-05): every effect takes its input from the effect before it, in
  slot order, in every layout and at every knob setting. No card builds its output from audio
  tapped earlier in the chain (the pitch stage's ring, another slot's output), and no card's work
  runs in another card's slot ahead of the cards between them. The rule protects what Adam hears:
  every card's effect lands on top of every card before it. Mob is the one exemption: it builds
  its copies from the pitch stage's ring (owner 2026-11-05). A card may listen earlier in the chain to
  set a gain or a key, as long as its output is built from its own slot's input alone: Chatter takes its
  word key from the Input gate's detector, and Feedback Tame listens at the mic and at slot 6's input
  (owner 2026-12-01, `docs/specs/2026-12-01-feedback-tame-design.md`). Autotune with Formant Shift or Apraxia
  directly behind it (only empty slots between) meets the rule by another route: the pair shares
  one grain cut taken from Autotune's input, and its output is what the two cards in slot order
  would give, cut once instead of twice (owner 2026-11-05, `docs/specs/2026-11-05-grain-group-design.md`).
  Formant Shift's dry share is Autotune's output, never the raw input, and a card between them ends the
  sharing. `pitch_split_test` ("pair matches the cards apart") and `checkGrainPairRule` in
  `core_chain_run` hold the pair to this. On drums the pair may sit up to 1.3 dB from the two cards apart in
  its third-octave envelope, against 1 dB on voice and noise, so that Formant Shift and Apraxia keep working
  there behind a running Autotune; each reads a different tracker through a kick (owner 2026-12-01,
  `docs/specs/2026-12-01-stand-in-pitch-design.md`). `pitch_split_test` holds the drum rows to that.
- Level rule (owner 2026-10-01): every stage engaged at its default setting outputs
  near unity, 0 to +0.5 dB RMS over its input on program material. The trim that
  gets a stage there lives in its tuning (wetDb / trimDb); the panel knobs never
  carry a hidden level offset. `level_test` enforces it. Stages with a MIX knob
  (Pitch Shift, Formant Shift, Reverb) are trimmed so the WET path alone is unity
  (the reverb's MIX tops at a 0.60 crossfade, so its
  `level_test` row forces the crossfade to the wet); the equal-power crossfade then stays near unity at
  every MIX. Trimming at MIX 50 % instead pushed the wet +8 dB and clipped at full mix
  (owner 2026-10-02). Cards that add their wet on top of the dry (Echo, Chatter,
  Unison) never lower the dry: their trim sits on the wet alone, so Adam's voice stays
  at unity at every AMOUNT (owner 2026-11-01). Distortion's TONE holds the card's loudness, not
  its RMS: a table by TONE and DRIVE keeps the band loudness of Adam's clips within 0.5 dB of
  TONE 50 %, because RMS hides a treble cut (owner 2026-12-01, `2026-10-01-distortion-design.md`).
- Version (owner 2026-10-02): the face shows `VERSION.txt` bottom left (started v0.01.00).
  Every change that rebuilds the app bumps it first with `tools/bump_version.sh`, in the
  same commit. Not named `VERSION`: the Mac's case-insensitive disk lets `<version>` find it.
- Gates never open a window: `cubevox-emulator --check` and `ctest` are the checks.
- Specs live in `docs/specs/`, one per stage and subsystem; `docs/specs/INDEX.md` lists every spec
  with what it covers and what superseded it. Read the index first, then the specs the task touches.
  Current direction (owner 2026-10-24): the Mac app is parked; the box ships to Adam with the default
  chain and updates by UF2 drag-and-drop, `2026-10-24-field-update-design.md`.
- `hardware/` holds the KiCad project. Teensy-H7-Port and DrumSynthV3 are references to read,
  never to edit; nothing in cubevox is copied from them any more (field-update spec).

## Names
Use these words or a plain description. Never a coined label (owner 2026-10-24).
- Enclosure: the box, lid, floor, front wall, rear wall (the back wall), beads, the TPU boot, coupon, solder jig.
- Panel: slot, pot, bypass toggle, MUTE toggle, MENU (the one encoder), mux, K102 (mute relay), K103 (pad relay).
- Effects: effect card (a library card), chain, layout, stage, engine, CLEANUP EQ, output trim, soft ceiling.
- Screens: splash, face, the scope (the voice screen's trace), readout and its value field, the MUTED and BYPASS banners, menu, the update screens.
- Update path: bootloader, update mode, the CUBEVOX drive, DIAG.TXT, boot block, boot report, image header, diag log, stall watch, boot-fail counter.
- People: the owner, Adam (the singer).
- Agents: "the agent working the <area> files", or its name. A group of files is "its files", not a named unit.

## Build / run
```
cmake -S . -B build && cmake --build build -j && ctest --test-dir build
open build/cubevox-emulator.app   # the emulator: the firmware's core, ui and engine on the Mac behind the panel (2026-11-01 emulator spec)
build/cubevox-emulator --check    # its headless gate, also ctest emulator_check; --proof out.ppm renders one frame
open build/cubevox-proto.app      # the prototype, parked; builds only with cmake -DCUBEVOX_BUILD_PROTO=ON
build/cubevox-render in.wav out.wav --depth 0.7
node tools/font-editor/serve.js   # font editor; edits save straight to tools/font-editor/fonts/cubevox-fonts.json
cd app && go run . --fake        # Mac app on a fake box; go test ./... ; app/bundle.sh builds dist/cubevox.app
```

## Panel (planned)
Slots (Adam 2026-10-07, `docs/specs/2026-10-07-slots-design.md`): 8 effect slots, each two identical pots and a bypass toggle; 16 pots on the mux. The slot is the fixed hardware unit. Cards are placed from the SLOT rows of the menu only; no serial command sets the layout (owner 2026-11-19, `docs/specs/2026-11-19-menu-only-layout-design.md`, which supersedes the Mac app's page placement of `docs/specs/2026-10-08-update-and-slots-design.md`); the box stores the layout in flash bank 2 and the OLED only shows it. The chain is the slot order, left to right. Top-left toggle is a global MUTE (output only, chain keeps running); the bypass relay K101 is gone, K102 mutes. A slide power switch SWPWR1 on the rear wall between the combo jack and the barrel breaks the 9 V input (owner 2026-10-09, owner-soldered, slide toward the barrel = ON). MENU is the only encoder; a click acts when the button comes up, and holding it for 600 ms closes the open menu like EXIT (owner 2026-11-05, `docs/specs/2026-10-24-polish-design.md`); KEY and SEMITONES are pots stepped in firmware. Firmware updates by dragging a `.uf2` onto the `CUBEVOX` drive, reached from the menu's `Update firmware` item; the bootloader reads no switch at a start (owner 2026-11-13, `docs/specs/2026-10-24-field-update-design.md`).
Default layout, slot 1 to 8, each card's knobs as upper pot+lower pot; the amount knob (MIX, DEPTH, DRIVE) is the lower pot of every slot (owner 2026-10-30): Input Gain (analog, off the grid) · Input gate Threshold+Decay (-80..-30 dBFS, 20 ms..2 s, owner 2026-10-30) · Autotune Key+Response (NATURAL → MECHANICAL, no mix) · Harmony has no card (owner 2026-10-08) and no engine in the code since 2026-10-24 ·
Pitch Shift (was Octave, owner 2026-11-17; id `octave`) Semitones (-12..+12, 25 positions, owner 2026-10-08)+Mix ·
Unison Rate+Depth · Echo (was Slapback, owner 2026-11-01; id `slapback`) Time (30..500 ms, log law, owner 2026-11-19)+Amount (level + repeats) · Distortion Tone+Drive · Feedback Tame (was Gate, owner 2026-12-01; id `gate`; the menu and OVERLOAD rows read FDBK TAME; an engine of its own since v2.02.27 that turns a ring down in a pause, `docs/specs/2026-12-01-feedback-tame-design.md`) Threshold (-41..-29 dB)+Depth (0..24 dB) ·
Reverb Time (decay; replaced Dwell, owner 2026-10-07)+Mix: each engine is its own library card, "Spring Reverb" (SPRING B) in the default layout, "Chasm Reverb" available; the old Spring engine is removed (owner 2026-10-08; the SLOT 8 menu row, was REVERB, swaps Spring and Chasm, owner 2026-11-05) · CLEANUP EQ (menu row: OFF, LIGHT, STRONG) · Output (OUTPUT PAD menu row).
Library cards that swap in from the SLOT rows of the menu (SLOT 3, 4, 6, 7, 8, in slot order): Formant Shift (was Formant, owner 2026-11-17; id `formant`; slot 3, with Pitch Shift; the menu row reads PITCH, FORMANT, APRAXIA), Mob (slot 4, with Unison), Deepthroat and Lo-fi (slot 6, with Distortion; Lo-fi moved there from slot 7, owner 2026-12-01), Chatter (slot 7, with Feedback Tame), Chasm Reverb (slot 8, with Spring).
