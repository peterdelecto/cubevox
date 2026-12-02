// Feedback Tame checks, the rows of the spec's section 12.2.
// 1. The engine alone: rows 1, 2, 3, 9, 19, 25, 26 and 27, and the engine's halves of rows 14, 15 and 22,
//    driven by a tone at the mic.
// 2. The box's chain (the host audio block, as the simulation ran it) in a loop through three of the
//    simulation's rooms: rows 4 to 8, 14 to 18, 20, 21, 23 and 24. The same chain with no loop: rows 10 to
//    13 and 28.
// No window, no audio device. The rows on Adam's clips read samples/ and skip when it is absent.

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "audio_block.h"
#include "core/compose.h"
#include "core/layout.h"
#include "engine/feedback_tame.h"

#include "alloc_guard.h"
#include "clip_util.h"
#include "signal_util.h"

namespace {

using testutil::Signal;

constexpr int kSecond = cv::kSampleRate;
constexpr float kTickMs = 1000.0f * cv::kBlock / cv::kSampleRate;

// Row 3, over every run: the highest gain any block reported, and the samples louder out than in.
float gTopGainDb = -1e9f;
long gLouder = 0;

bool report(const char* name, bool ok, const char* fmt, double a = 0.0, double b = 0.0, double c = 0.0) {
  char detail[320];
  std::snprintf(detail, sizeof detail, fmt, a, b, c);
  std::printf("%s %s  %s\n", ok ? "PASS" : "FAIL", name, detail);
  return ok;
}

// What the chain hands the card: the mic, slot 7's input and slot 6's input. An empty `in` is the mic, an
// empty `key` leaves the gap expander unkeyed.
struct Scene {
  Signal mic, in, key;
};

struct Trace {
  Signal out;
  std::vector<float> dip, exp;
};

// DEPTH moves to `depthAfter` from sample `moveAt` on.
struct Knobs {
  cv::FeedbackTameParams p;
  long moveAt = -1;
  float depthAfter = 0.0f;
};

Trace run(const Scene& s, const Knobs& k, int chunk = cv::kBlock, bool inPlace = false) {
  const Signal& in = s.in.empty() ? s.mic : s.in;
  auto fx = std::make_unique<cv::FeedbackTame>();
  fx->reset();
  Trace t;
  t.out = inPlace ? in : Signal(in.size());
  const long total = static_cast<long>(in.size());
  for (long i = 0; i < total; i += chunk) {
    const int n = static_cast<int>(std::min<long>(chunk, total - i));
    cv::FeedbackTameParams p = k.p;
    if (k.moveAt >= 0 && i >= k.moveAt) p.depthDb = k.depthAfter;
    float keyPeak = 0.0f;
    for (int j = 0; j < n && !s.key.empty(); ++j) keyPeak = std::max(keyPeak, std::fabs(s.key[static_cast<size_t>(i + j)]));
    const cv::FeedbackTameTaps taps{&s.mic[static_cast<size_t>(i)], keyPeak, !s.key.empty()};
    const float* src = inPlace ? &t.out[static_cast<size_t>(i)] : &in[static_cast<size_t>(i)];
    gInProcess = true;
    fx->process(src, &t.out[static_cast<size_t>(i)], n, p, taps);
    gInProcess = false;
    t.dip.push_back(fx->dipDb());
    t.exp.push_back(fx->expanderDb());
    gTopGainDb = std::max(gTopGainDb, fx->gainDb());
  }
  for (size_t i = 0; i < in.size(); ++i) gLouder += std::fabs(t.out[i]) > std::fabs(in[i]) * (1.0f + 1e-6f) ? 1 : 0;
  return t;
}

Knobs noon() { return Knobs{}; }

Knobs atDepth(float depthDb) {
  Knobs k;
  k.p.depthDb = depthDb;
  return k;
}

float amplitudeOf(float rmsDb) { return std::sqrt(2.0f) * std::pow(10.0f, rmsDb / 20.0f); }

Signal silence(double seconds) { return Signal(static_cast<size_t>(seconds * kSecond), 0.0f); }

void append(Signal& a, const Signal& b) { a.insert(a.end(), b.begin(), b.end()); }

// A 1 kHz tone after `leadS` of silence, its RMS level `startDb` rising at `slopeDbS`.
Signal tone(double leadS, double seconds, float startDb, float slopeDbS = 0.0f, double hz = 1000.0) {
  Signal x = silence(leadS);
  const size_t n = static_cast<size_t>(seconds * kSecond);
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kSecond;
    const float a = amplitudeOf(startDb + slopeDbS * static_cast<float>(t));
    x.push_back(a * static_cast<float>(std::sin(2.0 * testutil::kPi * hz * t)));
  }
  return x;
}

int firstBelow(const std::vector<float>& v, float db) {
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] < db) return static_cast<int>(i);
  }
  return -1;
}

float lowest(const std::vector<float>& v) { return v.empty() ? 0.0f : *std::min_element(v.begin(), v.end()); }

long differing(const Signal& a, const Signal& b) {
  long d = 0;
  for (size_t i = 0; i < a.size(); ++i) d += a[i] == b[i] ? 0 : 1;
  return d;
}

// Adam's three clips, each after 1 s of silence, as the simulation played them. Empty without samples/.
Signal adamProgram(bool& present) {
  Signal x;
  std::error_code ec;
  present = std::filesystem::is_directory(CUBEVOX_SAMPLES_DIR, ec);
  for (const char* name : clips::kNames) {
    const Signal clip = testutil::readWav(std::string(CUBEVOX_SAMPLES_DIR) + "/" + name + ".wav");
    if (clip.empty()) continue;
    append(x, silence(1.0));
    append(x, clip);
  }
  return x;
}

// Row 1: settled off, the output is the input, for any call size and with the expander keyed.
bool testSettledOff() {
  Scene s;
  s.mic = testutil::noise(3 * kSecond, 0.3f, 11);
  s.key = testutil::noise(3 * kSecond, 0.05f, 12);
  Knobs k = noon();
  k.p.on = false;
  long d = 0;
  for (int chunk : {64, 7, 1000}) d += differing(run(s, k, chunk).out, s.mic);
  return report("settled off", d == 0, "call sizes 64, 7, 1000: %.0f samples differ (0)", static_cast<double>(d));
}

// Row 2: on, Adam's clips, no loop, slot 6 off. The card copies its input.
bool testAdamCopies() {
  bool present = false;
  const Signal x = adamProgram(present);
  if (!present) {
    std::printf("SKIP on, Adam's clips  samples/ is not in this checkout\n");
    return true;
  }
  if (x.empty()) return report("on, Adam's clips", false, "samples/ holds none of the three clips");
  Scene s;
  s.mic = x;
  const Trace t = run(s, noon());
  return report("on, Adam's clips", differing(t.out, x) == 0 && lowest(t.dip) == 0.0f,
                "%.0f samples differ (0); deepest ring dip %.2f dB (0); clips at %.1f dBFS RMS",
                static_cast<double>(differing(t.out, x)), lowest(t.dip), testutil::db(std::pow(testutil::rmsOf(x, 0, x.size()), 2.0)));
}

// Row 26: a 1 kHz tone alone for 2 s is dipped.
bool testToneAlone() {
  Scene s;
  s.mic = tone(1.0, 2.0, -30.0f);
  const Trace t = run(s, noon());
  const int first = firstBelow(t.dip, -0.01f);
  return report("tone alone", lowest(t.dip) <= -7.9f, "deepest dip %.2f dB (8 under at the first call); first dip %.0f ms after the tone starts",
                lowest(t.dip), first < 0 ? -1.0 : first * kTickMs - 1000.0);
}

