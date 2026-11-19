#include "core/adc_mode.h"

#include <stddef.h>

#include <array>

namespace {

constexpr std::array<AdcSettings, kAdcModeCount> kModes = {{
    {1, AdcSample::Cycles810_5},
    {16, AdcSample::Cycles810_5},
    {64, AdcSample::Cycles64_5},
    {256, AdcSample::Cycles64_5},
    {256, AdcSample::Cycles16_5},
    {1024, AdcSample::Cycles16_5},
    {64, AdcSample::Cycles810_5},
    {64, AdcSample::Cycles32_5},
    {128, AdcSample::Cycles32_5},
}};

static_assert(kModes[3].ratio == kAdcDefault.ratio && kModes[3].sample == kAdcDefault.sample,
              "mode 3 is the release default");

}  // namespace

bool adcModeSettings(int mode, AdcSettings& out) {
  if (mode < 0 || mode >= kAdcModeCount) return false;
  out = kModes[static_cast<size_t>(mode)];
  return true;
}

const char* adcSampleText(AdcSample s) {
  switch (s) {
    case AdcSample::Cycles16_5: return "16.5";
    case AdcSample::Cycles32_5: return "32.5";
    case AdcSample::Cycles64_5: return "64.5";
    case AdcSample::Cycles810_5: return "810.5";
  }
  return "";
}
