// Checks the input logic on the host. Covers debouncing, the MENU button's click and hold, knob filtering, the periodic timer,
// the publish gate, the input jack switch, the mute sequence and the power-fail mute policy.

#include "support.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/debounce.h"
#include "core/jack_switch.h"
#include "core/knob_filter.h"
#include "core/loop_policy.h"
#include "core/menu_button.h"
#include "core/mute_sequence.h"
#include "core/panel.h"
#include "core/power_fail.h"
#include "core/settings.h"
#include "core/slots.h"
#include "core/timing.h"

namespace {

// One read of a pot per scan round in these tests.
constexpr uint32_t kReadMs = 20;

void checkDebounce() {
  DebouncedInput in;
  in.reset(false);
  check(!in.update(true, 100, 20), "debounce: edge not reported at once");
  check(!in.update(true, 110, 20) && !in.level(), "debounce: no change before hold time");
  check(in.update(true, 120, 20) && in.level(), "debounce: changes after hold time");
  check(!in.update(true, 200, 20), "debounce: reported once");
  in.update(false, 300, 20);
  in.update(true, 310, 20);
  check(!in.update(true, 325, 20) && in.level(), "debounce: glitch shorter than hold ignored");
}

// A press shorter than kMenuHoldMs is a click on the release, and a press that reaches it is one hold
// at that moment and nothing on the release.
void checkMenuButton() {
  MenuButton b;
  b.reset(false);
  uint32_t t = 1000;
  MenuButtonEvent ev = b.update(true, t);
  check(ev.press && !ev.click, "menu button: the down edge is a press, not a click");
  ev = b.update(true, t + 5);
  check(!ev.press && !ev.hold, "menu button: the press comes once while the button stays down");
  ev = b.update(false, t + 100);
  check(ev.click && !ev.hold && !ev.press, "menu button: a short press is a click on the release");
  ev = b.update(false, t + 200);
  check(!ev.click && !ev.hold, "menu button: and the click comes once");

  t = 2000;
  b.update(true, t);
  ev = b.update(true, t + kMenuHoldMs - 1);
  check(!ev.hold && !ev.click, "menu button: a press one ms under the hold time is not yet a hold");
  ev = b.update(false, t + kMenuHoldMs - 1 + 1);
  check(ev.click && !ev.hold, "menu button: a press that ends just under the hold time is a click");

  t = 3000;
  b.update(true, t);
  ev = b.update(true, t + kMenuHoldMs);
  check(ev.hold && !ev.click, "menu button: a press held for kMenuHoldMs is a hold at that moment");
  ev = b.update(true, t + kMenuHoldMs + 400);
  check(!ev.hold && !ev.click, "menu button: and the hold comes once while the button stays down");
  ev = b.update(false, t + kMenuHoldMs + 500);
  check(!ev.click && !ev.hold, "menu button: the release after a hold is not a click");

  t = 4000;
  b.update(true, t);
  b.update(true, t + 100);
  ev = b.update(false, t + 150);
  check(ev.click, "menu button: the next short press is a click again");

  t = 5000;
  b.update(true, t);
  b.cancel();
  ev = b.update(true, t + kMenuHoldMs + 100);
  check(!ev.hold, "menu button: a cancelled press never holds");
  ev = b.update(false, t + kMenuHoldMs + 200);
  check(!ev.click, "menu button: and does not click on the release");

  MenuButton down;
  down.reset(true);
  ev = down.update(true, 100000);
  check(!ev.hold && !ev.click && !ev.press, "menu button: a button already down at start reports no hold and no press");
  ev = down.update(false, 100010);
  check(!ev.click && !ev.press, "menu button: and no click when it is released");
  ev = down.update(true, 100100);
  check(ev.press, "menu button: the next press reports its down edge");
  ev = down.update(false, 100150);
  check(ev.click, "menu button: and the next press is a click");
}

void checkSteppedPosition() {
  for (int p = 0; p < 4; ++p) {
    const float centre = (static_cast<float>(p) + 0.5f) / 4.0f;
    check(steppedPosition(centre, 4, 0) == p, "stepped: band centre");
  }
  check(steppedPosition(0.26f, 4, 0) == 0, "stepped: hysteresis holds just past the edge");
  check(steppedPosition(0.40f, 4, 0) == 1, "stepped: moves once clear of the hysteresis");
  check(steppedPosition(0.24f, 4, 1) == 1, "stepped: hysteresis holds just below the edge");
  check(steppedPosition(-0.5f, 4, 2) == 0, "stepped: clamps at 0");
  check(steppedPosition(1.0f, 4, 0) == 3 && steppedPosition(2.0f, 4, 0) == 3, "stepped: clamps at 1");
  check(steppedPosition(NAN, 4, 2) == 0, "stepped: NaN reads as 0");
  check(steppedPosition(0.5f, 0, 0) == 0 && steppedPosition(0.5f, -3, 1) == 0, "stepped: no positions gives 0");
}

// Feeds `reads` reads of `norm`, one scan round apart, advancing `nowMs`. Returns how many reported
// a move.
int feed(KnobFilter& f, float norm, int steps, uint32_t& nowMs, int reads) {
  int moves = 0;
  for (int i = 0; i < reads; ++i) {
    nowMs += kReadMs;
    if (f.update(norm, steps, nowMs) == KnobEvent::Moved) ++moves;
  }
  return moves;
}

void settle(KnobFilter& f, float norm, int steps, uint32_t& nowMs) { feed(f, norm, steps, nowMs, 60); }

void checkKnobFilterContinuous() {
  KnobFilter f;
  uint32_t t = 0;
  check(f.update(0.5f, 0, t) == KnobEvent::Seeded, "filter: first sample seeds");
  check(std::fabs(f.value() - 0.5f) < 1e-6f, "filter: seed takes the sample");
  check(f.update(0.505f, 0, t += kReadMs) == KnobEvent::None, "filter: jitter under threshold is not a move");
  check(feed(f, 0.8f, 0, t, 20) > 0, "filter: real move reported");
  check(f.value() > 0.7f, "filter: value follows the knob");
}

void checkKnobFilterStepped() {
  KnobFilter s;
  uint32_t t = 0;
  s.update(0.1f, 5, t);
  check(s.value() == 0.0f, "filter: stepped seeds at the step under the knob");
  check(feed(s, 0.3f, 5, t, 30) == 1 && s.value() == 1.0f, "filter: stepped knob moves one step");
  check(s.update(0.3f, 5, t += kReadMs) == KnobEvent::None, "filter: stepped knob rests");
  settle(s, 0.95f, 5, t);
  check(s.update(0.95f, 10, t += kReadMs) == KnobEvent::Reseeded, "filter: step count change re-seeds");
  check(s.value() == 9.0f, "filter: re-seed lands on the position under the knob");
  check(s.update(0.95f, 0, t += kReadMs) == KnobEvent::Reseeded && s.value() < 1.0f,
        "filter: back to continuous re-seeds");
}

// A re-seed restarts the move reference, so a knob parked where it re-seeded does not report a move.
void checkKnobFilterReseedReference() {
  KnobFilter f;
  uint32_t t = 0;
  f.update(0.2f, 0, t);
  settle(f, 0.2f, 0, t);
  f.update(0.9f, 5, t += kReadMs);  // the card changed to a stepped knob
  settle(f, 0.9f, 5, t);
  check(f.update(0.9f, 0, t += kReadMs) == KnobEvent::Reseeded, "filter: back to continuous re-seeds again");
  check(feed(f, 0.9f, 0, t, 20) == 0, "filter: a parked knob reports no move after a re-seed");
}

// Turns a continuous knob from `from` to `to` in `reads` even steps, one read each.
void turn(KnobFilter& f, float from, float to, int reads, uint32_t& nowMs) {
  for (int i = 1; i <= reads; ++i) {
    const float pos = from + (to - from) * static_cast<float>(i) / static_cast<float>(reads);
    f.update(pos, 0, nowMs += kReadMs);
  }
}

// Turned to a stop, the knob reports exactly that end once it rests, though the one-pole alone
// would still be short of it, so a stage that is a plain copy at exactly 0 gets the 0 itself.
void checkKnobRestsAtTheStop() {
  constexpr int kRestReads = static_cast<int>(kKnobRestMs / kReadMs);
  KnobFilter down;
  uint32_t t = 0;
  down.update(0.5f, 0, t);
  turn(down, 0.5f, 0.0f, 10, t);
  feed(down, 0.0f, 0, t, kRestReads / 2);
  check(down.value() > 0.0f, "rest: before the rest ends the value is still the lagging one-pole");
  check(feed(down, 0.0f, 0, t, kRestReads / 2) > 0 && down.value() == 0.0f,
        "rest: a knob at its lower stop reports exactly 0");

  KnobFilter up;
  t = 0;
  up.update(0.5f, 0, t);
  turn(up, 0.5f, 1.0f, 10, t);
  feed(up, 1.0f, 0, t, kRestReads + 1);
  check(up.value() == 1.0f, "rest: a knob at its upper stop reports exactly 1");
}

// While the knob turns, every read reports, so the audio follows the knob rather than steps of the
// touch threshold.
void checkKnobTracksEveryChange() {
  KnobFilter f;
  uint32_t t = 0;
  f.update(0.2f, 0, t);
  check(feed(f, 0.3f, 0, t, 1) == 1, "track: the touch reports");
  bool everyRead = true;
  float last = f.value();
  for (int i = 1; i <= 8; ++i) {
    const float pos = 0.3f + 0.002f * static_cast<float>(i);
    const bool moved = f.update(pos, 0, t += kReadMs) == KnobEvent::Moved;
    everyRead = everyRead && moved && f.value() > last;
    last = f.value();
  }
  check(everyRead, "track: each read during a touch reports, under the touch threshold too");
}

// Mid-travel with ADC noise, the knob settles on the mean of its resting reads, and the noise after
// that is no touch.
void checkKnobNoisyRest() {
  constexpr std::array<float, 10> kNoise = {0.003f,  -0.002f, 0.001f, -0.003f,  0.002f,
                                            -0.001f, 0.0f,    0.0025f, -0.0025f, 0.0015f};
  KnobFilter f;
  uint32_t t = 0;
  f.update(0.2f, 0, t);
  turn(f, 0.2f, 0.6f, 8, t);
  int movesAfterRest = 0;
  for (int i = 0; i < 120; ++i) {
    const float pos = 0.6f + kNoise[static_cast<size_t>(i) % kNoise.size()];
    const bool moved = f.update(pos, 0, t += kReadMs) == KnobEvent::Moved;
    if (moved && i > 20) ++movesAfterRest;  // 420 ms in, well past the 200 ms rest
  }
  check(std::fabs(f.value() - 0.6f) < 0.002f, "rest: a noisy rest settles on the mean of its reads");
  check(movesAfterRest == 0, "rest: noise after the rest is no touch");
}

// A 1 % nudge from rest is a touch, and 0.3 % of noise around a rest is not.
void checkKnobFineNudge() {
  KnobFilter f;
  uint32_t t = 0;
  f.update(0.5f, 0, t);
  settle(f, 0.5f, 0, t);
  const float before = f.value();
  check(feed(f, 0.51f, 0, t, 3) > 0 && f.value() > before, "nudge: a +1 % move from rest changes the value");

  KnobFilter g;
  t = 0;
  g.update(0.5f, 0, t);
  settle(g, 0.5f, 0, t);
  int moves = 0;
  for (int i = 0; i < 60; ++i) {
    const float noise = (i % 2 == 0) ? 0.003f : -0.003f;
    moves += g.update(0.5f + noise, 0, t += kReadMs) == KnobEvent::Moved ? 1 : 0;
  }
  check(moves == 0 && g.value() == before, "nudge: 0.3 % noise at rest raises no move");
}

// Feeds `reads` reads of `norm` 40 ms apart with a deterministic +/-0.0005 of noise. Returns how
// many reported a move.
int feedNoisy(KnobFilter& f, float norm, uint32_t& nowMs, int reads) {
  constexpr std::array<float, 4> kNoise = {0.0005f, -0.0003f, -0.0005f, 0.0003f};
  int moves = 0;
  for (int i = 0; i < reads; ++i) {
    nowMs += 40;
    const float pos = norm + kNoise[static_cast<size_t>(i) % kNoise.size()];
    if (f.update(pos, 0, nowMs) == KnobEvent::Moved) ++moves;
  }
  return moves;
}

// A knob resting between 0.3 % and 1 % of travel from an end reads that end and then stays
// silent, whether it is turned there or seeded there at boot.
void checkKnobRestsInsideEndSnap() {
  for (const float off : {0.003f, 0.0053f, 0.007f, 0.0099f}) {
    for (const bool high : {false, true}) {
      const float rest = high ? 1.0f - off : off;
      const float end = high ? 1.0f : 0.0f;

      KnobFilter f;
      uint32_t t = 0;
      f.update(0.5f, 0, t);
      feedNoisy(f, rest, t, 20);  // 800 ms, well past the first settle
      check(f.value() == end, "snap rest: the knob reports its end after the first settle");
      check(feedNoisy(f, rest, t, 250) == 0, "snap rest: 10 s at rest inside the snap raises no move");
      check(f.value() == end, "snap rest: and the value stays exactly at the end");

      KnobFilter b;
      t = 0;
      b.update(rest, 0, t);
      check(feedNoisy(b, rest, t, 250) == 0, "snap rest: a knob seeded inside the snap raises no move");
      check(b.value() == end, "snap rest: and it reports the end");
    }
  }
}

// From a rest inside the snap, a 0.62 % nudge is a touch that settles where the knob went, and
// returning settles on the end again.
void checkKnobNudgeOutOfEndSnap() {
  KnobFilter f;
  uint32_t t = 0;
  f.update(0.5f, 0, t);
  feedNoisy(f, 0.0053f, t, 20);
  check(feedNoisy(f, 0.0115f, t, 20) > 0, "snap nudge: a 0.62 % nudge raises a move");
  check(std::fabs(f.value() - 0.0115f) < 0.002f, "snap nudge: the value settles where the knob went");
  check(feedNoisy(f, 0.0115f, t, 100) == 0, "snap nudge: and stays silent there");
  feedNoisy(f, 0.0053f, t, 20);
  check(f.value() == 0.0f, "snap nudge: back inside the snap settles to exactly 0");
}

void checkKnobPosition() {
  check(knobPosition(0.0f) == 0.0f && knobPosition(kKnobEndMargin) == 0.0f, "knob position: low dead band reads 0");
  check(knobPosition(1.0f) == 1.0f && knobPosition(1.0f - kKnobEndMargin) > 0.999f, "knob position: high dead band reads 1");
  check(std::fabs(knobPosition(0.5f) - 0.5f) < 1e-6f, "knob position: mid travel is unchanged");
  check(knobPosition(-0.2f) == 0.0f && knobPosition(1.7f) == 1.0f, "knob position: out of range clamps");
  check(knobPosition(NAN) == 0.0f, "knob position: NaN reads 0");
}

void checkKnobRestep() {
  KnobFilter f;
  uint32_t t = 0;
  check(f.restep(5) == KnobEvent::None, "restep: an unseeded filter does nothing");
  settle(f, 0.95f, 5, t);
  check(f.restep(5) == KnobEvent::None, "restep: an unchanged count does nothing");
  check(f.restep(10) == KnobEvent::Reseeded && f.value() == 9.0f, "restep: a new count re-derives the position");
}

// Feeds every pot once, a slot-owned pot first.
void seedBank(KnobBank& bank, float position) {
  for (int pot = 0; pot < kPotCount; ++pot) {
    bank.update(pot, position, LastMoved{static_cast<int8_t>(pot / 2), false}, 0);
  }
}

// Feeds `reads` reads of one pot, one scan round apart, advancing `nowMs`.
void feedBank(KnobBank& bank, int pot, float position, LastMoved owner, uint32_t& nowMs, int reads) {
  for (int i = 0; i < reads; ++i) bank.update(pot, position, owner, nowMs += kReadMs);
}

void checkKnobBankSeeding() {
  KnobBank bank;
  check(!bank.seeded() && !bank.takeChanged(), "bank: starts unseeded and unchanged");
  for (int pot = 0; pot < kPotCount - 1; ++pot) bank.update(pot, 0.5f, LastMoved{}, 0);
  check(!bank.seeded() && !bank.takeChanged(), "bank: not seeded until the last pot is read");
  bank.update(kPotCount - 1, 0.5f, LastMoved{}, 0);
  check(bank.seeded() && bank.takeChanged() && !bank.takeChanged(), "bank: the last pot seeds and reports once");
  bank.update(-1, 0.5f, LastMoved{}, 0);
  bank.update(kPotCount, 0.5f, LastMoved{}, 0);
  check(!bank.takeChanged(), "bank: a pot outside the panel is ignored");
}

void checkKnobBankMoves() {
  KnobBank bank;
  uint32_t t = 0;
  seedBank(bank, 0.2f);
  bank.takeChanged();
  feedBank(bank, 5, 0.9f, LastMoved{-1, false}, t, 30);
  check(!bank.takeChanged() && bank.lastMoved().slot == -1, "bank: a pot no slot owns moves without a report");
  feedBank(bank, 6, 0.9f, LastMoved{3, true}, t, 30);
  check(bank.takeChanged(), "bank: a slot pot move is reported");
  check(bank.lastMoved().slot == 3 && bank.lastMoved().knobB, "bank: the last moved knob is the owner");
  check(bank.value(6) > 0.8f, "bank: the value follows the pot");
}

// The value the snapshot and the glass read is the one last reported, so a resting pot whose
// smoothed reading drifts under the touch threshold does not drift in the audio either.
void checkKnobBankReportedValue() {
  KnobBank bank;
  LastMoved touch;
  uint32_t t = 0;
  seedBank(bank, 0.4f);
  feedBank(bank, 6, 0.403f, LastMoved{3, true}, t, 30);
  check(bank.value(6) == 0.4f && !bank.takeTouch(touch), "bank: drift under the threshold leaves the value");
}

void checkKnobBankSteps() {
  KnobBank bank;
  std::array<int, kPotCount> steps{};
  steps[2] = 5;
  bank.setSteps(steps);
  seedBank(bank, 0.9f);
  bank.takeChanged();
  check(bank.value(2) == 4.0f, "bank: a stepped pot seeds at its step");
  steps[2] = 10;
  bank.setSteps(steps);
  check(bank.takeChanged() && bank.value(2) == 9.0f, "bank: a new step count re-seeds every seeded pot at once");
  bank.setSteps(steps);
  check(!bank.takeChanged(), "bank: an unchanged count reports nothing");
}

// A touch is a move past the dead band on a slot's pot, taken once. It feeds the OLED readout.
void checkKnobBankTouch() {
  KnobBank bank;
  LastMoved touch;
  uint32_t t = 0;
  seedBank(bank, 0.2f);
  check(!bank.takeTouch(touch), "touch: seeding is no touch");
  feedBank(bank, 5, 0.9f, LastMoved{-1, false}, t, 30);
  check(!bank.takeTouch(touch), "touch: a pot no slot owns is no touch");
  feedBank(bank, 6, 0.9f, LastMoved{3, true}, t, 30);
  check(bank.takeTouch(touch) && touch.slot == 3 && touch.knobB, "touch: a slot pot move reports its owner");
  check(!bank.takeTouch(touch), "touch: one move reports once");
  feedBank(bank, 6, 0.2f, LastMoved{3, true}, t, 30);
  feedBank(bank, 2, 0.9f, LastMoved{1, false}, t, 30);
  check(bank.takeTouch(touch) && touch.slot == 1 && !touch.knobB, "touch: two moves between calls report the last");

  KnobBank stepped;
  std::array<int, kPotCount> steps{};
  steps[2] = 5;
  stepped.setSteps(steps);
  seedBank(stepped, 0.9f);
  steps[2] = 10;
  stepped.setSteps(steps);
  check(!stepped.takeTouch(touch), "touch: a re-seed after a card change is no touch");
  feedBank(stepped, 2, 0.1f, LastMoved{1, false}, t, 30);
  check(stepped.takeTouch(touch) && touch.slot == 1, "touch: a stepped knob crossing to another step is a touch");
}

// A bench knob read as the box reads it, one read per scan round of 40 ms, with deterministic noise
// and the ADC's 12-bit rounding. `pos` is the true knob position (0..1).
constexpr uint32_t kScanMs = 40;

struct ScanNoise {
  bool uniform;
  uint64_t state;