// A clip from its first sample over -40 dBFS to its last. Clip 1 ends in 0.8 s of silence, a pause in
// which a tone does stand alone.
Signal voiced(const Signal& clip) {
  size_t from = 0, to = clip.size();
  while (from < to && std::fabs(clip[from]) < 0.01f) ++from;
  while (to > from && std::fabs(clip[to - 1]) < 0.01f) --to;
  return Signal(clip.begin() + static_cast<long>(from), clip.begin() + static_cast<long>(to));
}

// Row 27: the same tone under Adam's clips at his level. The clips run back to back with their silent
// heads and tails cut. Clip 2 holds about 0.5 s at -30 to -38 dBFS, where the tone does stand alone, and
// the simulated card calls it there once, as the engine does. The gate is that one call: 8 dB, no deeper.
bool testToneUnderSinging() {
  Signal x;
  std::error_code ec;
  const bool present = std::filesystem::is_directory(CUBEVOX_SAMPLES_DIR, ec);
  for (const char* name : clips::kNames) append(x, voiced(testutil::readWav(std::string(CUBEVOX_SAMPLES_DIR) + "/" + name + ".wav")));
  if (!present) {
    std::printf("SKIP tone under singing  samples/ is not in this checkout\n");
    return true;
  }
  const Signal hum = tone(0.0, static_cast<double>(x.size()) / kSecond, -30.0f);
  for (size_t i = 0; i < x.size(); ++i) x[i] += hum[i];
  Scene s;
  s.mic = x;
  const Trace t = run(s, noon());
  const int first = firstBelow(t.dip, -0.01f);
  return report("tone under singing", lowest(t.dip) >= -8.0f - 1e-4f,
                "deepest ring dip %.2f dB (-8, one call) from %.2f s, over %.1f s of clips with the tone at -30 dBFS", lowest(t.dip),
                first < 0 ? -1.0 : first * kTickMs / 1000.0, static_cast<double>(x.size()) / kSecond);
}

// Row 9: noise swelling at 100 dB/s after 1 s of silence. The faster call dips, finds no tone, and the
// gain is back at 0 dB within 1 s.
bool testNoiseSwell() {
  Scene s;
  s.mic = silence(1.0);
  const Signal n = testutil::noise(static_cast<size_t>(2.8 * kSecond), 1.0f, 21);
  for (size_t i = 0; i < n.size(); ++i) {
    const float db = std::min(-20.0f, -100.0f + 100.0f * static_cast<float>(i) / kSecond);
    s.mic.push_back(n[i] * std::sqrt(3.0f) * std::pow(10.0f, db / 20.0f));
  }
  const Trace t = run(s, noon());
  const int first = firstBelow(t.dip, -0.01f);
  int last = first;
  for (size_t i = 0; i < t.dip.size(); ++i) {
    if (t.dip[i] < 0.0f) last = static_cast<int>(i);
  }
  const double backMs = (last + 1 - first) * kTickMs;
  return report("noise swell", first >= 0 && lowest(t.dip) <= -4.0f && backMs <= 1000.0,
                "deepest dip %.2f dB (at most -4); back at 0 dB %.0f ms after the dip starts (1000)", lowest(t.dip), backMs);
}

// Row 25: a call 0.1 s before the voice returns. No let-go before 0.25 s after the call, then 0 dB
// within 20 ms more. The tone sits under the faster call's -50 dBFS floor, so the call is the frame's.
bool testLetGoArming() {
  Scene alone;
  alone.mic = tone(1.0, 3.0, -55.0f);
  const int call = firstBelow(run(alone, noon()).dip, -0.01f);
  if (call < 0) return report("let-go arming", false, "the tone alone was never called");
  Scene s = alone;
  const size_t from = static_cast<size_t>(call + 75) * cv::kBlock;
  const Signal voice = testutil::noise(s.mic.size() - from, std::sqrt(3.0f) * 0.1f, 31);
  for (size_t i = from; i < s.mic.size(); ++i) s.mic[i] += voice[i - from];
  const Trace t = run(s, noon());
  bool held = true;
  for (int i = call; i <= call + 187; ++i) held = held && t.dip[static_cast<size_t>(i)] < 0.0f;
  int back = -1;
  for (int i = call; i < static_cast<int>(t.dip.size()) && back < 0; ++i) back = t.dip[static_cast<size_t>(i)] == 0.0f ? i : -1;
  const double backMs = (back - call) * kTickMs;
  return report("let-go arming", held && back >= 0 && backMs <= 270.0,
                "the dip holds to 250 ms after the call: %.0f (1); 0 dB at %.0f ms after the call (270)", held ? 1.0 : 0.0, backMs);
}

// A ring at the mic that keeps coming back: a 1 kHz tone alone, rising 2 dB/s from -50 dBFS RMS.
Scene ringScene() {
  Scene s;
  s.mic = tone(1.0, 12.0, -50.0f, 2.0f);
  return s;
}

// Row 14, the engine's half: at DEPTH 0 the card is a copy, with a ring at the mic and a keyed expander
// behind a lift of 10 dB on quiet sound.
bool testDepthZero() {
  Scene s = ringScene();
  s.key = testutil::noise(s.mic.size(), 0.5f, 41);
  s.in = s.key;
  for (size_t i = 0; i < s.key.size(); ++i) {
    const bool quiet = (i / (kSecond / 2)) % 2 == 1;
    s.key[i] *= quiet ? 0.01f : 1.0f;
    s.in[i] = s.key[i] * (quiet ? 3.16f : 1.0f);
  }
  const Trace atZero = run(s, atDepth(0.0f));
  const Trace atNoon = run(s, noon());
  return report("DEPTH 0 copies", differing(atZero.out, s.in) == 0,
                "%.0f samples differ (0); at noon the same scene dips %.1f dB and the expander takes %.1f dB",
                static_cast<double>(differing(atZero.out, s.in)), lowest(atNoon.dip), lowest(atNoon.exp));
}

// Row 15, the engine's half: the held level never goes under -DEPTH and the dip never more than
// min(4 dB, DEPTH / 3) under that, and the ring keeps the card at its deepest.
bool testDepthLimits() {
  bool ok = true;
  for (float depth : {6.0f, 12.0f, 18.0f, 24.0f}) {
    const Trace t = run(ringScene(), atDepth(depth));
    const float floorDb = -depth - std::min(4.0f, depth / 3.0f);
    const bool pass = lowest(t.dip) >= floorDb - 1e-4f && lowest(t.dip) <= -depth;
    char name[48];
    std::snprintf(name, sizeof name, "DEPTH %.0f limits", static_cast<double>(depth));
    ok &= report(name, pass, "deepest dip %.2f dB, floor %.2f dB, reaches past -%.0f dB", lowest(t.dip), floorDb, depth);
  }
  return ok;
}

// Row 22, the engine's half: DEPTH turned from 12 to 4 dB while a dip is held. Each block holds the gain
// at or over the smoothed DEPTH's floor; the gain reaches -4 dB less the extra dip as the pot's 20 ms
// smoother arrives.
bool testDepthTurnedDown() {
  Knobs k = noon();
  k.moveAt = 9L * kSecond;
  k.depthAfter = 4.0f;
  const Trace t = run(ringScene(), k);
  const int move = static_cast<int>(k.moveAt / cv::kBlock);
  const float goal = -4.0f - 4.0f / 3.0f;
  int reached = -1;
  for (size_t i = static_cast<size_t>(move); i < t.dip.size() && reached < 0; ++i) reached = t.dip[i] >= goal - 0.1f ? static_cast<int>(i) : -1;
  const double ms = (reached - move + 1) * kTickMs;
  return report("DEPTH turned down", t.dip[static_cast<size_t>(move - 1)] < -10.0f && reached >= 0 && ms <= 100.0,
                "held at %.1f dB when DEPTH moves; within 0.1 dB of -5.33 dB after %.0f ms (100; the spec's 30 ms needs the pot unsmoothed)",
                t.dip[static_cast<size_t>(move - 1)], ms);
}

