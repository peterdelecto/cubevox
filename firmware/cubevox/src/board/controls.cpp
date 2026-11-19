#include "board/controls.h"

#include <array>

#include "board/adc_setup.h"
#include "board/fault.h"
#include "board/pins.h"
#include "board/serial_link.h"
#include "board/slots.h"
#include "core/debounce.h"
#include "core/knob_filter.h"
#include "core/noise_tally.h"
#include "core/pot_log.h"
#include "core/registry.h"
#include "core/timing.h"

namespace {

constexpr float kAdcFull = static_cast<float>(kAdcSetupFullScale);
#if CUBEVOX_BENCH
constexpr double kAdcTwelveBitScale = 4096.0 / (static_cast<double>(kAdcSetupFullScale) + 1.0);  // 1.0 at 12 bits
#endif
constexpr bool kToggleOnWhenLow = true;  // throw-to-GND position engages the effect

// The 100 R / 1 nF at the ADC pin and the mux source impedance need at least 0.5 ms after a
// select change before the sample.
constexpr uint32_t kMuxSettleUs = 500;
// U107 holds 3V3A off for up to 1030 ms after power-on; a high select before that pushes
// ~20 mA through U101's input clamp into the dead rail. Selects stay low until this passes.
constexpr uint32_t kMuxSelectHoldMs = 1100;

// The pot ADC runs kAdcDefault (core/adc_mode.h): 256 conversions averaged per read at 64.5 cycles
// each, about 1971 us a read at the 10 MHz ADC clock, which averages out the noise on VREF+. A
// 16-pot round takes about 40 ms. A conversion still running after gConversionTimeoutUs is dropped.
AdcSettings gAdcSettings = kAdcDefault;
uint32_t gConversionTimeoutUs = adcTimeoutUs(kAdcDefault);
constexpr uint32_t kDropReportMs = 1000;  // at most one dropped-sample line this often

constexpr int kMuxSelectBits = 4;
constexpr std::array<uint32_t, kMuxSelectBits> kMuxSelectPins = {pins::kMuxS0, pins::kMuxS1, pins::kMuxS2,
                                                                 pins::kMuxS3};
static_assert(kPotCount <= (1 << kMuxSelectBits), "the mux select pins must address every pot");

ADC_HandleTypeDef gAdc;  // ADC3; ADC1 belongs to board/power_sense
const char* gAdcError = "not set up";  // the ADC3 step that failed; null once it runs
uint32_t gDropped = 0;
Every gDropReport{kDropReportMs};

KnobBank gKnobs;
std::array<DebouncedInput, kSlotCount> gToggles;
bool gToggleChanged = false;
ToggleFlip gFlip;  // the last debounced flip not yet taken; slot -1 for none
#if CUBEVOX_BENCH
std::array<float, kPotCount> gRaw;  // last unfiltered read per mux channel
std::array<noise::PotTally, kPotCount> gNoise;  // raw ADC reads per mux channel since the last take

// pot_log. gPotRound holds this round's raw counts by pot number minus one (potNumber(), the
// silkscreen POT01..POT16), not by mux channel. The scan visits mux channels 0..15 in order, so a
// round starts with channel 0 and ends with channel kPotCount - 1.
bool gPotLogOn = false;
bool gPotRoundOpen = false;  // the round began at channel 0 after the log went on
std::array<int16_t, kPotCount> gPotRound;
PotLogTotals gPotLogTotals;
#endif

// One pot's turn: select its mux channel, start the conversion once the mux has settled, read it.
enum class Scan : uint8_t { Select, Convert, Read };
Scan gScan = Scan::Select;
bool gMuxReady = false;  // kMuxSelectHoldMs has passed since power-on
uint8_t gScanChannel = 0;
uint32_t gStepAtUs = 0;

#if CUBEVOX_BENCH
// Queues the finished round as one line. A line the serial queue cannot take is dropped whole and
// counted; the round number still advances, so the host sees the gap.
void emitPotRound() {
  char line[potlog::kMaxLineBytes];
  const size_t n = potlog::formatLine(line, sizeof line, gPotLogTotals.rounds, micros(), gPotRound);
  const uint32_t droppedBefore = serialDropped();
  serialOut().write(reinterpret_cast<const uint8_t*>(line), n);
  if (serialDropped() != droppedBefore) ++gPotLogTotals.dropped;
  ++gPotLogTotals.rounds;
  gPotRoundOpen = false;
}

// Stores the read (or kDroppedRead) of the scan's current channel; the round's last channel emits.
void logPotRead(int16_t counts) {
  if (!gPotLogOn) return;
  if (gScanChannel == 0) {
    gPotRound.fill(potlog::kDroppedRead);
    gPotRoundOpen = true;
  }
  const int pot = potNumber(gScanChannel);
  if (!gPotRoundOpen || pot < 1) return;
  gPotRound[static_cast<size_t>(pot - 1)] = counts;
  if (gScanChannel == kPotCount - 1) emitPotRound();
}
#else
inline void logPotRead(int16_t) {}
#endif

void selectChannel(uint8_t channel) {
  for (int bit = 0; bit < kMuxSelectBits; ++bit) digitalWrite(kMuxSelectPins[bit], (channel >> bit) & 1);
}

void nextChannel() {
  gScanChannel = (gScanChannel + 1) % kPotCount;
  gScan = Scan::Select;
}

// A failed conversion skips its pot for this round rather than reading as a knob at its stop. The
// stop leaves ADC3 ready for the next start.
void dropSample(uint32_t nowMs, const char* why) {
  HAL_ADC_Stop(&gAdc);
  ++gDropped;
  if (gDropReport.due(nowMs)) {
    serialOut().print("[WARN] pots: ADC3 conversion ");
    serialOut().print(why);
    serialOut().print(" on mux channel ");
    serialOut().print(gScanChannel);
    serialOut().print(", sample dropped, ");
    serialOut().print(gDropped);
    serialOut().println(" since boot");
  }
  logPotRead(potlog::kDroppedRead);
  nextChannel();
}

void startConversion(uint32_t nowMs) {
  if (micros() - gStepAtUs < kMuxSettleUs) return;
  if (HAL_ADC_Start(&gAdc) != HAL_OK) {
    dropSample(nowMs, "would not start");
    return;
  }
  gStepAtUs = micros();
  gScan = Scan::Read;
}

void readConversion(uint32_t nowMs) {
  if (!__HAL_ADC_GET_FLAG(&gAdc, ADC_FLAG_EOC)) {
    if (micros() - gStepAtUs >= gConversionTimeoutUs) dropSample(nowMs, "timed out");
    return;
  }
  const uint32_t counts = HAL_ADC_GetValue(&gAdc);
  const float position = knobPosition(static_cast<float>(counts) / kAdcFull);
#if CUBEVOX_BENCH
  gRaw[gScanChannel] = position;
  gNoise[gScanChannel].add(counts);
#endif
  logPotRead(static_cast<int16_t>(counts));
  const PotOwner owner = potOwner(gScanChannel);
  gKnobs.update(gScanChannel, position, LastMoved{owner.slot, owner.knobB}, nowMs);
  nextChannel();
}

void scanMux(uint32_t nowMs) {
  // Selects stay low until 3V3A is up. The latch keeps a millis() wrap from re-arming the wait.
  if (!gMuxReady) gMuxReady = nowMs >= kMuxSelectHoldMs;
  if (!gMuxReady || gAdcError != nullptr) return;
  switch (gScan) {
    case Scan::Select:
      selectChannel(gScanChannel);
      gStepAtUs = micros();
      gScan = Scan::Convert;
      break;
    case Scan::Convert: startConversion(nowMs); break;
    case Scan::Read: readConversion(nowMs); break;
  }
}

bool readToggleOn(int slot) {
  const bool low = digitalRead(kSlots[slot].togglePin) == LOW;
  return low == kToggleOnWhenLow;
}

void scanToggles(uint32_t nowMs) {
  for (int s = 0; s < kSlotCount; ++s) {
    if (!gToggles[s].update(readToggleOn(s), nowMs, kSwitchDebounceMs)) continue;
    gToggleChanged = true;
    gFlip = ToggleFlip{static_cast<int8_t>(s), gToggles[s].level()};
  }
}

// Step count of every pot under `layout`; 0 for a continuous knob or a channel no slot uses.
std::array<int, kPotCount> stepCounts(const Layout& layout) {
  std::array<int, kPotCount> steps{};
  for (int pot = 0; pot < kPotCount; ++pot) {
    const PotOwner owner = potOwner(pot);
    if (owner.slot >= 0) steps[pot] = knobSteps(layout.card[owner.slot], owner.knobB ? 1 : 0);
  }
  return steps;
}

}  // namespace

