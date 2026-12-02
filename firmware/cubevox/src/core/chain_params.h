// Everything the audio block needs from the panel and menu. Built by the main loop,
// published whole to the audio interrupt (see audioPublish).

#pragma once

#include "engine/chatter.h"
#include "engine/mob.h"
#include "engine/distortion.h"
#include "engine/feedback_tame.h"
#include "engine/formant_follower.h"
#include "engine/gate.h"
#include "engine/deepthroat.h"
#include "engine/lofi.h"
#include "engine/pitch_params.h"
#include "engine/polish.h"
#include "engine/reverb.h"
#include "engine/slapback.h"
#include "engine/unison.h"

struct ChainParams {
  cv::GateParams inputGate;
  cv::PitchCardParams pitchCards;  // Autotune, Pitch Shift and the Formant Shift card (pitchCards.formant)
  cv::FormantFollowerParams follower;  // placing Apraxia hands pitchCards.formant's SHIFT to its envelope
  cv::MobParams mob;
  cv::UnisonParams unison;
  cv::SlapbackParams slapback;
  cv::DistortionParams distortion;
  cv::DeepthroatParams deepthroat;
  cv::FeedbackTameParams feedbackTame;
  cv::LofiParams lofi;
  cv::ChatterParams chatter;  // keyFromGate is set by placing the Input gate; runChatter passes the gate's state
  cv::ReverbParams reverb;
  cv::PolishParams eq;  // CLEANUP EQ: its front half runs ahead of slot 1, its back half after the last slot

  ChainParams();
};
