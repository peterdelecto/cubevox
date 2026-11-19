// Panel input: the 16-pot mux scan, per-pot smoothing, stepped knobs and the slot toggles. ADC3
// reads the mux, set up once; the core's analogRead is never called, because each call resets the
// ADC it uses and ADC1 carries the power-fail watch.

#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "board/build_kind.h"
#include "core/adc_mode.h"
#include "core/layout.h"
#include "core/noise_tally.h"
#include "core/panel.h"

// Sets up the mux selects, ADC3 and the toggles. A failed ADC leaves the panel unread, so the box
// stays muted; controlsReport() says why. The mux scan waits for 3V3A after power-on; on a warm
// start (core/restart_rule) the rail is already up and the scan starts with the first controlsPoll().
void controlsInit(bool warmStart);

// Call every loop pass. Each pass takes one step of the mux scan (select, start a conversion or
// read it) and never waits on the ADC; it also debounces the toggles. A conversion that fails or
// times out drops that pot's sample for the round. Step counts come from `layout`; when a card
// change alters a knob's step count the knob re-seeds before this call returns, so the reading
// that follows matches the layout.
void controlsPoll(uint32_t nowMs, const Layout& layout);

// The "[boot] pots ..." line with the samples dropped since boot, or "[ERROR] pots: ..." when ADC3
// would not come up.
void controlsReport(Print& out);

// True once every pot has been read at least once. Until then the panel values are not real.
bool controlsSeeded();

// True once since the last call if any knob, step or toggle changed (and once after the first full scan).
bool controlsTakeChanged();

// Knob values (0..1, or the step index for stepped knobs), toggles and the last moved knob.
PanelReading controlsReading();

// True once per touch, with the knob that moved past the dead band since the last call. Several
// moves in between report the last. The OLED readout follows it.
bool controlsTakeTouch(LastMoved& out);

// True once per flip, with the slot whose toggle settled on a new level since the last call and
// that level. Several flips in between report the last. The level read at power-on is the
// baseline and raises no flip. The OLED readout follows it.
bool controlsTakeToggle(ToggleFlip& out);

#if CUBEVOX_BENCH
// Unfiltered pot read, 0..1, for the panel self-test. `muxChannel` is 0-based; valid once controlsSeeded().
float controlsRawPot(int muxChannel);

// The raw ADC reads of one mux channel (before the knob filter, in counts of a 12-bit scale) since
// the previous call or boot. Clears the channel's tally. Call from the main loop.
noise::PotStats controlsTakePotNoise(int muxChannel);

// Reads of one ADC3 channel taken back to back for the pot_trace op.
constexpr int kTraceReads = 4096;
constexpr int kTraceVrefint = -1;  // the muxChannel that selects ADC3's VREFINT channel

// Stops the pot scan, parks the mux on `muxChannel` (or selects VREFINT for kTraceVrefint), waits the
// mux settle time, then stores kTraceReads raw counts into `out` and the burst's length in `us`.
// Restores the pot channel and restarts the scan step. Returns an error text, or null. Blocks the
// main loop for kTraceReads reads (about 8 s in the default mode, which averages 256 conversions a
// read) and kicks the watchdog while it runs. Call from the main loop.
const char* controlsTrace(int muxChannel, uint16_t* out, uint32_t& us);

// Applies `settings` (oversampling ratio and sample time) to ADC3 between pot reads. A conversion in
// flight finishes first, then the ADC is stopped and reconfigured, the conversion timeout becomes
// twice the new read time (at least 1000 us), and the scan resumes from its select step. Returns an
// error text, or null. A failure leaves the panel unread. Call from the main loop.
const char* controlsSetAdc(const AdcSettings& settings);

// What the pot_log op counted: rounds finished since the log went on, lines the serial queue could
// not take, and the pot ADC's read time in microseconds.
struct PotLogTotals {
  uint32_t rounds = 0;
  uint32_t dropped = 0;
  uint32_t readUs = 0;
};

// Turns the pot_log line on or off and returns the totals so far (zeroed when it turns on). While it
// is on, each finished 16-pot round queues one "[pots]" line of its raw reads (core/pot_log.h).
// Call from the main loop.
PotLogTotals controlsSetPotLog(bool on);
bool controlsPotLogOn();

// Debounced toggle state; true = on (throw to GND).
bool controlsToggleOn(int slot);
#endif
