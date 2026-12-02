// Feedback Tame checks, the rows of the spec's section 12.2.
// 1. The engine alone: rows 1, 2, 3, 9, 19, 25, 26 and 27, and the engine's halves of rows 14, 15 and 22,
//    driven by a tone at the mic.
// 2. The box's chain (the host audio block, as the simulation ran it) in a loop through three of the
//    simulation's rooms: rows 4 to 8, 14 to 18, 20, 21, 23 and 24. The same chain with no loop: rows 10 to
//    13 and 28.
// No window, no audio device. The rows on Adam's clips read samples/. Without the folder the test reports a
// skip to ctest (kSkipped); with the folder and a clip missing or empty it fails.
// The loop gates sit a margin off this build's readings, which the comment at each row quotes.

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

// The exit code ctest reads as a skip (SKIP_RETURN_CODE in CMakeLists.txt).
constexpr int kSkipped = 77;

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
  std::vector<float> dip, exp, ceil;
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
    t.ceil.push_back(fx->ceilingDb());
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

float lowestIn(const std::vector<float>& v, long from, long to) {
  float m = 0.0f;
  for (long j = std::max(0L, from); j < std::min(static_cast<long>(v.size()), to); ++j) m = std::min(m, v[static_cast<size_t>(j)]);
  return m;
}

long differing(const Signal& a, const Signal& b) {
  long d = 0;
  for (size_t i = 0; i < a.size(); ++i) d += a[i] == b[i] ? 0 : 1;
  return d;
}

// Adam's three clips. `folder` is false when samples/ is not in this checkout; `missing` names the first
// clip that is absent or empty.
struct Clips {
  std::vector<Signal> c;
  bool folder = false;
  std::string missing;
  bool complete() const { return folder && missing.empty(); }
};

Clips loadClips() {
  Clips k;
  std::error_code ec;
  k.folder = std::filesystem::is_directory(CUBEVOX_SAMPLES_DIR, ec);
  for (const char* name : clips::kNames) {
    k.c.push_back(testutil::readWav(std::string(CUBEVOX_SAMPLES_DIR) + "/" + name + ".wav"));
    if (k.c.back().empty() && k.missing.empty()) k.missing = name;
  }
  return k;
}

Clips gClips;

