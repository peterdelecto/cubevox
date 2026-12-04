#pragma once

// Feedback Tame, the slot 7 card that turns a ring down in a pause. The output is the input times one
// gain, the product of two parts, and neither part goes over 0 dB.
//
// The ring dip listens at the mic as the block entered the box. A frame detector tracks steady tones, and
// a tone that stands alone calls a dip. The faster call fires when the mic's level climbs on a straight
// line after a quiet stretch, and the detector must confirm a tone or the dip is undone. Singing at the
// mic, with the called tone notched out, lets the dip go, and the depth reached is kept for the next pause.
//
// The gap expander turns slot 7's input down in the gaps, keyed from slot 6's input, and opens its range
// only when the Distortion ahead lifts quiet sound 3 dB or more over loud sound.
//
// The frame's window, transform, power and peak scan share 11 blocks by weighted cost, and the tracks take a
// 12th, so no block carries much more than another.
// docs/specs/2026-12-01-feedback-tame-design.md holds the rules and their constants.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "engine/common.h"
#include "engine/dsp.h"
#include "engine/fastmath.h"
#include "engine/smooth.h"

namespace cv {

constexpr float kFeedbackTameThresholdMinDb = -41.0f;
constexpr float kFeedbackTameThresholdMaxDb = -29.0f;
constexpr float kFeedbackTameDepthMinDb = 0.0f;
constexpr float kFeedbackTameDepthMaxDb = 24.0f;

// Every constant of the spec's section 5. Levels are dBFS, times seconds, rates dB/s.
struct FeedbackTameTuning {
  // The detector (5.1).
  float bandLoHz = 90.0f;
  float bandHiHz = 11000.0f;
  float peakFloorDb = -70.0f;
  float neighbourDb = 10.0f;
  float trackCents = 35.0f;
  float trackMinHz = 1.0f;
  float trackMissFrames = 1.0f;
  float dropDb = 6.0f;
  float dropS = 0.3f;
  float trendS = 0.3f;

  // The call (5.2).
  float toneAgeS = 0.5f;
  float aloneDb = 10.0f;
  float aloneS = 0.5f;
  float aloneLookS = 2.0f;
  float aloneHarmonics = 5.0f;
  float minTrendDbS = -3.0f;
  float repeatS = 0.3f;

  // The dip (5.3). The deepest ceiling is DEPTH.
  float firstCeilDb = 4.0f;
  float extraDb = 4.0f;
  float stepDb = 2.0f;
  float attackDbS = 600.0f;
  float upDbS = 3.0f;
  float creepDbS = 0.1f;
  float creepSlowDbS = 0.02f;
  float creepBandDb = 2.0f;

  // Letting go (5.4). The singing line is THRESHOLD.
  float notchQ = 1.0f;
  float peakLimit = 0.9f;
  float armS = 0.25f;
  float hangS = 0.3f;
  float releaseDbS = 600.0f;

  // The faster call (5.5).
  float riseWinS = 0.032f;
  float riseMinDbS = 40.0f;
  float riseMaxDbS = 1500.0f;
  float riseResidDb = 0.75f;
  float riseLoDb = -50.0f;
  float riseHiDb = -25.0f;
  float riseQuietS = 0.6f;
  float riseQuietDb = -40.0f;
  float riseRecentS = 1.0f;
  float riseRepeatS = 0.06f;
  float riseConfirmS = 0.35f;
  float riseConfirmAgeS = 0.08f;
  float riseConfirmDb = -70.0f;
  float undoDbS = 30.0f;

