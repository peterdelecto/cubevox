#include "core/knob_filter.h"

#include <math.h>

namespace {

// One-pole step per update. The pot scan gives one read per pot about every 40 ms, so 0.7 is a
// time constant of about 33 ms.
constexpr float kSmoothing = 0.7f;

// A resting value this close to an end is the end.
float snapToEnds(float v) {
  if (v < kKnobEndSnap) return 0.0f;
  if (v > 1.0f - kKnobEndSnap) return 1.0f;
  return v;
}

}  // namespace

float knobPosition(float adcFraction) {
  const float n = (adcFraction - kKnobEndMargin) / (1.0f - 2.0f * kKnobEndMargin);
  if (!(n > 0.0f)) return 0.0f;  // also catches NaN
  return n > 1.0f ? 1.0f : n;
}

int steppedPosition(float norm, int positions, int current, float hysteresis) {
  if (positions <= 0) return 0;
  if (!(norm > 0.0f)) norm = 0.0f;  // also catches NaN
  if (norm > 1.0f) norm = 1.0f;

  const float band = 1.0f / static_cast<float>(positions);
  int pos = static_cast<int>(norm * static_cast<float>(positions));
  if (pos >= positions) pos = positions - 1;
  if (pos == current) return current;

  const float lo = static_cast<float>(current) * band - hysteresis * band;
  const float hi = static_cast<float>(current + 1) * band + hysteresis * band;
  return (norm >= lo && norm <= hi) ? current : pos;
}

// The knob is taken as resting where it is, so its value starts at the end it sits near.
void KnobFilter::reseed(int steps) {
  stepsSeeded_ = steps;
  rest_ = smoothed_;
  reported_ = snapToEnds(smoothed_);
  step_ = steps > 0 ? steppedPosition(reported_, steps, 0, 0.0f) : 0;
  tracking_ = false;
  restReads_ = 0;
}

KnobEvent KnobFilter::restep(int steps) {
  if (!seeded_ || steps == stepsSeeded_) return KnobEvent::None;
  reseed(steps);
  return KnobEvent::Reseeded;
}

void KnobFilter::restartRest(float norm, uint32_t nowMs) {
  restAnchor_ = norm;
  restSum_ = norm;
  restReads_ = 1;
  restSinceMs_ = nowMs;
}

// Ends the touch with the mean of the resting reads, which the one-pole would only approach. The
// mean is where the knob rests. A continuous knob reports it snapped to an end, and a stepped knob
// takes the step under it.
KnobEvent KnobFilter::settle(int steps) {
  tracking_ = false;
  smoothed_ = restSum_ / static_cast<float>(restReads_);
  rest_ = smoothed_;
  restReads_ = 0;
  if (steps > 0) {
    const int next = steppedPosition(smoothed_, steps, step_);
    if (next == step_) return KnobEvent::None;
    step_ = next;
    return KnobEvent::Moved;
  }
  const float value = snapToEnds(smoothed_);
  if (value == reported_) return KnobEvent::None;
  reported_ = value;
  return KnobEvent::Moved;
}

// Reports where the smoothed value has taken the knob during a touch.
KnobEvent KnobFilter::follow(int steps) {
  if (steps > 0) {
    const int next = steppedPosition(smoothed_, steps, step_);
    if (next == step_) return KnobEvent::None;
    step_ = next;
    return KnobEvent::Moved;
  }
  if (smoothed_ == reported_) return KnobEvent::None;
  reported_ = smoothed_;
  return KnobEvent::Moved;
}

// Opens a touch when the smoothed value has left where the knob rests by more than the threshold.
bool KnobFilter::openTouch(float norm, uint32_t nowMs) {
  if (fabsf(smoothed_ - rest_) <= kKnobMoveThreshold) {
    keepStill(norm, nowMs);
    return false;
  }
  tracking_ = true;
  restartRest(norm, nowMs);
  return true;
}

// Between touches, a knob that stays inside the rest band for kKnobReanchorMs rests at the mean of
// those reads. The reported value and the step stay as they are.
void KnobFilter::keepStill(float norm, uint32_t nowMs) {
  if (restReads_ == 0 || fabsf(norm - restAnchor_) > kKnobRestBand) {
    restartRest(norm, nowMs);
    return;
  }
  restSum_ += norm;
  ++restReads_;
  if (nowMs - restSinceMs_ < kKnobReanchorMs) return;
  rest_ = restSum_ / static_cast<float>(restReads_);
  restReads_ = 0;
}

KnobEvent KnobFilter::updateTouch(float norm, int steps, uint32_t nowMs) {
  if (!tracking_) {
    if (!openTouch(norm, nowMs)) return KnobEvent::None;
  } else if (fabsf(norm - restAnchor_) > kKnobRestBand) {
    restartRest(norm, nowMs);
  } else {
    restSum_ += norm;
    ++restReads_;
    if (nowMs - restSinceMs_ >= kKnobRestMs) return settle(steps);
  }
  return follow(steps);
}

KnobEvent KnobFilter::update(float norm, int steps, uint32_t nowMs) {
  if (!seeded_) {
    smoothed_ = norm;
    seeded_ = true;
    reseed(steps);
    return KnobEvent::Seeded;
  }
  smoothed_ += kSmoothing * (norm - smoothed_);
  if (steps != stepsSeeded_) {
    reseed(steps);
    return KnobEvent::Reseeded;
  }
  return updateTouch(norm, steps, nowMs);
}

void KnobBank::setSteps(const std::array<int, kPotCount>& steps) {
  for (size_t i = 0; i < steps.size(); ++i) {
    if (steps[i] == steps_[i]) continue;
    steps_[i] = steps[i];
    if (knob_[i].restep(steps[i]) == KnobEvent::Reseeded) changed_ = true;
  }
}

void KnobBank::update(int pot, float position, LastMoved owner, uint32_t nowMs) {
  if (pot < 0 || pot >= kPotCount) return;
  const size_t i = static_cast<size_t>(pot);
  switch (knob_[i].update(position, steps_[i], nowMs)) {
    case KnobEvent::Seeded:
      if (++seededCount_ == kPotCount) changed_ = true;
      break;
    case KnobEvent::Reseeded:
      changed_ = true;
      break;
    case KnobEvent::Moved:
      if (owner.slot < 0) break;
      lastMoved_ = owner;
      touched_ = true;
      changed_ = true;
      break;
    case KnobEvent::None:
      break;
  }
}

bool KnobBank::takeChanged() {
  const bool changed = changed_;
  changed_ = false;
  return changed;
}

bool KnobBank::takeTouch(LastMoved& out) {
  if (!touched_) return false;
  touched_ = false;
  out = lastMoved_;
  return true;
}
