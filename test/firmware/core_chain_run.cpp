// Checks the audio block's chain walk, the slot toggle crossfade and the BYPASS mix on the host.
// Covers the card to engine routing, the pitch path between slots, the ping-pong buffers, the NaN guard,
// the stage timing, the shipped layout over several blocks, the slot crossfade's gain law and its
// engine start and stop, and the BYPASS crossfade. The late block's dry pass is in core_block_tail.cpp.

#include "support.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/chain_run.h"
#include "core/compose.h"
#include "core/layout.h"
#include "core/layout_fade.h"
#include "core/panel.h"
#include "core/registry.h"
#include "core/settings.h"

namespace {

constexpr int kN = cv::kBlock;
using Block = std::array<float, kN>;

// Holds the engines of one chain, built the way the board builds them. It is too big for the stack.
struct Rig {
  std::unique_ptr<cv::AutotuneFx> autotune = std::make_unique<cv::AutotuneFx>();
  std::unique_ptr<cv::PitchShiftFx> pitchShift = std::make_unique<cv::PitchShiftFx>();
  std::unique_ptr<cv::Unison> unison = std::make_unique<cv::Unison>();
  std::unique_ptr<cv::Distortion> distortion = std::make_unique<cv::Distortion>();
  ChainEngines engines{*autotune, *pitchShift, *unison, *distortion};
  SlotFades fades;
};

std::unique_ptr<Rig> newRig() { return std::make_unique<Rig>(); }

// Stands in for the cycle counter and never advances, for runs that ignore the timing.
struct StillClock {
  uint32_t operator()() { return 0; }
};

// Stands in for the cycle counter. Its k-th read returns k * k, so each pair of reads differs by a
// number of its own.
struct SquareClock {
  uint32_t reads = 0;
  uint32_t operator()() {
    const uint32_t t = reads * reads;
    ++reads;
    return t;
  }
};

// Makes a steady tone that continues across blocks.
Block tone(int block, float amp) {
  constexpr double kPi = 3.14159265358979323846;
  constexpr double kHz = 220.0;
  Block x{};
  for (int i = 0; i < kN; ++i) {
    const double t = static_cast<double>(block * kN + i) / cv::kSampleRate;
    x[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(2.0 * kPi * kHz * t));
  }
  return x;
}

double rms(const Block& x) {
  double sum = 0.0;
  for (float v : x) sum += static_cast<double>(v) * static_cast<double>(v);
  return std::sqrt(sum / kN);
}

float maxAbsDiff(const Block& a, const Block& b) {
  float worst = 0.0f;
  for (size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::fabs(a[i] - b[i]));
  return worst;
}

bool allFinite(const Block& x) {
  return std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); });
}

bool allZero(const Block& x) {
  return std::all_of(x.begin(), x.end(), [](float v) { return v == 0.0f; });
}

// Places the cards in slot order and leaves the rest Empty.
Layout layoutOf(std::initializer_list<Card> cards) {
  Layout layout;
  layout.card.fill(Card::Empty);
  size_t slot = 0;
  for (Card c : cards) layout.card[slot++] = c;
  return layout;
}

// Turns every toggle on, puts every knob at `knob` and sets CLEANUP EQ to STRONG when `eq`, else OFF.
ChainSnapshot snapshotFor(const Layout& layout, float knob, bool eq) {
  PanelReading panel;
  panel.toggle.fill(true);
  for (auto& slot : panel.knob) slot.fill(knob);
  Settings settings;
  settings.cleanupEq = eq ? CleanupEq::Strong : CleanupEq::Off;
  return composeSnapshot(layout, panel, settings, BenchOverrides());
}

struct Run {
  Block out;
  bool finite;
  ChainCycles cycles;
};

// Runs one block through runChain on `rig`.
template <typename Clock>
Run runBlock(Rig& rig, const ChainSnapshot& snap, const Block& in, Clock clock) {
  Run run{in, true, {}};
  Block scratch{};
  run.finite = runChain(rig.engines, rig.fades, run.out.data(), scratch.data(), kN, snap, clock, run.cycles);
  return run;
}

// Runs the chain by hand on `rig`'s own engines, with a fresh buffer per stage and a plain copy in
// between. The front half of CLEANUP EQ goes first, then the slots, then the back half of CLEANUP EQ.
Block byHand(Rig& rig, const ChainSnapshot& snap, const Block& in) {
  Block cur = in;
  Block next{};
  const int tameSlot = feedbackTameSlot(snap.layout);
  if (tameSlot >= 0) noteTameMic(rig.engines, cur.data(), kN);
  rig.engines.polish.processFront(cur.data(), next.data(), kN, snap.params.eq);
  cur = next;
  PitchPath path;
  for (int s = 0; s < kSlotCount; ++s) {
    const Card c = snap.layout.card[static_cast<size_t>(s)];
    if (s + 1 == tameSlot && c == Card::Distortion) noteTameKey(rig.engines, cur.data(), kN);
    if (runStage(rig.engines, c, cur.data(), next.data(), kN, snap.params, path)) cur = next;
  }
  rig.engines.polish.processBack(cur.data(), next.data(), kN, snap.params.eq);
  return next;
}

void checkRouting() {
  ChainParams p;  // the Input gate is on
  p.inputGate.thresholdDb = 0.0f;
  p.inputGate.tuning.holdMs = 0.0f;

  // A gate that is on has closed after 66 ms of a -10 dBFS tone against a threshold of 0 dB.
  for (const bool gateOn : {true, false}) {
    ChainParams params = p;
    params.inputGate.on = gateOn;
    auto rig = newRig();
    Block in{};
    Block out{};
    PitchPath path;
    bool copied = true;
    for (int b = 0; b < 50; ++b) {
      in = tone(b, 0.3f);
      const bool wrote = runStage(rig->engines, Card::InputGate, in.data(), out.data(), kN, params, path);
      check(wrote, "stage: a gate card always writes");
      copied = copied && out == in;
    }
    if (gateOn) {
      check(rms(out) < 0.5 * rms(in), "stage: a card reads its own gate's settings and closes");
    } else {
      check(copied, "stage: a card whose gate is off passes the block untouched");
    }
  }
}

void checkEmptyAndPitchCards() {
  auto rig = newRig();
  const ChainParams p;
  const Block in = tone(0, 0.3f);
  Block out;
  out.fill(7.0f);
  PitchPath path;
  check(!runStage(rig->engines, Card::Empty, in.data(), out.data(), kN, p, path) && out[0] == 7.0f && !path.autotuneAhead,
        "stage: an Empty slot writes nothing");
  check(runStage(rig->engines, Card::Autotune, in.data(), out.data(), kN, p, path) && path.autotuneAhead && path.adjacent &&
            path.upstream.result == &rig->engines.autotune.pitch(),
        "stage: Autotune runs its own engine and hands its tracker on");
  out.fill(7.0f);
  check(runStage(rig->engines, Card::PitchShift, in.data(), out.data(), kN, p, path) && !path.adjacent && out[0] != 7.0f,
        "stage: a second pitch card in the same pass runs its own engine");
  PitchPath pitchShiftOnly;
  check(runStage(rig->engines, Card::PitchShift, in.data(), out.data(), kN, p, pitchShiftOnly) && !pitchShiftOnly.autotuneAhead,
        "stage: Pitch Shift alone runs, and hands nothing on with no Autotune ahead");
  check(runStage(rig->engines, Card::FormantShift, in.data(), out.data(), kN, p, pitchShiftOnly),
        "stage: Formant Shift runs its own engine");
}

// The walk equals the chain run by hand, whichever side the last writing stage left the block on.
// CLEANUP EQ is on, so a finished block left in the scratch buffer would miss the back half's dip,
// presence and trim and differ by much more than the tolerance.
void checkWalkAgainstHand() {
  constexpr float kTolerance = 1e-5f;
  const std::initializer_list<std::initializer_list<Card>> layouts = {
      {},
      {Card::Distortion},
      {Card::Slapback, Card::Distortion},
      {Card::Unison, Card::Empty, Card::Slapback, Card::Distortion},
  };
  for (const auto& cards : layouts) {
    const ChainSnapshot snap = snapshotFor(layoutOf(cards), 0.5f, true);
    auto chain = newRig();
    auto hand = newRig();
    float worst = 0.0f;
    bool finite = true;
    for (int b = 0; b < 4; ++b) {
      const Block in = tone(b, 0.3f);
      const Run run = runBlock(*chain, snap, in, StillClock());
      worst = std::max(worst, maxAbsDiff(run.out, byHand(*hand, snap, in)));
      finite = finite && run.finite;
    }
    check(worst < kTolerance, "chain: the finished block lands in the caller's buffer for any number of writing stages");
    check(finite, "chain: a clean pass reports finite");
  }
}

// With nothing in the slots and CLEANUP EQ off, the block passes bit for bit.
void checkEmptyChain() {
  const ChainSnapshot snap = snapshotFor(layoutOf({}), 0.5f, false);
  auto rig = newRig();
  bool same = true;
  for (int b = 0; b < 4; ++b) {
    const Block in = tone(b, 0.3f);
    same = same && runBlock(*rig, snap, in, StillClock()).out == in;
  }
  check(same, "chain: an empty layout with CLEANUP EQ off passes the block untouched");
}

// With CLEANUP EQ off, nothing runs between the guard and the end of the chain, so the chain's output is
// the block the guard passed, bit for bit, whichever buffer the last writing slot left it in.
void checkOffTailIsGuardedBlock() {
  const std::initializer_list<std::initializer_list<Card>> layouts = {
      {Card::Distortion},
      {Card::Slapback, Card::Distortion},
      {Card::Unison, Card::Empty, Card::Slapback, Card::Distortion},
  };
  bool same = true;
  for (const auto& cards : layouts) {
    const ChainSnapshot snap = snapshotFor(layoutOf(cards), 0.5f, false);
    auto rig = newRig();
    for (int b = 0; b < 4; ++b) {
      Block out = tone(b, 0.3f);
      Block scratch{};
      Block guarded{};
      ChainCycles cycles;
      auto tap = [&guarded](const float* block) { std::copy(block, block + kN, guarded.begin()); };
      runChain(rig->engines, rig->fades, out.data(), scratch.data(), kN, snap, StillClock(), cycles, tap);
      same = same && out == guarded && !allZero(out);
    }
  }
  check(same, "chain: with CLEANUP EQ off the output is the block the guard passed, bit for bit");
}

// Autotune and Pitch Shift in one layout each run their own engine on the block the slot ahead hands them: the
// chain's output is Autotune's engine run by hand, then Pitch Shift's on its output.
void checkPitchCardsInSeries() {
  const ChainSnapshot snap = snapshotFor(layoutOf({Card::Autotune, Card::PitchShift}), 0.5f, false);
  auto chain = newRig();
  auto direct = newRig();
  bool same = true;
  bool moved = false;
  for (int b = 0; b < 200; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*chain, snap, in, StillClock());
    Block tuned{};
    Block want{};
    direct->engines.autotune.process(in.data(), tuned.data(), kN, snap.params.pitchCards.autotune);
    direct->engines.pitchShift.process(tuned.data(), want.data(), kN, snap.params.pitchCards.pitchShift);
    same = same && run.out == want;
    moved = moved || maxAbsDiff(run.out, in) > 0.01f;
  }
  check(same && moved, "chain: Autotune and Pitch Shift each run their own engine, Pitch Shift on Autotune's output");
}

// A Deepthroat card keeps a ring of its own input. While its slot sits settled off, each block clears a slice of
// it (2 KB at most), so the ring is clear 31 blocks after the fade-out ends and the reset at the next
// switch-on has nothing left to clear.
void checkDeepthroatRingRests() {
  constexpr int kSlot = 5;
  ChainSnapshot snap = snapshotFor(layoutOf({Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Deepthroat}), 0.5f, false);
  auto rig = newRig();
  rig->fades.settle(snap.slotOn);
  const auto ringIsZero = [&rig] {
    for (const float v : rig->engines.deepthroat.ringForTest().data()) {
      if (v != 0.0f) return false;
    }
    return true;
  };
  int b = 0;
  for (; b < 300; ++b) runBlock(*rig, snap, tone(b, 0.3f), StillClock());
  const bool dirty = !ringIsZero();
  snap.slotOn[kSlot] = false;
  uint32_t worstStep = 0;
  for (int k = 0; k < kSlotFadeBlocks + 1; ++k, ++b) runBlock(*rig, snap, tone(b, 0.3f), StillClock());
  uint32_t cleared = rig->engines.deepthroat.ringClearedForTest();
  for (int k = 0; k < 40; ++k, ++b) {
    runBlock(*rig, snap, tone(b, 0.3f), StillClock());
    worstStep = std::max(worstStep, rig->engines.deepthroat.ringClearedForTest() - cleared);
    cleared = rig->engines.deepthroat.ringClearedForTest();
  }
  check(dirty && ringIsZero() && worstStep <= static_cast<uint32_t>(cv::InputRing<cv::deepthroat_detail::kRingLen>::kRestClearFloats),
        "chain: a stopped Deepthroat card clears its ring a slice a block, 2 KB at most");
}