  // The gap expander (5.6). Its range is DEPTH.
  float expReleaseS = 0.030f;
  float expLoudDb = -15.0f;
  float expQuietLoDb = -75.0f;
  float expQuietHiDb = -30.0f;
  float expRefCoef = 0.01f;
  float expThresholdDb = -30.0f;
  float expRatio = 4.0f;
  float expKneeDb = 6.0f;
  float expLiftMinDb = 3.0f;
  float expLiftSpanDb = 5.0f;
  float expOpenS = 0.001f;
  float expHoldS = 0.030f;
  float expCloseDbS = 200.0f;
};

struct FeedbackTameParams {
  bool on = true;
  float thresholdDb = -35.0f;
  float depthDb = 12.0f;
  FeedbackTameTuning tuning;
};

struct FeedbackTameTaps {
  const float* mic;  // n samples, the block as it entered the box; null, the detector hears silence
  float keyPeak;     // block peak of slot 6's input (linear)
  bool keyed;        // false: the gap expander stays shut and its references are cleared
};

namespace feedback_tame_detail {

constexpr int kDecimation = 2;
constexpr int kTaps = 31;
constexpr int kFrame = 2048;
constexpr int kHop = 1024;
constexpr int kPoints = kFrame / 2;
constexpr int kBins = kFrame / 2 + 1;
constexpr int kNeighbourLo = 3;
constexpr int kNeighbourHi = 12;
constexpr int kMaxPeaks = 8;
constexpr int kMaxTracks = 12;
constexpr int kHistory = 8;
constexpr int kTotalHistory = 64;
constexpr int kMaxFired = 16;
constexpr int kNotches = 3;
constexpr int kLevelRing = 32;
constexpr int kCountCap = 1 << 30;

constexpr float kFrameRate = static_cast<float>(kSampleRate) / kDecimation;
constexpr float kBinHz = kFrameRate / kFrame;
constexpr float kHopS = kHop / kFrameRate;
constexpr float kTickS = static_cast<float>(kBlock) / kSampleRate;
constexpr float kInvBlock = 1.0f / kBlock;

// 4 / (3 S^2), S the Hann window's sum (kFrame / 2): a sine's power over its three central bins.
constexpr float kPowerNorm = 4.0f / (3.0f * 1024.0f * 1024.0f);
constexpr float kAbsentDb = -200.0f;
constexpr float kPresentDb = -150.0f;
constexpr float kHeldDb = -0.01f;

// A listening sample past this, or a NaN, reads as silence.
constexpr float kInputLimit = 8.0f;

// Weights per item that size the frame's slices, in the ratio of their measured host times with a butterfly
// at 34 (the last pass has no twiddles). The peak scan's bins under kPeakSplitBin (5.9 kHz) hold a voice's
// harmonics and most of its candidates, so they weigh more; both weights are for a voiced frame.
constexpr int kWindowCost = 8;
constexpr int kButterflyCost = 34;
constexpr int kLastPassCost = 21;
constexpr int kSplitCost = 17;
constexpr int kPeakLowCost = 60;
constexpr int kPeakHighCost = 25;
constexpr int kPeakSplitBin = 500;
constexpr int kPasses = 5;
constexpr int kButterflies = kPoints / 4;
constexpr int kSplitItems = kPoints / 2 + 1;
constexpr int kNominalBinLo = 7;
constexpr int kNominalBinHi = 938;
constexpr int kFrameCost = kPoints * kWindowCost + (kPasses - 1) * kButterflies * kButterflyCost +
                           kButterflies * kLastPassCost + kSplitItems * kSplitCost +
                           (kPeakSplitBin - kNominalBinLo) * kPeakLowCost + (kNominalBinHi + 1 - kPeakSplitBin) * kPeakHighCost;

// The window, transform, power and peak scan share kWorkSlices blocks; the tracks take one more. Spreading
// the work keeps one block's share of it under the H7's cycle limit.
constexpr int kWorkSlices = 28;
constexpr int kSliceBudget = (kFrameCost + kWorkSlices - 1) / kWorkSlices;

// The H7's cycle limit set the answer delay, since 11 slices put one slice near 38,000 cycles, 6 % of a
// block. feedback_tame_test holds what the card does, not this constant.
constexpr int kAnswerBlocks = 29;
static_assert(kWorkSlices + 1 == kAnswerBlocks, "the answer lands kAnswerBlocks after the frame closes");
static_assert(kWorkSlices + 2 < kHop / (kBlock / kDecimation), "the frame's work ends before the next frame closes");

// reset() zeroes the decimator's phase and the frame count together, so with whole blocks a frame closes on a
// block's last decimated sample, and the first window slice at the next block's start sees no new samples.
static_assert(kFrame % (kBlock / kDecimation) == 0 && kHop % (kBlock / kDecimation) == 0,
              "a frame closes on a block's last decimated sample");
// The window reads the frame oldest first, and each later block's feed overwrites kBlock / kDecimation of the
// oldest samples. A window slice of at least that many samples stays ahead of the overwrite.
static_assert(kSliceBudget / kWindowCost >= kBlock / kDecimation / 2,
              "each window slice covers at least one block's new samples");

// Compile-time sine in double for the tables.
constexpr double kPiD = 3.14159265358979323846;

constexpr double sinNear(double x) {
  double term = x, sum = x;
  for (int k = 1; k < 14; ++k) {
    term *= -x * x / ((2.0 * k) * (2.0 * k + 1.0));
    sum += term;
  }
  return sum;
}

constexpr double sinC(double x) {
  const double turns = x / (2.0 * kPiD);
  const long long whole = static_cast<long long>(turns + (turns >= 0.0 ? 0.5 : -0.5));
  return sinNear(x - static_cast<double>(whole) * 2.0 * kPiD);
}

constexpr double cosC(double x) { return sinC(x + 0.5 * kPiD); }

// cos(2 pi i / kFrame) for i in [0, kFrame]. The sine is -cos at i + kFrame / 4.
constexpr std::array<float, kFrame + 1> makeCos() {
  std::array<float, kFrame + 1> t{};
  for (int i = 0; i <= kFrame; ++i) t[static_cast<size_t>(i)] = static_cast<float>(cosC(2.0 * kPiD * i / kFrame));
  return t;
}

// The base-4 digit reversal of a 10-bit index, the order the radix-4 passes leave their output in.
constexpr std::array<uint16_t, kPoints> makeReverse() {
  std::array<uint16_t, kPoints> t{};
  for (int i = 0; i < kPoints; ++i) {
    int r = 0, v = i;
    for (int d = 0; d < kPasses; ++d, v >>= 2) r = r * 4 + (v & 3);
    t[static_cast<size_t>(i)] = static_cast<uint16_t>(r);
  }
  return t;
}

// The decimator: a 31-tap Blackman-windowed sinc with its cutoff at 0.45 of the 24 kHz rate's half.
constexpr std::array<float, kTaps> makeDecimator() {
  double h[kTaps] = {};
  double sum = 0.0;
  const double fc = 0.45 / kDecimation;
  for (int i = 0; i < kTaps; ++i) {
    const double m = i - (kTaps - 1) / 2.0;
    const double sinc = m == 0.0 ? 2.0 * fc : sinC(2.0 * kPiD * fc * m) / (kPiD * m);
    const double turn = 2.0 * kPiD * i / (kTaps - 1);
    h[i] = sinc * (0.42 - 0.5 * cosC(turn) + 0.08 * cosC(2.0 * turn));
    sum += h[i];
  }
  std::array<float, kTaps> t{};
  for (int i = 0; i < kTaps; ++i) t[static_cast<size_t>(i)] = static_cast<float>(h[i] / sum);
  return t;
}

inline constexpr std::array<float, kFrame + 1> kCos = makeCos();
inline constexpr std::array<uint16_t, kPoints> kReverse = makeReverse();
inline constexpr std::array<float, kTaps> kDecimator = makeDecimator();

CV_INLINE float sane(float x) { return std::fabs(x) <= kInputLimit ? x : 0.0f; }

// 10 log10 of a power, floored at 1e-30.
CV_INLINE float powerDb(float p) { return 0.5f * dbFast(std::max(p, 1e-30f)); }

CV_INLINE float dbPower(float db) {
  const float a = dbToGainFast(db);
  return a * a;
}

// Window and pack complex values [from, to) of the frame that starts at ring[start]: the even samples are
// the real parts, the odd the imaginary.
inline void windowSlice(const float* ring, int start, float* z, int from, int to) {
  const float* c = kCos.data();
  for (int k = from; k < to; ++k) {
    const int i = 2 * k;
    z[i] = ring[(start + i) & (kFrame - 1)] * (0.5f - 0.5f * c[i]);
    z[i + 1] = ring[(start + i + 1) & (kFrame - 1)] * (0.5f - 0.5f * c[i + 1]);
  }
}

// x times W = cos t - i sin t, the forward twiddle at table index t.
CV_INLINE void twiddle(float& re, float& im, int t) {
  const float c = kCos[static_cast<size_t>(t)];
  const float s = -kCos[static_cast<size_t>(t + kFrame / 4)];
  const float r = re * c + im * s;
  im = im * c - re * s;
  re = r;
}

// Butterflies [from, to) of one radix-4 decimation-in-frequency pass over kPoints interleaved values.
inline void radix4Slice(float* z, int pass, int from, int to) {
  const int qShift = 8 - 2 * pass;
  const int q = 1 << qShift;
  const int step = 2 << (2 * pass);
  for (int b = from; b < to; ++b) {
    const int j = b & (q - 1);
    float* a = z + 2 * (((b >> qShift) << (qShift + 2)) + j);
    float* p1 = a + 2 * q;
    float* p2 = a + 4 * q;
    float* p3 = a + 6 * q;
    const float r0 = a[0] + p2[0], i0 = a[1] + p2[1], r1 = a[0] - p2[0], i1 = a[1] - p2[1];
    const float r2 = p1[0] + p3[0], i2 = p1[1] + p3[1], r3 = p1[0] - p3[0], i3 = p1[1] - p3[1];
    float yr1 = r1 + i3, yi1 = i1 - r3, yr2 = r0 - r2, yi2 = i0 - i2, yr3 = r1 - i3, yi3 = i1 + r3;
    if (j != 0) {
      twiddle(yr1, yi1, j * step);
      twiddle(yr2, yi2, 2 * j * step);
      twiddle(yr3, yi3, 3 * j * step);
    }
    a[0] = r0 + r2;
    a[1] = i0 + i2;
    p1[0] = yr1;
    p1[1] = yi1;
    p2[0] = yr2;
    p2[1] = yi2;
    p3[0] = yr3;
    p3[1] = yi3;
  }
}

// Pairs [from, to) of k and kPoints - k: joins the packed transform into the real frame's bins, in place
// at the digit-reversed slots, and writes their power. Slot 0 holds bin 0 and bin kPoints as one pair.
inline void splitSlice(float* z, float* pw, int from, int to) {
  for (int k = from; k < to; ++k) {
    if (k == 0) {
      const float x0 = z[0] + z[1], xn = z[0] - z[1];
      z[0] = x0;
      z[1] = xn;
      pw[0] = x0 * x0 * kPowerNorm;
      pw[kPoints] = xn * xn * kPowerNorm;
      continue;
    }
    float* zk = z + 2 * kReverse[static_cast<size_t>(k)];
    float* zm = z + 2 * kReverse[static_cast<size_t>(kPoints - k)];
    const float er = 0.5f * (zk[0] + zm[0]), ei = 0.5f * (zk[1] - zm[1]);
    float orr = 0.5f * (zk[1] + zm[1]), oi = -0.5f * (zk[0] - zm[0]);
    twiddle(orr, oi, k);
    zk[0] = er + orr;
    zk[1] = ei + oi;
    pw[k] = (zk[0] * zk[0] + zk[1] * zk[1]) * kPowerNorm;
    if (k == kPoints / 2) continue;
    zm[0] = er - orr;
    zm[1] = oi - ei;
    pw[kPoints - k] = (zm[0] * zm[0] + zm[1] * zm[1]) * kPowerNorm;
  }
}

// Values the tuning sets once, in frames, blocks and linear units.
struct Derived {
  int binLo = 7, binHi = 938, missFrames = 1, dropFrames = 7, trendFrames = 7, lookFrames = 46, harmonics = 5;
  float floorPower = 1e-7f, neighbourRatio = 10.0f, tolRatio = 0.0204f;
  int armTicks = 188, hangTicks = 225, riseWin = 24, riseQuietTicks = 450, riseRecentTicks = 750;
  int riseRepeatTicks = 45, riseConfirmTicks = 263, expHoldTicks = 23;
  float riseSxx = 1.0f, expRelease = 0.0435f, expOpen = 0.736f, expClose = 0.267f;
};

inline int ticksOf(float s) { return static_cast<int>(s / kTickS + 0.5f); }
inline int framesOf(float s) { return static_cast<int>(s / kHopS + 0.5f); }

inline Derived derive(const FeedbackTameTuning& t) {
  Derived d;
  d.binLo = std::max(kNeighbourLo, static_cast<int>(t.bandLoHz / kBinHz));
  d.binHi = std::min(kBins - kNeighbourHi - 2, static_cast<int>(t.bandHiHz / kBinHz));
  d.missFrames = std::clamp(static_cast<int>(t.trackMissFrames), 0, kHistory - 2);
  d.dropFrames = std::clamp(framesOf(t.dropS), 1, kHistory - 1);
  d.trendFrames = std::clamp(framesOf(t.trendS), 2, kHistory);
  d.lookFrames = std::clamp(static_cast<int>(t.aloneLookS / kHopS), 1, kTotalHistory - 1);
  d.harmonics = std::clamp(static_cast<int>(t.aloneHarmonics), 1, 8);
  d.floorPower = dbPower(t.peakFloorDb);
  d.neighbourRatio = dbPower(t.neighbourDb);
  d.tolRatio = exp2Fast(t.trackCents / 1200.0f) - 1.0f;
  d.armTicks = ticksOf(t.armS);
  d.hangTicks = ticksOf(t.hangS);
  d.riseWin = std::clamp(ticksOf(t.riseWinS), 4, kLevelRing - 1);
  d.riseQuietTicks = ticksOf(t.riseQuietS);
  d.riseRecentTicks = ticksOf(t.riseRecentS);
  d.riseRepeatTicks = ticksOf(t.riseRepeatS);
  d.riseConfirmTicks = ticksOf(t.riseConfirmS);
  const float mid = 0.5f * static_cast<float>(d.riseWin - 1);
  d.riseSxx = 0.0f;
  for (int b = 0; b < d.riseWin; ++b) d.riseSxx += (b - mid) * (b - mid) * kTickS * kTickS;
  d.expRelease = 1.0f - expf(-kTickS / t.expReleaseS);
  d.expOpen = 1.0f - expf(-kTickS / t.expOpenS);
  d.expHoldTicks = static_cast<int>(std::lround(t.expHoldS / kTickS));
  d.expClose = t.expCloseDbS * kTickS;
  return d;
}

// One tracked tone as a frame reports it.
struct Tone {
  float hz = 0.0f;
  float levelDb = kAbsentDb;
  float ageS = 0.0f;
  float trendDbS = 0.0f;
  float gapS = 0.0f;
  int id = 0;
  bool fresh = false;
};

// The frame detector: decimates the mic to 24 kHz, and every 1,024 samples there analyses the last 2,048
// in kWorkSlices slices, one a block, and tracks the peaks in one more.
class ToneDetector {
 public:
  void reset() {
    hist_.fill(0.0f);
    total_.fill(kAbsentDb);
    hpos_ = 0;
    phase_ = 0;
    wpos_ = 0;
    count_ = 0;
    need_ = kFrame;
    stage_ = kIdle;
    item_ = 0;
    frames_ = 0;
    nTracks_ = 0;
    nTones_ = 0;
    nextId_ = 1;
  }

