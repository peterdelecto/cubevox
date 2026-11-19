"""The bench letter map and the JSON request builder, shared by the host tools.

The firmware takes no single-byte commands. Every bench action is a framed request,
{"id":N,"cmd":"bench","op":"<name>"}, plus "slot" for slot_off and slot_on, and "slot", "knob" and
"value" for set_knob, "cycles" with an optional "blocks" and "slot" for burn, and "row" for menu_click. The familiar letters stay as
host-side shorthand and expand here (op names: core/bench_ops.cpp). DFU is its own command,
enter_dfu, in every build.
"""

import itertools
import json

LETTER_OPS = {
    "p": "stats",
    "r": "report",
    "q": "record_status",
    "m": "reset_peaks",
    "0": "slots_on",
    "n": "all_on",
    "u": "slots_live",
    "k": "pin_knobs",
    "y": "knobs_live",
    "c": "chasm",
    "v": "clip",
    "a": "stop_audio",
    "f": "fault",
    "w": "spin",
    "s": "record_save",
    "e": "record_erase",
    "t": "panel_test",
    "l": "panel_summary",
    "g": "panel_dump",
    "i": "panel_jack",
    "x": "panel_mute",
    "o": "panel_oled",
}
SLOT_LETTERS = frozenset("12345678")  # slot_off N
DFU_LETTER = "d"           # the enter_dfu command

QUERY_OPS = {"report", "stats", "record_status"}      # every build
SERVICE_OPS = {"diag_clear"}                           # every build; no letter of their own
RELEASE_OPS = QUERY_OPS | SERVICE_OPS                  # what a release image lists
ARG_OPS = {"slot_off", "slot_on", "set_knob", "menu_click"}        # ops with arguments and no letter of their own
FLAG_OPS = {"bypass", "cleanup_eq", "fail_restart"}  # each call flips a forced state; no letter of their own
MENU_ROWS = ("slot3", "slot4", "slot6", "slot7", "slot8", "cleanup_eq")  # the rows menu_click takes
DRILL_OPS ={"stream_fault", "fail_audio_start", "burn", "noise", "pot_trace", "adc_mode", "pot_log"}  # drills and reads with no letter of their own
ALL_OPS = set(LETTER_OPS.values()) | ARG_OPS | FLAG_OPS | DRILL_OPS | SERVICE_OPS  # the bench build lists these

_ids = itertools.count(1)


def next_id():
    return next(_ids)


def op_line(op, slot=None, req_id=None, knob=None, value=None, cycles=None, blocks=None, row=None):
    """The request line for a bench op, newline included. slot_off and slot_on take a slot;
    set_knob takes a slot, a knob (1 upper, 2 lower) and a value in whole percent of travel; burn takes
    the cycles spun inside each chain block (0 is off) and, optionally, how many blocks it lasts and the
    slot whose card it belongs to (it then spins only while that card runs). menu_click takes a row, one
    of MENU_ROWS, and clicks it as the MENU would. noise takes nothing: each call prints the resting pot
spread and the input level gathered since the previous call, then clears them, so one call starts a
window and the next reads it. pot_trace takes a slot (1 to 8) and a knob (1 upper, 2 lower) and prints
4096 back-to-back raw reads of that pot as "[trace]" lines; slot 0 reads the ADC's VREFINT channel
instead and ignores the knob. adc_mode takes only a value, the preset 0 to 8 of the pot ADC's
oversampling ratio and sample time (3 is the release setup, 0 the unaveraged read); the box prints one "[adc]" line.
pot_log takes only a value, 1 to start and 0 to stop; while on, each finished round of the 16-pot scan
prints "[pots] <round> <us> v01 ... v16" (raw counts, "-" for a dropped read)."""
    req = {"id": req_id if req_id is not None else next_id(), "cmd": "bench", "op": op}
    if slot is not None:
        req["slot"] = slot
    if knob is not None:
        req["knob"] = knob
    if value is not None:
        req["value"] = value
    if cycles is not None:
        req["cycles"] = cycles
    if blocks is not None:
        req["blocks"] = blocks
    if row is not None:
        req["row"] = row
    return json.dumps(req) + "\n"


def cmd_line(cmd, req_id=None):
    """The request line for a plain command such as enter_dfu, newline included."""
    return json.dumps({"id": req_id if req_id is not None else next_id(), "cmd": cmd}) + "\n"


def letter_line(letter, req_id=None):
    """The request line for a familiar letter, or None when the letter is unknown."""
    if letter == DFU_LETTER:
        return cmd_line("enter_dfu", req_id)
    if letter in SLOT_LETTERS:
        return op_line("slot_off", int(letter), req_id)
    op = LETTER_OPS.get(letter)
    return op_line(op, req_id=req_id) if op else None