// The poisoned blocks enter through the input, which the empty layout passes to the guard as a slot's
// output would arrive. The EQ is off for them, because a NaN at the input would reach the front half's
// filters, and the ADC cannot produce one.
void checkNanGuard() {
  const ChainSnapshot snap = snapshotFor(layoutOf({}), 0.5f, true);
  ChainSnapshot eqOff = snap;
  eqOff.params.eq.on = false;
  auto rig = newRig();
  Block poisoned = tone(0, 0.3f);
  poisoned[17] = NAN;
  Run run = runBlock(*rig, eqOff, poisoned, StillClock());
  check(!run.finite && allZero(run.out), "chain: a NaN out of the slots silences the block and reports it");

  poisoned = tone(1, 0.3f);
  poisoned[3] = INFINITY;
  run = runBlock(*rig, eqOff, poisoned, StillClock());
  check(!run.finite && allZero(run.out), "chain: an infinity is caught the same way");

  bool sound = false;
  bool clean = true;
  for (int b = 2; b < 12; ++b) {
    run = runBlock(*rig, snap, tone(b, 0.3f), StillClock());
    clean = clean && run.finite && allFinite(run.out);
    sound = sound || !allZero(run.out);
  }
  check(clean && sound, "chain: CLEANUP EQ plays on after a discarded block");
}

// The clock reads twice around the front half of CLEANUP EQ, twice around each slot, then twice around
// the back half. Each slot gets its own pair of reads, and the EQ bucket adds the front half's pair
// to the back half's.
void checkStageTiming() {
  const ChainSnapshot snap = snapshotFor(defaultLayout(), 0.5f, true);
  auto rig = newRig();
  const Run run = runBlock(*rig, snap, tone(0, 0.3f), SquareClock());
  bool slots = true;
  for (uint32_t s = 0; s < static_cast<uint32_t>(kSlotCount); ++s) {
    const uint32_t at = 2 + 2 * s;  // read index of the slot's first read
    slots = slots && run.cycles.slot[s] == (at + 1) * (at + 1) - at * at;
  }
  check(slots, "chain: each slot is timed by its own pair of reads");
  const uint32_t first = 2 + 2 * static_cast<uint32_t>(kSlotCount);  // read index of the back half's first read
  check(run.cycles.eq == 1 + (first + 1) * (first + 1) - first * first,
        "chain: CLEANUP EQ is timed by the first pair of reads and the last pair");
}

// The front half of CLEANUP EQ runs ahead of slot 1 in the caller's buffer. With the slots empty, the
// chain's output is the front half then the back half, and a 40 Hz tone loses
// level to the 70 Hz high-pass while the same tone with CLEANUP EQ OFF passes untouched.
void checkFrontHead() {
  constexpr double kPi = 3.14159265358979323846;
  const auto lowTone = [&](int block) {
    Block x{};
    for (int i = 0; i < kN; ++i) {
      const double t = static_cast<double>(block * kN + i) / cv::kSampleRate;
      x[static_cast<size_t>(i)] = 0.3f * static_cast<float>(std::sin(2.0 * kPi * 40.0 * t));
    }
    return x;
  };
  PanelReading panel;
  panel.toggle.fill(true);
  Settings eqOnly;
  eqOnly.cleanupEq = CleanupEq::Strong;
  Settings noCuts = eqOnly;
  noCuts.cleanupEq = CleanupEq::Light;
  const ChainSnapshot on = composeSnapshot(layoutOf({}), panel, eqOnly, BenchOverrides());
  const ChainSnapshot onNoCuts = composeSnapshot(layoutOf({}), panel, noCuts, BenchOverrides());
  const ChainSnapshot off = snapshotFor(layoutOf({}), 0.5f, false);
  auto chain = newRig();
  auto uncut = newRig();
  auto bare = newRig();
  auto plain = newRig();
  bool same = true;
  bool passes = true;
  double outRms = 0.0;
  double uncutRms = 0.0;
  double inRms = 0.0;
  for (int b = 0; b < 400; ++b) {
    const Block in = lowTone(b);
    Block mid{};
    Block want{};
    bare->engines.polish.processFront(in.data(), mid.data(), kN, on.params.eq);
    bare->engines.polish.processBack(mid.data(), want.data(), kN, on.params.eq);
    const Run run = runBlock(*chain, on, in, StillClock());
    same = same && run.out == want;
    passes = passes && runBlock(*plain, off, in, StillClock()).out == in;
    outRms = rms(run.out);
    uncutRms = rms(runBlock(*uncut, onNoCuts, in, StillClock()).out);
    inRms = rms(in);
  }
  check(same, "chain: the front half runs ahead of slot 1 and the back half after the last slot, in the caller's buffer");
  check(passes, "chain: with CLEANUP EQ OFF both halves pass the block bit for bit");
  check(outRms < 0.2 * inRms, "chain: at STRONG the 70 Hz high-pass takes a 40 Hz tone down by more than 14 dB");
  check(uncutRms > 0.7 * inRms && uncutRms > 3.0 * outRms,
        "chain: at LIGHT the 40 Hz tone loses only the subsonic high-pass's 3 dB, and stands well above its STRONG level");
}

// Runs the shipped layout with every toggle on, the knobs at mid travel and CLEANUP EQ at STRONG.
void checkDefaultChain() {
  const ChainSnapshot snap = snapshotFor(defaultLayout(), 0.5f, true);
  auto first = newRig();
  auto second = newRig();
  bool finite = true;
  bool same = true;
  double lastRms = 0.0;
  for (int b = 0; b < 24; ++b) {
    const Block in = tone(b, 0.3f);
    const Run one = runBlock(*first, snap, in, StillClock());
    const Run two = runBlock(*second, snap, in, StillClock());
    finite = finite && one.finite && allFinite(one.out);
    same = same && one.out == two.out;
    lastRms = rms(one.out);
  }
  check(finite, "chain: the shipped layout stays finite");
  check(lastRms > 0.01, "chain: the shipped layout plays");
  check(same, "chain: two chains on the same input give the same output, so the walk keeps no state of its own");
}

// Holds the gains mixBypass applies over `n` samples from `phase`. The chain gain comes from a block
// of ones mixed with zeros, and the dry gain from zeros mixed with ones.
struct Gains {
  std::vector<float> chain;
  std::vector<float> dry;
};

Gains gainsOver(uint32_t phase, bool bypassOn, int n) {
  const std::vector<float> zeros(static_cast<size_t>(n), 0.0f);
  const std::vector<float> ones(static_cast<size_t>(n), 1.0f);
  Gains g{ones, zeros};
  uint32_t at = phase;
  mixBypass(g.chain.data(), zeros.data(), n, bypassOn, at);
  at = phase;
  mixBypass(g.dry.data(), ones.data(), n, bypassOn, at);
  return g;
}

void checkBypassEnds() {
  const Block wet = tone(0, 0.3f);
  Block dry = tone(1, 0.2f);
  Block a = wet;
  uint32_t phase = 0;
  mixBypass(a.data(), dry.data(), kN, false, phase);
  check(a == wet && phase == 0, "bypass: off and settled leaves the chain output untouched");

  phase = kBypassFull;
  mixBypass(a.data(), dry.data(), kN, true, phase);
  check(a == dry && phase == kBypassFull, "bypass: on and settled plays exactly the dry input");

  // The shipped chain's own block meets both ends too.
  auto rig = newRig();
  const ChainSnapshot snap = snapshotFor(defaultLayout(), 0.5f, true);
  Run run = runBlock(*rig, snap, dry, StillClock());
  const Block chainOut = run.out;
  phase = 0;
  mixBypass(run.out.data(), dry.data(), kN, false, phase);
  check(run.out == chainOut, "bypass: the shipped chain's block passes untouched with BYPASS off");
  phase = kBypassFull;
  mixBypass(run.out.data(), dry.data(), kN, true, phase);
  check(run.out == dry, "bypass: with BYPASS on the shipped chain's block is replaced by the dry input");
}

// Runs one crossfade, sample by sample, from the chain to the dry input.
void checkBypassFade() {
  const int fadeSamples = kFadeMs * cv::kSampleRate / 1000;
  int steps = 0;
  uint32_t phase = 0;
  float one = 1.0f;
  const float zero = 0.0f;
  while (phase != kBypassFull && steps < 2 * fadeSamples) {
    mixBypass(&one, &zero, 1, true, phase);
    ++steps;
  }
  check(phase == kBypassFull && steps >= fadeSamples && steps <= fadeSamples + 2,
        "bypass: the crossfade lasts kFadeMs and lands on the dry end");

  // sinTurns holds 1e-6 absolute, which is all the flat ends of each gain can be trusted to. Inside a
  // block the gains follow the chord between the block's end points, which sits up to 2.2e-4 under the
  // sine and takes the sum of squares up to 4.4e-4 under 1.
  constexpr float kSinTolerance = 1e-6f;
  constexpr float kChordTolerance = 2.3e-4f;
  const Gains g = gainsOver(0, true, steps);
  const double phaseStep = static_cast<double>(kBypassFull / static_cast<uint32_t>(fadeSamples));
  bool equalPower = true;
  bool onSine = true;
  bool monotone = true;
  for (size_t i = 0; i < g.chain.size(); ++i) {
    const double at = std::fmin(static_cast<double>(i + 1) * phaseStep, static_cast<double>(kBypassFull));
    const double theta = std::acos(-1.0) / 2.0 * at / static_cast<double>(kBypassFull);
    equalPower = equalPower && std::fabs(g.chain[i] * g.chain[i] + g.dry[i] * g.dry[i] - 1.0f) < 4.6e-4f;
    onSine = onSine && std::fabs(static_cast<double>(g.chain[i]) - std::cos(theta)) < static_cast<double>(kChordTolerance) &&
             std::fabs(static_cast<double>(g.dry[i]) - std::sin(theta)) < static_cast<double>(kChordTolerance);
    if (i == 0) continue;
    monotone = monotone && g.chain[i] <= g.chain[i - 1] + kSinTolerance && g.dry[i] >= g.dry[i - 1] - kSinTolerance;
  }
  check(equalPower, "bypass: the two gains keep equal power all the way through");
  check(onSine, "bypass: each gain stays within 2.3e-4 of the sine law");
  check(monotone, "bypass: the chain gain only falls and the dry gain only rises");
  check(g.chain.front() > 0.999f && g.dry.front() < 0.001f && g.chain.back() == 0.0f && std::fabs(g.dry.back() - 1.0f) < 1e-6f,
        "bypass: the fade starts at the chain and ends at the dry input");
}

void checkBypassMidAndReversal() {
  const Block wet = tone(0, 0.3f);
  const Block dry = tone(3, 0.2f);
  const uint32_t half = kBypassFull / 2;
  const Gains g = gainsOver(half, true, kN);
  Block mixed = wet;
  uint32_t phase = half;
  mixBypass(mixed.data(), dry.data(), kN, true, phase);
  bool match = true;
  for (size_t i = 0; i < mixed.size(); ++i) {
    match = match && std::fabs(mixed[i] - (wet[i] * g.chain[i] + dry[i] * g.dry[i])) < 1e-6f;
  }
  check(match && phase > half, "bypass: a block mid-fade is the chain and the dry input weighted by the two gains");

  // Switching back mid-fade turns the phase around from where it is. The first gains after the turn
  // sit one sample's step from the last gains before it (at most pi/2 of 2400 samples).
  constexpr float kOneSampleStep = 8e-4f;
  const Gains back = gainsOver(phase, false, 1);
  uint32_t turned = phase;
  Block again = wet;
  mixBypass(again.data(), dry.data(), kN, false, turned);
  check(turned < phase, "bypass: BYPASS off mid-fade moves the phase back toward the chain");
  check(std::fabs(back.chain[0] - g.chain.back()) < kOneSampleStep && std::fabs(back.dry[0] - g.dry.back()) < kOneSampleStep,
        "bypass: reversing mid-fade steps the gains smoothly");
}

using Toggles = std::array<bool, kSlotCount>;

Toggles allToggles(bool on) {
  Toggles t;
  t.fill(on);
  return t;
}

// Every knob at `knob` and each slot's toggle as given, with CLEANUP EQ off, so a slot's
// block is the only thing between the input and the output.
ChainSnapshot snapshotToggles(const Layout& layout, float knob, const Toggles& on) {
  PanelReading panel;
  panel.toggle = on;
  for (auto& slot : panel.knob) slot.fill(knob);
  Settings settings;
  settings.cleanupEq = CleanupEq::Off;
  return composeSnapshot(layout, panel, settings, BenchOverrides());
}

// Appends `b` to `all`.
void append(std::vector<float>& all, const Block& b) { all.insert(all.end(), b.begin(), b.end()); }

float maxStep(const std::vector<float>& x) {
  float worst = 0.0f;
  for (size_t i = 1; i < x.size(); ++i) worst = std::max(worst, std::fabs(x[i] - x[i - 1]));
  return worst;
}

float maxAbs(const std::vector<float>& x) {
  float worst = 0.0f;
  for (const float v : x) worst = std::max(worst, std::fabs(v));
  return worst;
}

// The engine and dry gains mixSlotFade applies over one block that moves the fade from level
// `from` to level `to`. The engine gain comes from a block of ones mixed with zeros, and the dry gain
// from zeros mixed with ones.
struct SlotGains {
  std::vector<float> engine;
  std::vector<float> dry;
};

SlotGains slotGains(int from, int to) {
  const std::vector<float> ones(kN, 1.0f);
  const std::vector<float> zeros(kN, 0.0f);
  SlotGains g{ones, zeros};
  mixSlotFade(g.engine.data(), zeros.data(), kN, from, to);
  mixSlotFade(g.dry.data(), ones.data(), kN, from, to);
  return g;
}

