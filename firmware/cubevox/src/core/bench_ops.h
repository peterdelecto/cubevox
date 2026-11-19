// Bench operations of the serial protocol (spec 2026-10-12-serial-protocol-design.md, "Bench
// operations"). One table holds every op's wire name and class.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "core/slots.h"

// Table index. Count ends the list.
enum class BenchOp : uint8_t {
  Report,
  Stats,
  RecordStatus,
  SlotOff,
  SlotsOn,
  SlotOn,
  AllOn,
  SlotsLive,
  PinKnobs,
  SetKnob,
  KnobsLive,
  Chasm,
  Clip,
  ResetPeaks,
  StopAudio,
  Fault,
  Spin,
  RecordSave,
  RecordErase,
  PanelTest,
  PanelSummary,
  PanelDump,
  PanelJack,
  PanelMute,
  PanelOled,
  Bypass,
  CleanupEq,
  StreamFault,
  FailRestart,
  FailAudioStart,
  Burn,
  DiagClear,
  MenuClick,
  Noise,
  PotTrace,
  AdcMode,
  PotLog,
  Count,
};

// The rows menu_click can click, in the order of the wire words.
enum class MenuRow : uint8_t { Slot3, Slot4, Slot6, Slot7, Slot8, CleanupEq, Count };

constexpr int kMenuRowCount = static_cast<int>(MenuRow::Count);

// Bytes of a row word including the NUL; a longer word is clipped, so it cannot equal a real one.
constexpr size_t kMenuRowNameBytes = 16;

// The wire words, for an error message.
constexpr const char* kMenuRowList = "slot3, slot4, slot6, slot7, slot8, cleanup_eq";

// Looks up a row by its wire word.
bool menuRowFromName(const char* name, MenuRow& out);

// "" for MenuRow::Count.
const char* menuRowName(MenuRow row);

constexpr int kBenchOpCount = static_cast<int>(BenchOp::Count);

// Bytes of an op name including the NUL. A name read from the wire is clipped to this, so every
// real name is at least two characters shorter than it.
constexpr size_t kOpNameBytes = 20;

// Query ops are read-only and exist in every build. Service ops act on the box in a way a box
// leaving for the singer needs, so they exist in every build too. Bench ops exist only in bench
// builds.
enum class OpClass : uint8_t { Query, Service, Bench };

constexpr int kMinBenchSlot = 1;  // slot_off, slot_on and set_knob take the panel numbering
constexpr int kMaxBenchSlot = kSlotCount;

// set_knob names a knob 1 (upper) or 2 (lower) and a value in whole percent of the knob's travel.
constexpr int kMinBenchKnob = 1;
constexpr int kMaxBenchKnob = kKnobsPerCard;
constexpr int kMaxBenchKnobValue = 100;

// burn names the cycles spun inside each chain block (0 turns it off) and, optionally, how many
// blocks it lasts and the slot it belongs to. One block is 640 000 cycles at 480 MHz, so the range
// runs past a whole block.
constexpr int kMaxBenchBurnCycles = 1000000;
constexpr int kMaxBenchBurnBlocks = 1000;

// The arguments of a bench request, as the parser read them.
struct BenchArgs {
  int slot = 0;    // slot_off, slot_on, set_knob: 1 to kMaxBenchSlot; burn: the same, 0 when left out
  int knob = 0;    // set_knob: 1 to kMaxBenchKnob
  int value = 0;   // set_knob: 0 to kMaxBenchKnobValue
  int cycles = 0;  // burn: 0 to kMaxBenchBurnCycles
  int blocks = 0;  // burn: 1 to kMaxBenchBurnBlocks, 0 when left out (the burn lasts until burn 0)
  MenuRow row = MenuRow::Slot3;  // menu_click
};

// Which arguments an op needs. The parser requires and range-checks exactly these.
bool opTakesSlot(BenchOp op);
bool opTakesKnob(BenchOp op);    // knob and value
bool opTakesPotKnob(BenchOp op); // knob alone, required unless the slot is 0
bool opTakesPreset(BenchOp op);  // value alone, 0 to kAdcModeCount - 1 (adc_mode)
bool opTakesOnOff(BenchOp op);   // value alone, 0 or 1 (pot_log)

// pot_trace reads the ADC's VREFINT channel when its slot is 0, so its slot range starts there.
constexpr int kVrefintSlot = 0;

// The lowest slot the op accepts: kVrefintSlot for pot_trace, kMinBenchSlot for the others.
int opMinSlot(BenchOp op);
bool opTakesCycles(BenchOp op);  // cycles, and blocks when given
bool opTakesRow(BenchOp op);

// The op at table index `index`; BenchOp::Count when the index is out of range.
BenchOp benchOp(int index);

// "" for BenchOp::Count.
const char* opName(BenchOp op);

// Bench for BenchOp::Count, so an invalid op is never allowed in a release build.
OpClass opClass(BenchOp op);

// Looks up an op by its wire name.
bool opFromName(const char* name, BenchOp& out);

// Queries and service ops run everywhere; bench ops run only when `benchBuild` is true.
bool opAllowed(BenchOp op, bool benchBuild);