  // Decimates m samples into the ring and notes a closed frame.
  void feed(const float* x, int m) {
    const float* h = kDecimator.data();
    for (int i = 0; i < m; ++i) {
      hist_[static_cast<size_t>(hpos_)] = x[i];
      hist_[static_cast<size_t>(hpos_ + kTaps)] = x[i];
      hpos_ = hpos_ + 1 == kTaps ? 0 : hpos_ + 1;
      if (++phase_ < kDecimation) continue;
      phase_ = 0;
      const float* w = hist_.data() + hpos_;
      float y = h[kTaps / 2] * w[kTaps / 2];
      for (int k = 0; k < kTaps / 2; ++k) y += h[k] * (w[k] + w[kTaps - 1 - k]);
      ring_[static_cast<size_t>(wpos_)] = y;
      wpos_ = (wpos_ + 1) & (kFrame - 1);
      if (++count_ == need_) close();
    }
  }

  // One slice of the open frame's analysis. True when the frame's tones are ready.
  bool work(const Derived& d) {
    if (stage_ == kIdle) return false;
    if (stage_ == kTracks) {
      placePeaks();
      matchTracks(d);
      listTones(d);
      ++frames_;
      stage_ = kIdle;
      return true;
    }
    workSlice(d);
    return false;
  }

  int toneCount() const { return nTones_; }
  const Tone& tone(int i) const { return tones_[static_cast<size_t>(i)]; }

  // The few tuning values the frame work reads directly.
  void setTuning(const FeedbackTameTuning& t) {
    trackMinHz_ = t.trackMinHz;
    dropDb_ = t.dropDb;
    aloneDb_ = t.aloneDb;
  }

 private:
  struct Peak {
    float power = 0.0f;
    int k = 0;
    float hz = 0.0f;
    float db = kAbsentDb;
  };

  struct Track {
    float meanHz = 0.0f;
    int count = 0;
    int start = 0;
    int last = 0;
    int gapRun = 0;
    int id = 0;
    std::array<float, kHistory> level{};
  };

  static constexpr int kIdle = 0;
  static constexpr int kWindow = 1;
  static constexpr int kSplit = kWindow + 1 + kPasses;
  static constexpr int kPeaksLow = kSplit + 1;
  static constexpr int kPeaksHigh = kPeaksLow + 1;
  static constexpr int kTracks = kPeaksHigh + 1;