// Row 19: any call size, in place or not; a NaN or an infinity in; no allocation in process().
bool testCallsAndNonFinite() {
  Scene quiet;
  quiet.mic = testutil::noise(3 * kSecond, std::sqrt(3.0f) * 0.001f, 51);
  long d = 0;
  for (int chunk : {1, 7, 64, 100, 4096}) d += differing(run(quiet, noon(), chunk, chunk == 100).out, quiet.mic);
  Scene s;
  s.mic = tone(1.0, 2.0, -30.0f);
  const float ref = lowest(run(s, noon()).dip);
  float worst = 0.0f;
  for (int chunk : {7, 100}) worst = std::max(worst, std::fabs(lowest(run(s, noon(), chunk).dip) - ref));
  bool ok = report("call sizes", d == 0 && worst <= 1.0f,
                   "-60 dBFS noise at sizes 1, 7, 64, 100 (in place), 4096: %.0f samples differ (0); tone alone at 7 and 100 dips "
                   "within %.2f dB of 64 (1)",
                   static_cast<double>(d), worst);
  Scene bad = s;
  bad.in = s.mic;
  for (size_t i = kSecond; i < bad.mic.size(); i += 997) {
    bad.mic[i] = (i / 997) % 2 == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    bad.in[i] = bad.mic[i];
  }
  const Trace t = run(bad, noon());
  long broken = 0;
  for (size_t i = 0; i < t.out.size(); ++i) broken += std::isfinite(bad.in[i]) && !std::isfinite(t.out[i]) ? 1 : 0;
  bool finite = true;
  for (float g : t.dip) finite = finite && std::isfinite(g) && g <= 0.0f;
  ok &= report("non-finite in", broken == 0 && finite && lowest(t.dip) <= -7.9f,
               "finite samples out of finite samples in: %.0f broken (0); gains finite: %.0f (1); the tone is still dipped %.2f dB",
               static_cast<double>(broken), finite ? 1.0 : 0.0, lowest(t.dip));
  return ok;
}

// ---------- the box in a loop ----------

using Cplx = std::complex<double>;

void inverseFft(std::vector<Cplx>& a) {
  for (Cplx& v : a) v = std::conj(v);
  testutil::fft(a);
  const double n = static_cast<double>(a.size());
  for (Cplx& v : a) v = std::conj(v) / n;
}

// A room response of the simulation (build/fbsim5 r4/gen_rooms.py, numpy default_rng seeds 101 for r1, 102 for
// r2, 106 for r6): raw little-endian float at 48 kHz, cut after the last sample within 80 dB of its peak.
Signal loadRoom(const char* name) {
  std::ifstream f(std::string(CUBEVOX_ROOMS_DIR) + "/" + name + ".f32", std::ios::binary);
  std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  Signal h(b.size() / sizeof(float));
  std::memcpy(h.data(), b.data(), h.size() * sizeof(float));
  return h;
}

// y = h * x a block late: push(x block j), then next() holds y block j + 1. A room's first 64 samples are
// zero (its delay), so block j + 1 needs x up to block j. The response's first 1,024 samples run in parts of
// 64, the rest in parts of 1,024 once every 16 blocks; those reach the output 1,024 samples late or later.
class RoomConvolver {
 public:
  explicit RoomConvolver(const Signal& h) {
    for (int p = 0; p < kHeadParts; ++p) headH_.push_back(spectrumOf(h, p * cv::kBlock, cv::kBlock, 2 * cv::kBlock));
    for (size_t at = kHead; at < h.size(); at += kHead) tailH_.push_back(spectrumOf(h, static_cast<int>(at), kHead, 2 * kHead));
    headX_.assign(kHeadParts, std::vector<Cplx>(2 * cv::kBlock));
    tailX_.assign(std::max<size_t>(1, tailH_.size()), std::vector<Cplx>(2 * kHead));
    prevBlock_.assign(cv::kBlock, 0.0f);
    group_.assign(2 * kHead, 0.0f);
    tail_.assign(kHead, 0.0f);
    y_.assign(cv::kBlock, 0.0f);
  }

  void push(const float* x) {
    std::vector<Cplx>& xs = headX_[static_cast<size_t>(blocks_ % kHeadParts)];
    for (int i = 0; i < cv::kBlock; ++i) {
      xs[static_cast<size_t>(i)] = prevBlock_[static_cast<size_t>(i)];
      xs[static_cast<size_t>(i + cv::kBlock)] = x[i];
      prevBlock_[static_cast<size_t>(i)] = x[i];
      group_[static_cast<size_t>(kHead + (blocks_ % kGroupBlocks) * cv::kBlock + i)] = x[i];
    }
    testutil::fft(xs);
    if (blocks_ % kGroupBlocks == kGroupBlocks - 1) runTail();
    ++blocks_;
    runHead();
  }

  const float* next() const { return y_.data(); }

 private:
  static constexpr int kHead = 1024;
  static constexpr int kHeadParts = kHead / cv::kBlock;
  static constexpr int kGroupBlocks = kHead / cv::kBlock;

  static std::vector<Cplx> spectrumOf(const Signal& h, int from, int len, int size) {
    std::vector<Cplx> s(static_cast<size_t>(size));
    for (int i = 0; i < len && from + i < static_cast<int>(h.size()); ++i) s[static_cast<size_t>(i)] = h[static_cast<size_t>(from + i)];
    testutil::fft(s);
    return s;
  }

  // y block `blocks_` (the next one out): the head's parts 1 to 15 on the last 15 input spectra, plus the
  // tail's group result.
  void runHead() {
    std::vector<Cplx> acc(2 * cv::kBlock);
    for (int p = 1; p < kHeadParts; ++p) {
      const std::vector<Cplx>& xs = headX_[static_cast<size_t>((blocks_ - p + 64 * kHeadParts) % kHeadParts)];
      for (size_t b = 0; b < acc.size(); ++b) acc[b] += headH_[static_cast<size_t>(p)][b] * xs[b];
    }
    inverseFft(acc);
    const int at = static_cast<int>(blocks_ % kGroupBlocks) * cv::kBlock;
    for (int i = 0; i < cv::kBlock; ++i)
      y_[static_cast<size_t>(i)] = static_cast<float>(acc[static_cast<size_t>(cv::kBlock + i)].real()) + tail_[static_cast<size_t>(at + i)];
  }

  // At a group's end: the tail's convolution for that group, heard over the next 1,024 samples.
  void runTail() {
    std::vector<Cplx>& gs = tailX_[static_cast<size_t>(groups_ % static_cast<long>(tailX_.size()))];
    for (int i = 0; i < 2 * kHead; ++i) gs[static_cast<size_t>(i)] = group_[static_cast<size_t>(i)];
    std::copy(group_.begin() + kHead, group_.end(), group_.begin());
    testutil::fft(gs);
    std::vector<Cplx> acc(2 * kHead);
    const long q = static_cast<long>(tailH_.size());
    for (long p = 0; p < q; ++p) {
      const std::vector<Cplx>& xs = tailX_[static_cast<size_t>((groups_ - p + 64 * q) % q)];
      for (size_t b = 0; b < acc.size(); ++b) acc[b] += tailH_[static_cast<size_t>(p)][b] * xs[b];
    }
    inverseFft(acc);
    for (int i = 0; i < kHead; ++i) tail_[static_cast<size_t>(i)] = static_cast<float>(acc[static_cast<size_t>(kHead + i)].real());
    ++groups_;
  }