// The gain law of the slot crossfade. One whole fade in is 6 blocks of 64 samples, 8 ms, with the
// engine gain rising and the dry gain falling in a straight line, so the two sum to 1 at every sample
// and meet at 0.5 in the middle. A card whose output equals its input then holds its level.
void checkSlotFadeLaw() {
  std::vector<float> ge;
  std::vector<float> gd;
  for (int level = 0; level < kSlotFadeBlocks; ++level) {
    const SlotGains g = slotGains(level, level + 1);
    ge.insert(ge.end(), g.engine.begin(), g.engine.end());
    gd.insert(gd.end(), g.dry.begin(), g.dry.end());
  }
  check(ge.size() == 384 && kSlotFadeBlocks == 6 && kN == 64 && ge.size() * 1000 / cv::kSampleRate == 8,
        "slot fade: six blocks of 64 samples, 8 ms");
  float worstSum = 0.0f;
  bool monotone = true;
  for (size_t i = 0; i < ge.size(); ++i) {
    worstSum = std::max(worstSum, std::fabs(ge[i] + gd[i] - 1.0f));
    if (i > 0) monotone = monotone && ge[i] >= ge[i - 1] - 1e-6f && gd[i] <= gd[i - 1] + 1e-6f;
  }
  check(worstSum < 2e-7f, "slot fade: the two gains sum to unity gain at every sample");
  check(monotone, "slot fade: the engine gain only rises and the dry gain only falls");

  // The midpoint is the last sample of block 3, 192 samples into the 384.
  const SlotGains mid = slotGains(2, 3);
  check(std::fabs(mid.engine.back() - 0.5f) < 1e-6f && std::fabs(mid.dry.back() - 0.5f) < 1e-6f,
        "slot fade: at the midpoint both gains read 0.5");

  // The S curve is steepest at its middle, 1.5 times the straight line's 1/384 a sample, and flat at
  // both ends.
  const float step = 1.0f / static_cast<float>(ge.size());
  const float steepest = 1.5f * step;
  float worstStep = 0.0f;
  for (size_t i = 1; i < ge.size(); ++i) worstStep = std::max(worstStep, std::fabs(ge[i] - ge[i - 1]));
  const float firstStep = ge[1] - ge[0];
  const float lastStep = ge[ge.size() - 1] - ge[ge.size() - 2];
  check(worstStep < 1.01f * steepest + 2e-7f && step > 0.0026f && step < 0.0027f,
        "slot fade: no gain moves more than 1.5 / 384 a sample, at the middle");
  check(firstStep < 0.05f * step && lastStep < 0.05f * step,
        "slot fade: the gains leave and reach their ends flat");
  check(ge.front() < 2.0f * step && ge.back() == 1.0f && gd.back() == 0.0f && gd.front() > 0.9970f,
        "slot fade: the fade in starts at the dry input and ends at the engine alone");

  // A fade out is the same curve backwards: it runs from the sample before the fade in's last one
  // down to the dry end, which is one sample ahead of the fade in's first.
  std::vector<float> geOut;
  for (int level = kSlotFadeBlocks; level > 0; --level) {
    const SlotGains g = slotGains(level, level - 1);
    geOut.insert(geOut.end(), g.engine.begin(), g.engine.end());
  }
  bool mirrored = geOut.size() == ge.size() && geOut.back() == 0.0f;
  for (size_t i = 0; mirrored && i + 1 < ge.size(); ++i) mirrored = std::fabs(geOut[i] - ge[ge.size() - 2 - i]) < 2e-6f;
  check(mirrored, "slot fade: a fade out is the fade in run backwards");

  // A flip during a fade turns it round from where it is: the gains join one sample apart.
  const SlotGains down = slotGains(3, 2);
  const SlotGains up = slotGains(2, 3);
  check(std::fabs(up.engine.front() - down.engine.back()) < 1.01f * steepest + 2e-6f &&
            std::fabs(up.dry.front() - down.dry.back()) < 1.01f * steepest + 2e-6f,
        "slot fade: turning a fade round mid-way joins the gains without a step");
}

// A card whose output equals its input (an open gate, Unison at dry unity, Lo-fi's first blocks) crosses
// the fade without a swell or a dip: the level of every block, fading in and out, stays within 0.1 dB.
void checkSlotFadeHoldsLevel() {
  float worstDb = 0.0f;
  float worstDiff = 0.0f;
  for (const bool fadeIn : {true, false}) {
    for (int k = 0; k < kSlotFadeBlocks; ++k) {
      const int from = fadeIn ? k : kSlotFadeBlocks - k;
      const int to = fadeIn ? k + 1 : kSlotFadeBlocks - k - 1;
      std::vector<float> dry(kN);
      for (int i = 0; i < kN; ++i) dry[static_cast<size_t>(i)] = 0.5f * std::sin(0.31f * static_cast<float>(k * kN + i));
      std::vector<float> wet = dry;
      mixSlotFade(wet.data(), dry.data(), kN, from, to);
      double in2 = 0.0, out2 = 0.0;
      for (size_t i = 0; i < dry.size(); ++i) {
        in2 += static_cast<double>(dry[i]) * static_cast<double>(dry[i]);
        out2 += static_cast<double>(wet[i]) * static_cast<double>(wet[i]);
        worstDiff = std::max(worstDiff, std::fabs(wet[i] - dry[i]));
      }
      worstDb = std::max(worstDb, static_cast<float>(std::fabs(10.0 * std::log10(out2 / in2))));
    }
  }
  check(worstDb < 0.1f && worstDiff < 1e-6f, "slot fade: a card whose output equals its input holds its level within 0.1 dB across the fade");
}

void checkSlotFadeLevels() {
  SlotFades f;
  check(f.level(0) == kSlotFadeBlocks && f.level(kSlotCount - 1) == kSlotFadeBlocks, "slot fade: a new chain starts on the engines");
  SlotFades::Step s = f.step(2, false);
  check(s.from == kSlotFadeBlocks && s.to == kSlotFadeBlocks - 1 && f.level(2) == kSlotFadeBlocks - 1 && f.level(1) == kSlotFadeBlocks,
        "slot fade: a block moves one slot one level toward its toggle");
  int blocks = 1;
  while (f.level(2) > 0) {
    f.step(2, false);
    ++blocks;
  }
  s = f.step(2, false);
  check(blocks == kSlotFadeBlocks && s.from == 0 && s.to == 0, "slot fade: a fade out takes 6 blocks and then holds at the dry end");
  s = f.step(2, true);
  check(s.from == 0 && s.to == 1, "slot fade: a flip on starts from the dry end");
  f.step(2, true);
  f.step(2, true);
  s = f.step(2, false);
  check(s.from == 3 && s.to == 2, "slot fade: a flip back mid-fade turns round from where it is");
  Toggles on = allToggles(true);
  on[5] = false;
  f.settle(on);
  check(f.level(5) == 0 && f.level(4) == kSlotFadeBlocks && f.level(2) == kSlotFadeBlocks,
        "slot fade: settle puts each slot at the end its toggle selects");
}

// One slot flips off on a steady tone. The engine runs for exactly the 6 fade blocks and stops, the
// output joins without a click, and the dry input passes bit for bit afterwards.
void checkSlotFlipToOff() {
  const Layout layout = layoutOf({Card::Distortion});
  const ChainSnapshot on = snapshotToggles(layout, 1.0f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 1.0f, allToggles(false));
  auto flipped = newRig();
  auto steady = newRig();
  constexpr int kWarm = 60;
  constexpr int kAfter = 14;
  std::vector<float> outFlip;
  std::vector<float> outSteady;
  std::vector<float> dry;
  std::vector<int> differs;
  for (int b = 0; b < kWarm + kAfter; ++b) {
    const Block in = tone(b, 0.3f);
    const Run a = runBlock(*flipped, b < kWarm ? on : off, in, StillClock());
    const Run c = runBlock(*steady, on, in, StillClock());
    if (b >= kWarm - 2) {
      append(outFlip, a.out);
      append(outSteady, c.out);
      append(dry, in);
    }
    if (b >= kWarm) differs.push_back(a.out != in ? 1 : 0);
  }
  int engineBlocks = 0;
  for (int b = 0; b < kAfter; ++b) engineBlocks += differs[static_cast<size_t>(b)];
  bool contiguous = true;
  for (int b = 0; b < kSlotFadeBlocks; ++b) contiguous = contiguous && differs[static_cast<size_t>(b)] == 1;
  for (int b = kSlotFadeBlocks; b < kAfter; ++b) contiguous = contiguous && differs[static_cast<size_t>(b)] == 0;
  check(engineBlocks == kSlotFadeBlocks && contiguous,
        "slot flip: after a flip to off the engine runs for exactly the 6 fade blocks, then the dry input passes bit for bit");

  // The step bound. Each gain moves 0.0041 per sample at most, on the difference between the two
  // paths, on top of the paths' own slope. A hard switch would put the whole difference between two
  // samples.
  const float step = cv::kHalfPi / static_cast<float>(kSlotFadeBlocks * kN);
  const float naturalStep = std::max(maxStep(outSteady), maxStep(dry));
  const float allowed = 1.4143f * naturalStep + step * (maxAbs(outSteady) + maxAbs(dry));
  float hardStep = 0.0f;
  for (size_t i = 0; i < dry.size(); ++i) hardStep = std::max(hardStep, std::fabs(outSteady[i] - dry[i]));
  const float worst = maxStep(outFlip);
  check(worst <= allowed, "slot flip: no step in the output is larger than the fade allows");
  check(worst < 0.5f * hardStep, "slot flip: the largest step is well under the step of a hard switch between the two paths");
}

// The engine of a slot that comes back on starts cleared. An Echo that holds a full delay line,
// bypassed, then flipped on with silent input must stay silent, where an engine that kept running
// would still be playing its echo.
void checkSlotFlipOnClearsEngine() {
  const Layout layout = layoutOf({Card::Slapback});
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  auto flipped = newRig();
  auto steady = newRig();
  constexpr int kWarm = 400;
  int b = 0;
  for (; b < kWarm; ++b) {
    runBlock(*flipped, on, tone(b, 0.3f), StillClock());
    runBlock(*steady, on, tone(b, 0.3f), StillClock());
  }
  for (; b < kWarm + 12; ++b) {  // bypassed: 6 fade blocks and 6 settled
    runBlock(*flipped, off, tone(b, 0.3f), StillClock());
    runBlock(*steady, on, tone(b, 0.3f), StillClock());
  }
  const Block silence{};
  bool silent = true;
  double steadyEnergy = 0.0;
  for (int i = 0; i < 2 * kSlotFadeBlocks; ++i) {
    const Run a = runBlock(*flipped, on, silence, StillClock());
    const Run c = runBlock(*steady, on, silence, StillClock());
    silent = silent && allZero(a.out);
    steadyEnergy += rms(c.out);
  }
  check(silent, "slot flip: a flip back on starts from a cleared engine, so silent input stays silent through the fade in");
  check(steadyEnergy > 0.01, "slot flip: the same engine left running was still playing its echo, so the clear is what silenced it");
}

// Unison's output carries its input at unity, and right after the reset it equals its input exactly. A
// flip on then fades two equal signals across the slot fade, which holds the level where an equal-power
// pair would swell it by 3 dB. The wet stays out until the line holds live audio, so the chain's output
// equals the chain with Unison off through the fade and for the hold after it. A flip off keeps each
// block's level between the off and on levels.
void checkUnisonToggle() {
  const Layout layout = layoutOf({Card::Unison});
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  auto flipped = newRig();
  auto steadyOff = newRig();
  constexpr int kWarm = 80;
  constexpr int kOnBlocks = 60;
  constexpr int kHoldBlocks = 20;  // 1,280 samples, inside the 1,347-sample hold
  float worstOnDiff = 0.0f;
  bool wetAfterHold = false;
  for (int b = 0; b < kWarm + kOnBlocks; ++b) {
    const bool isOn = b >= kWarm;
    const Block in = tone(b, 0.3f);
    const Run a = runBlock(*flipped, isOn ? on : off, in, StillClock());
    const Run c = runBlock(*steadyOff, off, in, StillClock());
    if (b >= kWarm && b < kWarm + kHoldBlocks) worstOnDiff = std::max(worstOnDiff, maxAbsDiff(a.out, c.out));
    if (b >= kWarm + kHoldBlocks + 12) wetAfterHold = wetAfterHold || maxAbsDiff(a.out, c.out) > 1e-3f;
  }
  check(worstOnDiff < 1e-6f, "Unison toggle: through the fade in and the hold after it, the output equals the chain with Unison off");
  check(wetAfterHold, "Unison toggle: the wet arrives after the hold");

  auto down = newRig();
  auto lo = newRig();
  auto hi = newRig();
  double worstRatio = 0.0;
  for (int b = 0; b < kWarm + 2 * kSlotFadeBlocks; ++b) {
    const Block in = tone(b, 0.3f);
    const Run a = runBlock(*down, b < kWarm ? on : off, in, StillClock());
    const Run l = runBlock(*lo, off, in, StillClock());
    const Run h = runBlock(*hi, on, in, StillClock());
    if (b >= kWarm) worstRatio = std::max(worstRatio, rms(a.out) / std::max(rms(l.out), rms(h.out)));
  }
  check(worstRatio < 1.03, "Unison toggle: a flip off keeps each block's level at or under the larger of the off and on levels");
}