  float* spectrum(int frame) { return spectra_[static_cast<size_t>(frame & 1)].data(); }
  const float* spectrum(int frame) const { return spectra_[static_cast<size_t>(frame & 1)].data(); }

  void close() {
    count_ = 0;
    need_ = kHop;
    start_ = wpos_;
    stage_ = kWindow;
    item_ = 0;
  }

  // The first bin of a peak stage's range and its count of bins.
  static int peakFrom(int stage, const Derived& d) { return stage == kPeaksLow ? d.binLo : std::max(d.binLo, kPeakSplitBin); }
  static int peakBins(int stage, const Derived& d) {
    const int to = stage == kPeaksLow ? std::min(kPeakSplitBin, d.binHi + 1) : d.binHi + 1;
    return std::max(0, to - peakFrom(stage, d));
  }

  static int itemsOf(int stage, const Derived& d) {
    if (stage == kWindow) return kPoints;
    if (stage == kSplit) return kSplitItems;
    if (stage == kPeaksLow || stage == kPeaksHigh) return peakBins(stage, d);
    return kButterflies;
  }

  static int costOf(int stage) {
    if (stage == kWindow) return kWindowCost;
    if (stage == kSplit) return kSplitCost;
    if (stage == kPeaksLow) return kPeakLowCost;
    if (stage == kPeaksHigh) return kPeakHighCost;
    return stage == kSplit - 1 ? kLastPassCost : kButterflyCost;
  }

  void runStage(float* z, int from, int to, const Derived& d) {
    if (stage_ == kWindow) windowSlice(ring_.data(), start_, z, from, to);
    else if (stage_ == kSplit) splitSlice(z, pw_.data(), from, to);
    else if (stage_ >= kPeaksLow) findPeaks(d, peakFrom(stage_, d) + from, peakFrom(stage_, d) + to);
    else radix4Slice(z, stage_ - kWindow - 1, from, to);
  }

  // Window, transform passes, power and peak scan, as much as one block's share of their cycles allows.
  void workSlice(const Derived& d) {
    float* z = spectrum(frames_);
    int budget = kSliceBudget;
    while (stage_ < kTracks) {
      const int items = itemsOf(stage_, d);
      if (item_ >= items) {
        ++stage_;
        item_ = 0;
        continue;
      }
      const int take = std::min(items - item_, budget / costOf(stage_));
      if (take <= 0) return;
      runStage(z, item_, item_ + take, d);
      item_ += take;
      budget -= take * costOf(stage_);
    }
  }

  // The bin stands neighbourRatio over the mean of the bins kNeighbourLo to kNeighbourHi away. Below the
  // spectrum's low edge only the upper side counts. The sum stops once it already fails the test.
  static bool overNeighbours(const float* pw, int k, float c, float ratio) {
    const int lower = std::max(0, std::min(kNeighbourHi, k - 1) - kNeighbourLo + 1);
    const float limit = c * static_cast<float>(kNeighbourHi - kNeighbourLo + 1 + lower) / ratio;
    float sum = 0.0f;
    for (int d = kNeighbourLo; d <= kNeighbourHi; ++d) {
      sum += pw[k + d];
      if (k - d >= 1) sum += pw[k - d];
      if (sum > limit) return false;
    }
    return true;
  }

  // Keeps the kMaxPeaks strongest, strongest first.
  void keepPeak(int k, float power) {
    int i = std::min(nPeaks_, kMaxPeaks - 1);
    if (nPeaks_ == kMaxPeaks && power <= peaks_[static_cast<size_t>(i)].power) return;
    for (; i > 0 && peaks_[static_cast<size_t>(i - 1)].power < power; --i) peaks_[static_cast<size_t>(i)] = peaks_[static_cast<size_t>(i - 1)];
    peaks_[static_cast<size_t>(i)] = Peak{power, k, 0.0f, kAbsentDb};
    nPeaks_ = std::min(nPeaks_ + 1, kMaxPeaks);
  }

  // The bin's frequency from its phase advance over one hop.
  float peakHz(int k) const {
    if (frames_ == 0) return static_cast<float>(k) * kBinHz;
    const size_t slot = 2u * kReverse[static_cast<size_t>(k)];
    const float* x = spectrum(frames_) + slot;
    const float* p = spectrum(frames_ + 1) + slot;
    const float re = x[0] * p[0] + x[1] * p[1], im = x[1] * p[0] - x[0] * p[1];
    float dev = std::atan2(im, re) - ((k & 1) != 0 ? kPi : 0.0f);
    if (dev < -kPi) dev += kTwoPi;
    return (static_cast<float>(k) + dev / kPi) * kBinHz;
  }

  // The peak scan over bins [from, to). The scan's first bin clears the kept peaks and the band's sum.
  void findPeaks(const Derived& d, int from, int to) {
    const float* pw = pw_.data();
    if (from == d.binLo) {
      nPeaks_ = 0;
      band_ = 0.0f;
    }
    band_ += bandSum(pw, from, to);
    // Local maxima over the floor, gathered without a branch, then the neighbour test on those alone.
    int n = 0;
    for (int k = from; k < to; ++k) {
      const float c = pw[k];
      candidates_[static_cast<size_t>(n)] = static_cast<int16_t>(k);
      n += (c > pw[k - 1]) & (c >= pw[k + 1]) & (pw[k - 1] + c + pw[k + 1] >= d.floorPower);
    }
    for (int i = 0; i < n; ++i) {
      const int k = candidates_[static_cast<size_t>(i)];
      if (overNeighbours(pw, k, pw[k], d.neighbourRatio)) keepPeak(k, pw[k - 1] + pw[k] + pw[k + 1]);
    }
  }

  // The power of bins [from, to) in four running sums.
  static float bandSum(const float* pw, int from, int to) {
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    int k = from;
    for (; k + 3 < to; k += 4) {
      s0 += pw[k];
      s1 += pw[k + 1];
      s2 += pw[k + 2];
      s3 += pw[k + 3];
    }
    for (; k < to; ++k) s0 += pw[k];
    return (s0 + s1) + (s2 + s3);
  }

  // The kept peaks' frequencies and levels.
  void placePeaks() {
    for (int i = 0; i < nPeaks_; ++i) {
      Peak& q = peaks_[static_cast<size_t>(i)];
      q.hz = peakHz(q.k);
      q.db = powerDb(q.power);
    }
  }

  void restart(Track& t, int f, float hz, float db) {
    t.meanHz = hz;
    t.count = 1;
    t.start = f;
    t.last = f;
    t.level.fill(kAbsentDb);
    t.level[static_cast<size_t>(f & (kHistory - 1))] = db;
    t.gapRun = 0;
  }

  int closestPeak(float meanHz, const bool* used, const Derived& d) const {
    const float tol = std::max(trackMinHz_, meanHz * d.tolRatio);
    int best = -1;
    float bestD = 1e9f;
    for (int i = 0; i < nPeaks_; ++i) {
      const float dist = std::fabs(peaks_[static_cast<size_t>(i)].hz - meanHz);
      if (!used[i] && dist <= tol && dist < bestD) {
        bestD = dist;
        best = i;
      }
    }
    return best;
  }

