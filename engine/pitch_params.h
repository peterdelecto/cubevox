#pragma once

#include "engine/autotune.h"
#include "engine/formant_params.h"
#include "engine/pitch_shift.h"

// The three pitch cards' settings. Each card's engine (AutotuneFx, PitchShiftFx, FormantFx) takes its own
// member, and the chain carries the three together because the registry and the panel mapping set them
// by card.

namespace cv {

struct PitchCardParams {
  AutotuneParams autotune;
  PitchShiftParams pitchShift;
  FormantParams formant;
};

}  // namespace cv