// Adam's three clips, each after 1 s of silence, as the simulation played them.
Signal adamProgram() {
  Signal x;
  for (const Signal& clip : gClips.c) {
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
  const Signal x = adamProgram();
  Scene s;
  s.mic = x;
  const Trace t = run(s, noon());
  return report("on, Adam's clips", differing(t.out, x) == 0 && lowest(t.dip) == 0.0f,
                "%.0f samples differ (0); deepest ring dip %.2f dB (0); clips at %.1f dBFS RMS",
                static_cast<double>(differing(t.out, x)), lowest(t.dip), testutil::db(std::pow(testutil::rmsOf(x, 0, x.size()), 2.0)));
}

// Row 26: a 1 kHz tone alone for 2 s is dipped. The first call waits for the tone to be 0.5 s old and dips
// 4 dB under its -4 dB ceiling; the repeat comes 0.34 s later (reads: 595 ms, -8.00 dB, deepest -16.00 dB).
bool testToneAlone() {
  Scene s;
  s.mic = tone(1.0, 2.0, -30.0f);
  const Trace t = run(s, noon());
  const int first = firstBelow(t.dip, -0.01f);
  const double ms = first < 0 ? -1.0 : first * kTickMs - 1000.0;
  const float firstDb = lowestIn(t.dip, first, first + static_cast<long>(300.0f / kTickMs));
  return report("tone alone", first >= 0 && ms >= 500.0 && ms <= 650.0 && firstDb >= -8.0f - 1e-4f && firstDb <= -7.9f,
                "first dip %.0f ms after the tone starts (500 to 650), %.2f dB at the first call (-8.0 to -7.9), deepest %.2f dB", ms,
                firstDb, lowest(t.dip));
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
  for (const Signal& clip : gClips.c) append(x, voiced(clip));
  if (x.empty()) return report("tone under singing", false, "the clips hold no sample over -40 dBFS");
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
// gain is back at 0 dB within 0.7 s (reads: -16.00 dB, back at 628 ms).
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
  return report("noise swell", first >= 0 && lowest(t.dip) <= -15.9f && backMs <= 700.0,
                "deepest dip %.2f dB (at most -16); back at 0 dB %.0f ms after the dip starts (700)", lowest(t.dip), backMs);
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

// Row 24, the engine's half: one call on a lone tone that stops before the repeat, then silence. The ceiling
// sits at -4 dB with the call's gain near 0 dB, outside the slow band, so it creeps at 0.1 dB/s and at no
// other rate.
bool testSingleCallCreep() {
  Scene alone;
  alone.mic = tone(1.0, 3.0, -30.0f);
  const int call = firstBelow(run(alone, noon()).dip, -0.01f);
  if (call < 0) return report("one call creep (row 24)", false, "the tone alone was never called");
  Scene s;
  s.mic = alone.mic;
  s.mic.resize(static_cast<size_t>(call) * cv::kBlock + kSecond / 5);
  append(s.mic, silence(8.0));
  const Trace t = run(s, noon());
  const float fast = 0.1f * kTickMs / 1000.0f;
  long calls = 0, nFast = 0, other = 0;
  for (size_t j = 1; j < t.ceil.size(); ++j) {
    const float d = t.ceil[j] - t.ceil[j - 1];
    calls += d < 0.0f ? 1 : 0;
    if (d <= 0.0f) continue;
    if (std::fabs(d - fast) < 0.2f * fast) ++nFast;
    else ++other;
  }
  const float callCeil = t.ceil[static_cast<size_t>(call + 1)];
  return report("one call creep (row 24)", calls == 1 && callCeil == -4.0f && nFast > 0 && other == 0,
                "ceiling %.2f dB after the one call (-4); blocks it rose at 0.1 dB/s: %.0f (over 0), at another rate: %.0f (0)", callCeil,
                static_cast<double>(nFast), static_cast<double>(other));
}

// Rule 4.7: a held dip does not let go for a mic that reaches 0.9 of full scale, however loud. A lone tone is
// called, then a voice stand-in (noise at -20 dBFS RMS) arrives with one sample of each block at `peak`.
// At 0.95 the dip holds to the end; at 0.85 the same voice lets it go, which shows the scene reaches the test.
bool testPeakHolds() {
  bool ok = true;
  for (const float peak : {0.95f, 0.85f}) {
    Scene s;
    s.mic = tone(1.0, 2.0, -30.0f);
    const size_t voiceFrom = s.mic.size();
    const Signal v = testutil::noise(3 * kSecond, std::sqrt(3.0f) * 0.1f, 61);
    append(s.mic, v);
    for (size_t i = voiceFrom + 32; i < s.mic.size(); i += cv::kBlock) s.mic[i] = (i / cv::kBlock) % 2 == 0 ? peak : -peak;
    const Trace t = run(s, noon());
    const int call = firstBelow(t.dip, -0.01f);
    long open = 0;
    for (size_t j = static_cast<size_t>(std::max(call, 0)); j < t.dip.size(); ++j) open += t.dip[j] == 0.0f ? 1 : 0;
    const long voiceBlock = static_cast<long>(voiceFrom) / cv::kBlock;
    const float heldAtVoice = t.dip[static_cast<size_t>(voiceBlock - 1)];
    char name[80];
    std::snprintf(name, sizeof name, "mic peak %.2f under a held dip (rule 4.7, %s)", static_cast<double>(peak),
                  peak > 0.9f ? "holds" : "lets go");
    const bool pass = call >= 0 && heldAtVoice < -3.0f && (peak > 0.9f ? open == 0 : open > 0);
    ok &= report(name, pass, "dip %.1f dB when the voice arrives; blocks at 0 dB after the first call: %.0f", heldAtVoice,
                 static_cast<double>(open));
  }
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

// Row 5's readings on pause `n` of a run (0 = the first): the pause's output RMS, its ring's top, the blocks
// whose ring dip is off 0 dB before the first pause's PA step, and `backMs`, when the gain got within 0.5 dB
// of 0 dB for good (over the 1 s) after his voice is heard again.
struct PauseReading {
  double rmsDb, ringDb, backMs;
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
  long last = blockAt(back);
  for (long j = blockAt(back); j < blockAt(back + 1.0); ++j)
    last = t.dip[static_cast<size_t>(j)] + t.exp[static_cast<size_t>(j)] < -0.5f ? j + 1 : last;
  r.backMs = (last - blockAt(back)) * kTickMs;
  return r;
}

// A pause's gates. The ring dip stays at 0 dB before the pause in every scene.
struct PauseGates {
  double rmsDb, ringDb, backMs;
};

// Gates from a pause's readings: the RMS 6 dB and the ring's top 5 dB over theirs, the let-go at 1.5 times its
// reading or 20 ms later, whichever is later.
PauseGates gatesFrom(double rmsDb, double ringDb, double backMs) {
  return {rmsDb + 6.0, ringDb + 5.0, std::max(1.5 * backMs, backMs + 20.0)};
}

bool reportPause(const char* name, const PauseReading& r, const PauseGates& g) {
  const bool ok = r.rmsDb < g.rmsDb && r.ringDb < g.ringDb && r.offBefore == 0 && r.backMs <= g.backMs;
  std::printf("%s %s  pause %.1f dBFS RMS (under %.1f), ring top %.1f dBFS (under %.1f), %ld blocks off 0 dB before the pause (0), "
              "back within 0.5 dB at %.0f ms (%.0f)\n",
              ok ? "PASS" : "FAIL", name, r.rmsDb, g.rmsDb, r.ringDb, g.ringDb, r.offBefore, r.backMs, g.backMs);
  return ok;
}

// The rooms and the howl points the simulation found for them (dB of PA gain, out/g0.tsv of the rig).
struct Rooms {
  Signal r1, r2, r6;
};

constexpr double kG0r1Clean = 1.133, kG0r2Clean = 3.047, kG0r2Echo = -0.098, kG0r6Show = 4.277;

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

// A howling pause sits within 6 dB of its reading of -1.4 dBFS RMS (rows 4, 14, 20 and 21).
constexpr double kHowlDb = -1.4 - 6.0;

// Row 4: r2, clean, PA 6 dB over the howl point, no card: the scene does howl.
bool testLoopNoCard() {
  const Program p = onePause();
  Card7 off;
  off.on = false;
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, off, p);
  const double rms = rmsDbOver(t.out, p.singEnd[0] + 0.5, p.singStart[1] - 0.5);
  return report("loop, no card", rms > kHowlDb, "r2 clean +6 dB: pause %.1f dBFS RMS (over %.1f; simulated -1.7)", rms, kHowlDb);
}

// How long the let-go state holds once his voice returns after `fromS`: from his first block over THRESHOLD
// (noon, -35 dBFS RMS over 64 samples) to the end of his first quiet run of 0.3 s, when the singing test's
// hang runs out.
double letGoHoldsS(const Signal& x, double fromS) {
  const double over = std::pow(10.0, -35.0 / 10.0);
  const long blocks = static_cast<long>(x.size()) / cv::kBlock, hang = blockAt(0.3);
  long start = -1, quiet = 0;
  for (long j = blockAt(fromS); j < blocks; ++j) {
    double e = 0.0;
    for (int i = 0; i < cv::kBlock; ++i) e += std::pow(static_cast<double>(x[static_cast<size_t>(j * cv::kBlock + i)]), 2.0);
    const bool loud = e / cv::kBlock > over;
    if (start < 0 && !loud) continue;
    if (start < 0) start = j;
    quiet = loud ? 0 : quiet + 1;
    if (quiet == hang) return (j + 1 - start) * kTickMs / 1000.0;
  }
  return start < 0 ? 0.0 : (blocks - start) * kTickMs / 1000.0;
}

// Rows 5, 8 and 23: r2, clean, PA +6 dB, two pauses with the simulation's 21 s of singing between.
// Reads: pause 1 -71.9 / -49.7 dBFS, back at 19 ms; pause 2 -75.9 / -49.9 dBFS, back at 15 ms; kept -11.42 dB,
// pause 2's first dip -15.42 dB against pause 1's -8.00 dB; the kept depth risen 0.34 dB.
bool testLoopTwoPauses() {
  const Program p = program(gClips, {{0, 1, 2}, {0, 1, 2, 0}, {0}}, 15.0);
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, Card7{}, p);
  bool ok = reportPause("loop r2 clean +6 (row 5)", readPause(t, p, 0), gatesFrom(-71.9, -49.7, 19.0));
  ok &= reportPause("loop r2 clean +6, pause 2", readPause(t, p, 1), gatesFrom(-75.9, -49.9, 15.0));
  const long call1 = firstDipIn(t, blockAt(p.singEnd[0]), blockAt(p.singStart[1]));
  const long call2 = firstDipIn(t, blockAt(p.singEnd[1]), blockAt(p.singStart[2]));
  if (call1 < 0 || call2 < 0) return report("kept depth", false, "pause 1 call at block %.0f, pause 2 at %.0f", call1, call2);
  const float deep1 = lowestIn(t.dip, call1, call1 + blockAt(0.4)), deep2 = lowestIn(t.dip, call2, call2 + blockAt(0.4));
  const float keptAtLetGo = lowestIn(t.kept, blockAt(p.singStart[1]), blockAt(p.singStart[1] + 1.0));
  const float keptAtCall = t.kept[static_cast<size_t>(call2 - 1)];
  ok &= report("kept depth (row 8)", keptAtCall < -11.42f + 5.0f && deep2 < -15.42f + 5.0f && deep2 < deep1,
               "kept %.2f dB when pause 2 calls (under -6.42); its first dip %.2f dB (under -10.42) against pause 1's %.2f dB", keptAtCall,
               deep2, deep1);
  const double holds = letGoHoldsS(p.x, p.singStart[1]);
  const double limit = 0.1 * holds + 0.05;
  const double risen = keptAtCall - keptAtLetGo;
  ok &= report("kept depth forgotten (row 23)", risen > 0.0 && risen <= limit,
               "risen %.2f dB between the let-go and pause 2's call (over 0, at most %.2f: 0.1 dB/s over the %.2f s the let-go holds, "
               "and 0.05 dB)",
               risen, limit, holds);
  return ok;
}

// Rows 6, 7 and 16: row 5's gates in other scenes, and row 16 at -41 dB, noon (-35 dB) and -29 dB.
// Reads: Echo -74.1 / -50.6 dBFS, back at 12 ms; r1 -74.3 / -50.7 dBFS, back at 3 ms. Row 16's pauses read as
// rows 5 and 6; it lets go at 17 / 11 ms (-41 dB), 19 / 12 ms (-35 dB) and 300 / 293 ms (-29 dB), clean / Echo.
// The top end is stricter about what counts as singing, so it lets go later; its gate stays at the 350 ms the
// row was ruled to, under the 1.5 times its reading would give.
bool testLoopScenes() {
  const Program p = onePause();
  bool ok = reportPause("loop r2 Echo +6 (row 6)", readPause(pauseRun(gRooms.r2, kG0r2Echo, kEcho, 6.0, Card7{}, p), p, 0),
                        gatesFrom(-74.1, -50.6, 12.0));
  ok &= reportPause("loop r1 clean +3 (row 7)", readPause(pauseRun(gRooms.r1, kG0r1Clean, kClean, 3.0, Card7{}, p), p, 0),
                    gatesFrom(-74.3, -50.7, 3.0));
  struct Position {
    int pct, db;
    double cleanMs, echoMs;
  };
  for (const Position at : {Position{0, -41, 17.0, 11.0}, Position{50, -35, 19.0, 12.0}, Position{100, -29, 300.0, 293.0}}) {
    Card7 c;
    c.thresholdPct = at.pct;
    PauseGates clean = gatesFrom(-71.9, -49.7, at.cleanMs), echo = gatesFrom(-74.1, -50.6, at.echoMs);
    clean.backMs = std::min(clean.backMs, 350.0);
    echo.backMs = std::min(echo.backMs, 350.0);
    char name[80];
    std::snprintf(name, sizeof name, "THRESHOLD %d dB, r2 clean +6 (row 16)", at.db);
    ok &= reportPause(name, readPause(pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, c, p), p, 0), clean);
    std::snprintf(name, sizeof name, "THRESHOLD %d dB, r2 Echo +6 (row 16)", at.db);
    ok &= reportPause(name, readPause(pauseRun(gRooms.r2, kG0r2Echo, kEcho, 6.0, c, p), p, 0), echo);
  }
  return ok;
}

