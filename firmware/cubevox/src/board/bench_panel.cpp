#include "board/bench_panel.h"

#if CUBEVOX_BENCH

#include <Arduino.h>

#include "board/audio.h"
#include "board/controls.h"
#include "board/serial_link.h"
#include "board/slots.h"
#include "core/loop_policy.h"
#include "core/panel_test.h"

namespace {

PanelTest gPanel;
bool gPanelOn = false;
bool gOledPattern = false;
bool gOledDrawn = false;
CanvasHandoff gHandoff;
bool gMuteHeld = false;
bool gJackForced = false;
InputJack gJackForce = InputJack::Mic;
InputJack gJackEffective = InputJack::Mic;

void printTwoDigits(int n) {
  if (n < 10) serialOut().print('0');
  serialOut().print(n);
}

// "pot NN slot S A|B", slots numbered 1..8 as on the panel.
void printPotId(int channel) {
  const PotOwner owner = potOwner(channel);
  serialOut().print("pot ");
  printTwoDigits(potNumber(channel));
  serialOut().print(" slot ");
  serialOut().print(owner.slot + 1);
  serialOut().print(owner.knobB ? " B " : " A ");
}

void printToggle(int slot, bool on) {
  serialOut().print("toggle slot ");
  serialOut().print(slot + 1);
  serialOut().println(on ? " on" : " off");
}

void panelSummary() {
  serialOut().print("[panel] pots ");
  serialOut().print(gPanel.potsDone());
  serialOut().print('/');
  serialOut().print(kPanelTestPots);
  serialOut().print(" todo");
  for (int i = 0; i < kPanelTestPots; ++i) {
    if (gPanel.potDone(i)) continue;
    serialOut().print(' ');
    printTwoDigits(potNumber(i));
  }
  serialOut().print("; toggles ");
  serialOut().print(gPanel.togglesDone());
  serialOut().print('/');
  serialOut().print(kPanelTestToggles);
  serialOut().print(" todo");
  for (int i = 0; i < kPanelTestToggles; ++i) {
    if (gPanel.toggleDone(i)) continue;
    serialOut().print(' ');
    serialOut().print(i + 1);
  }
  serialOut().println();
}

void panelDump() {
  for (int ch = 0; ch < kPotCount; ++ch) {
    serialOut().print("[panel] raw ");
    printPotId(ch);
    serialOut().println(controlsRawPot(ch), 2);
  }
  for (int s = 0; s < kSlotCount; ++s) {
    serialOut().print("[panel] raw ");
    printToggle(s, controlsToggleOn(s));
  }
}

void printNoisePot(int channel) {
  const noise::PotStats s = controlsTakePotNoise(channel);
  serialOut().print("[noise] ");
  printPotId(channel);
  serialOut().print("n ");
  serialOut().print(s.reads);
  serialOut().print(" min ");
  serialOut().print(s.min, 1);
  serialOut().print(" max ");
  serialOut().print(s.max, 1);
  serialOut().print(" mean ");
  serialOut().print(s.mean, 1);
  serialOut().print(" rms ");
  serialOut().print(s.rms, 2);
  serialOut().println(" lsb");
}

void printNoiseInput() {
  const noise::InputStats s = audioTakeInputNoise();
  serialOut().print("[noise] input peak ");
  serialOut().print(s.peakDbfs, 1);
  serialOut().print(" dBFS rms ");
  serialOut().print(s.rmsDbfs, 1);
  serialOut().print(" dBFS blocks ");
  serialOut().print(s.blocks);
  serialOut().print(' ');
  serialOut().print(s.seconds, 2);
  serialOut().print(" s clipped ");
  serialOut().println(s.clipped ? "yes" : "no");
}

constexpr int kTraceLineValues = 32;
constexpr uint32_t kTraceFlushMs = 200;  // one line's wait for the port; a host that is slower gets the dump cut

uint16_t gTrace[kTraceReads];

// True when the line went out. Each line is flushed before the next is queued, so the 16 kB queue
// never fills and no line is dropped.
bool printTraceRow(int first) {
  serialOut().print("[trace]");
  for (int i = first; i < first + kTraceLineValues; ++i) {
    serialOut().print(' ');
    serialOut().print(gTrace[i]);
  }
  serialOut().println();
  return serialFlush(kTraceFlushMs);
}

void printTrace(int muxChannel, uint32_t us) {
  serialOut().print("[trace] ");
  if (muxChannel == kTraceVrefint) {
    serialOut().print("vrefint ");
  } else {
    printPotId(muxChannel);
  }
  serialOut().print("n ");
  serialOut().print(kTraceReads);
  serialOut().print(" us ");
  serialOut().println(us);
  for (int first = 0; first < kTraceReads; first += kTraceLineValues) {
    if (printTraceRow(first)) continue;
    serialOut().println("[trace] cut: the host did not read the dump");
    return;
  }
  serialOut().println("[trace] end");
}

void panelEnd() {
  gOledPattern = false;
  gMuteHeld = false;
  gJackForced = false;
}

void togglePanelTest() {
  gPanelOn = !gPanelOn;
  if (gPanelOn) {
    gPanel.reset();
    serialOut().println("[panel] test on (panel_dump, panel_summary, panel_jack, panel_mute, panel_oled, panel_test off)");
    return;
  }
  panelEnd();
  panelSummary();
  serialOut().println("[panel] test off");
}

// The ops below only act while the test is on.
bool requirePanelTest() {
  if (!gPanelOn) serialOut().println("[panel] start the test first with panel_test");
  return gPanelOn;
}

void stepRelay() {
  gJackForced = true;
  gJackForce = gJackEffective == InputJack::Mic ? InputJack::Line : InputJack::Mic;
  serialOut().println(gJackForce == InputJack::Line ? "[panel] K103 to LINE (PAD_EN high)"
                                                : "[panel] K103 to MIC (PAD_EN low)");
}

void toggleMute() {
  gMuteHeld = !gMuteHeld;
  serialOut().println(gMuteHeld ? "[panel] mute held (XSMT low, then K102 opens)"
                           : "[panel] mute released (K102 closes, then XSMT high)");
}

void showOledPattern() {
  gOledPattern = true;
  gOledDrawn = false;
  serialOut().println("[panel] OLED pattern up until panel_test");
}

}  // namespace