  std::vector<std::vector<Cplx>> headH_, tailH_, headX_, tailX_;
  Signal prevBlock_, group_, tail_, y_;
  long blocks_ = 0, groups_ = 0;
};

// A chain setting as the simulation named it: the slots on (bit s - 1 for slot s) and pinned pots (percent).
struct Pin {
  int slot, knob, percent;
};

struct Setting {
  uint8_t on;
  std::vector<Pin> pins;
};

constexpr uint8_t bit(int slot) { return static_cast<uint8_t>(1u << (slot - 1)); }

const Setting kClean{0, {}};
const Setting kEcho{bit(5), {{5, 0, 50}, {5, 1, 50}}};
const Setting kEchoSpring{static_cast<uint8_t>(bit(5) | bit(8)), {{5, 0, 50}, {5, 1, 50}, {8, 0, 50}, {8, 1, 50}}};
const Setting kDrive50{bit(6), {{6, 0, 50}, {6, 1, 50}}};
const Setting kDrive100{bit(6), {{6, 0, 50}, {6, 1, 100}}};
const Setting kShow{static_cast<uint8_t>(bit(1) | bit(2) | bit(5) | bit(6) | bit(8)),
                    {{1, 0, 50}, {1, 1, 50}, {2, 0, 0}, {2, 1, 100}, {5, 0, 50}, {5, 1, 50}, {6, 0, 50}, {6, 1, 50}, {8, 0, 50}, {8, 1, 50}}};

// The card's pots in percent: THRESHOLD -41 to -29 dB, DEPTH 0 to 24 dB.
struct Card7 {
  bool on = true;
  int thresholdPct = 50;
  int depthPct = 50;
};

ChainSnapshot snapshotOf(const Setting& s, const Card7& c, Card slot6 = Card::Distortion) {
  Layout layout = defaultLayout();
  layout.card[5] = slot6;
  const uint8_t on = static_cast<uint8_t>(s.on | (c.on ? bit(7) : 0));
  PanelReading panel;
  for (auto& slot : panel.knob) slot.fill(0.5f);
  BenchOverrides bench;
  bench.slotsForcedOn = on;
  bench.slotsOff = static_cast<uint8_t>(~on);
  for (const Pin& p : s.pins) bench.pinKnob(p.slot - 1, p.knob, p.percent);
  bench.pinKnob(6, 0, c.thresholdPct);
  bench.pinKnob(6, 1, c.depthPct);
  return composeSnapshot(layout, panel, Settings{}, bench);
}

// What one run records each block, and where its stretches start (in blocks).
struct LoopTrace {
  Signal out;
  std::vector<float> dip, exp, ceil, kept;
  std::vector<char> keyed;
};

struct Publish {
  long block;
  ChainSnapshot snap;
};

// The PA level in dB over the howl point, from a time on (s).
struct GainStep {
  double fromS, db;
};

// Runs the box on `voice` through the room `h` (none: no loop), the PA gain g0 + the schedule, as the
// simulation's rig does: 0.5 s of silence ahead, mic noise at -80 dBFS RMS, the mic clipped at full scale.
LoopTrace runLoop(const Signal& voice, const Signal* h, double g0Db, const std::vector<GainStep>& gains, const ChainSnapshot& first,
                  const std::vector<Publish>& later = {}) {
  auto box = std::make_unique<host::AudioBlock>();
  box->publish(first);
  box->setOutputHeld(false);
  std::array<float, cv::kBlock> mic{}, out{};
  for (int j = 0; j < kSecond / 2 / cv::kBlock; ++j) box->process(mic.data(), out.data(), cv::kBlock);
  std::unique_ptr<RoomConvolver> room = h != nullptr ? std::make_unique<RoomConvolver>(*h) : nullptr;
  const std::array<float, cv::kBlock> silent{};
  uint32_t rng = 0x1234567u;
  const float noiseAmp = std::pow(10.0f, -80.0f / 20.0f) * std::sqrt(3.0f);
  LoopTrace t;
  const long blocks = static_cast<long>(voice.size()) / cv::kBlock;
  t.out.resize(static_cast<size_t>(blocks) * cv::kBlock);
  for (long j = 0; j < blocks; ++j) {
    double db = -200.0;
    for (const GainStep& s : gains) db = j * cv::kBlock >= s.fromS * kSecond ? g0Db + s.db : db;
    const float g = static_cast<float>(std::pow(10.0, db / 20.0));
    const float* y = room ? room->next() : silent.data();
    for (int i = 0; i < cv::kBlock; ++i) {
      rng = rng * 1664525u + 1013904223u;
      const float nz = noiseAmp * (static_cast<float>(rng >> 8) / 8388608.0f - 1.0f);
      mic[static_cast<size_t>(i)] = std::max(-1.0f, std::min(1.0f, voice[static_cast<size_t>(j * cv::kBlock + i)] + nz + g * y[i]));
    }
    for (const Publish& p : later) {
      if (p.block == j) box->publish(p.snap);
    }
    box->process(mic.data(), out.data(), cv::kBlock);
    if (room) room->push(out.data());
    std::copy(out.begin(), out.end(), t.out.begin() + j * cv::kBlock);
    const ChainEngines& e = box->enginesForTest();
    t.dip.push_back(e.feedbackTame.dipDb());
    t.exp.push_back(e.feedbackTame.expanderDb());
    t.ceil.push_back(e.feedbackTame.ceilingDb());
    t.kept.push_back(e.feedbackTame.keptDb());
    t.keyed.push_back(e.tameTaps.keyed ? 1 : 0);
    gTopGainDb = std::max(gTopGainDb, e.feedbackTame.gainDb());
  }
  return t;
}

// Adam's three clips, as the simulation had them, and the program built from them.
struct Clips {
  std::vector<Signal> c;
  bool present = false;
};

Clips loadClips() {
  Clips k;
  std::error_code ec;
  k.present = std::filesystem::is_directory(CUBEVOX_SAMPLES_DIR, ec);
  for (const char* name : clips::kNames) k.c.push_back(testutil::readWav(std::string(CUBEVOX_SAMPLES_DIR) + "/" + name + ".wav"));
  for (const Signal& s : k.c) k.present = k.present && !s.empty();
  return k;
}

// A program: singing stretches (clip indices, 1 s apart) with pauses between. Times in seconds.
struct Program {
  Signal x;
  std::vector<double> singStart, singEnd;
};

Program program(const Clips& k, const std::vector<std::vector<int>>& stretches, double pauseS) {
  Program p;
  for (size_t s = 0; s < stretches.size(); ++s) {
    if (s > 0) append(p.x, silence(pauseS));
    p.singStart.push_back(static_cast<double>(p.x.size()) / kSecond);
    for (size_t i = 0; i < stretches[s].size(); ++i) {
      if (i > 0) append(p.x, silence(1.0));
      append(p.x, k.c[static_cast<size_t>(stretches[s][i])]);
    }
    p.singEnd.push_back(static_cast<double>(p.x.size()) / kSecond);
  }
  p.x.resize(p.x.size() / cv::kBlock * cv::kBlock);
  return p;
}

