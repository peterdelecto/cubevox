// Panel self-test (spec 2026-10-12 panel test), driven by the panel_* bench ops. Bench builds only;
// the release image gets inline stubs and none of the code.

#pragma once

#include "board/build_kind.h"
#include "core/bench_ops.h"
#include "core/canvas.h"
#include "core/settings.h"

#if CUBEVOX_BENCH

// Runs a panel_* op. panel_test turns the test on or off; the others act only while it is on, so
// leaving it restores the box. Returns an error text, or null on success.
const char* benchPanelRun(BenchOp op);

// The noise op: one line per pot and one for the input, gathered since the previous call (or boot).
// Clears the tallies.
void benchNoiseRun();

// The pot_trace op: kTraceReads raw reads of one pot (args.slot 1..8, args.knob 1..2) or, for slot 0,
// of ADC3's VREFINT, printed as "[trace]" lines. Returns an error text, or null on success.
const char* benchPotTraceRun(const BenchArgs& args);

// The adc_mode op: applies preset args.value to the pot ADC and prints one "[adc]" line. Returns an
// error text, or null on success.
const char* benchAdcModeRun(const BenchArgs& args);

// The pot_log op: args.value 1 starts the per-round "[pots]" log of raw pot reads, 0 stops it. Each
// change prints one header or summary line; starting a started log or stopping a stopped one is a no-op.
void benchPotLogRun(const BenchArgs& args);

// Call every loop pass after controlsPoll(); prints moved pots and toggle edges.
void benchPanelPoll(uint32_t nowMs);

// The jack the sketch should drive: `requested`, or the K103 state panel_jack forced. The change
// still goes through the JackSwitch mute dip.
InputJack benchJack(InputJack requested);

// True while panel_mute holds the output muted.
bool benchMuteHeld();

#else

inline void benchPanelPoll(uint32_t) {}
inline InputJack benchJack(InputJack requested) { return requested; }
inline bool benchMuteHeld() { return false; }

#endif

// Who owns the canvas this pass. Up: the OLED pattern is showing and the caller skips its own draw.
// Ended: the pattern let go on this pass, so the caller must repaint everything. Off: the caller draws.
enum class BenchPattern : uint8_t { Off, Up, Ended };

#if CUBEVOX_BENCH
// Draws the pattern once when it is up.
BenchPattern benchPanelPattern(Canvas& canvas);
#else
inline BenchPattern benchPanelPattern(Canvas&) { return BenchPattern::Off; }
#endif
