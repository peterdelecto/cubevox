#include "board/adc_setup.h"

namespace {

void fillInit(ADC_InitTypeDef& init, bool continuous, uint16_t ratio) {
  init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV2;
  init.Resolution = ADC_RESOLUTION_12B;  // kAdcSetupBits
  init.ScanConvMode = ADC_SCAN_DISABLE;
  init.EOCSelection = ADC_EOC_SINGLE_CONV;
  init.LowPowerAutoWait = DISABLE;
  init.ContinuousConvMode = continuous ? ENABLE : DISABLE;
  init.NbrOfConversion = 1;
  init.DiscontinuousConvMode = DISABLE;
  init.ExternalTrigConv = ADC_SOFTWARE_START;
  init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
  init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
  init.LeftBitShift = ADC_LEFTBITSHIFT_NONE;
  init.OversamplingMode = ratio > 1 ? ENABLE : DISABLE;
  if (ratio > 1) {
    // One start runs all `ratio` conversions. The shift values are the ADC_RIGHTBITSHIFT_n constants.
    init.Oversampling.Ratio = ratio;
    init.Oversampling.RightBitShift = static_cast<uint32_t>(adcShiftFor(ratio)) << ADC_CFGR2_OVSS_Pos;
    init.Oversampling.TriggeredMode = ADC_TRIGGEREDMODE_SINGLE_TRIGGER;
    init.Oversampling.OversamplingStopReset = ADC_REGOVERSAMPLING_CONTINUED_MODE;
  }
}

const char* configureChannel(ADC_HandleTypeDef& adc, uint32_t channel, uint32_t sampleTime) {
  ADC_ChannelConfTypeDef ch = {};
  ch.Channel = channel;
  ch.Rank = ADC_REGULAR_RANK_1;
  ch.SamplingTime = sampleTime;
  ch.SingleDiff = ADC_SINGLE_ENDED;
  ch.OffsetNumber = ADC_OFFSET_NONE;
  return HAL_ADC_ConfigChannel(&adc, &ch) == HAL_OK ? nullptr : "channel setup failed";
}

}  // namespace

uint32_t adcHalSampleTime(AdcSample sample) {
  switch (sample) {
    case AdcSample::Cycles16_5: return ADC_SAMPLETIME_16CYCLES_5;
    case AdcSample::Cycles32_5: return ADC_SAMPLETIME_32CYCLES_5;
    case AdcSample::Cycles64_5: return ADC_SAMPLETIME_64CYCLES_5;
    case AdcSample::Cycles810_5: return ADC_SAMPLETIME_810CYCLES_5;
  }
  return ADC_SAMPLETIME_810CYCLES_5;
}

const char* adcSetup(ADC_HandleTypeDef& adc, ADC_TypeDef* instance, uint32_t channel, uint32_t sampleTime,
                     bool continuous) {
  adc = ADC_HandleTypeDef{};
  adc.Instance = instance;
  fillInit(adc.Init, continuous, 1);
  if (HAL_ADC_Init(&adc) != HAL_OK) return "init failed";
  if (HAL_ADCEx_Calibration_Start(&adc, ADC_CALIB_OFFSET_LINEARITY, ADC_SINGLE_ENDED) != HAL_OK) {
    return "calibration failed";
  }
  return configureChannel(adc, channel, sampleTime);
}

#if CUBEVOX_BENCH
const char* adcReconfigure(ADC_HandleTypeDef& adc, uint32_t channel, const AdcSettings& settings) {
  HAL_ADC_Stop(&adc);
  fillInit(adc.Init, adc.Init.ContinuousConvMode == ENABLE, settings.ratio);
  if (HAL_ADC_Init(&adc) != HAL_OK) return "init failed";
  return configureChannel(adc, channel, adcHalSampleTime(settings.sample));
}
#endif

const char* adcSetup(ADC_HandleTypeDef& adc, ADC_TypeDef* instance, uint32_t channel, const AdcSettings& settings,
                     bool continuous) {
  const char* error = adcSetup(adc, instance, channel, adcHalSampleTime(settings.sample), continuous);
  if (error != nullptr || settings.ratio <= 1) return error;
  fillInit(adc.Init, continuous, settings.ratio);
  return HAL_ADC_Init(&adc) == HAL_OK ? nullptr : "oversampling setup failed";
}