// A flip back during the fade out turns the fade round without clearing the running engine.
void checkSlotFlipReverses() {
  const Layout layout = layoutOf({Card::Slapback});
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  auto rig = newRig();
  auto steady = newRig();
  int b = 0;
  for (; b < 400; ++b) {
    runBlock(*rig, on, tone(b, 0.3f), StillClock());
    runBlock(*steady, on, tone(b, 0.3f), StillClock());
  }
  std::vector<float> out;
  std::vector<float> dry;
  std::vector<float> ref;
  std::vector<int> levels;
  for (int k = 0; k < 8; ++k, ++b) {
    const Block in = tone(b, 0.3f);
    const bool flipOn = k >= 3;  // three blocks of fade out, then the toggle returns
    const Run a = runBlock(*rig, flipOn ? on : off, in, StillClock());
    const Run c = runBlock(*steady, on, in, StillClock());
    append(out, a.out);
    append(ref, c.out);
    append(dry, in);
    levels.push_back(rig->fades.level(0));
  }
  const std::vector<int> want = {5, 4, 3, 4, 5, 6, 6, 6};
  check(levels == want, "slot flip: the fade turns round from level 3 and climbs back to the engine in 3 blocks");
  float echo = 0.0f;
  for (size_t i = 3 * kN; i < out.size(); ++i) echo = std::max(echo, std::fabs(out[i] - dry[i]));
  check(echo > 0.01f, "slot flip: the engine was not cleared by the turn, its echo is still in the output");
  const float step = cv::kHalfPi / static_cast<float>(kSlotFadeBlocks * kN);
  const float allowed = 1.4143f * std::max(maxStep(ref), maxStep(dry)) + step * (maxAbs(ref) + maxAbs(dry));
  check(maxStep(out) <= allowed, "slot flip: the turn leaves no step larger than the fade allows");
}

// The Input gate's engine runs while its slot is off, because its detector feeds the status reply's
// floor_dbfs and keys the Chatter card. The dry input passes bit for bit.
void checkInputGateKeepsDetector() {
  const Block in = tone(0, 0.3f);
  const Layout layout = layoutOf({Card::InputGate});
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  auto rig = newRig();
  bool same = true;
  for (int b = 0; b < 30; ++b) {
    const Block x = tone(b, 0.3f);
    const Run run = runBlock(*rig, off, x, StillClock());
    if (b >= 2 * kSlotFadeBlocks) same = same && run.out == x;
  }
  const float peak = rig->engines.inputGate.takeDetectorPeak();
  runBlock(*rig, off, in, StillClock());
  const float after = rig->engines.inputGate.takeDetectorPeak();
  check(peak > 0.1f && after > 0.1f && same, "slot flip: the Input gate's detector keeps reading with its toggle off and the block passes untouched");
}

// Feedback Tame's taps. The chain copies the mic block ahead of CLEANUP EQ's front half only while the layout
// places the card, and reads the key peak of the slot directly ahead of it when that slot holds Distortion,
// toggle on or off. Any other card or an Empty slot there leaves the key shut.
void checkTameTaps() {
  const Block in = tone(0, 0.3f);
  const float peak = 0.3f * 0.9999f;  // the tone's block peak is under its amplitude
  struct Row {
    const char* label;
    Layout layout;
    bool toggles;
    bool keyed;
  };
  const Row rows[] = {
      {"Distortion on", layoutOf({Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Distortion, Card::FeedbackTame}), true, true},
      {"Distortion off", layoutOf({Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Distortion, Card::FeedbackTame}), false, true},
      {"Lo-fi", layoutOf({Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Lofi, Card::FeedbackTame}), true, false},
      {"Empty", layoutOf({Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::Empty, Card::FeedbackTame}), true, false},
  };
  for (const Row& row : rows) {
    auto rig = newRig();
    const ChainSnapshot snap = snapshotToggles(row.layout, 0.5f, allToggles(row.toggles));
    runBlock(*rig, snap, in, StillClock());
    const TameTaps& t = rig->engines.tameTaps;
    const bool micIsInput = std::equal(in.begin(), in.end(), t.mic.begin());
    const bool keyOk = t.keyed == row.keyed && (row.keyed ? t.keyPeak > 0.9f * peak && t.keyPeak <= 0.3f : t.keyPeak == 0.0f);
    check(micIsInput && keyOk, (std::string("tame taps: the mic block is the input and the key is read for ") + row.label).c_str());
  }
  auto none = newRig();
  runBlock(*none, snapshotFor(layoutOf({Card::Distortion}), 0.5f, false), in, StillClock());
  check(allZero(none->engines.tameTaps.mic) && !none->engines.tameTaps.keyed,
        "tame taps: a layout without the card copies no mic block and reads no key");
}

// A 1 kHz tone at 0.1 of full scale, alone, that continues across blocks.
Block loneTone(int block) {
  constexpr double kPi = 3.14159265358979323846;
  Block x{};
  for (int i = 0; i < kN; ++i) {
    const double t = static_cast<double>(block * kN + i) / cv::kSampleRate;
    x[static_cast<size_t>(i)] = static_cast<float>(0.1 * std::sin(2.0 * kPi * 1000.0 * t));
  }
  return x;
}

// A lone tone for 2 s gives Feedback Tame a dip, and 1 s of voice then lets it go, so the card keeps a depth
// for the next pause. Its toggle off past the slot fade and back on starts it clear: no ceiling and no kept depth.
void checkTameToggleStartsClear() {
  const Layout layout = layoutOf({Card::FeedbackTame});
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  auto rig = newRig();
  const cv::FeedbackTame& fx = rig->engines.feedbackTame;
  int b = 0;
  for (; b < 2 * cv::kSampleRate / kN; ++b) runBlock(*rig, on, loneTone(b), StillClock());
  const bool dipped = fx.dipDb() < -1.0f;
  for (int k = 0; k < cv::kSampleRate / kN; ++k, ++b) runBlock(*rig, on, tone(b, 0.3f), StillClock());
  const bool kept = fx.keptDb() < -1.0f;
  for (int k = 0; k < kSlotFadeBlocks + 4; ++k, ++b) runBlock(*rig, off, tone(b, 0.3f), StillClock());
  runBlock(*rig, on, tone(b, 0.3f), StillClock());
  check(dipped && kept && fx.ceilingDb() == 0.0f && fx.keptDb() == 0.0f,
        "slot flip: Feedback Tame switched off past the fade and back on forgets its ceiling and its kept depth");
}

// A call of 3 blocks and 5 samples on a layout holding Feedback Tame stays inside the kBlock mic tap (the
// firmware test runs under ASan) and leaves the card's gain at 0 dB on a quiet tone.
void checkTameLongCall() {
  constexpr int kLong = 3 * kN + 5;
  const ChainSnapshot snap = snapshotToggles(layoutOf({Card::FeedbackTame}), 0.5f, allToggles(true));
  auto rig = newRig();
  std::vector<float> a(kLong), b(kLong);
  for (int i = 0; i < kLong; ++i) a[static_cast<size_t>(i)] = 0.01f * std::sin(0.13f * static_cast<float>(i));
  ChainCycles cycles;
  bool finite = true;
  for (int k = 0; k < 4; ++k) finite = runChain(rig->engines, rig->fades, a.data(), b.data(), kLong, snap, StillClock(), cycles) && finite;
  check(finite && rig->engines.feedbackTame.gainDb() == 0.0f,
        "tame taps: a call longer than a block stays inside the mic tap and leaves the card at 0 dB");
}

// The Input gate switched off in a pause, with the room floor 9 dB under its threshold and the gate
// shut, brings the floor up to the dry level inside the slot fade and holds it there. The gate's own off
// fade ends with the slot fade, so the floor does not cut again and swell back after the slot passes the
// engine's output alone.
void checkInputGateOffInPause() {
  const Layout layout = layoutOf({Card::InputGate});
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, allToggles(true));
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, allToggles(false));
  constexpr float kFloorAmp = 0.0006f;  // -64 dBFS against the default threshold of -55 dBFS
  auto rig = newRig();
  for (int b = 0; b < 300; ++b) runBlock(*rig, on, tone(b, kFloorAmp), StillClock());
  const bool shut = rig->engines.inputGate.gainDb() < -60.0f;
  std::vector<double> gainDb;
  for (int b = 300; b < 330; ++b) {
    const Block in = tone(b, kFloorAmp);
    const Run run = runBlock(*rig, off, in, StillClock());
    gainDb.push_back(10.0 * std::log10(rms(run.out) * rms(run.out) / (rms(in) * rms(in))));
  }
  bool climbs = true;
  for (int b = 1; b < kSlotFadeBlocks; ++b) climbs = climbs && gainDb[static_cast<size_t>(b)] >= gainDb[static_cast<size_t>(b - 1)] - 0.05;
  double worstAfter = 0.0;
  double highest = -200.0;
  for (size_t b = 0; b < gainDb.size(); ++b) {
    highest = std::max(highest, gainDb[b]);
    if (b >= static_cast<size_t>(kSlotFadeBlocks)) worstAfter = std::max(worstAfter, std::fabs(gainDb[b]));
  }
  check(shut && climbs && worstAfter < 1.0 && highest < 0.1,
        "slot flip: the Input gate switched off in a pause brings the floor up inside the fade and holds it within 1 dB");
}

// Each pitch card fades its own slot. With Autotune off and Pitch Shift on, Autotune's slot sits on the dry
// input and Pitch Shift's runs its engine. When Pitch Shift's toggle goes off its slot runs the 6 fade blocks and
// then passes the dry input bit for bit, with Autotune's slot untouched.
void checkPitchCardToggles() {
  const Layout layout = layoutOf({Card::Autotune, Card::PitchShift});
  Toggles bothOff = allToggles(false);
  Toggles pitchShiftOnly = bothOff;
  pitchShiftOnly[1] = true;
  ChainSnapshot snapPitchShift = snapshotToggles(layout, 0.5f, pitchShiftOnly);
  snapPitchShift.params.pitchCards.pitchShift.semitones = 12;
  snapPitchShift.params.pitchCards.pitchShift.mix = 1.0f;
  ChainSnapshot snapOff = snapshotToggles(layout, 0.5f, bothOff);
  snapOff.params.pitchCards.pitchShift.semitones = 12;
  snapOff.params.pitchCards.pitchShift.mix = 1.0f;

  auto rig = newRig();
  bool running = true;
  for (int b = 0; b < 60; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*rig, snapPitchShift, in, StillClock());
    if (b >= 40) running = running && run.out != in;  // the ring holds the taps' reach after 31 blocks
  }
  check(running, "slot flip: with Autotune off and Pitch Shift on, Pitch Shift's engine runs in its own slot");
  check(rig->fades.level(0) == 0 && rig->fades.level(1) == kSlotFadeBlocks,
        "slot flip: Pitch Shift's toggle fades Pitch Shift's slot only, and Autotune's slot sits on the dry input");

  int engineBlocks = 0;
  bool dryAfter = true;
  for (int b = 60; b < 60 + 14; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*rig, snapOff, in, StillClock());
    if (b < 60 + kSlotFadeBlocks) engineBlocks += run.out != in ? 1 : 0;
    if (b >= 60 + kSlotFadeBlocks) dryAfter = dryAfter && run.out == in;
  }
  check(engineBlocks == kSlotFadeBlocks && dryAfter,
        "slot flip: with Pitch Shift's toggle off its slot runs for the 6 fade blocks, then passes the dry input bit for bit");
}

// A toggle fades only its own card's slot: Autotune, Pitch Shift and Formant Shift side by side, with each toggle flipped
// in turn, move the level of the one slot and leave the other two where they were.
void checkPitchTogglesFadeOwnSlot() {
  const Layout layout = layoutOf({Card::Autotune, Card::PitchShift, Card::FormantShift});
  auto rig = newRig();
  Toggles t = allToggles(false);
  rig->fades.settle(t);
  int b = 0;
  const auto play = [&](int blocks) {
    const ChainSnapshot snap = snapshotToggles(layout, 0.5f, t);
    for (int k = 0; k < blocks; ++k, ++b) runBlock(*rig, snap, tone(b, 0.3f), StillClock());
  };
  bool own = true;
  for (int flip = 0; flip < 3; ++flip) {
    t[static_cast<size_t>(flip)] = true;
    play(kSlotFadeBlocks + 2);
    for (int s = 0; s < 3; ++s) own = own && rig->fades.level(s) == (s <= flip ? kSlotFadeBlocks : 0);
  }
  for (int flip = 0; flip < 3; ++flip) {
    t[static_cast<size_t>(flip)] = false;
    play(kSlotFadeBlocks + 2);
    for (int s = 0; s < 3; ++s) own = own && rig->fades.level(s) == (s > flip ? kSlotFadeBlocks : 0);
  }
  check(own, "slot flip: each pitch card's toggle fades its own slot and leaves the other pitch slots settled");
}

// Twelve harmonics at 1/h of `hz`, peak about 0.35, continuing across blocks.
Block harmonicTone(int block, double hz) {
  constexpr double kPi = 3.14159265358979323846;
  Block x{};
  for (int i = 0; i < kN; ++i) {
    const double t = static_cast<double>(block * kN + i) / cv::kSampleRate;
    double s = 0.0;
    for (int h = 1; h <= 12; ++h) s += std::sin(2.0 * kPi * hz * h * t) / h;
    x[static_cast<size_t>(i)] = 0.2f * static_cast<float>(s);
  }
  return x;
}

// RMS in dB of the last `blocks` blocks of `x`, which ends at a block edge.
double tailDb(const std::vector<float>& x, int blocks) {
  const size_t from = x.size() - static_cast<size_t>(blocks * kN);
  double sum = 0.0;
  for (size_t i = from; i < x.size(); ++i) sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
  return 10.0 * std::log10(sum / (blocks * kN) + 1e-30);
}

