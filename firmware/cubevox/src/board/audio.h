// Audio path: SAI1 master TX to the PCM5102A and slave RX from the PCM1808 (both I2S, 32-bit
// slots, 48 kHz, MCLK 12.288 MHz on pins::kSaiMclkA). Each 64-frame block runs the engine chain in slot
// order from a low-priority interrupt that the RX DMA half-transfer pends.

#pragma once

#include <Arduino.h>
#include <stdint.h>

#include <array>

#include "board/build_kind.h"
#include "core/chain_params.h"
#include "core/compose.h"
#include "core/level.h"
#include "core/load_rule.h"
#include "core/noise_tally.h"
#include "core/panel.h"
#include "core/scope.h"

// Cycle buckets: one per slot, then one for CLEANUP EQ (both of its halves).
constexpr int kStatEq = kSlotCount;
constexpr int kStatBuckets = kSlotCount + 1;

struct AudioStats {
  uint32_t blocks = 0;        // blocks processed
  uint32_t late = 0;          // blocks past the budget, or written after the DMA began reading their half
  uint32_t dryBlocks = 0;     // blocks that skipped the chain and passed the dry input after a late one
  uint32_t overruns = 0;      // blocks that were not even started before the next one arrived
  uint32_t maxCycles = 0;     // worst block time in CPU cycles
  uint32_t avgCycles = 0;     // mean block time since the last peaks reset
  uint32_t budgetCycles = 0;  // CPU cycles available per block
  std::array<uint32_t, kStatBuckets> slotAvg = {};    // mean cycles per bucket since the reset
  std::array<uint32_t, kStatBuckets> slotWorst = {};  // worst single block per bucket since the reset
};

// Brings up PLL3, SAI1 and DMA, and starts the stream. Returns false on failure; audioReport() says why.
bool audioInit();

// What audioPoll did this pass.
enum class AudioEvent : uint8_t {
  None,
  Restarted,      // a fault stopped the stream and it runs again; the mute releases after the settle
  OutOfRestarts,  // a fault past the restart budget; the box resets (faultAudioWatch)
  RestartFailed,  // the restart did not bring the stream back; the box resets (faultAudioWatch)
};

// Call every loop pass and hand the result to faultAudioWatch. A fault that stopped the stream (a
// DMA error, a SAI frame-sync or clock error) or kept the block interrupt a ring behind holds the
// mute; once the output is fully muted the stream restarts, at most three times in any minute.
// Prints one line per restart, fault past the budget or failed restart.
AudioEvent audioPoll(uint32_t nowMs);

// The "[boot] audio ..." line, or the "[ERROR] audio: ..." line when audioInit failed. Also reports
// the SAI and DMA errors, overruns, restarts, NaN blocks and overload steps counted since boot.
void audioReport(Print& out);

// SAI and DMA errors since boot, and the HAL error bits seen.
struct AudioErrors {
  uint32_t count = 0;
  uint32_t codes = 0;
};
AudioErrors audioErrors();

// The audio fault counters for status and the boot report.
struct AudioHealth {
  AudioErrors errors;
  uint32_t overruns = 0;   // blocks never started before their half came round again
  uint32_t restarts = 0;   // stream restarts after a fault
  uint32_t nanBlocks = 0;  // blocks discarded before CLEANUP EQ's back half for a NaN or an infinity
};
AudioHealth audioHealth();

// The load rule (core/load_rule.h). Call once per loop pass, ahead of publishing. It takes the late
// window's trip from the audio interrupt and runs the rule over it.
// `toggles` are the slot toggles as slotToggles() reads them, and `layoutApplied` is true on the pass a
// layout apply or card swap happened. The step it returns holds nothing when its slot is -1. A hold
// that ends by a toggle, a changed layout or its wait shows only in audioHeldMask().
LoadStep audioLoadRulePoll(uint32_t nowMs, const Layout& layout, const std::array<bool, kSlotCount>& toggles,
                           bool layoutApplied);

// The load rule's state, for the snapshot, the status reply and the voice screen's OVERLOAD row. Main
// loop only.
uint8_t audioHeldMask();            // bit s set while slot s is held
uint32_t audioLoadSteps();          // holds made since boot