  double unit() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) / 9007199254740992.0;
  }

  // Uniform +/-0.001, or a gaussian of 0.0003 rms (twelve uniforms summed, so no tail past 6 sigma).
  double sample() {
    if (uniform) return (2.0 * unit() - 1.0) * 0.001;
    double sum = 0.0;
    for (int i = 0; i < 12; ++i) sum += unit();
    return (sum - 6.0) * 0.0003;
  }
};

constexpr std::array<ScanNoise, 2> kScanNoises = {ScanNoise{false, 12345}, ScanNoise{true, 6789}};

struct Bench {
  KnobFilter f;
  ScanNoise noise;
  int steps;
  uint32_t t = 0;

  Bench(int stepCount, const ScanNoise& n) : noise(n), steps(stepCount) {}

  float read(double pos) {
    const double raw = 0.01 + pos * 0.98 + noise.sample();
    const double counts = std::fmin(4095.0, std::fmax(0.0, std::floor(raw * 4095.0)));
    return knobPosition(static_cast<float>(counts / 4095.0));
  }

  // The first read seeds the filter.
  void seed(double pos) { f.update(read(pos), steps, t); }

  // Moves the knob from `from` to `to` in `reads` even steps. Returns how many reads reported a move.
  int ramp(double from, double to, int reads) {
    int moves = 0;
    for (int i = 1; i <= reads; ++i) {
      const double pos = from + (to - from) * static_cast<double>(i) / static_cast<double>(reads);
      if (f.update(read(pos), steps, t += kScanMs) == KnobEvent::Moved) ++moves;
    }
    return moves;
  }

