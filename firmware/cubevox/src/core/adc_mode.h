// Oversampling and sample time of the pot ADC (ADC3), and the arithmetic around them. The adc_mode
// bench op picks one of the presets below; the release image runs kAdcDefault.

#pragma once

#include <stdint.h>

// The sample times the pot ADC can take. adcSampleCyclesX2 gives the length in half cycles.
enum class AdcSample : uint8_t { Cycles16_5, Cycles32_5, Cycles64_5, Cycles810_5 };

struct AdcSettings {
  uint16_t ratio;     // conversions summed per read: 1 (oversampling off) or a power of two to 1024
  AdcSample sample;
};

// 256 conversions averaged per read at 64.5 cycles (preset 3), about 1971 us a read.
constexpr AdcSettings kAdcDefault = {256, AdcSample::Cycles64_5};

// The ADC kernel clock after the board's divider, and the cycles one 12-bit conversion takes.
constexpr uint32_t kAdcClockHz = 10000000;
constexpr uint32_t kAdcConvertCyclesX2 = 25;  // 12.5 cycles

// Shortest conversion timeout, in microseconds.
constexpr uint32_t kAdcMinTimeoutUs = 1000;

constexpr uint32_t adcSampleCyclesX2(AdcSample s) {
  return s == AdcSample::Cycles16_5   ? 33u
         : s == AdcSample::Cycles32_5 ? 65u
         : s == AdcSample::Cycles64_5 ? 129u
                                      : 1621u;
}

// Right shift that turns the oversampled sum back onto the 12-bit scale (log2 of the ratio).
constexpr uint8_t adcShiftFor(uint16_t ratio) {
  uint8_t shift = 0;
  while ((1u << (shift + 1)) <= ratio) ++shift;
  return shift;
}

// One read in microseconds, rounded: ratio x (sample + 12.5) cycles at kAdcClockHz.
constexpr uint32_t adcReadTimeUs(const AdcSettings& s) {
  const uint32_t halfCycles = (adcSampleCyclesX2(s.sample) + kAdcConvertCyclesX2) * s.ratio;
  const uint32_t halfCyclesPerUs = 2u * (kAdcClockHz / 1000000u);
  return (halfCycles + halfCyclesPerUs / 2u) / halfCyclesPerUs;
}

// Twice the read time, at least kAdcMinTimeoutUs.
constexpr uint32_t adcTimeoutUs(const AdcSettings& s) {
  return 2u * adcReadTimeUs(s) > kAdcMinTimeoutUs ? 2u * adcReadTimeUs(s) : kAdcMinTimeoutUs;
}

// The adc_mode op's presets, indexed by the op's value.
constexpr int kAdcModeCount = 9;

// Fills `out` with preset `mode`; false when the mode is outside 0 to kAdcModeCount - 1.
bool adcModeSettings(int mode, AdcSettings& out);

// The sample time in cycles as text, e.g. "64.5".
const char* adcSampleText(AdcSample s);