  // A matched peak extends the track. A level that falls dropDb under the track's recent peak restarts it.
  void follow(Track& t, const Peak& q, int f, const Derived& d) {
    ++t.count;
    t.meanHz += (q.hz - t.meanHz) / static_cast<float>(t.count);
    for (int g = t.last + 1; g < f; ++g) t.level[static_cast<size_t>(g & (kHistory - 1))] = kAbsentDb;
    t.level[static_cast<size_t>(f & (kHistory - 1))] = q.db;
    t.last = f;
    float top = kAbsentDb;
    for (int g = std::max(t.start, f - d.dropFrames); g < f; ++g) top = std::max(top, t.level[static_cast<size_t>(g & (kHistory - 1))]);
    if (q.db < top - dropDb_) restart(t, f, q.hz, q.db);
  }

  void sortTracks() {
    for (int i = 1; i < nTracks_; ++i) {
      const Track t = tracks_[static_cast<size_t>(i)];
      int j = i;
      for (; j > 0 && tracks_[static_cast<size_t>(j - 1)].start > t.start; --j) tracks_[static_cast<size_t>(j)] = tracks_[static_cast<size_t>(j - 1)];
      tracks_[static_cast<size_t>(j)] = t;
    }
  }

  void dropStale(int f, const Derived& d) {
    int keep = 0;
    for (int i = 0; i < nTracks_; ++i) {
      if (f - tracks_[static_cast<size_t>(i)].last > d.missFrames) continue;
      tracks_[static_cast<size_t>(keep++)] = tracks_[static_cast<size_t>(i)];
    }
    nTracks_ = keep;
  }

  // A new track, or the youngest track replaced when all are taken.
  void startTrack(const Peak& q, int f) {
    int at = nTracks_;
    if (nTracks_ == kMaxTracks) {
      at = 0;
      for (int i = 1; i < nTracks_; ++i) {
        if (tracks_[static_cast<size_t>(i)].start > tracks_[static_cast<size_t>(at)].start) at = i;
      }
      if (tracks_[static_cast<size_t>(at)].start >= f) return;
    } else {
      ++nTracks_;
    }
    Track& t = tracks_[static_cast<size_t>(at)];
    t.id = nextId_++;
    restart(t, f, q.hz, q.db);
  }

  // Oldest tracks take their nearest peak first.
  void matchTracks(const Derived& d) {
    const int f = frames_;
    bool used[kMaxPeaks] = {};
    sortTracks();
    for (int i = 0; i < nTracks_; ++i) {
      Track& t = tracks_[static_cast<size_t>(i)];
      const int best = closestPeak(t.meanHz, used, d);
      if (best < 0) continue;
      used[best] = true;
      follow(t, peaks_[static_cast<size_t>(best)], f, d);
    }
    dropStale(f, d);
    for (int i = 0; i < nPeaks_; ++i) {
      if (!used[i]) startTrack(peaks_[static_cast<size_t>(i)], f);
    }
  }

  // The band less this tone and its harmonics sits aloneDb under the band's recent peak.
  bool aloneNow(const Track& t, float levelDb, float recentMax, const Derived& d) const {
    float own = dbPower(levelDb);
    for (int h = 2; h <= d.harmonics; ++h) {
      const int kh = static_cast<int>(static_cast<float>(h) * t.meanHz / kBinHz + 0.5f);
      if (kh + 1 >= kBins) break;
      own += pw_[static_cast<size_t>(kh - 1)] + pw_[static_cast<size_t>(kh)] + pw_[static_cast<size_t>(kh + 1)];
    }
    const float rest = std::max(band_ - own, band_ * 1e-4f);
    return powerDb(rest) < recentMax - aloneDb_;
  }

  // Least-squares slope of the track's level over the trend window, dB/s.
  float trend(const Track& t, int f, const Derived& d) const {
    float sx = 0.0f, sy = 0.0f, sxx = 0.0f, sxy = 0.0f;
    int m = 0;
    for (int g = std::max(t.start, f - d.trendFrames + 1); g <= f; ++g) {
      const float v = t.level[static_cast<size_t>(g & (kHistory - 1))];
      if (v < kPresentDb) continue;
      const float x = static_cast<float>(g - f) * kHopS;
      sx += x;
      sy += v;
      sxx += x * x;
      sxy += x * v;
      ++m;
    }
    if (m < 2) return 0.0f;
    const float mf = static_cast<float>(m);
    return (mf * sxy - sx * sy) / std::max(1e-12f, mf * sxx - sx * sx);
  }

  void listTones(const Derived& d) {
    const int f = frames_;
    float recentMax = kAbsentDb;
    for (int g = 1; g <= d.lookFrames; ++g) recentMax = std::max(recentMax, total_[static_cast<size_t>((f - g + 4 * kTotalHistory) & (kTotalHistory - 1))]);
    total_[static_cast<size_t>(f & (kTotalHistory - 1))] = powerDb(band_);
    nTones_ = nTracks_;
    for (int i = 0; i < nTracks_; ++i) {
      Track& t = tracks_[static_cast<size_t>(i)];
      Tone& o = tones_[static_cast<size_t>(i)];
      o.hz = t.meanHz;
      o.levelDb = t.level[static_cast<size_t>(t.last & (kHistory - 1))];
      o.ageS = static_cast<float>(t.last - t.start) * kHopS;
      o.id = t.id;
      o.fresh = t.last == f;
      if (o.fresh) t.gapRun = aloneNow(t, o.levelDb, recentMax, d) ? t.gapRun + 1 : 0;
      o.gapS = static_cast<float>(t.gapRun) * kHopS;
      o.trendDbS = trend(t, f, d);
    }
  }

  std::array<float, 2 * kTaps> hist_{};
  std::array<float, kFrame> ring_{};
  std::array<std::array<float, kFrame>, 2> spectra_{};
  std::array<float, kBins> pw_{};
  std::array<Peak, kMaxPeaks> peaks_{};
  std::array<int16_t, kBins / 2 + 2> candidates_{};  // no two neighbouring bins are both local maxima
  std::array<Track, kMaxTracks> tracks_{};
  std::array<Tone, kMaxTracks> tones_{};
  std::array<float, kTotalHistory> total_{};
  int hpos_ = 0, phase_ = 0, wpos_ = 0, count_ = 0, need_ = kFrame, start_ = 0;
  int stage_ = kIdle, item_ = 0, frames_ = 0;
  int nPeaks_ = 0, nTracks_ = 0, nTones_ = 0;
  int nextId_ = 1;
  float band_ = 0.0f;
  float trackMinHz_ = 1.0f, dropDb_ = 6.0f, aloneDb_ = 10.0f;
};

// The dip's limits at the smoothed DEPTH.
struct DipLimits {
  float maxDb = 12.0f;
  float firstDb = 4.0f;
  float extraDb = 4.0f;
  float stepDb = 2.0f;
};

inline DipLimits limitsAt(float depthDb, const FeedbackTameTuning& t) {
  return {depthDb, std::min(t.firstCeilDb, depthDb), std::min(t.extraDb, depthDb / 3.0f), t.stepDb};
}

// The ring dip: the calls, the dip and its ceiling, the let-go and the kept depth.
class RingDip {
 public:
  void reset() {
    gain_ = 0.0f;
    ceil_ = 0.0f;
    target_ = 0.0f;
    edge_ = 1.0f;
    saved_ = 0.0f;
    dipping_ = false;
    fastUp_ = false;
    singing_ = false;
    riseOpen_ = false;
    hang_ = 0;
    sinceCall_ = kCountCap;
    sinceRise_ = kCountCap;
    nFired_ = 0;
    nNotches_ = 0;
    energies_.fill(0.0f);
    ticks_ = 0;
    pos_ = 0;
    quietRun_ = 0;
  }