def to_line(text):
    """A raw JSON request passes through; a letter expands. Raises ValueError on anything else."""
    if text.lstrip().startswith("{"):
        return text if text.endswith("\n") else text + "\n"
    line = letter_line(text)
    if line is None:
        raise ValueError(f"not a JSON request or a known bench letter: {text!r}")
    return line


# -- reaching a layout by the menu's rows

# Per SLOT row: the slot it changes (0-based) and the cards its clicks visit, in click order
# (kSwapCards in core/layout.cpp). The box skips a card the placement rules turn down, so a row
# is clicked at most as many times as it has cards.
SLOT_ROWS = {
    "slot3": (2, ("octave", "formant", "formant_follow")),
    "slot4": (3, ("unison", "crowd")),
    "slot6": (5, ("distortion", "growl")),
    "slot7": (6, ("gate", "lofi", "bloom")),
    "slot8": (7, ("reverb_spring", "reverb_chasm")),
}
CLEANUP_EQ_CYCLE = ("off", "light", "strong")  # the order CLEANUP EQ's menu row steps through


class ReachError(Exception):
    """A layout the SLOT rows cannot reach, or a reply that said no."""


def _ask_ok(port, wait_s, on_text, cmd, **fields):
    reply = port.ask(cmd, wait_s, on_text, **fields)
    if not isinstance(reply, dict) or reply.get("ok") is not True:
        raise ReachError(f"{cmd}: {str(reply)[:160]}")
    return reply


def _state(port, wait_s, on_text):
    """(slot card ids, CLEANUP EQ word) the box holds now."""
    reply = _ask_ok(port, wait_s, on_text, "get_layout")
    layout, settings = reply.get("layout"), reply.get("settings")
    if not (isinstance(layout, dict) and isinstance(layout.get("slots"), list) and isinstance(settings, dict)):
        raise ReachError(f"get_layout: no layout and settings in the reply: {str(reply)[:160]}")
    return list(layout["slots"]), settings.get("cleanup_eq")


def _click(port, wait_s, on_text, row):
    _ask_ok(port, wait_s, on_text, "bench", op="menu_click", row=row)


def reach_layout(port, slots, cleanup_eq, wait_s=5.0, on_text=None):
    """Clicks the menu's rows (bench op menu_click) until the box holds `slots` and `cleanup_eq`.

    Each SLOT row is clicked until its slot holds the wanted card, at most as many times as the row has
    cards; CLEANUP EQ is clicked until the setting matches. Raises ReachError, naming the slot and the
    card, for a layout the rows cannot reach. Returns the number of clicks, which is 0 when the box
    already held the layout. The caller waits for the fade and the engine clears after a click.
    """
    now, _ = _state(port, wait_s, on_text)
    if len(slots) != len(now):
        raise ReachError(f"the layout names {len(slots)} slots, the box has {len(now)}")
    row_slots = {slot for slot, _ in SLOT_ROWS.values()}
    for i, (want, have) in enumerate(zip(slots, now)):
        if i not in row_slots and want != have:
            raise ReachError(f"slot {i + 1} cannot hold {want}: no SLOT row changes it, and it holds {have}")
    for row, (slot, cards) in SLOT_ROWS.items():
        if slots[slot] not in cards:
            raise ReachError(f"slot {slot + 1} cannot hold {slots[slot]}: {row} reaches {', '.join(cards)}")
    if cleanup_eq not in CLEANUP_EQ_CYCLE:
        raise ReachError(f"cleanup_eq {cleanup_eq!r} is not one of {', '.join(CLEANUP_EQ_CYCLE)}")
    clicks = 0
    for row, (slot, cards) in SLOT_ROWS.items():
        for _ in range(len(cards)):
            if now[slot] == slots[slot]:
                break
            _click(port, wait_s, on_text, row)
            clicks += 1
            now, _ = _state(port, wait_s, on_text)
        if now[slot] != slots[slot]:
            raise ReachError(f"slot {slot + 1} cannot hold {slots[slot]}: {row} stayed at {now[slot]} "
                             "(the placement rules turn it down)")
    for _ in range(len(CLEANUP_EQ_CYCLE)):
        now, eq = _state(port, wait_s, on_text)
        if eq == cleanup_eq:
            return clicks
        _click(port, wait_s, on_text, "cleanup_eq")
        clicks += 1
    raise ReachError(f"CLEANUP EQ did not reach {cleanup_eq}")