  // Holds the knob at `pos` for `reads` reads. Counts a read as a change when it reports a move or
  // the value differs from the read before, but only once `graceMs` have passed since the call.
  int hold(double pos, int reads, uint32_t graceMs) {
    const uint32_t start = t;
    float last = f.value();
    int changes = 0;
    for (int i = 0; i < reads; ++i) {
      const bool moved = f.update(read(pos), steps, t += kScanMs) == KnobEvent::Moved;
      const float now = f.value();
      if (t - start > graceMs && (moved || now != last)) ++changes;
      last = now;
    }
    return changes;
  }

  // Brings a continuous knob to rest at `pos`, as a turn that ended there.
  void settleAt(double pos) {
    seed(pos - 0.05);
    ramp(pos - 0.05, pos, 5);
    hold(pos, 25, 0);
  }
};

constexpr int kSixtySeconds = 60000 / static_cast<int>(kScanMs);

// Every distinct step count a knob in the registry uses.
std::vector<int> registrySteps() {
  std::vector<int> counts;
  for (int c = 1; c < kCardCount; ++c) {
    for (int k = 0; k < cardDesc(card(c)).knobCount; ++k) {
      const int n = knobSteps(card(c), k);
      if (n > 0 && std::find(counts.begin(), counts.end(), n) == counts.end()) counts.push_back(n);
    }
  }
  return counts;
}