void controlsInit(bool warmStart) {
  // A warm reset never dropped 3V3A, so the mux scan has no rail to wait for.
  gMuxReady = warmStart;
  for (uint32_t pin : kMuxSelectPins) {
    digitalWrite(pin, LOW);
    pinMode(pin, OUTPUT);
    LL_GPIO_SetPinSpeed(pins::portOf(pin), pins::maskOf(pin), LL_GPIO_SPEED_FREQ_LOW);
  }
  pinMode(pins::kPotMuxOut, INPUT_ANALOG);
  gAdcError = adcSetup(gAdc, ADC3, pins::kPotMuxAdcChannel, gAdcSettings, false);
  for (int s = 0; s < kSlotCount; ++s) {
    pinMode(kSlots[s].togglePin, INPUT);  // pull-up is on the board
    gToggles[s].reset(readToggleOn(s));
  }
}

void controlsReport(Print& out) {
  if (gAdcError != nullptr) {
    out.print("[ERROR] pots: ADC3 ");
    out.print(gAdcError);
    out.println(", the panel stays unread and the output muted");
    return;
  }
  out.print("[boot] pots: ADC3, ");
  out.print(gDropped);
  out.println(" samples dropped");
}

void controlsPoll(uint32_t nowMs, const Layout& layout) {
  gKnobs.setSteps(stepCounts(layout));
  scanMux(nowMs);
  scanToggles(nowMs);
}

