#include "core/chain_params.h"

#include "core/registry.h"

namespace {

// Input gate THRESHOLD until composeSnapshot applies the card's knobs; the middle of its range.
constexpr float kInputGateThresholdDb = 0.5f * (cv::kInputGateThresholdMinDb + cv::kInputGateThresholdMaxDb);

}  // namespace

ChainParams::ChainParams() {
  inputGate.on = true;
  inputGate.thresholdDb = kInputGateThresholdDb;
  inputGate.tuning = cv::inputGateTuning();
  feedbackTame.on = false;
  pitchCards.autotune.on = false;
  pitchCards.pitchShift.on = false;
  pitchCards.pitchShift.mix = cv::kPitchShiftDefaultMix;  // until composeSnapshot reads its pot
  pitchCards.formant.on = false;
  mob.on = false;
  deepthroat.on = false;
  unison.on = false;
  slapback.on = false;
  distortion.on = false;
  lofi.on = false;
  chatter.on = false;
  reverb.on = false;
  applyPlacement(Card::ReverbSpring, *this);
  eq.on = true;
}