// The stops to test for a step count. Every hysteresis edge (up and down) at 0, +/-0.0003 and
// +/-0.0006 of travel, plus a dense grid across the travel.
std::vector<double> stopsFor(int steps) {
  constexpr double kHysteresis = 0.2;
  const double band = 1.0 / steps;
  std::vector<double> stops;
  for (int k = 1; k < steps; ++k) {
    for (const double edge : {k * band + kHysteresis * band, k * band - kHysteresis * band}) {
      for (const double off : {0.0, 0.0003, -0.0003, 0.0006, -0.0006}) stops.push_back(edge + off);
    }
  }
  for (double p = 0.003; p < 1.0; p += 0.0101) stops.push_back(p);
  return stops;
}

// A stepped knob turned from either end to any stop and left alone never changes its step, at every
// edge of the hysteresis band, for every step count the registry uses.
void checkSteppedKnobHoldsItsStep() {
  std::vector<int> counts = {10, 13, 15, 25};
  for (const int n : registrySteps()) {
    if (std::find(counts.begin(), counts.end(), n) == counts.end()) counts.push_back(n);
  }
  for (const ScanNoise& noise : kScanNoises) {
    int changes = 0;
    int runs = 0;
    for (const int steps : counts) {
      for (const double stop : stopsFor(steps)) {
        for (const double from : {0.0, 1.0}) {
          Bench b(steps, noise);
          b.noise.state += static_cast<uint64_t>(runs) * 7919u;
          b.seed(from);
          b.ramp(from, stop, 10);
          changes += b.hold(stop, kSixtySeconds, 500);
          ++runs;
        }
      }
    }
    check(runs > 1000, "steps hold: the sweep covers every step count and stop");
    check(changes == 0, noise.uniform ? "steps hold: a stepped knob left alone never changes step (uniform noise)"
                                      : "steps hold: a stepped knob left alone never changes step (gaussian noise)");
  }
}

// A stepped knob still follows the hand while it turns, and a turn that stops mid-band lands on
// that band.
void checkSteppedKnobFollowsTheHand() {
  for (const ScanNoise& noise : kScanNoises) {
    Bench b(10, noise);
    b.seed(0.05);
    std::vector<float> seen;
    for (int i = 1; i <= 30; ++i) {
      const bool moved = b.f.update(b.read(0.05 + 0.01 * i), 10, b.t += kScanMs) == KnobEvent::Moved;
      if (moved) seen.push_back(b.f.value());
    }
    check(seen.size() == 3 && seen[0] == 1.0f && seen[1] == 2.0f && seen[2] == 3.0f,
          "steps follow: a turn across three steps reports each step in order");
    b.hold(0.35, 50, 0);
    check(b.f.value() == 3.0f, "steps follow: the turn ends on the step under the knob");

    Bench m(10, noise);
    m.seed(0.05);
    m.ramp(0.05, 0.57, 12);
    m.hold(0.57, 50, 0);
    check(m.f.value() == 5.0f, "steps follow: a turn that stops mid-band reports that band's step");
  }
}

// Rest positions spread across the travel for the nudge checks.
std::vector<double> nudgeRests() {
  std::vector<double> rests;
  for (double p = 0.05; p < 0.92; p += 0.0173) rests.push_back(p);
  return rests;
}

// A nudge under the touch threshold is forgotten: nothing reports more than 1.5 s after the hand
// stopped.
void checkSubThresholdNudgeIsForgotten() {
  for (const ScanNoise& noise : kScanNoises) {
    int late = 0;
    int runs = 0;
    for (const double g : {0.0040, 0.0043, 0.0045, 0.0047}) {
      for (const double p : nudgeRests()) {
        Bench b(0, noise);
        b.noise.state += static_cast<uint64_t>(runs) * 7919u;
        b.settleAt(p);
        b.ramp(p, p + g, 2);
        late += b.hold(p + g, kSixtySeconds, 1500);
        ++runs;
      }
    }
    check(runs > 100 && late == 0, noise.uniform ? "nudge forgotten: a sub-threshold nudge reports nothing after 1.5 s (uniform noise)"
                                                  : "nudge forgotten: a sub-threshold nudge reports nothing after 1.5 s (gaussian noise)");
  }
}

// A real nudge still registers at once and settles on the knob's true position.
void checkRealNudgeStillRegisters() {
  for (const ScanNoise& noise : kScanNoises) {
    int missed = 0;
    int off = 0;
    int runs = 0;
    for (const double g : {0.006, -0.006, 0.01, -0.01}) {
      for (const double p : nudgeRests()) {
        Bench b(0, noise);
        b.noise.state += static_cast<uint64_t>(runs) * 7919u;
        b.settleAt(p);
        const float before = b.f.value();
        const int early = b.ramp(p, p + g, 2) + (b.hold(p + g, 12, 0) > 0 ? 1 : 0);
        if (early == 0 || b.f.value() == before) ++missed;
        b.hold(p + g, 50, 0);
        if (std::fabs(static_cast<double>(b.f.value()) - (p + g)) > 0.0025) ++off;
        ++runs;
      }
    }
    check(missed == 0, "real nudge: 0.6 % and 1 % nudges raise a move within 0.5 s");
    check(off == 0, "real nudge: and settle within 0.25 % of the true position");
  }
}