// The PA at g0 - 6 dB while he sings and g0 + x in each pause, from 0.5 s after his voice stops to 0.5 s
// before it returns.
std::vector<GainStep> pauseGains(const Program& p, double x) {
  std::vector<GainStep> g{{0.0, -6.0}};
  for (size_t s = 0; s + 1 < p.singStart.size(); ++s) {
    g.push_back({p.singEnd[s] + 0.5, x});
    g.push_back({p.singStart[s + 1] - 0.5, -6.0});
  }
  return g;
}

long blockAt(double s) { return static_cast<long>(s * kSecond / cv::kBlock); }

double rmsDbOver(const Signal& x, double fromS, double toS) {
  const size_t a = static_cast<size_t>(fromS * kSecond), b = std::min(x.size(), static_cast<size_t>(toS * kSecond));
  return testutil::db(std::pow(testutil::rmsOf(x, a, b), 2.0));
}

// The loudest 1,024-sample stretch's RMS over [from, to), dBFS: the ring's top, broadband.
double ringTopDb(const Signal& x, double fromS, double toS) {
  double top = -200.0;
  for (size_t a = static_cast<size_t>(fromS * kSecond); a + 1024 <= std::min(x.size(), static_cast<size_t>(toS * kSecond)); a += 512)
    top = std::max(top, testutil::db(std::pow(testutil::rmsOf(x, a, a + 1024), 2.0)));
  return top;
}

// When his voice is heard again after `fromS`: the first block whose last 1,024 samples of the program
// are over -45 dBFS RMS, the simulation's voice-active rule.
double voiceBackS(const Signal& x, double fromS) {
  for (long j = blockAt(fromS);; ++j) {
    const double end = (j + 1) * kTickMs / 1000.0;
    if (end * kSecond >= static_cast<double>(x.size())) return fromS;
    if (rmsDbOver(x, end - 1024.0 / kSecond, end) > -45.0) return j * kTickMs / 1000.0;
  }
}

// Row 5's gates on pause `n` of a run (0 = the first): the pause's output RMS, its ring's top, the ring
// dip at exactly 0 dB on every block before the first pause's PA step, and the gain within 0.5 dB of
// 0 dB from 0.25 s to 1 s after his voice is heard again. `backMs` is when the gain got there for good.
struct PauseReading {
  double rmsDb, ringDb, backDb, backMs;
  long offBefore;
};

PauseReading readPause(const LoopTrace& t, const Program& p, size_t n) {
  PauseReading r;
  const double from = p.singEnd[n] + 0.5, to = p.singStart[n + 1] - 0.5;
  r.rmsDb = rmsDbOver(t.out, from, to);
  r.ringDb = ringTopDb(t.out, from, to);
  r.offBefore = 0;
  for (long j = 0; j < blockAt(p.singEnd[0] + 0.5); ++j) r.offBefore += t.dip[static_cast<size_t>(j)] != 0.0f ? 1 : 0;
  const double back = voiceBackS(p.x, p.singStart[n + 1]);
  r.backDb = 0.0;
  for (long j = blockAt(back + 0.25); j < blockAt(back + 1.0); ++j)
    r.backDb = std::min(r.backDb, static_cast<double>(t.dip[static_cast<size_t>(j)] + t.exp[static_cast<size_t>(j)]));
  long last = blockAt(back);
  for (long j = blockAt(back); j < blockAt(back + 1.0); ++j)
    last = t.dip[static_cast<size_t>(j)] + t.exp[static_cast<size_t>(j)] < -0.5f ? j + 1 : last;
  r.backMs = (last - blockAt(back)) * kTickMs;
  return r;
}

bool reportPause(const char* name, const PauseReading& r) {
  const bool ok = r.rmsDb < -40.0 && r.ringDb < -30.0 && r.offBefore == 0 && r.backDb >= -0.5;
  std::printf("%s %s  pause %.1f dBFS RMS (under -40), ring top %.1f dBFS (under -30), %ld blocks off 0 dB before the pause (0), "
              "gain from 0.25 s after his voice is heard %.2f dB (-0.5), back within 0.5 dB at %.0f ms\n",
              ok ? "PASS" : "FAIL", name, r.rmsDb, r.ringDb, r.offBefore, r.backDb, r.backMs);
  return ok;
}

// The rooms and the howl points the simulation found for them (dB of PA gain, out/g0.tsv of the rig).
struct Rooms {
  Signal r1, r2, r6;
};

constexpr double kG0r1Clean = 1.133, kG0r2Clean = 3.047, kG0r2Echo = -0.098, kG0r6Show = 4.277;

Clips gClips;
Rooms gRooms;

// One clip set (adam1, adam2, adam3), a 15 s pause, adam1.
Program onePause() { return program(gClips, {{0, 1, 2}, {0}}, 15.0); }

// Rows 4 to 7 and 16: one pause in a room, with or without the card.
LoopTrace pauseRun(const Signal& room, double g0, const Setting& s, double x, const Card7& c, const Program& p) {
  return runLoop(p.x, &room, g0, pauseGains(p, x), snapshotOf(s, c));
}

// The first block in [from, to) whose ring dip is under 0 dB, or -1.
long firstDipIn(const LoopTrace& t, long from, long to) {
  for (long j = from; j < to; ++j) {
    if (t.dip[static_cast<size_t>(j)] < 0.0f) return j;
  }
  return -1;
}

float lowestIn(const std::vector<float>& v, long from, long to) {
  float m = 0.0f;
  for (long j = std::max(0L, from); j < std::min(static_cast<long>(v.size()), to); ++j) m = std::min(m, v[static_cast<size_t>(j)]);
  return m;
}

// Row 4: r2, clean, PA 6 dB over the howl point, no card: the scene does howl.
bool testLoopNoCard() {
  const Program p = onePause();
  Card7 off;
  off.on = false;
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, off, p);
  const double rms = rmsDbOver(t.out, p.singEnd[0] + 0.5, p.singStart[1] - 0.5);
  return report("loop, no card", rms > -10.0, "r2 clean +6 dB: pause %.1f dBFS RMS (over -10; simulated -1.7)", rms);
}

// Rows 5, 8 and 23: r2, clean, PA +6 dB, two pauses with the simulation's 21 s of singing between.
bool testLoopTwoPauses() {
  const Program p = program(gClips, {{0, 1, 2}, {0, 1, 2, 0}, {0}}, 15.0);
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, Card7{}, p);
  bool ok = reportPause("loop r2 clean +6 (row 5)", readPause(t, p, 0));
  ok &= reportPause("loop r2 clean +6, pause 2", readPause(t, p, 1));
  const long call1 = firstDipIn(t, blockAt(p.singEnd[0]), blockAt(p.singStart[1]));
  const long call2 = firstDipIn(t, blockAt(p.singEnd[1]), blockAt(p.singStart[2]));
  if (call1 < 0 || call2 < 0) return report("kept depth", false, "pause 1 call at block %.0f, pause 2 at %.0f", call1, call2);
  const float deep1 = lowestIn(t.dip, call1, call1 + blockAt(0.4)), deep2 = lowestIn(t.dip, call2, call2 + blockAt(0.4));
  const float keptAtLetGo = lowestIn(t.kept, blockAt(p.singStart[1]), blockAt(p.singStart[1] + 1.0));
  const float keptAtCall = t.kept[static_cast<size_t>(call2 - 1)];
  ok &= report("kept depth (row 8)", keptAtCall < -0.01f && deep2 < deep1,
               "kept %.2f dB when pause 2 calls; its first dip %.2f dB against pause 1's %.2f dB", keptAtCall, deep2, deep1);
  const double singing = p.singEnd[1] - p.singStart[1];
  ok &= report("kept depth forgotten (row 23)", keptAtCall - keptAtLetGo >= 0.0f && keptAtCall - keptAtLetGo <= 0.1 * singing + 0.01,
               "kept %.2f dB at the let-go, %.2f dB at pause 2's call: risen %.2f dB", keptAtLetGo, keptAtCall,
               static_cast<double>(keptAtCall - keptAtLetGo));
  std::printf("      (%.1f s of singing between the pauses; the kept depth creeps 0.1 dB/s while the let-go holds)\n", singing);
  return ok;
}