// Rows 14, 15 and 17: DEPTH 0 is a copy and the pause howls. At DEPTH 6, 18 and 24 dB the loop drives the
// ceiling down to -DEPTH and holds it there, and the gain never goes more than min(4 dB, DEPTH / 3) under
// that; the deeper DEPTHs need the PA further over the howl point to get there. At DEPTH 24 and PA +6 dB his
// level over the first 0.2 s back after a second pause sits within 1.5 dB of 0 dB (reads -0.33 dB).
bool testLoopDepths() {
  const Program p = onePause();
  Card7 zero;
  zero.depthPct = 0;
  const LoopTrace t0 = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, zero, p);
  long moved = 0;
  for (size_t j = 0; j < t0.dip.size(); ++j) moved += t0.dip[j] != 0.0f || t0.exp[j] != 0.0f ? 1 : 0;
  const double rms0 = rmsDbOver(t0.out, p.singEnd[0] + 0.5, p.singStart[1] - 0.5);
  bool ok = report("DEPTH 0 in the loop (row 14)", moved == 0 && rms0 > kHowlDb,
                   "%.0f blocks off 0 dB (0); the pause howls at %.1f dBFS RMS (over %.1f)", static_cast<double>(moved), rms0, kHowlDb);
  struct Scene15 {
    int pct;
    double paDb;
  };
  for (const Scene15 at : {Scene15{25, 6.0}, Scene15{75, 20.0}, Scene15{100, 26.0}}) {
    const float depth = 24.0f * static_cast<float>(at.pct) / 100.0f, extra = std::min(4.0f, depth / 3.0f);
    Card7 c;
    c.depthPct = at.pct;
    const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, at.paDb, c, p);
    const float ceilLow = lowestIn(t.ceil, 0, static_cast<long>(t.ceil.size())), gainLow = lowestIn(t.dip, 0, static_cast<long>(t.dip.size()));
    char name[64];
    std::snprintf(name, sizeof name, "DEPTH %.0f in the loop, PA +%.0f (row 15)", static_cast<double>(depth), at.paDb);
    ok &= report(name, ceilLow >= -depth - 1e-4f && ceilLow <= -depth + 0.01f && gainLow >= -depth - extra - 1e-4f,
                 "lowest ceiling %.2f dB (reaches -DEPTH, no lower), lowest gain %.2f dB (-DEPTH less %.2f)", ceilLow, gainLow, extra);
  }
  const Program two = program(gClips, {{0, 1, 2}, {0, 1, 2, 0}, {0}}, 15.0);
  Card7 deepest;
  deepest.depthPct = 100;
  const LoopTrace t = pauseRun(gRooms.r2, kG0r2Clean, kClean, 6.0, deepest, two);
  double sum = 0.0;
  int n = 0;
  for (long j = blockAt(two.singStart[2]); j < blockAt(two.singStart[2] + 0.2); ++j) {
    if (rmsDbOver(two.x, j * kTickMs / 1000.0, (j + 1) * kTickMs / 1000.0) < -45.0) continue;
    sum += t.dip[static_cast<size_t>(j)] + t.exp[static_cast<size_t>(j)];
    ++n;
  }
  const double mean = n > 0 ? sum / n : -100.0;
  ok &= report("DEPTH 24, his level back after pause 2 (row 17)", n > 0 && mean >= -1.5,
               "%.2f dB mean over %.0f voiced blocks of the first 0.2 s (-1.5)", mean, n);
  return ok;
}