// After a forgotten nudge, the next real touch lands on the knob.
void checkTouchAfterForgottenNudge() {
  for (const ScanNoise& noise : kScanNoises) {
    int off = 0;
    int runs = 0;
    for (const double p : nudgeRests()) {
      Bench b(0, noise);
      b.noise.state += static_cast<uint64_t>(runs) * 7919u;
      b.settleAt(p);
      b.ramp(p, p + 0.0045, 2);
      b.hold(p + 0.0045, 125, 0);
      b.ramp(p + 0.0045, p + 0.0145, 2);
      b.hold(p + 0.0145, 50, 0);
      if (std::fabs(static_cast<double>(b.f.value()) - (p + 0.0145)) > 0.0025) ++off;
      ++runs;
    }
    check(off == 0, "after a forgotten nudge: the next real touch settles within 0.25 % of the knob");
  }
}

// A stepped knob resting inside the end snap stays on its end step.
void checkSteppedKnobRestsInsideEndSnap() {
  for (const ScanNoise& noise : kScanNoises) {
    for (const int steps : {10, 25}) {
      for (const bool high : {false, true}) {
        const double rest = high ? 1.0 - 0.0053 : 0.0053;
        const float end = high ? static_cast<float>(steps - 1) : 0.0f;
        Bench b(steps, noise);
        b.seed(0.5);
        b.ramp(0.5, rest, 10);
        check(b.hold(rest, kSixtySeconds, 500) == 0 && b.f.value() == end,
              "snap rest: a stepped knob resting inside the end snap stays on its end step for 60 s");
      }
    }
  }
}

void checkKnobFilter() {
  checkSteppedKnobHoldsItsStep();
  checkSteppedKnobFollowsTheHand();
  checkSubThresholdNudgeIsForgotten();
  checkRealNudgeStillRegisters();
  checkTouchAfterForgottenNudge();
  checkSteppedKnobRestsInsideEndSnap();
  checkKnobFilterContinuous();
  checkKnobFilterStepped();
  checkKnobFilterReseedReference();
  checkKnobRestsAtTheStop();
  checkKnobTracksEveryChange();
  checkKnobNoisyRest();
  checkKnobFineNudge();
  checkKnobRestsInsideEndSnap();
  checkKnobNudgeOutOfEndSnap();
  checkKnobPosition();
  checkKnobRestep();
  checkKnobBankSeeding();
  checkKnobBankMoves();
  checkKnobBankReportedValue();
  checkKnobBankSteps();
  checkKnobBankTouch();
}

void checkEvery() {
  Every e(100);
  check(!e.due(50), "every: not due inside the first period");
  check(e.due(100) && !e.due(150), "every: due once per period");
  check(e.due(200), "every: due again after a period");
  Every wrap(100);
  wrap.due(0xFFFFFF00u);
  check(!wrap.due(0xFFFFFF50u) && wrap.due(0x00000020u), "every: survives the millisecond counter wrapping");
}

void checkPublishGate() {
  PublishGate gate;
  check(!gate.take(true, false), "publish gate: nothing changed, nothing to publish");
  check(gate.take(true, true), "publish gate: a change publishes");
  check(!gate.take(false, true) && gate.take(true, false), "publish gate: a change before the panel is read waits for it");
  gate.markStale();
  check(!gate.take(false, false) && gate.take(true, false) && !gate.take(true, false),
        "publish gate: a stale request waits for the panel and fires once");
}

void checkCanvasHandoff() {
  CanvasHandoff h;
  check(!h.update(false), "handoff: the face owning the canvas is not a release");
  check(!h.update(true) && !h.update(true), "handoff: holding the canvas is not a release");
  check(h.update(false) && !h.update(false), "handoff: the first pass after the release reports it once");
}

// The sketch saves a pending settings change the moment the menu closes.
void checkMenuCloseSave() {
  FallingEdge closed;
  check(!closed.update(false), "menu close: a menu that was never open does not close");
  check(!closed.update(true) && !closed.update(true), "menu close: clicks in an open menu save on the debounce");
  check(closed.update(false), "menu close: the pass the menu closes saves at once");
  check(!closed.update(false), "menu close: it fires once per close");
}

void checkResetWait() {
  ResetWait w;
  w.start(1000);
  check(w.update(1000, false, false) == ResetWait::Verdict::Go, "reset wait: idle stores reset at once");
  check(w.update(1000 + kResetWaitMs - 1, true, false) == ResetWait::Verdict::Wait,
        "reset wait: busy stores are waited for");
  check(w.update(1000 + kResetWaitMs, true, false) == ResetWait::Verdict::GiveUp,
        "reset wait: the wait gives up after kResetWaitMs");

  ResetWait e;
  e.start(0);
  check(e.update(4000, true, true) == ResetWait::Verdict::Wait, "reset wait: a running erase is waited out, however long");
  check(e.update(4000 + kResetWaitMs - 1, true, false) == ResetWait::Verdict::Wait,
        "reset wait: the program words after an erase get the whole wait");
  check(e.update(4000 + kResetWaitMs, true, false) == ResetWait::Verdict::GiveUp, "reset wait: then it gives up");

  ResetWait wrap;
  wrap.start(0xFFFFFF00u);
  check(wrap.update(0xFFFFFF00u + kResetWaitMs - 1, true, false) == ResetWait::Verdict::Wait &&
            wrap.update(0xFFFFFF00u + kResetWaitMs, true, false) == ResetWait::Verdict::GiveUp,
        "reset wait: the count holds across a millisecond wrap");
}

void checkJackSwitch() {
  JackSwitch j(InputJack::Mic);
  j.update(0, InputJack::Mic, false);
  check(!j.holdMute() && j.relay() == InputJack::Mic, "jack: no change, no hold");

  j.update(10, InputJack::Line, false);
  check(j.holdMute() && j.relay() == InputJack::Mic, "jack: request holds the mute, relay waits");
  j.update(20, InputJack::Line, false);
  check(j.relay() == InputJack::Mic, "jack: relay waits until fully muted");
  j.update(30, InputJack::Line, true);
  check(j.relay() == InputJack::Line && j.holdMute(), "jack: relay switches when fully muted");
  j.update(30 + kRelaySettleMs - 1, InputJack::Line, true);
  check(j.holdMute(), "jack: hold stays until the relay settles");
  j.update(30 + kRelaySettleMs, InputJack::Line, true);
  check(!j.holdMute() && j.relay() == InputJack::Line, "jack: hold released after the settle time");

  j.update(100, InputJack::Mic, true);
  j.update(110, InputJack::Line, true);
  check(j.relay() == InputJack::Mic, "jack: relay moved on the first request");
  j.update(111, InputJack::Line, true);
  j.update(111 + kRelaySettleMs, InputJack::Line, true);
  j.update(112 + kRelaySettleMs, InputJack::Line, true);
  check(j.holdMute() && j.relay() == InputJack::Line, "jack: a second change mid-sequence ends on the latest request");
  j.update(112 + 2 * kRelaySettleMs, InputJack::Line, true);
  check(!j.holdMute() && j.relay() == InputJack::Line, "jack: latest request settles and releases");
}