bool controlsSeeded() { return gKnobs.seeded(); }

bool controlsTakeChanged() {
  const bool changed = gKnobs.takeChanged() || gToggleChanged;
  gToggleChanged = false;
  return changed;
}

bool controlsTakeTouch(LastMoved& out) { return gKnobs.takeTouch(out); }

bool controlsTakeToggle(ToggleFlip& out) {
  if (gFlip.slot < 0) return false;
  out = gFlip;
  gFlip = ToggleFlip{};
  return true;
}

#if CUBEVOX_BENCH
float controlsRawPot(int muxChannel) { return gRaw[muxChannel]; }

noise::PotStats controlsTakePotNoise(int muxChannel) {
  noise::PotTally& tally = gNoise[muxChannel];
  const noise::PotStats out = tally.stats(kAdcTwelveBitScale);
  tally = noise::PotTally{};
  return out;
}

namespace {

// Points ADC3's one regular rank at `channel` with the active sample time. The ADC is disabled
// (HAL_ADC_Stop), which the HAL needs before it opens the VREFINT path.
bool configureChannel(uint32_t channel) {
  ADC_ChannelConfTypeDef ch = {};
  ch.Channel = channel;
  ch.Rank = ADC_REGULAR_RANK_1;
  ch.SamplingTime = adcHalSampleTime(gAdcSettings.sample);
  ch.SingleDiff = ADC_SINGLE_ENDED;
  ch.OffsetNumber = ADC_OFFSET_NONE;
  return HAL_ADC_ConfigChannel(&gAdc, &ch) == HAL_OK;
}

// One start-and-wait conversion into `out`; false when it will not start or times out.
bool convertOnce(uint16_t& out) {
  if (HAL_ADC_Start(&gAdc) != HAL_OK) return false;
  const uint32_t startUs = micros();
  while (!__HAL_ADC_GET_FLAG(&gAdc, ADC_FLAG_EOC)) {
    if (micros() - startUs >= gConversionTimeoutUs) return false;
  }
  out = static_cast<uint16_t>(HAL_ADC_GetValue(&gAdc));
  return true;
}

// A slow adc_mode preset stretches the burst past the watchdog period, so the burst kicks it.
constexpr int kTraceKickEvery = 16;

bool traceBurst(uint16_t* out, uint32_t& us) {
  const uint32_t beginUs = micros();
  bool ok = true;
  for (int i = 0; ok && i < kTraceReads; ++i) {
    ok = convertOnce(out[i]);
    if (i % kTraceKickEvery == 0) faultWatchdogKick();
  }
  us = micros() - beginUs;
  return ok;
}

}  // namespace