// The wet's share of a pitch card's slot at the end of the last block: the card's own crossfade times the
// slot fade's engine gain. Pitch Shift's equal-power wet gain comes from its latency, which weights the voice's
// delay by that gain squared.
double wetShare(const Rig& rig, Card card, int slot) {
  const double x = static_cast<double>(rig.fades.level(slot)) / kSlotFadeBlocks;
  const double slotGain = x * x * (3.0 - 2.0 * x);
  if (card == Card::PitchShift) return slotGain * std::sqrt(static_cast<double>(rig.engines.pitchShift.outputLatency()));
  return slotGain * static_cast<double>(rig.engines.formant.fade());
}

// A pitch card switched on after sitting off in the layout for 400 ms, behind a running Autotune, behind a
// settled-off one, or alone, at MIX 50 and 100 % and at both ends of SHIFT, SEMITONES or RANGE, on steady
// tones at 98, 147, 196 and 294 Hz. Levels are read over the 8 blocks to each block.
// 1. No block of the 150 ms after the toggle is exact zeros.
// 2. The wet reaches within 1 dB of its share in the same layout settled on inside 30 ms of the toggle.
// 3. From 0 to 150 ms the level never dips 3 dB under the lowest of the input, the settled card at the same
//    block, and the settled card's own lowest level over the 200 ms before the toggle (Pitch Shift's grains beat on
//    a steady tone by several dB). Apraxia's settled card has its follower reset at the toggle, so its sweep
//    drops the throat at the same block: the sweep's own level is the card, not the switch-on.
// 4. The level never swells 6 dB over the higher of the input and the settled card.
void checkPitchCardSwitchOnFromRest() {
  constexpr int kWarm = 300;
  constexpr int kAfter = 113;     // 150 ms
  constexpr int kFull = 22;       // the first block that ends past 30 ms
  constexpr int kWindow = 8;
  constexpr double kMaxDipDb = 3.0;
  constexpr double kMaxSwellDb = 6.0;
  constexpr double kFullShare = 0.891;  // -1 dB
  bool noZeros = true;
  bool full = true;
  double dip = 0.0;
  double swell = 0.0;
  std::string dipCase = "none";
  std::string lateCase = "none";
  for (Card card : {Card::FormantShift, Card::FormantFollower, Card::PitchShift}) {
    for (int ahead = 0; ahead < 3; ++ahead) {  // Autotune on, Autotune off, alone
      const Layout layout = ahead == 2 ? layoutOf({card}) : layoutOf({Card::Autotune, card});
      const int slot = ahead == 2 ? 0 : 1;
      for (float upper : {0.0f, 1.0f}) {
        for (float lower : {0.5f, 1.0f}) {
          if (card == Card::FormantFollower && lower == 0.5f) continue;  // RANGE runs 0 to 1 below
          for (double hz : {98.0, 147.0, 196.0, 294.0}) {
            Toggles off = allToggles(false);
            if (ahead == 0) off[0] = true;
            Toggles on = off;
            on[static_cast<size_t>(slot)] = true;
            // Apraxia's RANGE is the lower pot, so its two runs take RANGE at both ends.
            const float knobLower = card == Card::FormantFollower ? upper : lower;
            const float knobUpper = card == Card::FormantFollower ? 0.5f : upper;
            const auto snapWith = [&](const Toggles& t) {
              PanelReading panel;
              panel.toggle = t;
              for (auto& k : panel.knob) k.fill(0.5f);
              panel.knob[static_cast<size_t>(slot)] = {knobUpper, knobLower};
              Settings settings;
                          settings.cleanupEq = CleanupEq::Off;
              return composeSnapshot(layout, panel, settings, BenchOverrides());
            };
            const ChainSnapshot snapOff = snapWith(off);
            const ChainSnapshot snapOn = snapWith(on);
            auto rig = newRig();
            auto settled = newRig();
            rig->fades.settle(off);
            settled->fades.settle(on);
            std::vector<float> in;
            std::vector<float> out;
            std::vector<float> ref;
            double refLow = 1e9;
            bool reached = false;
            const std::string name = std::string(cardDesc(card).name) +
                                     (ahead == 0 ? " behind Autotune on" : ahead == 1 ? " behind Autotune off" : " alone") +
                                     ", knobs " + std::to_string(knobUpper).substr(0, 3) + "/" +
                                     std::to_string(knobLower).substr(0, 3) + ", " + std::to_string(static_cast<int>(hz)) +
                                     " Hz";
            for (int b = 0; b < kWarm + kAfter; ++b) {
              const Block x = harmonicTone(b, hz);
              if (b == kWarm && card == Card::FormantFollower) settled->engines.follower.reset();
              const Run run = runBlock(*rig, b < kWarm ? snapOff : snapOn, x, StillClock());
              const Run want = runBlock(*settled, snapOn, x, StillClock());
              append(in, x);
              append(out, run.out);
              append(ref, want.out);
              if (b >= kWarm - 150 && b < kWarm) refLow = std::min(refLow, tailDb(ref, kWindow));
              if (b < kWarm) continue;
              noZeros = noZeros && !allZero(run.out);
              const double settledShare = wetShare(*settled, card, slot);
              if (settledShare > 0.0 && wetShare(*rig, card, slot) >= kFullShare * settledShare) reached = true;
              if (b - kWarm == kFull - 1 && !reached) {
                full = false;
                lateCase = name;
              }
              const double inDb = tailDb(in, kWindow);
              const double refDb = tailDb(ref, kWindow);
              const double outDb = tailDb(out, kWindow);
              swell = std::max(swell, outDb - std::max(inDb, refDb));
              const double under = std::min({inDb, refDb, refLow}) - outDb;
              if (under > dip) {
                dip = under;
                dipCase = name + ", block +" + std::to_string(b - kWarm);
              }
            }
          }
        }
      }
    }
  }
  check(noZeros, "pitch cards: switched on after 400 ms off, no block in the first 150 ms is exact zeros");
  const std::string late = "pitch cards: switched on after 400 ms off, the wet is within 1 dB of settled inside 30 ms (late: " +
                           lateCase + ")";
  check(full, late.c_str());
  const std::string what = "pitch cards: switched on after 400 ms off, no dip of 3 dB in the first 150 ms (worst " +
                           std::to_string(dip) + " dB, " + dipCase + ") and no swell of 6 dB (" + std::to_string(swell) +
                           " dB)";
  check(dip <= kMaxDipDb && swell <= kMaxSwellDb, what.c_str());
  std::printf("NOTE %s\n", what.c_str());
}

// 200 ms of the tone: the tracker finds its period in about 32 ms and the voices sound at least
// 22 ms after that.
constexpr int kMobBlocks = 150;

// The Mob card on `rig`'s own engines, by hand. With an Autotune slot ahead, the Autotune slot writes the
// card's ring, Autotune's engine runs with its tracker kept alive for the card, and the card reads that
// tracker and Autotune's correction. With none ahead the card writes its own ring and runs its own tracker.
Block mobByHand(Rig& rig, const ChainSnapshot& snap, const Block& in, bool autotuneAhead, bool autotuneBehind = false) {
  Block mid = in;
  Block out{};
  cv::MobPitch pitch;
  if (autotuneAhead) {
    cv::TrackerNeeds need;
    need.run = true;
    need.outOfRange = true;
    rig.engines.mob.write(in.data(), kN);
    rig.engines.autotune.process(in.data(), mid.data(), kN, snap.params.pitchCards.autotune, need);
    pitch = {&rig.engines.autotune.pitch(), rig.engines.autotune.correctionSemis()};
    if (!snap.params.pitchCards.autotune.on) mid = in;  // the Autotune slot passes the dry input while its toggle is off
  }
  rig.engines.mob.process(mid.data(), out.data(), kN, snap.params.mob, pitch);
  if (autotuneBehind) {
    Block tuned{};
    rig.engines.autotune.process(out.data(), tuned.data(), kN, snap.params.pitchCards.autotune);
    return tuned;
  }
  return out;
}

struct MobOutcome {
  bool sameAsHand = true;  // every block equals the Mob card run by hand
  bool heard = false;      // the second half of the run differs from the input
  bool live = false;       // a voice sounds
};

// Every knob at 0.5 except the Mob card's VOICES, which stands at step 4 so its copies sound. At 0.5 a
// stepped knob lands on its first position, where the Mob card plays no copy.
ChainSnapshot snapshotMob(const Layout& layout, const Toggles& on) {
  ChainSnapshot snap = snapshotToggles(layout, 0.5f, on);
  snap.params.mob.voicesStep = 4;
  return snap;
}

MobOutcome runMobLayout(const Layout& layout, const Toggles& on, bool autotuneAhead, bool autotuneBehind = false) {
  const ChainSnapshot snap = snapshotMob(layout, on);
  auto chain = newRig();
  auto hand = newRig();
  chain->fades.settle(snap.slotOn);
  hand->fades.settle(snap.slotOn);
  MobOutcome o;
  for (int b = 0; b < kMobBlocks; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*chain, snap, in, StillClock());
    o.sameAsHand = o.sameAsHand && run.out == mobByHand(*hand, snap, in, autotuneAhead, autotuneBehind);
    if (b >= kMobBlocks / 2) o.heard = o.heard || run.out != in;
  }
  o.live = chain->engines.mob.activeVoices() > 0;
  return o;
}

Toggles togglesOn(std::initializer_list<int> slots) {
  Toggles t = allToggles(false);
  for (const int s : slots) t[static_cast<size_t>(s)] = true;
  return t;
}

void checkMobStage() {
  auto rig = newRig();
  ChainParams p;
  const Block in = tone(0, 0.3f);
  Block out;
  out.fill(7.0f);
  PitchPath none;
  check(runStage(rig->engines, Card::Mob, in.data(), out.data(), kN, p, none) && out == in &&
            rig->engines.mob.ringForTest().head() == kN,
        "stage: a Mob card that is off with no Autotune ahead writes its own ring and passes the block untouched");

  // Behind an Autotune slot that fed no tracker, the Mob card has no period. It holds its lead at 1 and
  // its copies at 0, so every block comes out as it went in.
  auto behind = newRig();
  p.mob.on = true;
  PitchPath ahead;
  ahead.autotuneAhead = true;
  ahead.upstream.result = &behind->engines.autotune.pitch();
  bool wrote = true;
  bool unity = true;
  for (int b = 0; b < 20; ++b) {
    wrote = wrote && runStage(behind->engines, Card::Mob, tone(b, 0.3f).data(), out.data(), kN, p, ahead);
    unity = unity && out == tone(b, 0.3f);
  }
  check(wrote && unity && behind->engines.autotune.pitch().period == 0.0f && behind->engines.mob.leadGain() == 1.0f,
        "stage: a Mob card behind an Autotune slot with no tracker runs only its own engine");
}

// Mob is exempt from the chain order. With an Autotune slot ahead of it, wherever the other cards sit, the
// Autotune slot writes Mob's ring from Autotune's input and keeps its tracker alive for Mob even with its
// own toggle off, and Mob reads that tracker and Autotune's correction. With none ahead, Mob writes its own
// ring and runs its own tracker, whatever sits behind it.
void checkMobPitchStage() {
  const MobOutcome alone = runMobLayout(layoutOf({Card::Mob}), togglesOn({0}), false);
  check(alone.sameAsHand && alone.heard && alone.live, "mob: alone in a layout it gets a live ring and tracker of its own");

  const MobOutcome ahead = runMobLayout(layoutOf({Card::Mob, Card::Autotune}), togglesOn({0}), false);
  check(ahead.sameAsHand && ahead.heard && ahead.live,
        "mob: ahead of Autotune it runs its own ring and tracker, whatever Autotune does");

  const MobOutcome aheadBoth = runMobLayout(layoutOf({Card::Mob, Card::Autotune}), togglesOn({0, 1}), false, true);
  check(aheadBoth.sameAsHand && aheadBoth.heard && aheadBoth.live,
        "mob: ahead of Autotune with both on, Autotune plays no part in Mob's ring or tracker");

  const MobOutcome behind =
      runMobLayout(layoutOf({Card::Autotune, Card::PitchShift, Card::Mob}), togglesOn({2}), true);
  check(behind.sameAsHand && behind.heard && behind.live,
        "mob: behind Autotune and Pitch Shift with only Mob on, Autotune's slot feeds its ring and tracker");

  const MobOutcome all = runMobLayout(layoutOf({Card::Autotune, Card::Mob}), togglesOn({0, 1}), true);
  check(all.sameAsHand && all.heard && all.live, "mob: behind Autotune with both on, it reads Autotune's tracker and correction");

  auto rig = newRig();
  const ChainSnapshot snap = snapshotMob(layoutOf({Card::Autotune, Card::PitchShift, Card::Mob}), togglesOn({2}));
  rig->fades.settle(snap.slotOn);
  for (int b = 0; b < kMobBlocks; ++b) runBlock(*rig, snap, tone(b, 0.3f), StillClock());
  check(rig->fades.level(0) == 0 && rig->engines.autotune.pitch().period > 0.0f,
        "mob: Autotune's slot stays on the dry input while its tracker runs for Mob");
}

