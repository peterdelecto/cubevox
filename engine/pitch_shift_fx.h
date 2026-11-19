#pragma once

#include <array>
#include <cstring>

#include "engine/common.h"
#include "engine/crossfade_hold.h"
#include "engine/fastmath.h"
#include "engine/input_ring.h"
#include "engine/pitch_shift.h"
#include "engine/smooth.h"

// The Pitch Shift card's engine. It keeps a ring of its own input, cuts the granular voice from it and mixes
// the voice against the input at equal power. The voice needs no pitch, so the engine runs no tracker.
// The toggle's fade and the MIX knob share the one crossfade, so the dry and wet stay equal-power at every
// fade. A stopped card in the layout keeps writing its ring (idle), so a switch-on finds the taps' history
// and the voice sounds from the first block. After a clear (power-on, a layout swap) the card comes on only
// once its ring holds the taps' deepest read, and passes its input until then. The voice resets on its enable edge only once the
// crossfade has settled at zero, so a quick off and on keeps the running voice. Settled off, the output is
// the input bit for bit.

namespace cv {

// The ring holds the voice's deepest read, the 80 ms window and the taps' reach (pitch_shift.h checks it),
// a block and a pad.
constexpr int kPitchShiftRingLen = 3920;
static_assert(kPitchShiftRingLen >= static_cast<int>(PitchShiftVoice::kMaxWindowMs * kSmpPerMs) + 4 + 3 + kBlock + 4,
              "the ring holds the voice's deepest read");

class PitchShiftFx {
 public:
  PitchShiftFx() { reset(); }

  // Leaves the ring zero, as at power-on and when a layout swap places the card.
  void reset() {
    ring_.clear();
    settle();
    idle_ = false;
  }

  // A call for each block the card sits stopped in the layout. It writes the block into the ring, so a
  // switch-on finds the taps' history and the voice sounds at once. The first call after the engine ran
  // settles the crossfade and the voice at off.
  void idle(const float* in, int n) {
    if (!idle_) settle();
    for (int c = 0; c < n; c += kBlock) ring_.write(in + c, n - c < kBlock ? n - c : kBlock);
  }

  // Runs n samples of any call length, in chunks of at most kBlock. in and out may be the same buffer.
  // A chunk ends where the ring comes to hold the taps' deepest read, so the card comes on at that sample
  // whatever the call length.
  void process(const float* in, float* out, int n, const PitchShiftParams& p) {
    idle_ = false;
    const int deepest = PitchShiftVoice::deepestRead(p.tuning);
    for (int c = 0; c < n;) {
      int m = n - c < kBlock ? n - c : kBlock;
      const int filled = ring_.filled();
      if (filled < deepest && filled + m > deepest) m = deepest - filled;
      chunk(in + c, out + c, m, p, deepest);
      c += m;
    }
  }

  // True when the voice carries at least half the output's power: the wet gain's sine of its share of
  // the quarter turn reaches 1 / sqrt(2) at a share of 0.5.
  bool leads() const { return mix_ * fade_ >= 0.5f; }

  // The interval the voice plays at in semitones, the SEMITONES step after its glide.
  float intervalSemis() const { return voice_.intervalSemis(); }

  // The delay of the card's output behind its input in samples, the mean over the voices heard. The dry
  // input has none, and the voice lags by half its grain window. The wet share follows the crossfade's
  // power.
  float outputLatency() const { return gains_.wet * gains_.wet * voice_.latency(); }

  // Test hooks: the ring, and the floats the ring clears have zeroed.
  const InputRing<kPitchShiftRingLen>& ringForTest() const { return ring_; }
  uint32_t ringClearedForTest() const { return ring_.clearedForTest(); }

 private:
  // The equal-power pair: the voice's share and the dry input's. A card that is off contributes exactly
  // 0 and 1.
  struct Gains {
    float wet = 0.0f;
    float dry = 1.0f;
  };

  // The crossfade and the voice at off, the next chunk taking its targets outright. The ring stays.
  void settle() {
    voice_.reset();
    mix_ = 0.0f;
    fade_ = 0.0f;
    gains_ = Gains{};
    was_ = false;
    fresh_ = true;
    idle_ = true;
    cross_.reset();
  }

  Gains gainsNow() const {
    Gains g;
    quarterTurn(mix_ * fade_, g.wet, g.dry);
    return g;
  }