const char* controlsTrace(int muxChannel, uint16_t* out, uint32_t& us) {
  if (gAdcError != nullptr) return "ADC3 is not set up";
  const bool vrefint = muxChannel == kTraceVrefint;
  HAL_ADC_Stop(&gAdc);  // drops a pot conversion in flight and disables the ADC
  if (!configureChannel(vrefint ? ADC_CHANNEL_VREFINT : pins::kPotMuxAdcChannel)) {
    configureChannel(pins::kPotMuxAdcChannel);
    gScan = Scan::Select;
    return "ADC3 channel setup failed";
  }
  if (!vrefint) selectChannel(static_cast<uint8_t>(muxChannel));
  delayMicroseconds(kMuxSettleUs);
  const bool ok = traceBurst(out, us);
  HAL_ADC_Stop(&gAdc);
  if (vrefint) LL_ADC_SetCommonPathInternalCh(__LL_ADC_COMMON_INSTANCE(ADC3), LL_ADC_PATH_INTERNAL_NONE);
  const bool restored = configureChannel(pins::kPotMuxAdcChannel);
  gScan = Scan::Select;  // the scan takes its next step with a fresh select and settle
  if (!restored) return "ADC3 channel restore failed";
  return ok ? nullptr : "ADC3 conversion failed";
}

const char* controlsSetAdc(const AdcSettings& settings) {
  if (gAdcError != nullptr) return "ADC3 is not set up";
  // A read in flight finishes before the stop, so the stop never cuts a conversion.
  if (gScan == Scan::Read) {
    const uint32_t startUs = micros();
    while (!__HAL_ADC_GET_FLAG(&gAdc, ADC_FLAG_EOC) && micros() - startUs < gConversionTimeoutUs) {
    }
  }
  gAdcSettings = settings;
  gConversionTimeoutUs = adcTimeoutUs(settings);
  gScan = Scan::Select;  // the next read is a fresh select, settle and conversion
  gAdcError = adcReconfigure(gAdc, pins::kPotMuxAdcChannel, settings);
  return gAdcError;
}

PotLogTotals controlsSetPotLog(bool on) {
  if (on) {
    gPotLogTotals = PotLogTotals{};
    gPotLogTotals.readUs = adcReadTimeUs(gAdcSettings);
    gPotRoundOpen = false;  // the first line is the first round that starts after this call
  }
  gPotLogOn = on;
  return gPotLogTotals;
}

bool controlsPotLogOn() { return gPotLogOn; }

bool controlsToggleOn(int slot) { return gToggles[slot].level(); }
#endif

PanelReading controlsReading() {
  PanelReading r;
  for (int s = 0; s < kSlotCount; ++s) {
    const std::array<int, kKnobsPerCard> pots = {kSlots[s].muxChannelA, kSlots[s].muxChannelB};
    for (int k = 0; k < kKnobsPerCard; ++k) r.knob[s][k] = gKnobs.value(pots[k]);
    r.toggle[s] = gToggles[s].level();
  }
  r.lastMoved = gKnobs.lastMoved();
  return r;
}
