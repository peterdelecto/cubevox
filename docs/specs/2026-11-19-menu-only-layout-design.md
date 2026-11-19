# cubevox — the layout changes only from the menu

Owner 2026-11-19: "yes lets retire the second", then "B" (remove it everywhere).
Status: spec written 2026-11-19, not built. Code state read: main at 2bdd643f, v2.02.04.

## Why
1. Every card's code is compiled into the firmware. A new card reaches Adam as a `.uf2` dragged onto
   the `CUBEVOX` drive, and the same file adds it to a SLOT row of the menu.
2. Adam never budgets cards on the box. The card set is fixed (owner 2026-11-13) and the Mac app that
   placed cards is parked (owner 2026-10-24).
3. `set_layout` is the only way to put any card in any slot, and every build parses it, the one Adam
   gets included. With it gone, a layout the box can hold is a layout a SLOT row can reach, and those
   are few enough to test one by one.
4. The benches then change the layout by the same code a MENU click runs, so they measure what Adam
   can set.

## What Adam sees
Nothing changes. The five SLOT rows (SLOT 3, 4, 6, 7, 8) cycle the same cards, and a box in the field
keeps its saved layout and settings across the update.

## What goes
1. The protocol command `set_layout`: its entry in `kCommands` and `enum Command`, `setLayoutProblem`,
   `resolveLayout`, `applySettings`, the request-side settings parser (`parseSettingsField` and the
   word parsers only it calls), and `replySetLayout` in `cubevox.ino`. A `set_layout` request gets
   `unknown cmd`, like any other unknown command.
2. The layout name. `recordSetName` and the name rules go. `hello` and `get_layout` no longer carry
   `name`, and `layoutDisplayName` goes with them.
3. The reply strings only `set_layout` produced: `unknown card "<id>" in slot <n>`, `missing name`,
   the name rule, `missing slots`, `slots needs 8 card ids`, and the settings word errors.

## What stays
1. `hello`, `get_layout`, `status`, `enter_dfu` and `bench`. `get_layout` replies `slots` and `settings`.
2. `layoutValid`, `layoutCost` and `layoutReason`. The menu's `cycleCard` still passes over a card
   `layoutValid` turns down, and a start still falls back to the default layout on a bad record with
   the `[WARN] record layout invalid (<reason>)` line.
3. The layout record, schema 2, byte for byte. The 32 name bytes stay in the entry, are written as
   zeros on every save and are ignored on read, so an old record with a name loads as before.
4. The apply path behind the menu: the published snapshot, the 50 ms fade, the off-slot swap without
   a fade, the engine clears, the save.
5. The bench op `chasm` and every other bench op.

## New bench op `menu_click`
1. Class Bench, so the release image has no way to change the layout over USB.
2. One argument `row`, one of `slot3`, `slot4`, `slot6`, `slot7`, `slot8`, `cleanup_eq`.
3. It runs the sketch's `applyAction` with the action a MENU click on that row gives
   (`SwapPitchFormant`, `SwapUnisonMob`, `SwapDistortionDeepthroat`, `CycleSlot7Card`, `SwapReverb`,
   `CycleCleanupEq`), then the same save. Nothing in it differs from the click but where it came from.
4. It replies `ok` whether the click changed anything or not. The caller reads `get_layout` to see
   where the row landed.
5. A missing or unknown `row` is an error that names the field.

## Host scripts
1. One helper, `reach_layout(port, slots, cleanup_eq)` in `firmware/bench_ops.py`: for each SLOT row
   it clicks until the slot holds the wanted card, at most the row's card count, then clicks
   `cleanup_eq` until the setting matches. A layout the rows cannot reach raises an error that names
   the slot and the card. `stress.py` and `bringup.py` both use it, to set a layout and to put the
   found one back.
2. `stress.py` loses three layouts no SLOT row can reach: `pitch-shift-alone` and
   `formant-shift-alone` (Autotune's slot empty) and `heaviest` (Unison and Mob together). In their
   place `pitch-shift-autotune-off` and `formant-shift-autotune-off` run the same cards with
   Autotune's slot switched off by `slot_off`, which is the case Adam makes with the bypass toggle.
   `costliest` is the worst layout the rows can build and stays. The "refused" result row goes.
3. `bringup.py` drill 9 (the layout survives an update) clicks SLOT 7 once in place of swapping
   slots 1 and 2, and compares `slots`. `survival_setup` and `survival_restore` use `reach_layout`.
4. `tools/protocol_check.py` drops its `set_layout` cases and checks that `set_layout` gets
   `unknown cmd`. The `FakeLink` in `tools/scripts_check.py` answers `menu_click` in place of
   `set_layout`.

## Tests
1. New in `test/firmware/core_layout.cpp`: every layout the SLOT rows can reach from the default
   layout (3 x 2 x 2 x 3 x 2 = 72) passes `layoutValid`, so each sits under the 75 % mean and 95 %
   worst lines of `costs.h`. A layout over a line found when this is built goes to the owner.
2. New in `test/firmware/core_protocol.cpp`: `set_layout` parses as `unknown cmd`; `menu_click`
   parses with each `row` word and turns down a missing or unknown one; `hello` and `get_layout`
   replies carry no `name`.
3. Removed from `core_protocol.cpp`: `checkSetLayoutNameRules`, `checkSetLayoutSlotRules`,
   `checkResolveErrors`, `checkSettingsRequest`. `core_protocol_fuzz.cpp` keeps fuzzing the parser
   and loses its resolve step.
4. Record tests gain one case: a saved entry with a name loads with its slots and settings, and the
   next save writes zeros in the name bytes.
5. Gates: `ctest` at 100 % (with `emulator_check` and `tooling_scripts`), then on board 1 the stress
   run and `bringup.py --survival` from the bench image.

## The parked Mac app
`app/` is not touched. Its layout push would get `unknown cmd` from a box on this firmware, and its
Go tests run against its own fake, so they still pass.

## Supersedes
1. `2026-10-12-serial-protocol-design.md`: the `set_layout` row, rule 5 (the name), the `settings`
   request rules, Apply item 1, and `name` in the `hello` and `get_layout` rows.
2. `2026-10-12-layout-record-design.md`: the name field is written as zeros and ignored.
3. `2026-11-01-stress-bench-design.md`: the layout list and how a layout is set.
4. `2026-10-08-update-and-slots-design.md` and the project `CLAUDE.md` Panel paragraph: Adam places
   cards from the SLOT rows of the menu only.