  float gainDb() const { return gain_; }
  float ceilingDb() const { return ceil_; }
  float keptDb() const { return saved_; }

  // The mic's energy over m samples through the notches on the called tone, or 0 with no notch aimed.
  float notchedEnergy(const float* x, int m) {
    if (nNotches_ == 0) return 0.0f;
    float e = 0.0f;
    for (int i = 0; i < m; ++i) {
      float y = x[i];
      for (int k = 0; k < nNotches_; ++k) y = notches_[static_cast<size_t>(k)].filter.run(y);
      e += y * y;
    }
    return e;
  }

  bool notching() const { return nNotches_ > 0; }

  // The singing test, once a block, ahead of every call.
  void hear(float meanSquare, float peak, float thresholdPower, const FeedbackTameTuning& t, const Derived& d) {
    sinceCall_ = std::min(sinceCall_ + 1, kCountCap);
    sinceRise_ = std::min(sinceRise_ + 1, kCountCap);
    const bool loud = meanSquare > thresholdPower && peak < t.peakLimit;
    const bool held = gain_ < kHeldDb || ceil_ < kHeldDb;
    if (loud && (singing_ || (held && !riseOpen_ && sinceCall_ >= d.armTicks))) {
      if (!singing_) singingStarts();
      singing_ = true;
      hang_ = d.hangTicks;
    } else if (singing_ && --hang_ <= 0) {
      singing_ = false;
    }
  }

  // The faster call, once a block, on the mic's energy over the block.
  void rise(float energy, const DipLimits& lim, const FeedbackTameTuning& t, const Derived& d) {
    pushLevel(energy, t, d);
    if (singing_ || ticks_ < d.riseWin + d.riseQuietTicks + 8 || sinceRise_ < d.riseRepeatTicks) return;
    const float now = level(0);
    if (!(now >= t.riseLoDb && now <= t.riseHiDb) || !onLine(t, d)) return;
    if (quietRun_ < d.riseQuietTicks && sinceRise_ > d.riseRecentTicks) return;
    if (!riseOpen_) {
      riseCeil_ = ceil_;
      riseEdge_ = edge_;
    }
    dip(lim);
    sinceRise_ = 0;
    riseOpen_ = true;
  }

  // A frame's tones: the faster call's confirmation, then the calls.
  void frame(const ToneDetector& det, const DipLimits& lim, const FeedbackTameTuning& t, const Derived& d) {
    if (riseOpen_) confirmRise(det, t, d);
    for (int i = 0; i < det.toneCount(); ++i) {
      const Tone& o = det.tone(i);
      if (!o.fresh || singing_) continue;
      if (o.ageS < t.toneAgeS || o.gapS < t.aloneS || o.trendDbS < t.minTrendDbS) continue;
      if (!markFired(o, t)) continue;
      dip(lim);
      aimNotches(o.hz, t);
    }
    forgetGone(det);
  }

  // The gain's step for the block. Turning DEPTH down raises a held dip with it.
  void advance(const DipLimits& lim, const FeedbackTameTuning& t) {
    if (singing_) {
      gain_ = std::min(0.0f, gain_ + t.releaseDbS * kTickS);
      saved_ = std::min(0.0f, saved_ + t.creepDbS * kTickS);
    } else if (dipping_) {
      gain_ = std::max(target_, gain_ - t.attackDbS * kTickS);
      if (gain_ <= target_) dipping_ = false;
    } else if (gain_ < ceil_) {
      gain_ = std::min(ceil_, gain_ + (fastUp_ ? t.undoDbS : t.upDbS) * kTickS);
    } else {
      fastUp_ = false;
      ceil_ = std::min(0.0f, ceil_ + creepRate(t) * kTickS);
      gain_ = ceil_;
    }
    const float floorDb = -lim.maxDb - lim.extraDb;
    ceil_ = std::max(ceil_, -lim.maxDb);
    target_ = std::max(target_, floorDb);
    gain_ = std::max(gain_, floorDb);
  }

 private:
  struct Notch {
    float hz = 0.0f;
    Biquad filter;
  };

  struct Fired {
    int id = 0;
    float ageS = 0.0f;
  };

  float level(int back) const { return levels_[static_cast<size_t>((pos_ - back + kLevelRing) & (kLevelRing - 1))]; }

  // The mic's RMS over the last 8 blocks, in dB, and the run of quiet blocks ahead of the fit window.
  void pushLevel(float energy, const FeedbackTameTuning& t, const Derived& d) {
    energies_[static_cast<size_t>(pos_ & 7)] = energy;
    float sum = 0.0f;
    for (float e : energies_) sum += e;
    pos_ = (pos_ + 1) & (kLevelRing - 1);
    levels_[static_cast<size_t>(pos_)] = powerDb(sum * (1.0f / (8 * kBlock)) + 1e-30f);
    ticks_ = std::min(ticks_ + 1, kCountCap);
    if (ticks_ <= d.riseWin) return;
    quietRun_ = level(d.riseWin) <= t.riseQuietDb ? std::min(quietRun_ + 1, kCountCap) : 0;
  }

  // The level over the fit window lies on a line of the right slope.
  bool onLine(const FeedbackTameTuning& t, const Derived& d) const {
    const int n = d.riseWin;
    const float mid = 0.5f * static_cast<float>(n - 1);
    float sy = 0.0f, sxy = 0.0f;
    for (int b = 0; b < n; ++b) {
      const float y = level(b);
      sy += y;
      sxy += (mid - static_cast<float>(b)) * kTickS * y;
    }
    const float slope = sxy / d.riseSxx, mean = sy / static_cast<float>(n);
    if (!(slope >= t.riseMinDbS && slope <= t.riseMaxDbS)) return false;
    float r2 = 0.0f;
    for (int b = 0; b < n; ++b) {
      const float e = level(b) - (mean + slope * (mid - static_cast<float>(b)) * kTickS);
      r2 += e * e;
    }
    return r2 <= t.riseResidDb * t.riseResidDb * static_cast<float>(n);
  }

  // The confirmation: a fresh tone old enough whose own alone test has held. Otherwise, once the time is
  // up, the faster call's dip is undone.
  void confirmRise(const ToneDetector& det, const FeedbackTameTuning& t, const Derived& d) {
    float best = kAbsentDb, hz = 0.0f;
    for (int i = 0; i < det.toneCount(); ++i) {
      const Tone& o = det.tone(i);
      if (o.fresh && o.ageS >= t.riseConfirmAgeS && o.gapS > 0.0f && o.levelDb > best) {
        best = o.levelDb;
        hz = o.hz;
      }
    }
    if (best > t.riseConfirmDb) {
      riseOpen_ = false;
      aimNotches(hz, t);
      return;
    }
    if (sinceRise_ < d.riseConfirmTicks) return;
    riseOpen_ = false;
    ceil_ = std::max(ceil_, riseCeil_);
    edge_ = riseEdge_;
    dipping_ = false;
    fastUp_ = true;
  }