// The Mob's toggle off fades its slot out. After the fade the dry input passes bit for bit.
void checkMobToggleOff() {
  const Layout layout = layoutOf({Card::Mob});
  const ChainSnapshot on = snapshotMob(layout, togglesOn({0}));
  const ChainSnapshot off = snapshotMob(layout, allToggles(false));
  auto rig = newRig();
  for (int b = 0; b < kMobBlocks; ++b) runBlock(*rig, on, tone(b, 0.3f), StillClock());
  bool dryAfter = true;
  for (int b = kMobBlocks; b < kMobBlocks + 14; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*rig, off, in, StillClock());
    if (b >= kMobBlocks + kSlotFadeBlocks) dryAfter = dryAfter && run.out == in;
  }
  check(dryAfter, "mob: with its toggle off the slot fades out in 6 blocks, then passes the dry input bit for bit");
  check(rig->engines.mob.leadGain() == 1.0f, "mob: the engine ramped back to the lead alone before its slot stopped");
}

// Slot 3 is the third slot, index 2, where Formant Shift stands in for Pitch Shift. Slot 6 is the sixth, index 5,
// where Lo-fi stands in for Distortion. Slot 7 is the seventh, index 6, where Chatter stands in for Feedback Tame.
constexpr int kSlot3 = 2;
constexpr int kSlot6 = 5;
constexpr int kSlot7 = 6;

// 200 ms of the tone, as for the Mob card: the tracker finds its period in about 32 ms, the Formant
// voice sounds 22 ms after that, and the Chatter card's first capture lands at 40 to 50 ms and loops by about 110 ms.
constexpr int kCardRunBlocks = 150;

// A layout with `c` in its slot, slot 3 for Formant Shift and the Formant follower, slot 6 for Lo-fi and
// slot 7 for the others, and every other slot empty.
Layout soloLayout(Card c) {
  Layout layout = layoutOf({});
  layout.card[c == Card::FormantShift || c == Card::FormantFollower ? kSlot3 : c == Card::Lofi ? kSlot6 : kSlot7] = c;
  return layout;
}

// The engine of the card called by hand on `rig`'s own engines with the snapshot's params.
Block soloEngine(Rig& rig, Card c, const ChainSnapshot& snap, const Block& in) {
  Block out{};
  switch (c) {
    case Card::FormantShift:
      rig.engines.formant.process(in.data(), out.data(), kN, snap.params.pitchCards.formant, cv::UpstreamPitch{});
      break;
    case Card::FormantFollower:
      rig.engines.formant.process(
          in.data(), out.data(), kN,
          rig.engines.follower.follow(in.data(), kN, snap.params.pitchCards.formant, snap.params.follower),
          cv::UpstreamPitch{});
      break;
    case Card::Lofi: rig.engines.lofi.process(in.data(), out.data(), kN, snap.params.lofi); break;
    case Card::Chatter: rig.engines.chatter.process(in.data(), out.data(), kN, snap.params.chatter); break;
    default: break;
  }
  return out;
}

// Formant Shift and the Formant follower in slot 3, Lo-fi in slot 6 and Chatter in slot 7 each run their engine, change
// the tone, and pass the dry input bit for bit once their toggle has been off for the fade. A reset clears
// the Lo-fi and Chatter engines.
void checkAppendedCardsRun() {
  for (const Card c : {Card::FormantShift, Card::FormantFollower, Card::Lofi, Card::Chatter}) {
    const std::string name = cardDesc(c).name;
    const ChainSnapshot snap = snapshotToggles(soloLayout(c), 0.5f, allToggles(true));
    auto chain = newRig();
    auto hand = newRig();
    bool same = true;
    bool finite = true;
    bool heard = false;
    for (int b = 0; b < kCardRunBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      const Run run = runBlock(*chain, snap, in, StillClock());
      same = same && run.out == soloEngine(*hand, c, snap, in);
      finite = finite && run.finite && allFinite(run.out);
      if (b >= kCardRunBlocks / 2) heard = heard || run.out != in;
    }
    check(same, (name + " runs its engine over the block in its slot").c_str());
    check(finite && heard, (name + " stays finite and changes the tone in its slot").c_str());

    const ChainSnapshot off = snapshotToggles(soloLayout(c), 0.5f, allToggles(false));
    auto settled = newRig();
    bool dry = true;
    for (int b = 0; b < 3 * kSlotFadeBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      const Run run = runBlock(*settled, off, in, StillClock());
      if (b >= kSlotFadeBlocks) dry = dry && run.out == in;
    }
    check(dry, (name + " with its toggle off passes the dry input bit for bit after the fade").c_str());
  }

  const ChainSnapshot chatter = snapshotToggles(soloLayout(Card::Chatter), 0.5f, allToggles(true));
  auto rig = newRig();
  for (int b = 0; b < kCardRunBlocks; ++b) runBlock(*rig, chatter, tone(b, 0.3f), StillClock());
  check(rig->engines.chatter.inWord() && rig->engines.chatter.looping(),
        "Chatter with no Input gate placed keys on its own input, so a word opens and its slice loops");
  resetEngine(rig->engines, Engine::Chatter);
  check(!rig->engines.chatter.inWord() && !rig->engines.chatter.looping() && rig->engines.chatter.wetGain() == 0.0f,
        "resetEngine clears the Chatter card's word and its loop");

  const ChainSnapshot follower = snapshotToggles(soloLayout(Card::FormantFollower), 0.5f, allToggles(true));
  auto followerRig = newRig();
  for (int b = 0; b < 40; ++b) runBlock(*followerRig, follower, tone(b, 0.3f), StillClock());
  const bool driven = followerRig->engines.follower.drive() > 0.5f;
  resetEngine(followerRig->engines, Engine::Formant);
  check(driven && followerRig->engines.follower.drive() == 0.0f,
        "the Apraxia follower's envelope follows the tone, and resetEngine on the Formant engine clears it");

  const ChainSnapshot lofi = snapshotToggles(soloLayout(Card::Lofi), 0.5f, allToggles(true));
  auto lofiRig = newRig();
  for (int b = 0; b < 40; ++b) runBlock(*lofiRig, lofi, tone(b, 0.3f), StillClock());
  resetEngine(lofiRig->engines, Engine::Lofi);
  check(allZero(runBlock(*lofiRig, lofi, Block{}, StillClock()).out), "resetEngine clears the Lo-fi engine, so silence in is silence out");
}

// The slots of `snap` run by hand on `rig`'s own engines, each card's engine called on the block the slot
// ahead hands it. The pitch path is kept as spec section 2 lays it out. It covers Autotune (with a Formant Shift
// directly behind it asking for its tracker), Pitch Shift, Formant Shift, Mob with no Autotune ahead, and Distortion.
Block walkSlotsByHand(Rig& rig, const ChainSnapshot& snap, const Block& in) {
  Block cur = in;
  bool autotuneAhead = false;
  bool adjacent = false;
  cv::UpstreamPitch up;
  for (int s = 0; s < kSlotCount; ++s) {
    const Card c = snap.layout.card[static_cast<size_t>(s)];
    if (c == Card::Empty) continue;
    Block next{};
    switch (c) {
      case Card::Autotune: {
        cv::TrackerNeeds need;
        cv::GridMarks grid;
        for (int t = s + 1; t < kSlotCount; ++t) {
          const Card behind = snap.layout.card[static_cast<size_t>(t)];
          if (behind == Card::Empty) continue;
          if (behind == Card::FormantShift) {
            need = {true, true, true};
            grid = rig.engines.formant.gridMarks();
            rig.engines.formant.feed(cur.data(), kN);
          }
          break;
        }
        rig.engines.autotune.process(cur.data(), next.data(), kN, snap.params.pitchCards.autotune, need, grid);
        autotuneAhead = true;
        adjacent = true;
        up = {&rig.engines.autotune.pitch(), rig.engines.autotune.correctionSemis(), rig.engines.autotune.outputLatency(),
              &rig.engines.autotune, 1.0f, 1.0f};
        break;
      }
      case Card::PitchShift:
        rig.engines.pitchShift.process(cur.data(), next.data(), kN, snap.params.pitchCards.pitchShift);
        adjacent = false;
        if (autotuneAhead) {
          if (rig.engines.pitchShift.leads()) up.shiftSemis += rig.engines.pitchShift.intervalSemis();
          up.latency += rig.engines.pitchShift.outputLatency();
        }
        break;
      case Card::FormantShift:
        rig.engines.formant.process(cur.data(), next.data(), kN, snap.params.pitchCards.formant,
                                    autotuneAhead && adjacent ? up : cv::UpstreamPitch{});
        adjacent = false;
        if (autotuneAhead) up.latency += rig.engines.formant.outputLatency();
        break;
      case Card::Mob: rig.engines.mob.process(cur.data(), next.data(), kN, snap.params.mob, cv::MobPitch{}); break;
      case Card::Distortion:
        rig.engines.distortion.process(cur.data(), next.data(), kN, snap.params.distortion);
        adjacent = false;
        break;
      default: break;
    }
    cur = next;
  }
  return cur;
}

// Each card's slot output equals its engine run by hand on that slot's input. The layouts are the audit's
// 4a (Autotune 2, Distortion 3, Pitch Shift 4), 4b (Mob 2, Pitch Shift 3), 4c (Pitch Shift 2, Autotune 3) and 4d (Autotune 2,
// Formant Shift 3, Pitch Shift 4), where Formant Shift sits directly behind Autotune and reads its tracker.
void checkSlotsEqualEngines() {
  struct Case {
    const char* name;
    Layout layout;
  };
  const Case cases[] = {
      {"4a Autotune, Distortion, Pitch Shift", layoutOf({Card::Empty, Card::Autotune, Card::Distortion, Card::PitchShift})},
      {"4b Mob, Pitch Shift", layoutOf({Card::Empty, Card::Mob, Card::PitchShift})},
      {"4c Pitch Shift, Autotune", layoutOf({Card::Empty, Card::PitchShift, Card::Autotune})},
      {"4d Autotune, Formant Shift, Pitch Shift", layoutOf({Card::Empty, Card::Autotune, Card::FormantShift, Card::PitchShift})},
  };
  for (const Case& k : cases) {
    const ChainSnapshot snap = snapshotToggles(k.layout, 0.5f, allToggles(true));
    auto chain = newRig();
    auto hand = newRig();
    chain->fades.settle(snap.slotOn);
    hand->fades.settle(snap.slotOn);
    bool same = true;
    bool heard = false;
    for (int b = 0; b < kCardRunBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      const Run run = runBlock(*chain, snap, in, StillClock());
      same = same && run.out == walkSlotsByHand(*hand, snap, in);
      if (b >= kCardRunBlocks / 2) heard = heard || run.out != in;
    }
    check(same && heard, (std::string("slots: ") + k.name + ": every slot equals its engine run by hand on its input").c_str());
  }
}

// Formant Shift joins Autotune's grain pass when it sits directly behind it: it reads Autotune's tracker, so its own
// tracker stays idle, and cuts its grains from Autotune's input. Anywhere else (a card between, Autotune behind
// it, no Autotune) it runs a tracker and a ring of its own, and the chain still equals the engines run by hand.
void checkFormantShiftReusesTracker() {
  struct Case {
    const char* name;
    Layout layout;
    bool reuses;
  };
  const Case cases[] = {
      {"Formant Shift directly behind Autotune", layoutOf({Card::Autotune, Card::FormantShift}), true},
      {"Formant Shift behind Autotune with an Empty slot between", layoutOf({Card::Autotune, Card::Empty, Card::FormantShift}), true},
      {"Formant Shift behind Autotune and Pitch Shift", layoutOf({Card::Autotune, Card::PitchShift, Card::FormantShift}), false},
      {"Formant Shift ahead of Autotune", layoutOf({Card::FormantShift, Card::Autotune}), false},
      {"Formant Shift alone", layoutOf({Card::FormantShift}), false},
  };
  for (const Case& k : cases) {
    const ChainSnapshot snap = snapshotToggles(k.layout, 0.5f, allToggles(true));
    auto chain = newRig();
    auto hand = newRig();
    chain->fades.settle(snap.slotOn);
    hand->fades.settle(snap.slotOn);
    bool same = true;
    for (int b = 0; b < kCardRunBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      same = same && runBlock(*chain, snap, in, StillClock()).out == walkSlotsByHand(*hand, snap, in);
    }
    const bool ownRuns = chain->engines.formant.ownPitch().period > 0.0f;
    check(same, (std::string(k.name) + ": the chain equals the engines run by hand").c_str());
    check(ownRuns == !k.reuses,
          (std::string(k.name) + (k.reuses ? ": Formant Shift's own tracker stays idle" : ": Formant Shift runs its own tracker")).c_str());
    check(chain->engines.formant.groupedForTest() == k.reuses,
          (std::string(k.name) + (k.reuses ? ": Formant Shift cuts from Autotune's input" : ": Formant Shift cuts from its own ring")).c_str());
  }
}

// Owner rule (root CLAUDE.md, chain order): Formant Shift's dry share is Autotune's output, never the raw input, and
// a card between them ends the sharing. On a voice 37 cents sharp of D3, hard-tuned to C major, the raw input
// and Autotune's output differ plainly.
// 1. MIX 0: the pair's output is Autotune's output, bit for bit, and not the raw input.
// 2. MIX 50 %, SHIFT 0 and -7: the pair's output carries the raw input's partials (k x 150 Hz) at least 30 dB
//    under the corrected ones (k x 146.83 Hz), summed over the first six, so neither share is the raw input.
// 3. Formant Shift and Apraxia with Distortion between cut from their own slot input with their own tracker; with an
//    Empty slot between they share Autotune's cut.

