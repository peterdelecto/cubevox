# Slot 7 choices: Gate, Formant, Lo-fi or Bloom from the menu

Owner 2026-11-01: "for number 7 gate, is there another effect we could swap into that position as
an option in case a second backup gate is overkill?" Then the Formant, Lo-fi and Bloom specs. Built
v2.00.95; Formant left the row at v2.00.96 (section 5); Bloom shows as Chatter from v2.01.02
(section 6).

## 1. Menu row

1. A row after the SLOT n row for Unison and Mob (polish spec), built the same way: an `Item`, a
   finder, a `UiAction`, `ui::applyAction`.
2. Label `SLOT n`, n the slot holding one of the four cards (`SLOT -` when none). Value `GATE`,
   `FORMANT`, `LO-FI` or `BLOOM`.
3. A click moves to the next card in that order and wraps. A card the box will not load, over the
   CPU limit, is passed over, so the row never stops on a layout that is refused.
4. The layout change takes the path every menu swap takes: the snapshot goes out stale, the 50 ms
   layout fade, the engine resets, the save.
5. Finder `slot7CardSlot(const Layout&)` in `core/layout`, the first slot holding Gate, Formant,
   Lo-fi or Bloom. Action `UiAction::CycleSlot7Card`.

## 2. Emulator

1. The card switch under slot 7 is a four-position switch, `GATE | FORMANT | LO-FI | BLOOM`, the
   same widget as UNISON | MOB, driving the menu's own action. Its position follows the layout.
2. `--check` cycles the four and asserts the layout and the cost sum after each.

## 3. CPU, every combination

Rows from `costs.h` plus the three new estimates (`kFormantShift{3, 4}`, `kLofi{2, 2}`, `kChatter{5, 6}`;
Bloom's from the host bench against Echo and Gate, 2026-11-01, where the spec's first estimate of
{1, 2} did not hold). Each sum holds `kFixed` and `kTracker`.

| Slot 4 / slot 8 | Gate | Formant | Lo-fi | Bloom |
|---|---|---|---|---|
| Unison / Spring | 67 / 76 | 66 / 75 | 65 / 73 | 68 / 77 |
| Mob / Spring | 72 / 84 | 71 / 83 | 70 / 81 | 73 / 85 |
| Unison / Chasm | 69 / 78 | 68 / 77 | 67 / 75 | 70 / 79 |
| Mob / Chasm | 74 / 86 | 73 / 85 | 72 / 83 | 75 / 87 |

Every cell is mean / worst %, at or under the 75 / 95 lines (`layoutValid` refuses over, not at).
Mob, Chasm and Bloom together sit exactly on the mean line, so a board figure for Bloom above its
estimate would make the row pass over Bloom in that layout. The stress run measures each new card once
built, and its row replaces the estimate.

## 4. Order of building

Formant, Lo-fi and Bloom are independent cards; each lands with its own row in `costs.h` and joins
the cycle when it lands. The row itself lands with the first of them.

## 5. Formant leaves the row (owner 2026-11-01, v2.00.96)

Formant became Octave's alternate in slot 3 (`2026-11-01-formant-design.md` section 9). The SLOT 7
row cycles GATE, LO-FI, BLOOM. The menu runs REVERB, SLOT 3 (OCTAVE / FORMANT), SLOT 4 (UNISON /
MOB), SLOT 7, then the rest. The emulator's slot 7 switch is GATE | LO-FI over a full-width BLOOM.
A Formant left in slot 7 by an older saved layout no longer counts for this row, which reads SLOT -.
The Formant column of section 3's table no longer applies.

## 6. Chatter (v2.01.02 on, as of v2.01.05)

The Bloom card shows as Chatter (`2026-11-01-bloom-design.md` sections 14 to 18). The row's value
and the emulator's switch read `CHATTER` where sections 1 and 2 say `BLOOM`; the card id stays
`bloom`.

## 7. Costs after the 2026-11-02 passes (v2.01.09)

`kChatter` is {3, 5, false} (bloom spec section 19), and the Input gate, Gate and Echo rows took
the 2026-11-01 stress run (`kInputGate {3, 4}`, `kGate {3, 5}`, `kSlapback {1, 2}`). This
overrides section 3's Bloom column and section 6's sums. The default layout sums 56 % mean and
68 % worst; with Mob, Chasm and Chatter in it, 68 % and 82 %. No layout the registry allows reaches either line, so the cycle passes over
a card only when it would repeat a card already placed.