void checkJackRequestWithdrawn() {
  JackSwitch j(InputJack::Mic);
  j.update(0, InputJack::Line, false);
  check(j.holdMute(), "jack: a request holds the mute");
  j.update(5, InputJack::Mic, false);
  check(!j.holdMute() && j.relay() == InputJack::Mic, "jack: a request withdrawn before the mute needs no dip");
}

// Steps the sequence once per ms from `from` to `to` inclusive and returns the last outputs.
MuteOutputs runMute(MuteSequence& m, uint32_t from, uint32_t to, bool released) {
  MuteOutputs out;
  for (uint32_t t = from; t <= to; ++t) out = m.update(t, released);
  return out;
}

// Brings a sequence through the power-on release: clocks at 100 ms, the relay closing at
// kRelayCloseAfterPowerOnMs, Unmuted kRelaySettleMs later. Returns the time it reached Unmuted.
uint32_t powerOnRelease(MuteSequence& m) {
  m.reset(true, 0);
  m.clocksRunning();
  const uint32_t unmutedAt = kRelayCloseAfterPowerOnMs + kRelaySettleMs;
  runMute(m, 0, unmutedAt, true);
  return unmutedAt;
}

// The power-on release: XSMT rises as soon as the clocks run, into the open relay with the output
// held at zero, MUTE_N rises no earlier than 6.0 s after reset, the relay settles, and then the hold
// lifts so the output fades up.
void checkMuteSequence() {
  MuteSequence m;
  m.reset(true, 0);
  MuteOutputs out = runMute(m, 0, 99, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted() && m.outputHeld(), "mute: stays muted before the clocks run");
  m.clocksRunning();
  out = m.update(100, true);
  check(out.xsmtHigh && !out.muteNHigh && !m.fullyMuted() && m.outputHeld(),
        "mute: XSMT rises as soon as the clocks run, with MUTE_N low and the output held at zero");
  out = runMute(m, 101, kRelayCloseAfterPowerOnMs - 1, true);
  check(out.xsmtHigh && !out.muteNHigh && m.outputHeld(), "mute: MUTE_N waits for 6.0 s after reset");
  out = m.update(kRelayCloseAfterPowerOnMs, true);
  check(out.xsmtHigh && out.muteNHigh && m.active() && m.outputHeld(),
        "mute: MUTE_N rises at 6.0 s and the output is still held");
  out = runMute(m, kRelayCloseAfterPowerOnMs + 1, kRelayCloseAfterPowerOnMs + kRelaySettleMs - 1, true);
  check(out.xsmtHigh && out.muteNHigh && m.outputHeld(), "mute: the output stays held while the relay settles");
  out = m.update(kRelayCloseAfterPowerOnMs + kRelaySettleMs, true);
  check(out.xsmtHigh && out.muteNHigh && !m.active() && !m.outputHeld(),
        "mute: after the settle the sequence is unmuted and the hold lifts for the fade up");

  // The mute order is unchanged: XSMT falls, 5 ms, MUTE_N falls. The hold stays down until fully muted.
  uint32_t t = kRelayCloseAfterPowerOnMs + kRelaySettleMs + 100;
  runMute(m, t, t + kSwitchDebounceMs - 1, false);
  out = m.update(t + kSwitchDebounceMs, false);
  check(!out.xsmtHigh && out.muteNHigh && !m.outputHeld(), "mute: XSMT falls first, MUTE_N still high");
  out = runMute(m, t + kSwitchDebounceMs + 1, t + kSwitchDebounceMs + kXsmtLeadMs - 1, false);
  check(!out.xsmtHigh && out.muteNHigh && !m.fullyMuted() && !m.outputHeld(), "mute: MUTE_N waits out the XSMT lead");
  out = m.update(t + kSwitchDebounceMs + kXsmtLeadMs, false);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted() && m.outputHeld(),
        "mute: MUTE_N falls after the lead and the output is held at zero");

  // A later release has the same order without the 6 s wait: XSMT, 5 ms, MUTE_N, 20 ms, hold lifts.
  t += 1000;
  m.update(t, true);
  runMute(m, t + 1, t + kSwitchDebounceMs - 1, true);
  out = m.update(t + kSwitchDebounceMs, true);
  check(out.xsmtHigh && !out.muteNHigh && m.outputHeld(), "mute: a later release raises XSMT first");
  const uint32_t xsmtAt = t + kSwitchDebounceMs;
  out = runMute(m, xsmtAt + 1, xsmtAt + kXsmtLeadMs - 1, true);
  check(out.xsmtHigh && !out.muteNHigh, "mute: a later release waits only the XSMT lead, not 6 s");
  out = m.update(xsmtAt + kXsmtLeadMs, true);
  check(out.xsmtHigh && out.muteNHigh && m.outputHeld(), "mute: a later release raises MUTE_N after the lead");
  out = runMute(m, xsmtAt + kXsmtLeadMs + 1, xsmtAt + kXsmtLeadMs + kRelaySettleMs - 1, true);
  check(m.outputHeld(), "mute: a later release holds the output through the relay settle");
  out = m.update(xsmtAt + kXsmtLeadMs + kRelaySettleMs, true);
  check(!m.active() && !m.outputHeld(), "mute: a later release lifts the hold after the relay settle");
}

// A switch held muted at power-on and released at 2 s still waits for 6.0 s, and clocks that start
// after 6.0 s release at once.
void checkMutePowerOnWait() {
  MuteSequence early;
  early.reset(false, 0);
  early.clocksRunning();
  runMute(early, 0, 1999, false);
  MuteOutputs out = runMute(early, 2000, 2000 + kSwitchDebounceMs, true);
  check(out.xsmtHigh && !out.muteNHigh, "mute: a switch released at 2 s raises XSMT and keeps MUTE_N low");
  out = runMute(early, 2000 + kSwitchDebounceMs + 1, kRelayCloseAfterPowerOnMs - 1, true);
  check(out.xsmtHigh && !out.muteNHigh, "mute: the relay still waits for 6.0 s after reset");
  out = early.update(kRelayCloseAfterPowerOnMs, true);
  check(out.xsmtHigh && out.muteNHigh, "mute: MUTE_N rises at 6.0 s");

  MuteSequence late;
  late.reset(true, 0);
  runMute(late, 0, 7999, true);
  late.clocksRunning();
  out = late.update(8000, true);
  check(out.xsmtHigh && !out.muteNHigh, "mute: clocks starting after 6.0 s raise XSMT at once");
  out = late.update(8000 + kXsmtLeadMs, true);
  check(out.xsmtHigh && out.muteNHigh, "mute: and MUTE_N follows after the XSMT lead");
}