// The power of x[from, from + n) at hz under a Hann window, by the Goertzel recurrence.
double powerAt(const std::vector<float>& x, size_t from, size_t n, double hz) {
  constexpr double kPi = 3.14159265358979323846;
  const double w = 2.0 * kPi * hz / cv::kSampleRate;
  const double c = 2.0 * std::cos(w);
  double s1 = 0.0;
  double s2 = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double win = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
    const double s = win * static_cast<double>(x[from + i]) + c * s1 - s2;
    s2 = s1;
    s1 = s;
  }
  return s1 * s1 + s2 * s2 - c * s1 * s2;
}

// The raw input's partials against the corrected ones, in dB, over the first six.
double rawLeakDb(const std::vector<float>& x, size_t from, size_t n) {
  double raw = 0.0;
  double tuned = 0.0;
  for (int k = 1; k <= 6; ++k) {
    raw += powerAt(x, from, n, 150.0 * k);
    tuned += powerAt(x, from, n, 146.8323839587038 * k);
  }
  return 10.0 * std::log10(raw / tuned + 1e-30);
}

void checkGrainPairRule() {
  const Layout pair = layoutOf({Card::Autotune, Card::FormantShift});
  constexpr int kBlocks = 900;
  constexpr int kFrom = 300;
  for (float mixKnob : {0.0f, 0.5f}) {
    for (int shift : {0, -7}) {
      if (mixKnob == 0.0f && shift != 0) continue;
      PanelReading panel;
      panel.toggle = togglesOn({0, 1});
      for (auto& k : panel.knob) k.fill(0.5f);
      panel.knob[1][1] = mixKnob;
      Settings settings;
          settings.cleanupEq = CleanupEq::Off;
      ChainSnapshot snap = composeSnapshot(pair, panel, settings, BenchOverrides());
      snap.params.pitchCards.formant.shiftSt = shift;
      snap.params.pitchCards.autotune.key = 0;
      snap.params.pitchCards.autotune.responseMs = 1.0f;
      auto chain = newRig();
      auto hand = newRig();
      chain->fades.settle(snap.slotOn);
      bool same = true;
      std::vector<float> out;
      std::vector<float> tunedAll;
      for (int b = 0; b < kBlocks; ++b) {
        const Block in = harmonicTone(b, 150.0);
        const Run run = runBlock(*chain, snap, in, StillClock());
        Block tuned{};
        hand->engines.autotune.process(in.data(), tuned.data(), kN, snap.params.pitchCards.autotune);
        same = same && run.out == tuned;
        append(out, run.out);
        append(tunedAll, tuned);
      }
      const size_t from = static_cast<size_t>(kFrom * kN);
      const size_t n = static_cast<size_t>((kBlocks - kFrom) * kN);
      const double leak = rawLeakDb(out, from, n);
      const double tunedLeak = rawLeakDb(tunedAll, from, n);
      if (mixKnob == 0.0f) {
        check(same && tunedLeak < -30.0, "grain pair: at MIX 0 the pair's output is Autotune's output bit for bit, not the raw input");
      } else {
        const std::string what = std::string("grain pair: at MIX 50 %, SHIFT ") + std::to_string(shift) +
                                 ", the raw input's partials sit " + std::to_string(-leak) +
                                 " dB under the corrected ones (>= 30)";
        check(leak < -30.0, what.c_str());
        std::printf("NOTE %s\n", what.c_str());
      }
    }
  }

  for (Card card : {Card::FormantShift, Card::FormantFollower}) {
    for (Card between : {Card::Distortion, Card::Empty}) {
      const Layout layout = layoutOf({Card::Autotune, between, card});
      const ChainSnapshot snap = snapshotToggles(layout, 0.5f, allToggles(true));
      auto chain = newRig();
      chain->fades.settle(snap.slotOn);
      for (int b = 0; b < kCardRunBlocks; ++b) runBlock(*chain, snap, harmonicTone(b, 150.0), StillClock());
      const bool shares = between == Card::Empty;
      const bool grouped = chain->engines.formant.groupedForTest();
      const bool ownRuns = chain->engines.formant.ownPitch().period > 0.0f;
      const std::string what = std::string("grain pair: ") + cardDesc(card).name + " behind Autotune with " +
                               (shares ? "an Empty slot between shares Autotune's cut" :
                                         "Distortion between cuts from its own slot input with its own tracker");
      check(grouped == shares && ownRuns == !shares, what.c_str());
    }
  }
}

// Apraxia runs the Formant engine, so directly behind Autotune it joins the pass too: its sweep sets the rate
// of the render that cuts from Autotune's input, and its own tracker stays idle.
void checkApraxiaJoinsAutotunePass() {
  const ChainSnapshot snap = snapshotFor(layoutOf({Card::Autotune, Card::FormantFollower}), 0.5f, false);
  auto chain = newRig();
  chain->fades.settle(snap.slotOn);
  bool heard = false;
  for (int b = 0; b < kCardRunBlocks; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*chain, snap, in, StillClock());
    if (b >= kCardRunBlocks / 2) heard = heard || run.out != in;
  }
  check(heard && chain->engines.formant.groupedForTest() && chain->engines.formant.ownPitch().period == 0.0f,
        "Apraxia directly behind Autotune cuts from Autotune's input and runs no tracker of its own");
}

// A 220 Hz voice of ten harmonics at 1/k that continues across blocks, peaking near `amp`. A sine would do
// for a card that passes it, but the Formant Shift card moves its one harmonic and the mix cancels it.
Block harmonics(int block, float amp) {
  constexpr double kPi = 3.14159265358979323846;
  Block x{};
  for (int i = 0; i < kN; ++i) {
    const double phase = 2.0 * kPi * 220.0 * static_cast<double>(block * kN + i) / cv::kSampleRate;
    double s = 0.0;
    for (int k = 1; k <= 10; ++k) s += std::sin(k * phase) / k;
    x[static_cast<size_t>(i)] = amp * static_cast<float>(s / 1.9);
  }
  return x;
}

// The Autotune slot flipped on and off under a Formant Shift card directly behind it, through the slot's fade and
// Autotune's own crossfade. The card plays the share of Autotune's input and the share of its corrected voice
// at one delay, so for 300 ms after each flip the output's largest step stays at the settled outputs'.
void checkAutotuneToggleUnderFormantShift() {
  const Layout layout = layoutOf({Card::Autotune, Card::FormantShift});
  const ChainSnapshot off = snapshotToggles(layout, 0.5f, togglesOn({1}));
  const ChainSnapshot on = snapshotToggles(layout, 0.5f, togglesOn({0, 1}));
  constexpr int kWarm = 300;
  constexpr int kHold = 300;
  constexpr int kWindow = 225;  // 300 ms
  auto toggled = newRig();
  auto settledOff = newRig();
  auto settledOn = newRig();
  toggled->fades.settle(off.slotOn);
  settledOff->fades.settle(off.slotOn);
  settledOn->fades.settle(on.slotOn);
  std::vector<float> t;
  std::vector<float> lo;
  std::vector<float> hi;
  for (int b = 0; b < kWarm + 2 * kHold; ++b) {
    const bool between = b >= kWarm && b < kWarm + kHold;
    const Block in = harmonics(b, 0.3f);
    append(t, runBlock(*toggled, between ? on : off, in, StillClock()).out);
    append(lo, runBlock(*settledOff, off, in, StillClock()).out);
    append(hi, runBlock(*settledOn, on, in, StillClock()).out);
  }
  float worst = 0.0f;
  for (const int edge : {kWarm, kWarm + kHold}) {
    const auto from = static_cast<std::ptrdiff_t>(edge) * kN;
    const auto to = from + static_cast<std::ptrdiff_t>(kWindow) * kN;
    auto windowStep = [&](const std::vector<float>& x) {
      return maxStep(std::vector<float>(x.begin() + from, x.begin() + to));
    };
    worst = std::max(worst, windowStep(t) / std::max(windowStep(lo), windowStep(hi)));
  }
  check(worst < 1.1f, "Autotune slot flipped under Formant Shift: the largest step in 300 ms stays within 10 % of the settled outputs'");
}

// A Formant engine that joins Autotune's grain pass waits for the corrected voice once, so the delay the path
// hands on to the cards behind equals Autotune's own latency. Behind a card in between, or ahead of nothing, it
// cuts from its own ring and adds its whole lag on top.
void checkGroupedFormantShiftLatency() {
  struct Case {
    const char* name;
    Layout layout;
    bool grouped;
  };
  const Case cases[] = {
      {"Formant Shift directly behind Autotune", layoutOf({Card::Autotune, Card::FormantShift}), true},
      {"Formant Shift behind Autotune with an Empty slot between", layoutOf({Card::Autotune, Card::Empty, Card::FormantShift}), true},
      {"Formant Shift behind Autotune and Echo", layoutOf({Card::Autotune, Card::Slapback, Card::FormantShift}), false},
  };
  for (const Case& k : cases) {
    const ChainSnapshot snap = snapshotFor(k.layout, 0.5f, false);
    auto withFormantShift = newRig();
    auto autotuneOnly = newRig();
    float behind = 0.0f;
    float alone = 0.0f;
    for (int b = 0; b < kCardRunBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      Block mid{};
      Block out{};
      PitchPath soloPath;
      runStage(autotuneOnly->engines, Card::Autotune, in.data(), mid.data(), kN, snap.params, soloPath);
      alone = soloPath.upstream.latency;

      // The chain's walk: Autotune with its reader's needs, then the cards behind it.
      PitchPath path;
      StageContext ctx;
      ctx.tracker = {true, true, true};
      ctx.feedsFormant = k.grouped;
      if (k.grouped) ctx.groupGrid = withFormantShift->engines.formant.gridMarks();
      runStage(withFormantShift->engines, Card::Autotune, in.data(), mid.data(), kN, snap.params, path, ctx);
      Block cur = mid;
      for (int s = 0; s < kSlotCount; ++s) {
        const Card c = snap.layout.card[static_cast<size_t>(s)];
        if (c == Card::Autotune || c == Card::Empty) continue;
        runStage(withFormantShift->engines, c, cur.data(), out.data(), kN, snap.params, path);
        cur = out;
      }
      behind = path.upstream.latency;
    }
    check(alone > 0.0f, (std::string(k.name) + ": Autotune's own latency is the corrected voice's delay").c_str());
    if (k.grouped) {
      check(std::fabs(behind - alone) < 0.5f, (std::string(k.name) + ": the delay handed on equals Autotune's alone").c_str());
    } else {
      check(behind > alone + 1000.0f, (std::string(k.name) + ": the delay handed on adds the Formant engine's own lag").c_str());
    }
  }
}

// Autotune's tracker runs with Autotune's toggle off while a reader behind it is on, and the slot passes the
// dry input bit for bit. Formant Shift directly behind reads that tracker and equals its engine run by hand on it.
void checkAutotuneTrackerForReaders() {
  const Layout layout = layoutOf({Card::Autotune, Card::FormantShift});
  const ChainSnapshot snap = snapshotToggles(layout, 0.5f, togglesOn({1}));
  auto chain = newRig();
  auto hand = newRig();
  chain->fades.settle(snap.slotOn);
  hand->fades.settle(snap.slotOn);
  bool same = true;
  bool dry = true;
  for (int b = 0; b < kCardRunBlocks; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*chain, snap, in, StillClock());

    // By hand: Autotune runs for its reader and the slot hands on the dry input, Formant reads the tracker.
    Block tuned{};
    Block want{};
    cv::TrackerNeeds need{true, true, true};
    hand->engines.formant.feed(in.data(), kN);
    hand->engines.autotune.process(in.data(), tuned.data(), kN, snap.params.pitchCards.autotune, need,
                                   hand->engines.formant.gridMarks());
    const cv::UpstreamPitch up{&hand->engines.autotune.pitch(), 0.0f, 0.0f, &hand->engines.autotune, 0.0f, 0.0f};
    hand->engines.formant.process(in.data(), want.data(), kN, snap.params.pitchCards.formant, up);
    same = same && run.out == want;
    dry = dry && chain->fades.level(0) == 0;
  }
  check(same && dry, "autotune: with its toggle off and Formant Shift on behind it, the slot passes the dry input and Formant Shift equals its engine");
  check(chain->engines.autotune.pitch().period > 0.0f && chain->engines.formant.ownPitch().period == 0.0f,
        "autotune: its tracker holds the period for Formant Shift, whose own tracker stays idle");

  // With Formant Shift off too, no reader is left: the Autotune slot passes its input, its tracker idles, and the
  // engine keeps writing the slot's input into its ring, newest at the head.
  const ChainSnapshot none = snapshotToggles(layout, 0.5f, togglesOn({}));
  bool passes = true;
  Block last{};
  for (int b = 0; b < 3 * kSlotFadeBlocks; ++b) {
    last = tone(300 + b, 0.3f);
    const Run run = runBlock(*chain, none, last, StillClock());
    if (b >= kSlotFadeBlocks) passes = passes && run.out == last;
  }
  const auto& ring = chain->engines.autotune.ringForTest();
  bool holds = true;
  for (int j = 0; j < kN; ++j) {
    const int at = (ring.head() - kN + j + cv::kAutotuneRingLen) % cv::kAutotuneRingLen;
    holds = holds && ring.data()[static_cast<size_t>(at)] == last[static_cast<size_t>(j)];
  }
  check(passes && holds && chain->engines.autotune.pitch().period == 0.0f,
        "autotune: with no reader on, a settled-off slot passes its input, idles its tracker and keeps writing its ring");

  // Formant Shift on at MIX 0 passes its input, so it reads nothing and Autotune's tracker stays idle.
  PanelReading panel;
  panel.toggle = togglesOn({1});
  for (auto& k : panel.knob) k.fill(0.5f);
  panel.knob[1][1] = 0.0f;
  Settings settings;
  settings.cleanupEq = CleanupEq::Off;
  const ChainSnapshot mixZero = composeSnapshot(layout, panel, settings, BenchOverrides());
  auto quiet = newRig();
  quiet->fades.settle(mixZero.slotOn);
  bool plain = true;
  for (int b = 0; b < 200; ++b) {
    const Block in = tone(b, 0.3f);
    plain = plain && runBlock(*quiet, mixZero, in, StillClock()).out == in;
  }
  check(mixZero.params.pitchCards.formant.mix == 0.0f && plain && quiet->engines.autotune.pitch().period == 0.0f,
        "autotune: with Formant Shift on at MIX 0 behind it, the chain passes the input and Autotune's tracker stays idle");
}