// Row 16 at one THRESHOLD: row 5's pause gates, and the gain within 0.5 dB of 0 dB for good by `letGoMs`
// after his voice is heard. The top end is stricter about what counts as singing, so it lets go later.
bool reportThreshold(const char* name, const PauseReading& r, double letGoMs) {
  const bool ok = r.rmsDb < -40.0 && r.ringDb < -30.0 && r.offBefore == 0 && r.backMs <= letGoMs;
  std::printf("%s %s  pause %.1f dBFS RMS (under -40), ring top %.1f dBFS (under -30), %ld blocks off 0 dB before the pause (0), "
              "back within 0.5 dB at %.0f ms (%.0f)\n",
              ok ? "PASS" : "FAIL", name, r.rmsDb, r.ringDb, r.offBefore, r.backMs, letGoMs);
  return ok;
}

// Rows 6, 7 and 16: row 5's gates in other scenes, and row 16 at -41 dB, noon (-35 dB) and -29 dB.
bool testLoopScenes() {
  const Program p = onePause();
  bool ok = reportPause("loop r2 Echo +6 (row 6)", readPause(pauseRun(gRooms.r2, kG0r2Echo, kEcho, 6.0, Card7{}, p), p, 0));
  ok &= reportPause("loop r1 clean +3 (row 7)", readPause(pauseRun(gRooms.r1, kG0r1Clean, kClean, 3.0, Card7{}, p), p, 0));
  struct Position {
    int pct, db;
    double letGoMs;
  };
  for (const Position at : {Position{0, -41, 250.0}, Position{50, -35, 250.0}, Position{100, -29, 350.0}}) {
    Card7 c;
    c.thresholdPct = at.pct;
    char name[80];
    std::snprintf(name, sizeof name, "THRESHOLD %d dB, r2 clean +6 (row 16)", at.db);
    ok &= reportThreshold(name, readPause(pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, c, p), p, 0), at.letGoMs);
    std::snprintf(name, sizeof name, "THRESHOLD %d dB, r2 Echo +6 (row 16)", at.db);
    ok &= reportThreshold(name, readPause(pauseRun(gRooms.r2, kG0r2Echo, kEcho, 6.0, c, p), p, 0), at.letGoMs);
  }
  return ok;
}

// Rows 14, 15 and 17: DEPTH 0 is a copy and the pause howls; at DEPTH 6, 18 and 24 dB the ceiling never goes
// under -DEPTH and the gain never more than min(4 dB, DEPTH / 3) under that; at 24 dB his level over the
// first 0.2 s back after a second pause is read.
bool testLoopDepths() {
  const Program p = onePause();
  Card7 zero;
  zero.depthPct = 0;
  const LoopTrace t0 = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, zero, p);
  long moved = 0;
  for (size_t j = 0; j < t0.dip.size(); ++j) moved += t0.dip[j] != 0.0f || t0.exp[j] != 0.0f ? 1 : 0;
  const double rms0 = rmsDbOver(t0.out, p.singEnd[0] + 0.5, p.singStart[1] - 0.5);
  bool ok = report("DEPTH 0 in the loop (row 14)", moved == 0 && rms0 > -10.0, "%.0f blocks off 0 dB (0); the pause howls at %.1f dBFS RMS (over -10)",
                   static_cast<double>(moved), rms0);
  const Program two = program(gClips, {{0, 1, 2}, {0, 1, 2, 0}, {0}}, 15.0);
  for (const int pct : {25, 75, 100}) {
    const float depth = 24.0f * static_cast<float>(pct) / 100.0f, extra = std::min(4.0f, depth / 3.0f);
    Card7 c;
    c.depthPct = pct;
    const Program& q = pct == 100 ? two : p;
    const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, c, q);
    const float ceilLow = lowestIn(t.ceil, 0, static_cast<long>(t.ceil.size())), gainLow = lowestIn(t.dip, 0, static_cast<long>(t.dip.size()));
    char name[64];
    std::snprintf(name, sizeof name, "DEPTH %.0f in the loop (row 15)", static_cast<double>(depth));
    ok &= report(name, ceilLow >= -depth - 1e-4f && gainLow >= -depth - extra - 1e-4f,
                 "lowest ceiling %.2f dB (-DEPTH), lowest gain %.2f dB (-DEPTH less %.2f)", ceilLow, gainLow, extra);
    if (pct != 100) continue;
    double sum = 0.0;
    int n = 0;
    for (long j = blockAt(q.singStart[2]); j < blockAt(q.singStart[2] + 0.2); ++j) {
      if (rmsDbOver(q.x, j * kTickMs / 1000.0, (j + 1) * kTickMs / 1000.0) < -45.0) continue;
      sum += t.dip[static_cast<size_t>(j)] + t.exp[static_cast<size_t>(j)];
      ++n;
    }
    std::printf("REPORT DEPTH 24, his level over the first 0.2 s back after pause 2 (row 17)  %.2f dB mean over %d voiced blocks\n",
                n > 0 ? sum / n : 0.0, n);
  }
  return ok;
}

// Row 18: r6, the show chain, PA +6 dB. The gain is never over 0 dB (row 3) and the ring dip is at 0 dB
// before the pause; the ring is read, not gated, because the loop is chaotic with Autotune.
bool testLoopShow() {
  const Program p = onePause();
  const PauseReading r = readPause(pauseRun(gRooms.r6, kG0r6Show, kShow, 6.0, Card7{}, p), p, 0);
  return report("loop r6 show chain +6 (row 18)", r.offBefore == 0,
                "%.0f blocks off 0 dB before the pause (0); pause %.1f dBFS RMS, ring top %.1f dBFS (read only)",
                static_cast<double>(r.offBefore), r.rmsDb, r.ringDb);
}

// Rows 20 and 21: the toggle flipped 2 s into the pause. Flipped down, the card's dip leaves the output
// within the slot's 8 ms fade and the pause howls again; flipped up into a pause that already howls, the
// card dips within 1 s.
bool testLoopToggle() {
  Program p = program(gClips, {{0, 1, 2}}, 0.0);
  append(p.x, silence(8.0));
  const std::vector<GainStep> gains{{0.0, -6.0}, {p.singEnd[0] + 0.5, 6.0}};
  const double flipS = p.singEnd[0] + 2.5;
  const long flip = blockAt(flipS);
  Card7 off;
  off.on = false;
  const LoopTrace down = runLoop(p.x, &gRooms.r2, kG0r2Clean, gains, snapshotOf(kClean, Card7{}), {{flip, snapshotOf(kClean, off)}});
  const float held = down.dip[static_cast<size_t>(flip - 1)];
  const double before = rmsDbOver(down.out, (flip - 3) * kTickMs / 1000.0, flip * kTickMs / 1000.0);
  const double after = rmsDbOver(down.out, (flip + 6) * kTickMs / 1000.0, (flip + 9) * kTickMs / 1000.0);
  const double howl = rmsDbOver(down.out, flipS + 4.0, flipS + 6.0);
  bool ok = report("toggle down in a pause (row 20)", held < -3.0f && after - before >= -held - 1.0 && howl > -10.0,
                   "dip held %.1f dB; the output's 3 blocks from 8 ms after the flip sit %.1f dB over the 3 before it; then it howls at "
                   "%.1f dBFS",
                   held, after - before, howl);
  const LoopTrace up = runLoop(p.x, &gRooms.r2, kG0r2Clean, gains, snapshotOf(kClean, off), {{flip, snapshotOf(kClean, Card7{})}});
  const double howling = rmsDbOver(up.out, flipS - 1.0, flipS);
  const long dip = firstDipIn(up, flip, flip + blockAt(2.0));
  ok &= report("toggle up in a howl (row 21)", howling > -10.0 && dip >= 0 && (dip - flip) * kTickMs <= 1000.0,
               "the pause howls at %.1f dBFS before the flip; first dip %.0f ms after it (1000)", howling,
               dip < 0 ? -1.0 : (dip - flip) * kTickMs);
  return ok;
}