// A warm start skips the 6 s: XSMT rises when the clocks run, MUTE_N follows the XSMT lead later, the
// relay settles, and the hold lifts. A hold, the switch and the clocks still gate it.
void checkMuteWarmStart() {
  MuteSequence m;
  m.reset(true, 0);
  m.warmStart();
  MuteOutputs out = runMute(m, 0, 99, true);
  check(!out.xsmtHigh && !out.muteNHigh, "mute warm: stays muted before the clocks run");
  m.clocksRunning();
  out = m.update(100, true);
  check(out.xsmtHigh && !out.muteNHigh && m.outputHeld(), "mute warm: XSMT rises with the clocks");
  out = runMute(m, 101, 100 + kXsmtLeadMs - 1, true);
  check(!out.muteNHigh, "mute warm: MUTE_N waits for the XSMT lead");
  out = m.update(100 + kXsmtLeadMs, true);
  check(out.xsmtHigh && out.muteNHigh && m.outputHeld(), "mute warm: MUTE_N rises one XSMT lead after XSMT");
  out = runMute(m, 100 + kXsmtLeadMs + 1, 100 + kXsmtLeadMs + kRelaySettleMs - 1, true);
  check(m.outputHeld(), "mute warm: the output stays held through the relay settle");
  out = m.update(100 + kXsmtLeadMs + kRelaySettleMs, true);
  check(!m.active() && !m.outputHeld() && m.powerOnWait() == false, "mute warm: the output fades up after the settle, with no 6 s");

  MuteSequence cold;
  cold.reset(true, 0);
  cold.clocksRunning();
  out = runMute(cold, 0, 5000, true);
  check(!out.muteNHigh, "mute warm: a cold start still waits for 6 s");

  MuteSequence held;
  held.reset(true, 0);
  held.warmStart();
  held.clocksRunning();
  held.hold(true);
  out = runMute(held, 0, 2000, true);
  check(!out.xsmtHigh && !out.muteNHigh, "mute warm: a hold keeps the relay open");
  held.hold(false);
  out = runMute(held, 2001, 2001 + kXsmtLeadMs + 1, true);
  check(out.muteNHigh, "mute warm: the relay closes once the hold lifts");

  MuteSequence sw;
  sw.reset(false, 0);
  sw.warmStart();
  sw.clocksRunning();
  out = runMute(sw, 0, 2000, false);
  check(!out.xsmtHigh && !out.muteNHigh, "mute warm: the MUTE switch keeps the relay open");
}

// The power-on wait runs once. A release just after the millisecond counter wraps, 49.7 days on,
// waits only the XSMT lead.
void checkMuteClockWrap() {
  MuteSequence m;
  powerOnRelease(m);
  const uint32_t mutedAt = 0xFFFF0000u;
  runMute(m, mutedAt, mutedAt + kSwitchDebounceMs + kXsmtLeadMs, false);
  check(m.fullyMuted(), "mute wrap: muted before the counter wraps");
  const uint32_t releasedAt = 100;
  MuteOutputs out = runMute(m, releasedAt, releasedAt + kSwitchDebounceMs, true);
  check(out.xsmtHigh && !out.muteNHigh, "mute wrap: a release after the wrap raises XSMT");
  out = m.update(releasedAt + kSwitchDebounceMs + kXsmtLeadMs, true);
  check(out.muteNHigh, "mute wrap: MUTE_N follows after the XSMT lead, not the power-on wait");
}

// powerOnWait() holds from reset through the release and clears for good once Unmuted. When the
// switch or a hold keeps the output muted, it clears at kRelayCloseAfterPowerOnMs instead.
void checkMutePowerOnFlag() {
  MuteSequence m;
  m.reset(true, 0);
  check(m.powerOnWait(), "mute wait: set from reset");
  m.clocksRunning();
  runMute(m, 0, kRelayCloseAfterPowerOnMs + kRelaySettleMs - 1, true);
  check(m.powerOnWait() && m.active(), "mute wait: still set through the release");
  m.update(kRelayCloseAfterPowerOnMs + kRelaySettleMs, true);
  check(!m.active() && !m.powerOnWait(), "mute wait: clear once Unmuted");
  m.update(kRelayCloseAfterPowerOnMs + kRelaySettleMs + 1, false);
  runMute(m, kRelayCloseAfterPowerOnMs + kRelaySettleMs + 2, kRelayCloseAfterPowerOnMs + 5000, false);
  check(m.active() && !m.powerOnWait(), "mute wait: a later mute does not set it again");

  MuteSequence sw;
  sw.reset(false, 0);
  sw.clocksRunning();
  runMute(sw, 0, kRelayCloseAfterPowerOnMs - 1, false);
  check(sw.powerOnWait(), "mute wait: a muted switch keeps it set before 6.0 s");
  sw.update(kRelayCloseAfterPowerOnMs, false);
  check(!sw.powerOnWait() && sw.active(), "mute wait: a muted switch clears it at 6.0 s");
  runMute(sw, kRelayCloseAfterPowerOnMs + 1, kRelayCloseAfterPowerOnMs + 3000, false);
  sw.update(kRelayCloseAfterPowerOnMs + 3001, true);
  check(!sw.powerOnWait(), "mute wait: it stays clear after the switch is released");

  MuteSequence held;
  held.reset(true, 0);
  held.clocksRunning();
  held.hold(true);
  runMute(held, 0, kRelayCloseAfterPowerOnMs - 1, true);
  check(held.powerOnWait(), "mute wait: a hold keeps it set before 6.0 s");
  held.update(kRelayCloseAfterPowerOnMs, true);
  check(!held.powerOnWait() && held.active(), "mute wait: a hold clears it at 6.0 s");
  held.hold(false);
  runMute(held, kRelayCloseAfterPowerOnMs + 1, kRelayCloseAfterPowerOnMs + 3000, true);
  check(!held.powerOnWait(), "mute wait: it stays clear after the hold lifts");

  MuteSequence trip;
  trip.reset(true, 0);
  trip.clocksRunning();
  trip.trip(true);
  runMute(trip, 0, kRelayCloseAfterPowerOnMs - 1, true);
  check(trip.powerOnWait(), "mute wait: a trip keeps it set before 6.0 s");
  trip.update(kRelayCloseAfterPowerOnMs, true);
  check(!trip.powerOnWait() && trip.active(), "mute wait: a trip clears it at 6.0 s");

  MuteSequence noClocks;
  noClocks.reset(true, 0);
  runMute(noClocks, 0, kRelayCloseAfterPowerOnMs, true);
  check(!noClocks.powerOnWait(), "mute wait: clocks that never run clear it at 6.0 s");
}

void checkMuteLatchAndHold() {
  MuteSequence m;
  uint32_t t = powerOnRelease(m);
  check(!m.active(), "mute: unmuted after the power-on release");

  t += 1000;
  m.hold(true);
  MuteOutputs out = runMute(m, t, t + kXsmtLeadMs, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted(), "mute: a hold mutes through the sequence");
  t += 100;
  out = runMute(m, t, t + kRelaySettleMs + 1, true);
  check(!out.xsmtHigh && !out.muteNHigh, "mute: the output stays muted while held");
  m.hold(false);
  t += 100;
  out = runMute(m, t, t + kXsmtLeadMs + kRelaySettleMs + 1, true);
  check(out.xsmtHigh && out.muteNHigh && !m.active(), "mute: releasing the hold runs the release sequence");

  t += 100;
  m.latch();
  out = runMute(m, t, t + kXsmtLeadMs, true);
  check(m.fullyMuted() && !out.xsmtHigh, "mute: a latch mutes");
  out = runMute(m, t + 100, t + 300, true);
  check(!out.xsmtHigh && !out.muteNHigh, "mute: a latch ignores a released switch");
}