  // A call's dip. The first call of a pause goes to the depth the last pause reached.
  void dip(const DipLimits& lim) {
    edge_ = std::min(gain_, -0.001f);
    if (saved_ < kHeldDb && ceil_ >= kHeldDb) {
      ceil_ = std::max(-lim.maxDb, saved_);
      saved_ = 0.0f;
    } else {
      ceil_ = ceil_ >= kHeldDb ? -lim.firstDb : std::max(-lim.maxDb, std::min(ceil_, gain_) - lim.stepDb);
    }
    target_ = std::min(gain_, std::max(-lim.maxDb - lim.extraDb, ceil_ - lim.extraDb));
    dipping_ = true;
    fastUp_ = false;
  }

  // The ceiling creeps up, slower near the gain of the last call; past 1 dB over it the call is forgotten.
  float creepRate(const FeedbackTameTuning& t) {
    if (edge_ < 0.5f && ceil_ > edge_ + 1.0f) edge_ = 1.0f;
    const bool near = edge_ < 0.5f && ceil_ >= edge_ - t.creepBandDb;
    return near ? t.creepSlowDbS : t.creepDbS;
  }

  // Singing is back: the dip goes and the pause's calls are forgotten.
  void singingStarts() {
    saved_ = std::min(saved_, ceil_);
    ceil_ = 0.0f;
    dipping_ = false;
    fastUp_ = false;
    edge_ = 1.0f;
    nFired_ = 0;
    nNotches_ = 0;
    riseOpen_ = false;
  }

  // The singing test's notches move to the called tone, 2x and 3x, below 20 kHz.
  void aimNotches(float hz, const FeedbackTameTuning& t) {
    sinceCall_ = 0;
    int n = 0;
    for (int h = 1; h <= kNotches && static_cast<float>(h) * hz < 20000.0f; ++h, ++n) {
      Notch& v = notches_[static_cast<size_t>(n)];
      const float f = static_cast<float>(h) * hz;
      const RbjCorner c = rbjCorner(f);
      const float a0 = 1.0f + rbjAlpha(c.sw, t.notchQ);
      v.filter.b0 = 1.0f / a0;
      v.filter.b1 = -2.0f * c.cw / a0;
      v.filter.b2 = v.filter.b0;
      v.filter.a1 = v.filter.b1;
      v.filter.a2 = (1.0f - rbjAlpha(c.sw, t.notchQ)) / a0;
      if (std::fabs(v.hz / f - 1.0f) > 0.03f) v.filter.clear();
      v.hz = f;
    }
    nNotches_ = n;
  }

  // False when the tone was called less than repeatS of its age ago.
  bool markFired(const Tone& o, const FeedbackTameTuning& t) {
    int at = -1;
    for (int i = 0; i < nFired_; ++i) {
      if (fired_[static_cast<size_t>(i)].id == o.id) at = i;
    }
    if (at >= 0 && o.ageS - fired_[static_cast<size_t>(at)].ageS < t.repeatS) return false;
    if (at < 0) at = nFired_ < kMaxFired ? nFired_++ : 0;
    fired_[static_cast<size_t>(at)] = Fired{o.id, o.ageS};
    return true;
  }

  void forgetGone(const ToneDetector& det) {
    int keep = 0;
    for (int i = 0; i < nFired_; ++i) {
      bool live = false;
      for (int k = 0; k < det.toneCount(); ++k) live = live || det.tone(k).id == fired_[static_cast<size_t>(i)].id;
      if (live) fired_[static_cast<size_t>(keep++)] = fired_[static_cast<size_t>(i)];
    }
    nFired_ = keep;
  }

  float gain_ = 0.0f, ceil_ = 0.0f, target_ = 0.0f, edge_ = 1.0f, saved_ = 0.0f;
  float riseCeil_ = 0.0f, riseEdge_ = 1.0f;
  bool dipping_ = false, fastUp_ = false, singing_ = false, riseOpen_ = false;
  int hang_ = 0, sinceCall_ = kCountCap, sinceRise_ = kCountCap;
  std::array<Fired, kMaxFired> fired_{};
  int nFired_ = 0;
  std::array<Notch, kNotches> notches_{};
  int nNotches_ = 0;
  std::array<float, 8> energies_{};
  std::array<float, kLevelRing> levels_{};
  int ticks_ = 0, pos_ = 0, quietRun_ = 0;
};

// The gap expander: a downward expander on slot 7's input, keyed from slot 6's input.
class GapExpander {
 public:
  void reset() {
    keyEnv_ = 1e-12f;
    slotEnv_ = 1e-12f;
    gain_ = 0.0f;
    loud_ = 0.0f;
    quiet_ = 0.0f;
    hold_ = 0;
    haveLoud_ = false;
    haveQuiet_ = false;
  }

  float gainDb() const { return gain_; }

  void step(float keyPeak, float slotPeak, bool keyed, float rangeDb, const FeedbackTameTuning& t, const Derived& d) {
    if (!keyed) {
      reset();
      return;
    }
    keyEnv_ += (keyPeak * keyPeak > keyEnv_ ? 1.0f : d.expRelease) * (keyPeak * keyPeak - keyEnv_);
    slotEnv_ += (slotPeak * slotPeak > slotEnv_ ? 1.0f : d.expRelease) * (slotPeak * slotPeak - slotEnv_);
    const float key = powerDb(keyEnv_), lift = powerDb(slotEnv_) - key;
    if (key > t.expLoudDb) {
      loud_ = haveLoud_ ? loud_ + t.expRefCoef * (lift - loud_) : lift;
      haveLoud_ = true;
    } else if (key < t.expQuietHiDb && key > t.expQuietLoDb) {
      quiet_ = haveQuiet_ ? quiet_ + t.expRefCoef * (lift - quiet_) : lift;
      haveQuiet_ = true;
    }
    const float corrected = haveLoud_ ? key - std::max(0.0f, lift - loud_) : key;
    const float spread = haveLoud_ && haveQuiet_ ? quiet_ - loud_ : 0.0f;
    const float range = rangeDb * smooth::clamp01((spread - t.expLiftMinDb) / t.expLiftSpanDb);
    const float target = -std::min(range, (t.expRatio - 1.0f) * under(t.expThresholdDb - corrected, t.expKneeDb));
    move(target, d);
  }

 private:
  // dB under the threshold through a soft knee.
  static float under(float u, float knee) {
    if (u <= -0.5f * knee) return 0.0f;
    if (u >= 0.5f * knee) return u;
    return (u + 0.5f * knee) * (u + 0.5f * knee) / (2.0f * std::max(knee, 1e-6f));
  }

  // Opens with a 1 ms time constant, holds, then closes at a fixed rate.
  void move(float target, const Derived& d) {
    if (target >= gain_ - 0.05f) {
      gain_ = smooth::step(gain_, target, d.expOpen);
      hold_ = d.expHoldTicks;
    } else if (hold_ > 0) {
      --hold_;
    } else {
      gain_ = std::max(target, gain_ - d.expClose);
    }
  }

  float keyEnv_ = 1e-12f, slotEnv_ = 1e-12f, gain_ = 0.0f, loud_ = 0.0f, quiet_ = 0.0f;
  int hold_ = 0;
  bool haveLoud_ = false, haveQuiet_ = false;
};

}  // namespace feedback_tame_detail

class FeedbackTame {
 public:
  // The constructor runs reset(), so the non-zero defaults below land in .bss with the rest.
  FeedbackTame() { reset(); }