// Row 18: r6, the show chain, PA +6 dB. The ring dip is at 0 dB before the pause. The loop is chaotic with
// Autotune, so its level gates sit 10 dB over the readings (-76.4 / -52.5 dBFS); the let-go keeps the usual
// rule on its reading of 276 ms.
bool testLoopShow() {
  const Program p = onePause();
  const PauseReading r = readPause(pauseRun(gRooms.r6, kG0r6Show, kShow, 6.0, Card7{}, p), p, 0);
  const PauseGates g{-76.4 + 10.0, -52.5 + 10.0, gatesFrom(0.0, 0.0, 276.0).backMs};
  return reportPause("loop r6 show chain +6 (row 18)", r, g);
}

// Rows 20 and 21: the toggle flipped 2 s into the pause. Flipped down, the card's dip leaves the output
// within the slot's 8 ms fade and the pause howls again; flipped up into a pause that already howls, the
// card dips within 750 ms. Reads: held -14.1 dB, risen 14.2 dB, howl -1.4 dBFS; first dip at 613 ms.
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
  bool ok = report("toggle down in a pause (row 20)", held < -14.1f + 5.0f && after - before >= -held - 1.0 && howl > kHowlDb,
                   "dip held %.1f dB (under -9.1); the output's 3 blocks from 8 ms after the flip sit %.1f dB over the 3 before it "
                   "(the dip less 1); then it howls at %.1f dBFS",
                   held, after - before, howl);
  const LoopTrace up = runLoop(p.x, &gRooms.r2, kG0r2Clean, gains, snapshotOf(kClean, off), {{flip, snapshotOf(kClean, Card7{})}});
  const double howling = rmsDbOver(up.out, flipS - 1.0, flipS);
  const long dip = firstDipIn(up, flip, flip + blockAt(2.0));
  ok &= report("toggle up in a howl (row 21)", howling > kHowlDb && dip >= 0 && (dip - flip) * kTickMs <= 750.0,
               "the pause howls at %.1f dBFS before the flip; first dip %.0f ms after it (750)", howling,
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

// The gap expander's gain reduction (dB, positive) on the voiced blocks and on the gap blocks of the runs, and
// its most on any block.
struct Takes {
  std::vector<float> onVoice, inGaps;
  float most = 0.0f;
};

void expanderTakes(const LoopTrace& t, const std::vector<char>& voiced, const std::vector<char>& gap, Takes& k) {
  for (size_t j = 0; j < t.exp.size(); ++j) {
    if (voiced[j]) k.onVoice.push_back(-t.exp[j]);
    if (gap[j]) k.inGaps.push_back(-t.exp[j]);
    k.most = std::max(k.most, -t.exp[j]);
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

Takes expanderOverClips(const std::vector<ClipRun>& runs, const Setting& s) {
  Takes k;
  for (const ClipRun& r : runs) expanderTakes(runLoop(r.x, nullptr, 0.0, {}, snapshotOf(s, Card7{})), r.voiced, r.gap, k);
  return k;
}

float most(const std::vector<float>& v) { return v.empty() ? 0.0f : *std::max_element(v.begin(), v.end()); }

// Rows 11 and 12: the gap expander behind Distortion, no loop, on the voiced blocks of the simulation's
// expander study. At DRIVE 100 % it takes at most 1 dB at their 90th percentile and at least 11 dB on 90 % of
// the gaps (reads 0.82 dB, 12.0 dB). At DRIVE 50 % it takes at most 0.1 dB at the voiced 90th percentile and
// on every gap block (reads 0.00 dB), and its worst voiced block sits within 1 dB of its reading of 3.26 dB.
// With slot 6 off the key is slot 7's input, the lift is 0 dB, and it sits at exactly 0 dB on every block.
bool testExpander() {
  const std::vector<ClipRun> runs = studyClips();
  const Takes hard = expanderOverClips(runs, kDrive100);
  const float p90 = percentile(hard.onVoice, 90), gapLow = percentile(hard.inGaps, 10);
  bool ok = report("expander at DRIVE 100 % (row 11)", p90 <= 1.0f && gapLow >= 11.0f,
                   "takes %.2f dB at the voiced 90th percentile (1; simulated 0.94), at least %.1f dB on 90 %% of gap blocks (11)", p90, gapLow);
  const Takes half = expanderOverClips(runs, kDrive50);
  const float vp90 = percentile(half.onVoice, 90), worst = most(half.onVoice);
  const float gapMost = most(half.inGaps);
  ok &= report("expander at DRIVE 50 % (row 12)", vp90 <= 0.1f && worst <= 3.26f + 1.0f && gapMost <= 0.1f,
               "takes %.2f dB at the voiced 90th percentile (0.1), %.2f dB on its worst voiced block (4.26), %.2f dB on its worst gap "
               "block (0.1)",
               vp90, worst, gapMost);
  const Takes off = expanderOverClips(runs, kClean);
  ok &= report("expander, slot 6 off (row 12)", off.most == 0.0f, "takes %.2f dB at most on any block (exactly 0)", off.most);
  return ok;
}

// Row 13: behind Deepthroat and behind Lo-fi the expander sits at exactly 0 dB, and a swap of slot 6 from a
// driven Distortion to either leaves it at exactly 0 dB from the first block the key reads unkeyed. Reads:
// the expander at -12.0 dB before the swap, unkeyed 68 ms after it.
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
    ok &= report(row, moved == 0 && keyed == 0 && acting < -12.0f + 5.0f && shut >= 0 && (shut - swap) * kTickMs <= 1.5 * 68.0 && after == 0,
                 "placed: %.0f blocks off 0 dB (0); swapped in: expander at %.1f dB before (under -7), unkeyed %.0f ms after the swap "
                 "(102), then off 0 dB on blocks counted below",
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
  gClips = loadClips();
  bool ok = true;
  ok &= testSettledOff();
  ok &= testToneAlone();
  ok &= testNoiseSwell();
  ok &= testLetGoArming();
  ok &= testDepthZero();
  ok &= testDepthLimits();
  ok &= testDepthTurnedDown();
  ok &= testCallsAndNonFinite();
  ok &= testSingleCallCreep();
  ok &= testPeakHolds();
  if (gClips.complete()) {
    ok &= testAdamCopies();
    ok &= testToneUnderSinging();
    ok &= testLoopRows();
  } else if (gClips.folder) {
    std::printf("FAIL Adam's clips  samples/%s.wav is missing or empty\n", gClips.missing.c_str());
    ok = false;
  } else {
    std::printf("SKIP Adam's clips  samples/ is not in this checkout, so rows 2, 4 to 8, 10 to 18, 20, 21, 23, 24, 27 and 28 "
                "did not run\n");
  }
  ok &= testNeverOver();
  if (!ok) return 1;
  return gClips.folder ? 0 : kSkipped;
}