// Muted again while XSMT is up and the relay still open: XSMT drops, MUTE_N never rose.
void checkMuteMidRelease() {
  MuteSequence mid;
  mid.reset(true, 0);
  mid.clocksRunning();
  runMute(mid, 0, 500, true);
  mid.hold(true);
  MuteOutputs out = mid.update(501, true);
  check(!out.xsmtHigh && !out.muteNHigh && mid.fullyMuted() && mid.outputHeld(),
        "mute: muted again before the relay closes drops XSMT and keeps MUTE_N low");

  // Muted again after MUTE_N rose: XSMT drops first, MUTE_N follows after the lead, and the output
  // stays held through it.
  MuteSequence closing;
  closing.reset(true, 0);
  closing.clocksRunning();
  runMute(closing, 0, kRelayCloseAfterPowerOnMs + 1, true);
  closing.hold(true);
  const uint32_t t = kRelayCloseAfterPowerOnMs + 2;
  out = closing.update(t, true);
  check(!out.xsmtHigh && out.muteNHigh && closing.outputHeld(), "mute: muted again mid-release keeps XSMT low");
  out = runMute(closing, t + 1, t + kXsmtLeadMs, true);
  check(!out.muteNHigh && closing.fullyMuted() && closing.outputHeld(), "mute: a mid-release mute ends fully muted");
}

// reset() returns to the fully muted start: no latch, hold or running clocks survive it, and the
// power-on wait counts from the reset.
void checkMuteReset() {
  MuteSequence m;
  m.reset(true, 0);
  m.clocksRunning();
  m.latch();
  m.hold(true);
  m.reset(true, 5000);
  const MuteOutputs out = runMute(m, 5000, 20000, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted() && m.outputHeld(), "mute: reset waits for the clocks again");
  m.clocksRunning();
  runMute(m, 20001, 20001 + kXsmtLeadMs + kRelaySettleMs + 1, true);
  check(!m.active(), "mute: after reset a released switch and running clocks unmute");

  MuteSequence fresh;
  fresh.reset(true, 5000);
  fresh.clocksRunning();
  const MuteOutputs wait = runMute(fresh, 5000, 5000 + kRelayCloseAfterPowerOnMs - 1, true);
  check(wait.xsmtHigh && !wait.muteNHigh, "mute: the power-on wait counts from the reset");
}

// An interrupt has already pulled both pins low. The sequence counts as muted at once, holds there
// while the trip lasts, and then releases in the usual order.
void checkMuteTrip() {
  MuteSequence m;
  powerOnRelease(m);
  m.trip(true);
  const uint32_t t = kRelayCloseAfterPowerOnMs + 1000;
  MuteOutputs out = m.update(t, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted() && m.outputHeld(),
        "mute trip: both pins low, fully muted and the output held at once");
  out = runMute(m, t + 1, t + 500, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.active() && m.outputHeld(), "mute trip: holds while the trip lasts");
  m.trip(false);
  out = m.update(t + 501, true);
  check(out.xsmtHigh && !out.muteNHigh && m.outputHeld(), "mute trip: the release raises XSMT first");
  out = runMute(m, t + 502, t + 501 + kXsmtLeadMs, true);
  check(out.muteNHigh && out.xsmtHigh && m.outputHeld(), "mute trip: MUTE_N follows after the lead");
  out = runMute(m, t + 502 + kXsmtLeadMs, t + 501 + kXsmtLeadMs + kRelaySettleMs, true);
  check(out.muteNHigh && out.xsmtHigh && !m.active() && !m.outputHeld(), "mute trip: the hold lifts after the settle");

  // Mid-release the trip still wins at once, and a restart's release runs in the usual order.
  const uint32_t u = t + 2000;
  m.hold(true);
  m.update(u, true);
  m.hold(false);
  m.trip(true);
  out = m.update(u + 1, true);
  check(!out.xsmtHigh && !out.muteNHigh && m.fullyMuted() && m.outputHeld(), "mute trip: a trip mid-mute drops both pins");
  m.clocksRunning();
  m.trip(false);
  out = m.update(u + 2, true);
  check(out.xsmtHigh && !out.muteNHigh && m.outputHeld(), "mute trip: a restart raises XSMT into the open relay");
}

void checkPowerFailCounts() {
  check(railCounts(kPowerTripMv, 12) == 2947u, "power: 4.75 V on 5VA reads 2947 at 12 bits");
  check(railMv(4095, 12) == kVaSenseDivider * kVrefMv, "power: full scale is twice VREF+");
  check(railMv(2947, 12) == 4749, "power: the trip count reads back just under 4.75 V");
}

// Holds `mv` from `from` to `to` in 10 ms polls. Returns whether the watch still held the mute at
// the last poll.
bool pollRail(PowerFailWatch& w, uint32_t from, uint32_t to, uint32_t mv) {
  bool holding = false;
  for (uint32_t t = from; t <= to; t += 10) holding = w.update(t, mv, false);
  return holding;
}

void checkPowerFailWatch() {
  PowerFailWatch w;
  check(!w.update(0, 5000, false), "power: a good rail does not trip");
  check(w.update(10, 5000, true), "power: the interrupt trips at once");
  check(pollRail(w, 20, 20 + kPowerHoldMs - 10, 5000), "power: the mute holds until the rail has held");
  check(!w.update(20 + kPowerHoldMs, 5000, false), "power: the mute releases after kPowerHoldMs of good rail");

  check(w.update(1000, 5000, true) && pollRail(w, 1010, 2000, 4800),
        "power: a rail between the trip and clear levels never releases");
  check(pollRail(w, 2010, 2010 + kPowerHoldMs - 10, 4900) && !w.update(2010 + kPowerHoldMs, 4900, false),
        "power: above the clear level the hold runs from the first good reading");

  check(w.update(3000, 5000, true) && pollRail(w, 3010, 3290, 5000), "power: tripped again");
  check(w.update(3300, 4700, false), "power: a dip under the trip level in the hold trips again");
  check(pollRail(w, 3310, 3300 + kPowerHoldMs, 5000) && !w.update(3310 + kPowerHoldMs, 5000, false),
        "power: the dip restarts the hold");

  PowerFailWatch polled;
  check(polled.update(0, 4700, false) && polled.tripped(), "power: a low reading trips without the interrupt");
}

}  // namespace

void checkInputLogic() {
  checkDebounce();
  checkMenuButton();
  checkSteppedPosition();
  checkKnobFilter();
  checkEvery();
  checkPublishGate();
  checkCanvasHandoff();
  checkMenuCloseSave();
  checkResetWait();
  checkJackSwitch();
  checkJackRequestWithdrawn();
  checkMuteSequence();
  checkMutePowerOnWait();
  checkMuteWarmStart();
  checkMuteClockWrap();
  checkMutePowerOnFlag();
  checkMuteLatchAndHold();
  checkMuteMidRelease();
  checkMuteReset();
  checkMuteTrip();
  checkPowerFailCounts();
  checkPowerFailWatch();
}