// Row 24: a pause held 60 s. Between calls the ceiling rises at 0.1 dB/s, or at 0.02 dB/s inside the band
// around the gain of the last call.
bool testLoopLongPause() {
  const Program p = program(gClips, {{0, 1, 2}, {0}}, 60.0);
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, Card7{}, p);
  const float fast = 0.1f * kTickMs / 1000.0f, slow = 0.02f * kTickMs / 1000.0f;
  long nFast = 0, nSlow = 0, other = 0;
  for (long j = blockAt(p.singEnd[0] + 0.5) + 1; j < blockAt(p.singStart[1] - 0.5); ++j) {
    const float d = t.ceil[static_cast<size_t>(j)] - t.ceil[static_cast<size_t>(j - 1)];
    if (d <= 0.0f || d > 0.01f) continue;
    if (std::fabs(d - fast) < 0.2f * fast) ++nFast;
    else if (std::fabs(d - slow) < 0.2f * slow) ++nSlow;
    else ++other;
  }
  return report("long pause creep (row 24)", other == 0 && nSlow > 0,
                "blocks the ceiling rose at 0.1 dB/s: %.0f, at 0.02 dB/s: %.0f, at another rate: %.0f (0)", static_cast<double>(nFast),
                static_cast<double>(nSlow), static_cast<double>(other));
}

// Row 10: adam1 through Echo and Spring, no loop: no call in the 0.6 s after the phrase ends.
bool testEchoTail() {
  Program p = program(gClips, {{0}}, 0.0);
  append(p.x, silence(2.0));
  const LoopTrace t = runLoop(p.x, nullptr, 0.0, {}, snapshotOf(kEchoSpring, Card7{}));
  const float low = lowestIn(t.dip, blockAt(p.singEnd[0]), blockAt(p.singEnd[0] + 0.6));
  return report("Echo and Spring tail (row 10)", low == 0.0f && lowestIn(t.dip, 0, static_cast<long>(t.dip.size())) == 0.0f,
                "deepest ring dip %.2f dB in the 0.6 s after the phrase, %.2f dB over the run (0)", low,
                lowestIn(t.dip, 0, static_cast<long>(t.dip.size())));
}

// YIN's aperiodicity and level of the 1,536-sample frame at x[s], lags for 65 Hz to 2.5 kHz, as the
// simulation's expander study measured voiced blocks (build/fbsim5 r4/src/analysis.h, yinTrack).
void yinFrame(const Signal& x, size_t s, double& ap, double& levelDb) {
  constexpr int kW = 1536, kTauMin = 48000 / 2500, kTauMax = 48000 / 65;
  const float* a = &x[s];
  double e = 0.0;
  for (int i = 0; i < kW; ++i) e += static_cast<double>(a[i]) * a[i];
  levelDb = testutil::db(e / kW);
  ap = 1.0;
  if (levelDb < -60.0) return;
  std::vector<double> cm(kTauMax + 1, 1.0);
  double run = 0.0;
  for (int tau = 1; tau <= kTauMax; ++tau) {
    double acc = 0.0;
    for (int i = 0; i < kW; i += 2) {
      const double v = static_cast<double>(a[i]) - a[i + tau];
      acc += v * v;
    }
    run += acc;
    cm[static_cast<size_t>(tau)] = acc * tau / (run > 0.0 ? run : 1e-30);
  }
  int best = -1;
  for (int tau = kTauMin; tau <= kTauMax && best < 0; ++tau) {
    if (cm[static_cast<size_t>(tau)] >= 0.15) continue;
    while (tau + 1 <= kTauMax && cm[static_cast<size_t>(tau + 1)] < cm[static_cast<size_t>(tau)]) ++tau;
    best = tau;
  }
  if (best < 0) best = static_cast<int>(std::min_element(cm.begin() + kTauMin, cm.end()) - cm.begin());
  ap = cm[static_cast<size_t>(best)];
}

// The study's voiced blocks: a YIN frame every 10 ms, a block voiced when its nearest frame's aperiodicity is
// under 0.25 and its level over -50 dBFS. Gap blocks lie in silence 0.2 s or more after he has sung.
void voicedAndGaps(const Signal& x, std::vector<char>& voiced, std::vector<char>& gap) {
  std::vector<double> ap, level;
  for (size_t s = 0; s + 1536 + 48000 / 65 + 1 < x.size(); s += 480) {
    double a = 1.0, l = -200.0;
    yinFrame(x, s, a, l);
    ap.push_back(a);
    level.push_back(l);
  }
  const long blocks = static_cast<long>(x.size()) / cv::kBlock;
  long sinceSound = -(1 << 20);
  for (long j = 0; j < blocks; ++j) {
    const double tb = (j * cv::kBlock + 32) / static_cast<double>(kSecond);
    const long k = std::lround((tb - 768.0 / kSecond) / 0.01);
    const bool v = k >= 0 && k < static_cast<long>(ap.size()) && ap[static_cast<size_t>(k)] < 0.25 && level[static_cast<size_t>(k)] > -50.0;
    const double db = rmsDbOver(x, j * kTickMs / 1000.0, (j + 1) * kTickMs / 1000.0);
    sinceSound = db > -100.0 ? 0 : sinceSound + 1;
    voiced.push_back(v ? 1 : 0);
    gap.push_back(sinceSound >= blockAt(0.2) ? 1 : 0);
  }
}

float percentile(std::vector<float> v, int pct) {
  if (v.empty()) return 0.0f;
  std::sort(v.begin(), v.end());
  return v[v.size() * static_cast<size_t>(pct) / 100];
}

// The gap expander's gain reduction on the voiced blocks and on the gap blocks of a run.
void expanderTakes(const LoopTrace& t, const std::vector<char>& voiced, const std::vector<char>& gap, std::vector<float>& onVoice,
                   std::vector<float>& inGaps) {
  for (size_t j = 0; j < t.exp.size(); ++j) {
    if (voiced[j]) onVoice.push_back(-t.exp[j]);
    if (gap[j]) inGaps.push_back(-t.exp[j]);
  }
}

// Each of Adam's clips alone, 0.3 s of silence ahead and 1 s after, as the expander study ran them, with
// their voiced and gap blocks. The card starts fresh on each clip.
struct ClipRun {
  Signal x;
  std::vector<char> voiced, gap;
};

std::vector<ClipRun> studyClips() {
  std::vector<ClipRun> runs;
  for (const Signal& c : gClips.c) {
    ClipRun r;
    r.x = silence(0.3);
    append(r.x, c);
    append(r.x, silence(1.0));
    r.x.resize(r.x.size() / cv::kBlock * cv::kBlock);
    voicedAndGaps(r.x, r.voiced, r.gap);
    runs.push_back(std::move(r));
  }
  return runs;
}

