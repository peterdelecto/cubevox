// Pure input logic: stepped positions and the per-knob filter.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "core/panel.h"
#include "core/slots.h"

// Dead band at each end of pot travel, as a fraction of the ADC range.
constexpr float kKnobEndMargin = 0.01f;

// Travel from the last reported value that counts as a touch (0.5 % of travel, owner 2026-11-19).
constexpr float kKnobMoveThreshold = 0.005f;

// A touched knob is at rest once its raw reads stay inside this band for kKnobRestMs. The band sits
// above the ADC noise, or a resting knob would never settle.
constexpr float kKnobRestBand = 0.005f;
constexpr uint32_t kKnobRestMs = 200;

// With no touch open, a knob that stays still this long takes the mean of those reads as where it
// rests, so a nudge under the touch threshold is forgotten instead of being completed by noise.
constexpr uint32_t kKnobReanchorMs = 1000;

// A resting value this close to an end reads as that end (1 % of travel).
constexpr float kKnobEndSnap = 0.01f;

// Maps an ADC fraction (0..1) to a knob position (0..1). The dead band at each end reads as 0 and
// 1, so a pot that stops short of the rails still reaches both ends. NaN reads as 0.
float knobPosition(float adcFraction);

// Maps a 0..1 knob position onto `positions` equal bands. The knob must travel
// `hysteresis` of a band past an edge before the position changes, so a value resting on
// an edge does not flicker. `current` is the previous position. Returns 0 when `positions`
// is not positive.
int steppedPosition(float norm, int positions, int current, float hysteresis = 0.2f);

enum class KnobEvent : uint8_t {
  None,      // nothing to report
  Seeded,    // first sample taken
  Reseeded,  // step count changed; position re-derived from the knob
  Moved,     // knob travelled past the threshold or crossed to another step
};

// Smooths one pot and reports when it moved. `steps` is the knob's step count, 0 for a
// continuous knob. Every knob waits for a touch, then reports every change of its smoothed value
// (a stepped knob, every change of step) until it rests, and then reports once more from the mean
// of its resting reads. Outside a touch the value is frozen, so a knob left alone never changes.
// A resting value within kKnobEndSnap of an end is that end, so a knob at its stop reads exactly 0
// or 1. A touch is travel from where the knob rests, not from the snapped value, so a knob resting
// inside the snap stays silent. Where the knob rests follows its reads every kKnobReanchorMs, so a
// turn slower than about 0.5 % of travel per second does not register until it speeds up.
class KnobFilter {
 public:
  // `nowMs` times the rest that ends a touch.
  KnobEvent update(float norm, int steps, uint32_t nowMs);

  // Re-derives the step position for a new step count without a new sample. None until seeded or
  // when the count is unchanged.
  KnobEvent restep(int steps);

  // Step index for a stepped knob. For a continuous knob, the value last reported, which is what
  // the audio and the glass both hold.
  float value() const { return stepsSeeded_ > 0 ? static_cast<float>(step_) : reported_; }

 private:
  void reseed(int steps);
  KnobEvent updateTouch(float norm, int steps, uint32_t nowMs);
  bool openTouch(float norm, uint32_t nowMs);
  void keepStill(float norm, uint32_t nowMs);
  void restartRest(float norm, uint32_t nowMs);
  KnobEvent follow(int steps);
  KnobEvent settle(int steps);

  float smoothed_ = 0.0f;
  float rest_ = 0.0f;        // where the knob rests, unsnapped; a touch is travel from here
  float reported_ = 0.0f;    // value at the last Moved event
  float restAnchor_ = 0.0f;  // raw read that opened the current still window
  float restSum_ = 0.0f;     // raw reads inside the still window
  int restReads_ = 0;        // 0 when no window is open
  uint32_t restSinceMs_ = 0;
  int step_ = 0;
  int stepsSeeded_ = 0;    // step count step_ was seeded for; 0 for a continuous knob
  bool seeded_ = false;
  bool tracking_ = false;  // touched and not yet at rest
};

// The panel's pots together: one filter each, plus the changed flag, the seeded count and the
// last moved knob the sketch needs.
class KnobBank {
 public:
  // Sets the step count per pot (0 = continuous). A seeded pot whose count changed re-derives its
  // position at once, so the next snapshot never mixes a new card with an old step index.
  void setSteps(const std::array<int, kPotCount>& steps);

  // Feeds one reading of `pot` taken at `nowMs`. `owner.slot` is -1 for a pot no slot uses.
  void update(int pot, float position, LastMoved owner, uint32_t nowMs);

  float value(int pot) const { return knob_[static_cast<size_t>(pot)].value(); }

  // True once every pot has been read.
  bool seeded() const { return seededCount_ == kPotCount; }

  // True once since the last call if any knob moved, re-seeded, or the last pot was first read.
  bool takeChanged();

  LastMoved lastMoved() const { return lastMoved_; }

  // True once per touch with the knob that moved since the last call. Several moves in between
  // report the last one. Seeding and re-seeding never count, and neither does a pot no slot uses.
  bool takeTouch(LastMoved& out);

 private:
  std::array<KnobFilter, kPotCount> knob_;
  std::array<int, kPotCount> steps_{};
  int seededCount_ = 0;
  bool changed_ = false;
  bool touched_ = false;
  LastMoved lastMoved_;
};
