// One ADC brought up for the firmware's own use. The core's analogRead is never called: each call
// re-initialises its ADC and then resets ADC1 and ADC2 together, which would silence the
// power-fail watch on ADC1.

#pragma once

#include <Arduino.h>

#include "board/build_kind.h"
#include "core/adc_mode.h"

// The resolution adcSetup sets (ADC_RESOLUTION_12B).
constexpr int kAdcSetupBits = 12;
constexpr uint32_t kAdcSetupFullScale = (1u << kAdcSetupBits) - 1u;

// Sets up `instance` with one regular channel on software start, 12-bit, the newest result in DR,
// and runs the offset and linearity calibration. The clock is the 40 MHz PLL2 kernel clock
// (board/sysclock) divided by 2, which rev V silicon halves again inside the ADC. `continuous`
// converts without pause once started. Returns null on success, else the step that failed.
const char* adcSetup(ADC_HandleTypeDef& adc, ADC_TypeDef* instance, uint32_t channel, uint32_t sampleTime,
                     bool continuous);

// The same with the sample time and hardware oversampling taken from `settings`. The oversampled sum
// is shifted right by log2(ratio), so a result stays 0..kAdcSetupFullScale.
const char* adcSetup(ADC_HandleTypeDef& adc, ADC_TypeDef* instance, uint32_t channel, const AdcSettings& settings,
                     bool continuous);

// The HAL constant for a sample time.
uint32_t adcHalSampleTime(AdcSample sample);

#if CUBEVOX_BENCH
// Stops `adc`, applies `settings` to its oversampler and to `channel`'s sample time, and leaves it
// stopped for the next start. The calibration is not repeated because the ADC stays powered and
// the HAL only disables it.
const char* adcReconfigure(ADC_HandleTypeDef& adc, uint32_t channel, const AdcSettings& settings);
#endif