void benchNoiseRun() {
  for (int ch = 0; ch < kPotCount; ++ch) printNoisePot(ch);
  printNoiseInput();
}

const char* benchPotTraceRun(const BenchArgs& args) {
  int channel = kTraceVrefint;
  if (args.slot != kVrefintSlot) {
    const Slot& def = kSlots[args.slot - kMinBenchSlot];
    channel = args.knob == kMinBenchKnob ? def.muxChannelA : def.muxChannelB;
  }
  uint32_t us = 0;
  const char* error = controlsTrace(channel, gTrace, us);
  if (error != nullptr) return error;
  printTrace(channel, us);
  return nullptr;
}

const char* benchAdcModeRun(const BenchArgs& args) {
  AdcSettings settings = kAdcDefault;
  if (!adcModeSettings(args.value, settings)) return "adc_mode value out of range";
  const char* error = controlsSetAdc(settings);
  if (error != nullptr) return error;
  serialOut().print("[adc] mode ");
  serialOut().print(args.value);
  serialOut().print(": oversample ");
  serialOut().print(settings.ratio);
  serialOut().print(", shift ");
  serialOut().print(adcShiftFor(settings.ratio));
  serialOut().print(", sample ");
  serialOut().print(adcSampleText(settings.sample));
  serialOut().print(" cycles, about ");
  serialOut().print(adcReadTimeUs(settings));
  serialOut().println(" us a read");
  return nullptr;
}

void benchPotLogRun(const BenchArgs& args) {
  const bool on = args.value != 0;
  if (on == controlsPotLogOn()) return;
  const PotLogTotals totals = controlsSetPotLog(on);
  if (on) {
    serialOut().print("[pots] log on, ");
    serialOut().print(totals.readUs);
    serialOut().println(" us a read, pots 01..16, raw counts of 4096, columns round us v01..v16");
    return;
  }
  serialOut().print("[pots] log off, ");
  serialOut().print(totals.rounds);
  serialOut().print(" rounds, ");
  serialOut().print(totals.dropped);
  serialOut().println(" lines dropped");
}

const char* benchPanelRun(BenchOp op) {
  if (op == BenchOp::PanelTest) {
    togglePanelTest();
    return nullptr;
  }
  if (op == BenchOp::PanelDump) {
    panelDump();
    return nullptr;
  }
  if (!requirePanelTest()) return "panel test is off";
  switch (op) {
    case BenchOp::PanelSummary: panelSummary(); break;
    case BenchOp::PanelJack: stepRelay(); break;
    case BenchOp::PanelMute: toggleMute(); break;
    case BenchOp::PanelOled: showOledPattern(); break;
    default: return "op not handled";
  }
  return nullptr;
}

void benchPanelPoll(uint32_t nowMs) {
  if (!gPanelOn || !controlsSeeded()) return;
  for (int ch = 0; ch < kPotCount; ++ch) {
    const float v = controlsRawPot(ch);
    if (!gPanel.updatePot(ch, v, nowMs)) continue;
    serialOut().print("[panel] ");
    printPotId(ch);
    serialOut().println(v, 2);
  }
  for (int s = 0; s < kSlotCount; ++s) {
    const bool on = controlsToggleOn(s);
    if (gPanel.updateToggle(s, on)) {
      serialOut().print("[panel] ");
      printToggle(s, on);
    }
  }
}

InputJack benchJack(InputJack requested) {
  gJackEffective = gJackForced ? gJackForce : requested;
  return gJackEffective;
}

bool benchMuteHeld() { return gMuteHeld; }

BenchPattern benchPanelPattern(Canvas& canvas) {
  if (gHandoff.update(gOledPattern)) return BenchPattern::Ended;
  if (!gOledPattern) return BenchPattern::Off;
  if (!gOledDrawn) {
    drawPanelTestPattern(canvas);
    gOledDrawn = true;
  }
  return BenchPattern::Up;
}

#endif