// Apraxia behind a Deepthroat-first layout: Deepthroat has no Autotune ahead, so Apraxia runs its own tracker
// on Deepthroat's output, and its SHIFT sweeps with the follower's envelope of that block.
void checkApraxiaBehindDeepthroat() {
  const Layout layout = layoutOf({Card::Deepthroat, Card::FormantFollower});
  const ChainSnapshot snap = snapshotToggles(layout, 1.0f, allToggles(true));  // RANGE at +12 st
  auto chain = newRig();
  auto hand = newRig();
  chain->fades.settle(snap.slotOn);
  hand->fades.settle(snap.slotOn);
  bool same = true;
  bool finite = true;
  float lowest = 1e9f;
  float highest = -1e9f;
  for (int b = 0; b < 240; ++b) {
    const Block in = tone(b, (b / 40) % 2 == 0 ? 0.3f : 0.0f);
    const Run run = runBlock(*chain, snap, in, StillClock());
    Block grown{};
    Block want{};
    hand->engines.deepthroat.process(in.data(), grown.data(), kN, snap.params.deepthroat, cv::UpstreamPitch{});
    hand->engines.formant.process(
        grown.data(), want.data(), kN,
        hand->engines.follower.follow(grown.data(), kN, snap.params.pitchCards.formant, snap.params.follower),
        cv::UpstreamPitch{});
    same = same && run.out == want;
    finite = finite && run.finite && allFinite(run.out);
    lowest = std::min(lowest, chain->engines.formant.shiftSemis());
    highest = std::max(highest, chain->engines.formant.shiftSemis());
  }
  check(same && finite, "apraxia: behind Deepthroat it equals the engines run by hand and stays finite");
  check(highest - lowest > 0.5f, "apraxia: behind Deepthroat its SHIFT sweeps with the envelope");
}

// The Chatter card keys on the Input gate's detector when the layout places that card, whether or not
// its slot is on, and on its own input when it does not. A gate held shut by a 0 dB threshold keeps the
// card out of a word the tone would open on its own detector at -45 dBFS.
void checkChatterKey() {
  Layout layout = layoutOf({Card::InputGate});
  layout.card[kSlot7] = Card::Chatter;
  const Toggles chatterOnly = togglesOn({kSlot7});
  struct Outcome {
    bool same = true;      // every block equals the gate's call, then the Chatter card keyed by its state
    bool inWord = false;   // the card holds a word at the end
    bool looping = false;  // a slice loops at the end
    float residual = 0.0f;  // the last block's largest distance from the input under its best single gain
    float gain = 0.0f;      // that best single gain
  };
  const auto play = [&](float gateDb, bool gatePlaced) {
    Layout l = layout;
    if (!gatePlaced) l.card[0] = Card::Empty;
    ChainSnapshot snap = snapshotToggles(l, 0.5f, chatterOnly);
    snap.params.inputGate.thresholdDb = gateDb;
    auto chain = newRig();
    chain->fades.settle(snap.slotOn);  // the Input gate's slot starts settled off, so it passes the block untouched
    auto hand = newRig();
    Outcome o;
    for (int b = 0; b < kCardRunBlocks; ++b) {
      const Block in = tone(b, 0.3f);
      const Run run = runBlock(*chain, snap, in, StillClock());
      Block gated{};
      hand->engines.inputGate.process(in.data(), gated.data(), kN, snap.params.inputGate);
      cv::ChatterParams keyed = snap.params.chatter;
      keyed.keyFromGate = gatePlaced;
      Block want{};
      hand->engines.chatter.process(in.data(), want.data(), kN, keyed, gatePlaced && hand->engines.inputGate.open());
      o.same = o.same && run.out == want;
      if (b == kCardRunBlocks - 1) {
        // Outside a word the block is the dry input, one gain. A loop adds to it.
        double dot = 0.0;
        double energy = 0.0;
        for (size_t i = 0; i < in.size(); ++i) {
          dot += static_cast<double>(run.out[i]) * static_cast<double>(in[i]);
          energy += static_cast<double>(in[i]) * static_cast<double>(in[i]);
        }
        const float gain = static_cast<float>(dot / energy);
        o.gain = gain;
        for (size_t i = 0; i < in.size(); ++i) o.residual = std::max(o.residual, std::fabs(run.out[i] - gain * in[i]));
      }
    }
    o.inWord = chain->engines.chatter.inWord();
    o.looping = chain->engines.chatter.looping();
    return o;
  };

  // A loop on a steady tone can land in phase with it, so a loop shows as a residual off the best single
  // gain or as that gain moving off the dry's own, which the shut gate's run gives.
  const Outcome shut = play(0.0f, true);
  const auto addsLoop = [&](const Outcome& o) { return o.residual > 0.01f || std::fabs(o.gain - shut.gain) > 0.05f; };
  const Outcome open = play(-55.0f, true);
  check(open.same && open.inWord && open.looping && addsLoop(open),
        "Chatter: an open Input gate keys a word, and the chain equals the card keyed by the gate's state");
  check(shut.same && !shut.inWord && !shut.looping && shut.residual < 1e-5f,
        "Chatter: a shut Input gate keeps the card out of a word the tone would open on its own detector");
  const Outcome own = play(0.0f, false);
  check(own.same && own.inWord && own.looping && addsLoop(own),
        "Chatter: with no Input gate placed it keys on its own input, whatever the gate's threshold");
}

// What the Chatter card cut from a run of the chain: how many finished slices it holds, whether every
// one equals its slot's input at the cut clock, and how many of their samples differ from the chain's
// own input after the front half of CLEANUP EQ.
struct SourceRun {
  int slices = 0;
  bool matchesSlotInput = true;
  int differs = 0;
  int samples = 0;
};

// Runs `layout` through the chain, and the slots ahead of the Chatter card by hand beside it. The hand
// run on a second rig gives the block entering the Chatter slot.
SourceRun runSource(const Layout& layout, const Toggles& toggles, int kBlocks = 250) {
  const ChainSnapshot snap = snapshotMob(layout, toggles);
  int chatterSlot = 0;
  for (int s = 0; s < kSlotCount; ++s) {
    if (layout.card[static_cast<size_t>(s)] == Card::Chatter) chatterSlot = s;
  }
  auto chain = newRig();
  auto hand = newRig();
  chain->fades.settle(snap.slotOn);
  hand->fades.settle(snap.slotOn);
  std::vector<float> entering;
  std::vector<float> head;
  for (int b = 0; b < kBlocks; ++b) {
    const Block in = tone(b, 0.3f);
    runBlock(*chain, snap, in, StillClock());
    Block a{};
    Block scratch{};
    hand->engines.polish.processFront(in.data(), a.data(), kN, snap.params.eq);
    append(head, a);
    PitchPath path;
    for (int s = 0; s < chatterSlot; ++s) {
      if (runSlot(hand->engines, hand->fades, s, snap, a.data(), scratch.data(), kN, path)) std::swap(a, scratch);
    }
    append(entering, a);
  }
  SourceRun r;
  const cv::Chatter& chatter = chain->engines.chatter;
  for (int slot = 0; slot < cv::Chatter::kSlices; ++slot) {
    if (!chatter.sliceValid(slot)) continue;
    ++r.slices;
    const size_t cut = chatter.sliceCutAt(slot);

    // A slice is the slot's input through the card's 11 kHz low-pass, started clear at its cut. Its
    // first and last 300 samples carry the pass window (278 samples) and are left out.
    constexpr int kEdge = 300;
    cv::Biquad lp;
    lp.setLowPass(cv::Chatter::kLowpassHz, cv::Chatter::kLowpassQ);
    for (int j = 0; j < chatter.sliceLen(slot); ++j) {
      const float want = lp.run(entering[cut + static_cast<size_t>(j)]);
      if (j < kEdge || j >= chatter.sliceLen(slot) - kEdge) continue;
      const float s = chatter.sliceData(slot)[j];
      if (std::fabs(s - want) > 1e-5f) r.matchesSlotInput = false;
      if (std::fabs(s - head[cut + static_cast<size_t>(j)]) > 1e-3f) ++r.differs;
      ++r.samples;
    }
  }
  return r;
}

// The Chatter card cuts its slices from its own input, the block leaving the slot ahead of it, so the
// slices carry every card between the voice and the slot. With Distortion in slot 2 the slices equal the
// distorted block and differ from the chain input; with Mob after Pitch Shift they equal Mob's output; with
// Mob ahead of Pitch Shift they equal the block leaving slot 6; with the card in slot 1 they equal the
// chain input.
void checkChatterSource() {
  Layout dist = layoutOf({Card::Empty, Card::Distortion});
  dist.card[kSlot7] = Card::Chatter;
  const SourceRun d = runSource(dist, togglesOn({1, kSlot7}));
  check(d.slices >= 2 && d.matchesSlotInput && d.samples > 0 && d.differs > d.samples / 2,
        "chatter source: with Distortion ahead of it the slices equal the distorted block, not the chain input");

  Layout behind = layoutOf({Card::InputGate, Card::Autotune, Card::PitchShift, Card::Mob});
  behind.card[kSlot7] = Card::Chatter;
  const SourceRun a = runSource(behind, togglesOn({1, 2, 3, kSlot7}));
  check(a.slices >= 2 && a.matchesSlotInput && a.samples > 0 && a.differs > a.samples / 2,
        "chatter source: with Mob in slot 4 the slices equal Mob's output");

  Layout mobFirst = layoutOf({Card::InputGate, Card::Mob, Card::PitchShift});
  mobFirst.card[kSlot7] = Card::Chatter;
  const SourceRun c = runSource(mobFirst, togglesOn({1, 2, kSlot7}), 600);
  check(c.slices >= 2 && c.matchesSlotInput && c.differs > c.samples / 2,
        "chatter source: with Mob ahead of Pitch Shift, the slices equal the block leaving slot 6");

  Layout early = layoutOf({Card::Chatter, Card::Empty, Card::PitchShift});
  const SourceRun first = runSource(early, togglesOn({0, 2}));
  check(first.slices >= 2 && first.matchesSlotInput && first.samples > 0,
        "chatter source: with the card in slot 1 the slices equal the chain input");
}

// The shipped layout with every toggle on is the plain chain: the crossfade changes nothing while no
// toggle moves, and a fresh chain given a settled-off slot never starts its engine.
void checkSettledSlotsAreInert() {
  const Layout layout = layoutOf({Card::Slapback, Card::Distortion});
  Toggles first = allToggles(true);
  first[0] = false;
  const ChainSnapshot snap = snapshotToggles(layout, 0.5f, first);
  auto rig = newRig();
  rig->fades.settle(snap.slotOn);
  auto hand = newRig();
  float worst = 0.0f;
  for (int b = 0; b < 6; ++b) {
    const Block in = tone(b, 0.3f);
    const Run run = runBlock(*rig, snap, in, StillClock());
    // By hand: slot 0 is off and stopped, slot 1 runs its engine on the input.
    Block next{};
    PitchPath path;
    runStage(hand->engines, Card::Distortion, in.data(), next.data(), kN, snap.params, path);
    worst = std::max(worst, maxAbsDiff(run.out, next));
  }
  check(worst == 0.0f, "slot flip: a slot settled off runs no engine and the next slot gets the dry input");
}

}  // namespace

void checkChainRun() {
  checkRouting();
  checkEmptyAndPitchCards();
  checkWalkAgainstHand();
  checkEmptyChain();
  checkOffTailIsGuardedBlock();
  checkPitchCardsInSeries();
  checkDeepthroatRingRests();
  checkNanGuard();
  checkStageTiming();
  checkFrontHead();
  checkDefaultChain();
  checkBypassEnds();
  checkBypassFade();
  checkBypassMidAndReversal();
  checkSlotFadeLaw();
  checkSlotFadeHoldsLevel();
  checkSlotFadeLevels();
  checkSlotFlipToOff();
  checkSlotFlipOnClearsEngine();
  checkUnisonToggle();
  checkSlotFlipReverses();
  checkInputGateKeepsDetector();
  checkTameTaps();
  checkTameToggleStartsClear();
  checkTameLongCall();
  checkInputGateOffInPause();
  checkPitchCardToggles();
  checkPitchTogglesFadeOwnSlot();
  checkPitchCardSwitchOnFromRest();
  checkMobStage();
  checkMobPitchStage();
  checkMobToggleOff();
  checkAppendedCardsRun();
  checkSlotsEqualEngines();
  checkFormantShiftReusesTracker();
  checkGroupedFormantShiftLatency();
  checkApraxiaJoinsAutotunePass();
  checkGrainPairRule();
  checkAutotuneToggleUnderFormantShift();
  checkAutotuneTrackerForReaders();
  checkApraxiaBehindDeepthroat();
  checkChatterKey();
  checkChatterSource();
  checkSettledSlotsAreInert();
}