// Hands a complete snapshot to the audio interrupt. Lock-free, call from the main loop. A snapshot with
// the layout the interrupt runs is adopted at once; a different layout fades the output out and in
// around the swap (core/layout_fade).
void audioPublish(const ChainSnapshot& snapshot);

// CPU load over the blocks since the previous call (or since boot), as percent of the block budget,
// and the cumulative late-block and dry-block counts. Resets the window; call from the main loop.
struct AudioLoad {
  float meanPercent = 0.0f;
  float worstPercent = 0.0f;
  uint32_t late = 0;
  uint32_t dryBlocks = 0;
};
AudioLoad audioTakeLoad();

// The worst block of the last whole second as a percent of the block budget, 0 to 999. It has its own
// one-second window, so audioTakeLoad() does not disturb it. Reads 0 for the first second after boot.
int audioWorstLoadPercent();

// The mean block of the last whole second as a percent of the block budget, 0 to 999, from the same
// window as audioWorstLoadPercent(). Reads 0 for the first second after boot.
int audioMeanLoadPercent();

// The late, dry and overrun blocks counted since boot, summed. It changes whenever one of the three
// counts does. Three word reads with no mask, so the main loop may call it on every pass.
uint32_t audioTroubleBlocks();

// Cost of the last layout swap in CPU cycles: the swap block (where the engine clears land) and the
// worst block from the swap to the end of the fade-in. Zero until a swap has happened.
struct AudioSwapStats {
  uint32_t count = 0;
  uint32_t swapBlockCycles = 0;
  uint32_t worstCycles = 0;
};
AudioSwapStats audioSwapStats();

// Blocks processed so far. One word read, cheap enough for every loop pass.
uint32_t audioBlockCount();

// The energy of the input since the previous call (or since boot), for the OLED's voice screen. It
// is measured on the samples that enter the chain. Resets the window; call from the main loop.
level::InputEnergy audioTakeInputEnergy();

// The scope's ring, which holds the newest chain output. Read it from the main loop.
const ScopeRing& audioScope();

// The highest level of the Input gate's detector (linear, full scale 1) since the previous call, or
// since boot. It reads 0 while no block has run the Input gate. Resets the peak; call from the main
// loop.
float audioTakeGatePeak();

AudioStats audioStats();

#if CUBEVOX_BENCH
// Clears late, overruns and maxCycles so a measurement can exclude the first blocks.
void audioResetPeaks();

// The input's peak, rms, block count, window length and clip flag since the previous call (or boot),
// measured on the samples that enter the chain. Clears the window; call from the main loop.
noise::InputStats audioTakeInputNoise();

// Stops the RX DMA so no more blocks arrive, to prove the stall watch. The TX ring goes silent
// within a ring, because no block refills it.
void audioStopForBench();

// Raises a stream fault the way a DMA error that stops the stream arrives: the RX stream stops, and
// the HAL's error callback counts the error, silences the TX ring and flags the fault. audioPoll
// then restarts the stream, or resets the box once the restart budget is spent.
void audioStreamFaultForBench();

// Makes the next audioInit() fail once, across a reset: the word that says so sits in the boot
// block's application area. Returns false when no bootloader wrote the block.
bool audioBenchFailNextStart();

// Makes every block that runs the chain spin `cycles` cycles after the chain, inside the block's
// measured time, so the block is late when the chain and the spin together pass the budget. `slot`
// (0 to 7) ties the burn to that slot: it spins only while the slot's card runs and counts in the
// slot's cycles. A slot of -1 attributes it to no slot. `blocks` limits the burn to that many burnt
// blocks; 0 keeps it until cycles is 0.
void audioBenchBurn(uint32_t cycles, uint32_t blocks, int slot);

// Flips whether the next stream restart fails, as one whose DMA start is refused. Returns the new
// state. A failed restart clears it.
bool audioBenchToggleFailRestart();

// Loops the clip compiled in by CUBEVOX_BENCH_CLIP in place of the SAI input. Returns the
// new state; false when no clip is compiled in.
bool audioBenchClip(bool on);

// True while the clip replaces the SAI input.
bool audioBenchClipOn();
#endif