  // `deepest` is the taps' deepest read behind the sample they play.
  void chunk(const float* in, float* out, int n, const PitchShiftParams& p, int deepest) {
    // The card waits until the ring holds what the taps read: `deepest` samples ahead of the chunk's first.
    // A voice coming on starts clean only when its crossfade has settled at zero; while the crossfade is
    // still up the running voice carries on.
    const bool held = ring_.filled() >= deepest;
    const int first = ring_.write(in, n);
    bool on = voice_.prepare(p) && held;
    if (on && !was_ && fade_ == 0.0f) {
      voice_.reset();
      on = voice_.prepare(p);
    }
    was_ = on;
    const float mixTarget = smooth::clamp01(p.mix);
    const float fadeTarget = on ? 1.0f : 0.0f;
    if (fresh_) {
      mix_ = mixTarget;
      fade_ = fadeTarget;
      gains_ = gainsNow();
      fresh_ = false;
    }
    if (fade_ == 0.0f && fadeTarget == 0.0f) {
      // MIX can snap since nothing reads it until the card comes on. The voice keeps its blocker and glide
      // after its fade reaches 0, and clearing them leaves it idle.
      mix_ = mixTarget;
      if (!voice_.idle()) voice_.reset();
      gains_ = Gains{};
      if (out != in) std::memmove(out, in, sizeof(float) * static_cast<size_t>(n));
      cross_.reset();
      cross_.pass(n);
      return;
    }
    const Gains g0 = gains_;
    if (mix_ != mixTarget || fade_ != fadeTarget) {
      const float a = coef_.at(n);
      mix_ = smooth::step(mix_, mixTarget, a);
      fade_ = smooth::step(fade_, fadeTarget, a);
      gains_ = gainsNow();
    }
    const Gains g1 = gains_;

    // A voice nobody hears does not render: one whose wet gain is 0 at both edges parks.
    const bool heard = (fade_ > 0.0f || fadeTarget > 0.0f) && (g0.wet != 0.0f || g1.wet != 0.0f);
    if (heard) voice_.render(ring_.data(), first, n, buf_.data());
    else if (!voice_.idle()) voice_.park();
    const bool settled = g0.dry == g1.dry && g0.wet == g1.wet;
    if (heard && !settled) {
      crossLoop(in, out, n, g0, g1);
      return;
    }
    if (heard) mixLoop<true, true>(in, out, n, g0, g1);
    else if (settled) mixLoop<false, true>(in, out, n, g0, g1);
    else mixLoop<false, false>(in, out, n, g0, g1);
    releaseHold(out, n);
  }

  // A settled chunk: the held gain glides back to 1, then the hold only keeps count.
  void releaseHold(float* out, int n) {
    if (cross_.idle()) {
      cross_.pass(n);
      return;
    }
    for (int j = 0; j < n; ++j) out[j] = cross_.release(out[j]);
  }

  // The gains ramp by increments; a settled gain holds one value, so it takes no step.
  template <bool Heard, bool Settled>
  void mixLoop(const float* in, float* out, int n, const Gains& g0, const Gains& g1) {
    const float inv = 1.0f / static_cast<float>(n);
    const float dDry = (g1.dry - g0.dry) * inv;
    const float dWet = (g1.wet - g0.wet) * inv;
    float dry = g0.dry;
    float wet = g0.wet;
    for (int j = 0; j < n; ++j) {
      if (!Settled) dry += dDry;
      float y = in[j];
      y *= dry;
      if (Heard) {
        if (!Settled) wet += dWet;
        y += wet * buf_[static_cast<size_t>(j)];
      }
      out[j] = y;
    }
  }

  // A moving crossfade of a heard voice. The equal-power pair holds the level only while the voice and the
  // input are unrelated. Within a semitone of unison the voice is nearly a delayed copy of the input, and the
  // two swell or cancel by where the grain window sits, so there the sum is held at the unrelated pair's
  // power, fully at unison and not at all from a semitone out.
  void crossLoop(const float* in, float* out, int n, const Gains& g0, const Gains& g1) {
    const float inv = 1.0f / static_cast<float>(n);
    const float dDry = (g1.dry - g0.dry) * inv;
    const float dWet = (g1.wet - g0.wet) * inv;
    const float off = fabsf(voice_.intervalSemis());
    const float weight = off < 1.0f ? 1.0f - off : 0.0f;
    float dry = g0.dry;
    float wet = g0.wet;
    for (int j = 0; j < n; ++j) {
      dry += dDry;
      wet += dWet;
      const float x = in[j] * dry;
      const float v = wet * buf_[static_cast<size_t>(j)];
      out[j] = cross_.hold(x * x + v * v, x + v, weight);
    }
  }

  InputRing<kPitchShiftRingLen> ring_;
  PitchShiftVoiceT<kPitchShiftRingLen> voice_;
  std::array<float, kBlock> buf_{};  // the voice's chunk
  CrossfadeHold cross_;              // holds a moving crossfade at the unrelated pair's power
  float mix_ = 0.0f;                 // MIX after its smoothing
  float fade_ = 0.0f;                // the toggle's fade, 0 off .. 1 on
  Gains gains_;                      // the gains at the end of the last chunk
  smooth::BlockCoef coef_;           // the 20 ms one-pole's step over the last chunk length
  bool was_ = false;     // the voice was on last chunk
  bool fresh_ = true;    // the next chunk takes its targets outright
  bool idle_ = false;    // the card sat stopped since it last ran, its crossfade settled at off
};

}  // namespace cv
