// Checks the pot ADC presets behind the adc_mode bench op: the table, the shift for a ratio, and the
// read time and timeout arithmetic.

#include "support.h"

#include <cstdint>
#include <cstring>

#include "core/adc_mode.h"

namespace {

struct Row {
  uint16_t ratio;
  uint8_t shift;
  const char* sample;
  uint32_t readUs;
};

// The preset table as the lever documents it, with the read time of each.
constexpr Row kExpected[kAdcModeCount] = {
    {1, 0, "810.5", 82},   {16, 4, "810.5", 1317}, {64, 6, "64.5", 493},   {256, 8, "64.5", 1971},
    {256, 8, "16.5", 742}, {1024, 10, "16.5", 2970}, {64, 6, "810.5", 5267}, {64, 6, "32.5", 288},
    {128, 7, "32.5", 576},
};

void checkTable() {
  for (int m = 0; m < kAdcModeCount; ++m) {
    AdcSettings s = kAdcDefault;
    const Row& e = kExpected[m];
    check(adcModeSettings(m, s), "adc: every preset resolves");
    check(s.ratio == e.ratio && std::strcmp(adcSampleText(s.sample), e.sample) == 0, "adc: preset ratio and sample time");
    check(adcShiftFor(s.ratio) == e.shift, "adc: shift is log2 of the ratio");
    check(adcReadTimeUs(s) == e.readUs, "adc: read time of the preset");
    check((1u << adcShiftFor(s.ratio)) == s.ratio, "adc: shift divides the sum back to one 12-bit read");
  }
  AdcSettings none = kAdcDefault;
  check(!adcModeSettings(-1, none) && !adcModeSettings(kAdcModeCount, none), "adc: modes outside the table are refused");
}

void checkDefault() {
  AdcSettings zero{};
  check(adcModeSettings(0, zero) && zero.ratio == kAdcDefault.ratio && zero.sample == kAdcDefault.sample,
        "adc: mode 0 is the release default");
  check(kAdcDefault.ratio == 1 && adcSampleCyclesX2(kAdcDefault.sample) == 1621, "adc: the default is no oversampling at 810.5 cycles");
  check(adcTimeoutUs(kAdcDefault) == 1000, "adc: the default timeout is today's 1000 us");
}

void checkTimeout() {
  check(adcTimeoutUs({256, AdcSample::Cycles64_5}) == 2u * 1971u, "adc: a long read gets twice its time");
  check(adcTimeoutUs({1, AdcSample::Cycles16_5}) == 1000, "adc: a short read keeps the 1000 us floor");
  check(adcTimeoutUs({64, AdcSample::Cycles810_5}) == 2u * 5267u, "adc: the slowest preset scales");
}

}  // namespace

void checkAdcMode() {
  checkTable();
  checkDefault();
  checkTimeout();
}