  // Clears the small state. The ring, the spectra and the power are written before they are read, so
  // they stay as they are.
  void reset() {
    detector_.reset();
    dip_.reset();
    exp_.reset();
    mix_ = 0.0f;
    running_ = false;
    tickPos_ = 0;
    rampFrom_ = 1.0f;
    rampTo_ = 1.0f;
    rampPos_ = 0;
    gainNow_ = 1.0f;
    frameReady_ = false;
    clearTick();
  }

  // `in` and `out` may be the same buffer.
  void process(const float* in, float* out, int n, const FeedbackTameParams& p, const FeedbackTameTaps& taps) {
    const float target = p.on ? 1.0f : 0.0f;
    if (mix_ == 0.0f && target == 0.0f) {
      running_ = false;
      for (int i = 0; i < n; ++i) out[i] = in[i];
      return;
    }
    if (!running_) {
      reset();
      running_ = true;
      threshold_ = thresholdOf(p);
      depth_ = depthOf(p);
    }
    if (!derivedValid_ || !sameWords(p.tuning, applied_)) applyTuning(p.tuning);
    callKeyPeak_ = feedback_tame_detail::sane(taps.keyPeak);
    keyed_ = taps.keyed;
    for (int done = 0; done < n;) {
      if (tickPos_ == 0 && detector_.work(derived_)) frameReady_ = true;
      const int m = std::min(kBlock - tickPos_, n - done);
      gather(in + done, taps.mic != nullptr ? taps.mic + done : nullptr, m);
      const bool whole = tickPos_ == 0 && m == kBlock;
      if (whole) decide(p, target);
      emit(in + done, out + done, m);
      tickPos_ += m;
      if (tickPos_ == kBlock) {
        if (!whole) decide(p, target);
        tickPos_ = 0;
      }
      done += m;
    }
  }

  float gainDb() const { return dip_.gainDb() + exp_.gainDb(); }
  float dipDb() const { return dip_.gainDb(); }
  float expanderDb() const { return exp_.gainDb(); }

  // The ring dip's ceiling, and the depth kept for the next pause's first call, for the tests.
  float ceilingDb() const { return dip_.ceilingDb(); }
  float keptDb() const { return dip_.keptDb(); }

 private:
  static float thresholdOf(const FeedbackTameParams& p) {
    return clampf(p.thresholdDb, kFeedbackTameThresholdMinDb, kFeedbackTameThresholdMaxDb);
  }
  static float depthOf(const FeedbackTameParams& p) {
    return clampf(p.depthDb, kFeedbackTameDepthMinDb, kFeedbackTameDepthMaxDb);
  }

  void applyTuning(const FeedbackTameTuning& t) {
    derived_ = feedback_tame_detail::derive(t);
    detector_.setTuning(t);
    applied_ = t;
    derivedValid_ = true;
  }

  void clearTick() {
    micPeak_ = 0.0f;
    micEnergy_ = 0.0f;
    notched_ = 0.0f;
    heardNotched_ = false;
    slotPeak_ = 0.0f;
    keyPeak_ = 0.0f;
  }

  // The tick's listening: the mic's peak, energy and notched energy, slot 7's and slot 6's peaks, and the
  // decimator.
  void gather(const float* in, const float* mic, int m) {
    std::array<float, kBlock> x;
    float peak = micPeak_, energy = micEnergy_, slot = slotPeak_;
    for (int i = 0; i < m; ++i) {
      const float v = mic != nullptr ? feedback_tame_detail::sane(mic[i]) : 0.0f;
      x[static_cast<size_t>(i)] = v;
      peak = std::max(peak, std::fabs(v));
      energy += v * v;
      slot = std::max(slot, std::fabs(feedback_tame_detail::sane(in[i])));
    }
    micPeak_ = peak;
    micEnergy_ = energy;
    slotPeak_ = slot;
    keyPeak_ = std::max(keyPeak_, callKeyPeak_);
    if (dip_.notching()) {
      notched_ += dip_.notchedEnergy(x.data(), m);
      heardNotched_ = true;
    }
    detector_.feed(x.data(), m);
  }

  // The tick's decisions, in the order the simulated card ran them, and the gain's ramp for the block.
  void decide(const FeedbackTameParams& p, float target) {
    using namespace feedback_tame_detail;
    threshold_ = smooth::step(threshold_, thresholdOf(p), smooth::kSmoothBlockCoef);
    depth_ = smooth::step(depth_, depthOf(p), smooth::kSmoothBlockCoef);
    const DipLimits lim = limitsAt(depth_, p.tuning);
    const float heard = heardNotched_ ? notched_ : micEnergy_;
    dip_.hear(heard * kInvBlock, micPeak_, dbPower(threshold_), p.tuning, derived_);
    dip_.rise(micEnergy_, lim, p.tuning, derived_);
    if (frameReady_) {
      dip_.frame(detector_, lim, p.tuning, derived_);
      frameReady_ = false;
    }
    exp_.step(keyPeak_, slotPeak_, keyed_, depth_, p.tuning, derived_);
    dip_.advance(lim, p.tuning);
    mix_ = smooth::step(mix_, target, smooth::kSmoothBlockCoef);
    const float db = gainDb();
    const float g = db == 0.0f ? 1.0f : dbToGainFast(db);
    rampFrom_ = gainNow_;
    rampTo_ = mix_ >= 1.0f ? g : 1.0f + mix_ * (g - 1.0f);
    rampPos_ = 0;
    clearTick();
  }

  // The gain moves in a straight line across the block.
  void emit(const float* in, float* out, int m) {
    if (rampFrom_ == rampTo_) {
      const float g = rampTo_;
      if (g == 1.0f) {
        for (int i = 0; i < m; ++i) out[i] = in[i];
      } else {
        for (int i = 0; i < m; ++i) out[i] = in[i] * g;
      }
      rampPos_ += m;
      gainNow_ = g;
      return;
    }
    const float span = rampTo_ - rampFrom_;
    for (int i = 0; i < m; ++i) {
      const int k = rampPos_ + i + 1;
      out[i] = in[i] * (k >= kBlock ? rampTo_ : rampFrom_ + span * (static_cast<float>(k) * feedback_tame_detail::kInvBlock));
    }
    rampPos_ += m;
    gainNow_ = rampPos_ >= kBlock ? rampTo_ : rampFrom_ + span * (static_cast<float>(rampPos_) * feedback_tame_detail::kInvBlock);
  }

  feedback_tame_detail::ToneDetector detector_;
  feedback_tame_detail::RingDip dip_;
  feedback_tame_detail::GapExpander exp_;
  feedback_tame_detail::Derived derived_;
  FeedbackTameTuning applied_;
  bool derivedValid_ = false, running_ = false;
  float threshold_ = -35.0f, depth_ = 12.0f, mix_ = 0.0f;
  float rampFrom_ = 1.0f, rampTo_ = 1.0f, gainNow_ = 1.0f;
  int rampPos_ = 0, tickPos_ = 0;
  bool frameReady_ = false, keyed_ = false, heardNotched_ = false;
  float micPeak_ = 0.0f, micEnergy_ = 0.0f, notched_ = 0.0f, slotPeak_ = 0.0f, keyPeak_ = 0.0f, callKeyPeak_ = 0.0f;
};

}  // namespace cv