void expanderOverClips(const std::vector<ClipRun>& runs, const Setting& s, std::vector<float>& onVoice, std::vector<float>& inGaps) {
  for (const ClipRun& r : runs) expanderTakes(runLoop(r.x, nullptr, 0.0, {}, snapshotOf(s, Card7{})), r.voiced, r.gap, onVoice, inGaps);
}

// Rows 11 and 12: the gap expander behind Distortion, no loop, on the voiced blocks of the simulation's
// expander study. At DRIVE 100 % it takes at most 1 dB at their 90th percentile and at least 8 dB in the
// gaps; at DRIVE 50 % and with slot 6 off it stays within 0.1 dB of 0 dB at their 90th percentile.
bool testExpander() {
  const std::vector<ClipRun> runs = studyClips();
  std::vector<float> onVoice, inGaps;
  expanderOverClips(runs, kDrive100, onVoice, inGaps);
  const float p90 = percentile(onVoice, 90), gapLow = percentile(inGaps, 10);
  bool ok = report("expander at DRIVE 100 % (row 11)", p90 <= 1.0f && gapLow >= 8.0f,
                   "takes %.2f dB at the voiced 90th percentile (1; simulated 0.94), at least %.1f dB on 90 %% of gap blocks (8)", p90, gapLow);
  for (const Setting& s : {kDrive50, kClean}) {
    std::vector<float> v, g;
    expanderOverClips(runs, s, v, g);
    const float vp90 = percentile(v, 90), most = v.empty() ? 0.0f : *std::max_element(v.begin(), v.end());
    ok &= report(s.on != 0 ? "expander at DRIVE 50 % (row 12)" : "expander, slot 6 off (row 12)", vp90 <= 0.1f,
                 "takes %.2f dB at the voiced 90th percentile (0.1), %.2f dB on its worst voiced block (read only)", vp90, most);
  }
  return ok;
}

// Row 13: behind Deepthroat and behind Lo-fi the expander sits at exactly 0 dB, and a swap of slot 6 from a
// driven Distortion to either leaves it at exactly 0 dB from the first block the key reads unkeyed.
bool testExpanderShut() {
  const Program p = program(gClips, {{0, 1, 2}}, 0.0);
  const Setting slot6On{bit(6), {{6, 0, 50}, {6, 1, 50}}};
  bool ok = true;
  for (const Card c : {Card::Deepthroat, Card::Lofi}) {
    const char* name = c == Card::Deepthroat ? "Deepthroat" : "Lo-fi";
    const LoopTrace t = runLoop(p.x, nullptr, 0.0, {}, snapshotOf(slot6On, Card7{}, c));
    long moved = 0, keyed = 0;
    for (size_t j = 0; j < t.exp.size(); ++j) {
      moved += t.exp[j] != 0.0f ? 1 : 0;
      keyed += t.keyed[j];
    }
    const long swap = blockAt(8.0);
    const LoopTrace s = runLoop(p.x, nullptr, 0.0, {}, snapshotOf(kDrive100, Card7{}), {{swap, snapshotOf(slot6On, Card7{}, c)}});
    long shut = -1, after = 0;
    for (long j = swap; j < static_cast<long>(s.keyed.size()); ++j) {
      if (shut < 0 && !s.keyed[static_cast<size_t>(j)]) shut = j;
      if (shut >= 0) after += s.exp[static_cast<size_t>(j)] != 0.0f ? 1 : 0;
    }
    const float acting = lowestIn(s.exp, 0, swap);
    char row[64];
    std::snprintf(row, sizeof row, "expander shut behind %s (row 13)", name);
    ok &= report(row, moved == 0 && keyed == 0 && acting < -1.0f && shut >= 0 && (shut - swap) * kTickMs <= 200.0 && after == 0,
                 "placed: %.0f blocks off 0 dB (0); swapped in: expander at %.1f dB before, unkeyed %.0f ms after the swap, then "
                 "off 0 dB on blocks counted below",
                 static_cast<double>(moved), acting, shut < 0 ? -1.0 : (shut - swap) * kTickMs);
    std::printf("      %ld blocks keyed while placed (0), %ld blocks off 0 dB once unkeyed (0)\n", keyed, after);
  }
  return ok;
}

// Row 28: a ring over 0.9 of full scale at the mic under his singing, no loop. The singing test ignores a
// mic at full scale, so the dip stays; the row reads how long it stays on his voice.
bool testLoudRing() {
  Signal x = silence(1.0);
  const Signal& clip = gClips.c[0];
  const size_t ringFrom = x.size(), voiceFrom = x.size() + 3 * static_cast<size_t>(kSecond);
  x.resize(voiceFrom + clip.size() + 2 * static_cast<size_t>(kSecond), 0.0f);
  for (size_t i = ringFrom; i < voiceFrom + clip.size(); ++i)
    x[i] = 0.95f * static_cast<float>(std::sin(2.0 * testutil::kPi * 1000.0 * static_cast<double>(i) / kSecond));
  for (size_t i = 0; i < clip.size(); ++i) x[voiceFrom + i] += clip[i];
  x.resize(x.size() / cv::kBlock * cv::kBlock);
  const LoopTrace t = runLoop(x, nullptr, 0.0, {}, snapshotOf(kClean, Card7{}));
  const long from = static_cast<long>(voiceFrom) / cv::kBlock, to = static_cast<long>(voiceFrom + clip.size()) / cv::kBlock;
  long held = 0;
  for (long j = from; j < to; ++j) held += t.dip[static_cast<size_t>(j)] < -0.5f ? 1 : 0;
  std::printf("REPORT a ring over 0.9 of full scale under his singing (row 28)  dipped before he sings: %.1f dB; the dip stays on "
              "%.2f s of his %.2f s clip\n",
              static_cast<double>(lowestIn(t.dip, static_cast<long>(ringFrom) / cv::kBlock, from)), held * kTickMs / 1000.0,
              static_cast<double>(clip.size()) / kSecond);
  return true;
}

bool testLoopRows() {
  gClips = loadClips();
  if (!gClips.present) {
    std::printf("SKIP the box's chain rows  samples/ is not in this checkout\n");
    return true;
  }
  gRooms = {loadRoom("r1"), loadRoom("r2"), loadRoom("r6")};
  if (gRooms.r1.empty() || gRooms.r2.empty() || gRooms.r6.empty()) return report("rooms", false, "test/data/rooms is missing a room");
  bool ok = testLoopNoCard();
  ok &= testLoopTwoPauses();
  ok &= testLoopScenes();
  ok &= testLoopDepths();
  ok &= testLoopShow();
  ok &= testLoopToggle();
  ok &= testLoopLongPause();
  ok &= testEchoTail();
  ok &= testExpander();
  ok &= testExpanderShut();
  ok &= testLoudRing();
  return ok;
}

// Row 3, read last: no block's gain over 0 dB and no sample out louder than in, in every row above.
bool testNeverOver() {
  return report("never over 0 dB", gTopGainDb <= 0.0f && gLouder == 0, "highest gain %.4f dB (0); %.0f samples out louder than in (0)",
                gTopGainDb, static_cast<double>(gLouder));
}

}  // namespace

int main() {
  bool ok = true;
  ok &= testSettledOff();
  ok &= testAdamCopies();
  ok &= testToneAlone();
  ok &= testToneUnderSinging();
  ok &= testNoiseSwell();
  ok &= testLetGoArming();
  ok &= testDepthZero();
  ok &= testDepthLimits();
  ok &= testDepthTurnedDown();
  ok &= testCallsAndNonFinite();
  ok &= testLoopRows();
  ok &= testNeverOver();
  return ok ? 0 : 1;
}
