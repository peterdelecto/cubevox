#include "core/bench_ops.h"

#include <string.h>

#include <array>

namespace {

struct OpEntry {
  BenchOp op;
  const char* name;
  OpClass cls;
};

// Indexed by BenchOp value.
constexpr std::array<OpEntry, kBenchOpCount> kOps = {{
    {BenchOp::Report, "report", OpClass::Query},
    {BenchOp::Stats, "stats", OpClass::Query},
    {BenchOp::RecordStatus, "record_status", OpClass::Query},
    {BenchOp::SlotOff, "slot_off", OpClass::Bench},
    {BenchOp::SlotsOn, "slots_on", OpClass::Bench},
    {BenchOp::SlotOn, "slot_on", OpClass::Bench},
    {BenchOp::AllOn, "all_on", OpClass::Bench},
    {BenchOp::SlotsLive, "slots_live", OpClass::Bench},
    {BenchOp::PinKnobs, "pin_knobs", OpClass::Bench},
    {BenchOp::SetKnob, "set_knob", OpClass::Bench},
    {BenchOp::KnobsLive, "knobs_live", OpClass::Bench},
    {BenchOp::Chasm, "chasm", OpClass::Bench},
    {BenchOp::Clip, "clip", OpClass::Bench},
    {BenchOp::ResetPeaks, "reset_peaks", OpClass::Bench},
    {BenchOp::StopAudio, "stop_audio", OpClass::Bench},
    {BenchOp::Fault, "fault", OpClass::Bench},
    {BenchOp::Spin, "spin", OpClass::Bench},
    {BenchOp::RecordSave, "record_save", OpClass::Bench},
    {BenchOp::RecordErase, "record_erase", OpClass::Bench},
    {BenchOp::PanelTest, "panel_test", OpClass::Bench},
    {BenchOp::PanelSummary, "panel_summary", OpClass::Bench},
    {BenchOp::PanelDump, "panel_dump", OpClass::Bench},
    {BenchOp::PanelJack, "panel_jack", OpClass::Bench},
    {BenchOp::PanelMute, "panel_mute", OpClass::Bench},
    {BenchOp::PanelOled, "panel_oled", OpClass::Bench},
    {BenchOp::Bypass, "bypass", OpClass::Bench},
    {BenchOp::CleanupEq, "cleanup_eq", OpClass::Bench},
    {BenchOp::StreamFault, "stream_fault", OpClass::Bench},
    {BenchOp::FailRestart, "fail_restart", OpClass::Bench},
    {BenchOp::FailAudioStart, "fail_audio_start", OpClass::Bench},
    {BenchOp::Burn, "burn", OpClass::Bench},
    {BenchOp::DiagClear, "diag_clear", OpClass::Service},
    {BenchOp::MenuClick, "menu_click", OpClass::Bench},
    {BenchOp::Noise, "noise", OpClass::Bench},
    {BenchOp::PotTrace, "pot_trace", OpClass::Bench},
    {BenchOp::AdcMode, "adc_mode", OpClass::Bench},
    {BenchOp::PotLog, "pot_log", OpClass::Bench},
}};

constexpr std::array<const char*, kMenuRowCount> kRowNames = {{"slot3", "slot4", "slot6", "slot7", "slot8", "cleanup_eq"}};

// Every entry sits at its own enum index, and every name fits the clip width with room to spare,
// so a clipped over-long name can never equal a real one.
constexpr bool tableIsSound() {
  for (int i = 0; i < kBenchOpCount; ++i) {
    const OpEntry& e = kOps[static_cast<size_t>(i)];
    if (static_cast<int>(e.op) != i || e.name == nullptr) return false;
    if (__builtin_strlen(e.name) + 2 > kOpNameBytes) return false;
  }
  return true;
}
static_assert(tableIsSound(), "kOps must follow the BenchOp enum and keep names short");

}  // namespace

BenchOp benchOp(int index) {
  return index >= 0 && index < kBenchOpCount ? kOps[static_cast<size_t>(index)].op : BenchOp::Count;
}

const char* opName(BenchOp op) {
  const size_t i = static_cast<size_t>(op);
  return i < kOps.size() ? kOps[i].name : "";
}

OpClass opClass(BenchOp op) {
  const size_t i = static_cast<size_t>(op);
  return i < kOps.size() ? kOps[i].cls : OpClass::Bench;
}

bool opFromName(const char* name, BenchOp& out) {
  for (const OpEntry& e : kOps) {
    if (strcmp(name, e.name) == 0) {
      out = e.op;
      return true;
    }
  }
  return false;
}

bool opAllowed(BenchOp op, bool benchBuild) { return benchBuild || opClass(op) != OpClass::Bench; }

bool opTakesSlot(BenchOp op) {
  return op == BenchOp::SlotOff || op == BenchOp::SlotOn || op == BenchOp::SetKnob || op == BenchOp::PotTrace;
}

bool opTakesKnob(BenchOp op) { return op == BenchOp::SetKnob; }

bool opTakesPotKnob(BenchOp op) { return op == BenchOp::PotTrace; }

bool opTakesPreset(BenchOp op) { return op == BenchOp::AdcMode; }

bool opTakesOnOff(BenchOp op) { return op == BenchOp::PotLog; }

int opMinSlot(BenchOp op) { return op == BenchOp::PotTrace ? kVrefintSlot : kMinBenchSlot; }

bool opTakesCycles(BenchOp op) { return op == BenchOp::Burn; }

bool opTakesRow(BenchOp op) { return op == BenchOp::MenuClick; }

const char* menuRowName(MenuRow row) {
  const size_t i = static_cast<size_t>(row);
  return i < kRowNames.size() ? kRowNames[i] : "";
}

bool menuRowFromName(const char* name, MenuRow& out) {
  for (int i = 0; i < kMenuRowCount; ++i) {
    if (strcmp(name, kRowNames[static_cast<size_t>(i)]) == 0) {
      out = static_cast<MenuRow>(i);
      return true;
    }
  }
  return false;
}
