// Formant Shift card checks: settled off is a plain copy, MIX 0 leaves the input untouched, SHIFT 0 keeps
// the spectrum's centroid, a SHIFT step moves the spectral envelope's first peak by 2^(st / 12), the
// sung pitch holds with Autotune off and on, the formant voice lands with Autotune's corrected
// voice, a quick off and on keeps the running voice, MIX leaves 0 and 100 % without a click or a dip,
// the toggle holds steady-state curvature, the MIX level, the trim, any call length, and no
// allocation. The voice's silence skip returns the plain voice's samples, SHIFT starts at the knob
// when the card comes up, a Formant Shift that starts beside a running Autotune lines up, the card stays on
// through the tracker's range flags on the last period read inside the range, and a NaN does not stay in the
// level gain. A pitch step reaches the output behind Autotune with Autotune's own, and Autotune's toggle under
// the card holds the largest step and the pitch of a 440 Hz sine. Switched on over noise and drums the card
// works at once on the stand-in pitch, and its hand-over to a vowel's period holds the vowel's curvature and
// level. SHIFT and MIX steps are knob_step_test's, the default level is level_test's. No window, no audio device.

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <vector>

#include "alloc_guard.h"
#include "drum_util.h"
#include "pitch_series.h"
#include "signal_util.h"

using testutil::peakCurvature;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = cv::kSampleRate;
constexpr int kShift = cv::kFormantDefaultShiftSt;  // the SHIFT the card starts on
constexpr double kSungHz = 150.0;                       // a whole 320 samples a period
constexpr double kTunedHz = 146.8323839587038;          // D3, the C major note nearest 150 Hz
constexpr double kBumpHz = 1100.0;                      // the vowel's spectral peak
constexpr double kBumpWidthHz = 280.0;

using Signal = std::vector<float>;

bool report(const char* name, bool ok, const char* fmt, double a = 0.0, double b = 0.0, double c = 0.0,
            double d = 0.0) {
  char detail[240];
  std::snprintf(detail, sizeof detail, fmt, a, b, c, d);
  std::printf("%s %s  %s\n", ok ? "PASS" : "FAIL", name, detail);
  return ok;
}

double cents(double ratio) { return 1200.0 * std::log2(ratio); }

// Signals.

// A sawtooth at hz, harmonics at 1/k up to 8 kHz, peak-normalised to 0.5.
Signal sawtooth(double hz, int n) {
  std::vector<double> x(static_cast<size_t>(n), 0.0);
  double peak = 0.0;
  for (int i = 0; i < n; ++i) {
    double s = 0.0;
    for (int k = 1; hz * k < 8000.0; ++k) s += std::sin(2.0 * kPi * hz * k * i / kRate) / k;
    x[static_cast<size_t>(i)] = s;
    peak = std::max(peak, std::fabs(s));
  }
  Signal out(x.size());
  for (size_t i = 0; i < x.size(); ++i) out[i] = static_cast<float>(0.5 * x[i] / peak);
  return out;
}

// The harmonic amplitudes of a vowel at hz: a Gaussian bump at kBumpHz over flat harmonics.
std::vector<double> bumpAmps(double hz) {
  std::vector<double> amp;
  for (int k = 1; hz * k < 4000.0; ++k) {
    const double z = (hz * k - kBumpHz) / kBumpWidthHz;
    amp.push_back(std::exp(-0.5 * z * z));
  }
  return amp;
}

// The vowel's harmonics under that bump, so a formant move shifts the bump and the log of the
// harmonic amplitudes is a parabola around its peak. The waveform starts `offset` samples in, so
// the grain grid meets it at a different phase.
Signal vowel(double hz, int n, int offset = 0) {
  const std::vector<double> amp = bumpAmps(hz);
  std::vector<double> x(static_cast<size_t>(n), 0.0);
  double peak = 0.0;
  for (int i = 0; i < n; ++i) {
    double s = 0.0;
    for (size_t k = 0; k < amp.size(); ++k) {
      s += amp[k] * std::sin(2.0 * kPi * hz * static_cast<double>(k + 1) * (i + offset) / kRate);
    }
    x[static_cast<size_t>(i)] = s;
    peak = std::max(peak, std::fabs(s));
  }
  Signal out(x.size());
  for (size_t i = 0; i < x.size(); ++i) out[i] = static_cast<float>(0.5 * x[i] / peak);
  return out;
}

// x under a random piecewise-linear envelope (a new level every 20 ms, 0.3 to 1), so a
// cross-correlation has one peak where a steady tone has one per period.
Signal withEnvelope(Signal x) {
  constexpr int kStep = kRate / 50;
  const int n = static_cast<int>(x.size());
  uint64_t s = 0x9E3779B97F4A7C15ULL;
  double a = 0.6;
  double b = 0.6;
  for (int i = 0; i < n; ++i) {
    if (i % kStep == 0) {
      a = b;
      s = s * 6364136223846793005ULL + 1442695040888963407ULL;
      b = 0.3 + 0.7 * static_cast<double>(s >> 40) / 16777216.0;
    }
    const double f = static_cast<double>(i % kStep) / kStep;
    x[static_cast<size_t>(i)] *= static_cast<float>(a + (b - a) * f);
  }
  return x;
}

// The vowel under that envelope.
Signal irregular(double hz, int n) { return withEnvelope(vowel(hz, n)); }

// The vowel with 5 Hz vibrato of +-cents about hz, under that envelope. The harmonic weights stay those
// of the vowel at hz and the phase runs from the sung frequency.
Signal vibratoVowel(double hz, int n, double cents) {
  const std::vector<double> amp = bumpAmps(hz);
  std::vector<double> x(static_cast<size_t>(n), 0.0);
  double peak = 0.0;
  double phase = 0.0;
  for (int i = 0; i < n; ++i) {
    phase += 2.0 * kPi * hz * std::exp2(cents * std::sin(2.0 * kPi * 5.0 * i / kRate) / 1200.0) / kRate;
    double s = 0.0;
    for (size_t k = 0; k < amp.size(); ++k) s += amp[k] * std::sin(static_cast<double>(k + 1) * phase);
    x[static_cast<size_t>(i)] = s;
    peak = std::max(peak, std::fabs(s));
  }
  Signal out(x.size());
  for (size_t i = 0; i < x.size(); ++i) out[i] = static_cast<float>(0.5 * x[i] / peak);
  return withEnvelope(out);
}

// level_test's pink-ish noise: white noise through a Kellet economy filter.
std::vector<double> pinkNoise(size_t n) {
  std::vector<double> noise(n);
  uint64_t s = 0x9E3779B97F4A7C15ULL;
  double b0 = 0.0;
  double b1 = 0.0;
  double b2 = 0.0;
  for (size_t i = 0; i < n; ++i) {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    const double w = static_cast<double>(s >> 11) / 4503599627370496.0 - 1.0;
    b0 = 0.99765 * b0 + w * 0.0990460;
    b1 = 0.96300 * b1 + w * 0.2965164;
    b2 = 0.57000 * b2 + w * 1.0526913;
    noise[i] = b0 + b1 + b2 + w * 0.1848;
  }
  return noise;
}

// level_test's program: a 180 Hz tone of ten harmonics at 1/k with 5 Hz vibrato of +-20 cents under a
// 2 Hz raised-cosine phrase envelope, plus pink-ish noise at -40 dBFS, the whole at -18 dBFS RMS.
Signal program(int seconds) {
  const size_t n = static_cast<size_t>(seconds) * kRate;
  std::vector<double> tone(n);
  const std::vector<double> noise = pinkNoise(n);
  double phase = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kRate;
    const double hz = 180.0 * std::pow(2.0, 20.0 * std::sin(2.0 * kPi * 5.0 * t) / 1200.0);
    phase += 2.0 * kPi * hz / kRate;
    double v = 0.0;
    for (int k = 1; k <= 10; ++k) v += std::sin(k * phase) / k;
    tone[i] = v * 0.5 * (1.0 - std::cos(2.0 * kPi * 2.0 * t));
  }
  auto rmsOf = [n](const std::vector<double>& x) {
    double e = 0.0;
    for (double v : x) e += v * v;
    return std::sqrt(e / static_cast<double>(n));
  };
  const double target = std::pow(10.0, -18.0 / 20.0);
  const double tg = target / rmsOf(tone);
  const double ng = std::pow(10.0, -40.0 / 20.0) / rmsOf(noise);
  std::vector<double> sum(n);
  for (size_t i = 0; i < n; ++i) sum[i] = tone[i] * tg + noise[i] * ng;
  const double g = target / rmsOf(sum);
  Signal x(n);
  for (size_t i = 0; i < n; ++i) x[i] = static_cast<float>(sum[i] * g);
  return x;
}

// A pure sine at hz, amplitude 0.25.
Signal tone(double hz, int n) {
  Signal x(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) x[static_cast<size_t>(i)] = static_cast<float>(0.25 * std::sin(2.0 * kPi * hz * i / kRate));
  return x;
}

// A pure 220 Hz sine, whose second difference is small and steady, so any cut stands out.
Signal sine(int n) { return tone(220.0, n); }

// Runs.

static PitchSeries gFx;

// The card on at unity trim, so the checks read the voice itself. level_test reads the shipped trim.
cv::PitchCardParams formantOn(int shiftSt, float mix = 1.0f) {
  cv::PitchCardParams p;
  p.formant.on = true;
  p.formant.shiftSt = shiftSt;
  p.formant.mix = mix;
  p.formant.tuning.trimDb.fill(0.0f);
  return p;
}

// The card off, with the same unity trim as formantOn, so a toggle changes nothing else.
cv::PitchCardParams formantOff() {
  cv::PitchCardParams p;
  p.formant.tuning.trimDb.fill(0.0f);
  return p;
}

// Autotune hard-tuned to C major.
void autotuneOn(cv::PitchCardParams& p) {
  p.autotune.on = true;
  p.autotune.key = 0;
  p.autotune.responseMs = 1.0f;
}

// Runs `in` through a fresh series in calls of `block` samples, with `a` before sample `stepAt` and
// `b` from there on (a block edge).
Signal runSteps(const Signal& in, const cv::PitchCardParams& a, const cv::PitchCardParams& b, int stepAt,
                int block = cv::kBlock) {
  gFx.reset();
  Signal out(in.size());
  const int total = static_cast<int>(in.size());
  for (int i = 0; i < total;) {
    const int n = std::min(block, total - i);
    gInProcess = true;
    gFx.process(&in[static_cast<size_t>(i)], &out[static_cast<size_t>(i)], n, i < stepAt ? a : b);
    gInProcess = false;
    i += n;
  }
  return out;
}

Signal run(const Signal& in, const cv::PitchCardParams& p, int block = cv::kBlock) {
  return runSteps(in, p, p, 0, block);
}

// Measures.

double rms(const Signal& x, int from, int to) {
  double e = 0.0;
  for (int i = from; i < to; ++i) e += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i)];
  return std::sqrt(e / (to - from));
}

double db(double ratio) { return 20.0 * std::log10(ratio); }

constexpr int kWindow = 8192;  // 171 ms: bins 5.9 Hz apart, 25 per harmonic of 150 Hz

// The magnitude of the Hann-windowed DFT of x[from, from + kWindow) at its largest within a quarter
// bin grid either side of hz, so a pitch a few cents off the harmonic still reads its peak.
double peakMag(const Signal& x, int from, double hz) {
  static const std::vector<double> window = [] {
    std::vector<double> w(kWindow);
    for (int i = 0; i < kWindow; ++i) w[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / kWindow);
    return w;
  }();
  const double bin = static_cast<double>(kRate) / kWindow;
  double best = 0.0;
  for (int j = -24; j <= 24; ++j) {
    const double f = hz + 0.25 * bin * j;
    const std::complex<double> step = std::polar(1.0, -2.0 * kPi * f / kRate);
    std::complex<double> rot = 1.0;
    std::complex<double> sum = 0.0;
    for (size_t i = 0; i < window.size(); ++i) {
      sum += window[i] * x[static_cast<size_t>(from) + i] * rot;
      rot *= step;
    }
    best = std::max(best, std::abs(sum));
  }
  return best;
}

// Magnitudes of harmonics 1..count of f0.
std::vector<double> harmonics(const Signal& x, int from, double f0, int count) {
  std::vector<double> m;
  for (int k = 1; k <= count; ++k) m.push_back(peakMag(x, from, f0 * k));
  return m;
}

// Amplitude-weighted mean frequency of the harmonics.
double centroidHz(const std::vector<double>& m, double f0) {
  double num = 0.0;
  double den = 0.0;
  for (size_t k = 0; k < m.size(); ++k) {
    num += f0 * static_cast<double>(k + 1) * m[k];
    den += m[k];
  }
  return num / den;
}

// The frequency of the envelope's peak. The envelope is one bump, so the harmonic magnitudes are fit
// with a Gaussian: a least-squares parabola through their logs in kHz, each point weighted by its
// power, and the peak is the parabola's vertex. Three harmonics around the largest would sample a
// bump 150 Hz apart and read the comb's ripple, not the bump.
double envelopePeakHz(const std::vector<double>& m, double f0) {
  double s[5] = {0.0, 0.0, 0.0, 0.0, 0.0};  // sums of w f^0 .. w f^4
  double t[3] = {0.0, 0.0, 0.0};            // sums of w y f^0 .. w y f^2
  for (size_t k = 0; k < m.size(); ++k) {
    if (m[k] < 1e-3) continue;
    const double f = f0 * static_cast<double>(k + 1) * 0.001;
    const double y = std::log(m[k]);
    const double w = m[k] * m[k];
    double fp = 1.0;
    for (int j = 0; j < 5; ++j) {
      s[j] += w * fp;
      if (j < 3) t[j] += w * y * fp;
      fp *= f;
    }
  }
  const double det = s[0] * (s[2] * s[4] - s[3] * s[3]) - s[1] * (s[1] * s[4] - s[3] * s[2]) + s[2] * (s[1] * s[3] - s[2] * s[2]);
  const double c1 = (s[0] * (t[1] * s[4] - s[3] * t[2]) - t[0] * (s[1] * s[4] - s[3] * s[2]) + s[2] * (s[1] * t[2] - t[1] * s[2])) / det;
  const double c2 = (s[0] * (s[2] * t[2] - t[1] * s[3]) - s[1] * (s[1] * t[2] - t[1] * s[2]) + t[0] * (s[1] * s[3] - s[2] * s[2])) / det;
  return -c1 / (2.0 * c2) * 1000.0;
}

// The period of a steady periodic signal near `nominal` samples: the lag of the best autocorrelation
// peak near ten periods out, refined by a parabola and divided by ten.
double periodOf(const Signal& x, int from, double nominal) {
  constexpr int kPeriods = 10;
  constexpr int kLen = 8000;
  const int centre = static_cast<int>(std::lround(nominal * kPeriods));
  const int reach = static_cast<int>(nominal * kPeriods * 0.01);
  std::vector<double> r;
  for (int lag = centre - reach - 1; lag <= centre + reach + 1; ++lag) {
    double s = 0.0;
    for (int i = 0; i < kLen; ++i) s += static_cast<double>(x[static_cast<size_t>(from + i)]) * x[static_cast<size_t>(from + i + lag)];
    r.push_back(s);
  }
  size_t top = 1;
  for (size_t k = 1; k + 1 < r.size(); ++k) {
    if (r[k] > r[top]) top = k;
  }
  const double d = r[top - 1] - 2.0 * r[top] + r[top + 1];
  const double off = d < 0.0 ? 0.5 * (r[top - 1] - r[top + 1]) / d : 0.0;
  return (static_cast<double>(centre - reach - 1) + static_cast<double>(top) + off) / kPeriods;
}

// The lag in [-reach, reach] at which b best matches a over [from, from + len): b[i + lag] ~ a[i].
int bestLag(const Signal& a, const Signal& b, int from, int len, int reach) {
  int best = 0;
  double bestSum = -1e300;
  for (int lag = -reach; lag <= reach; ++lag) {
    double s = 0.0;
    for (int i = from; i < from + len; ++i) s += static_cast<double>(a[static_cast<size_t>(i)]) * b[static_cast<size_t>(i + lag)];
    if (s > bestSum) {
      bestSum = s;
      best = lag;
    }
  }
  return best;
}

// bestLag refined by a parabola through the correlation at the best lag and its two neighbours.
double bestLagFine(const Signal& a, const Signal& b, int from, int len, int reach) {
  const int best = bestLag(a, b, from, len, reach);
  double r[3];
  for (int k = -1; k <= 1; ++k) {
    r[k + 1] = 0.0;
    for (int i = from; i < from + len; ++i) r[k + 1] += static_cast<double>(a[static_cast<size_t>(i)]) * b[static_cast<size_t>(i + best + k)];
  }
  const double d = r[0] - 2.0 * r[1] + r[2];
  return best + (d < 0.0 ? 0.5 * (r[0] - r[2]) / d : 0.0);
}

// Checks.

// Switched off from the start, and switched off after a spell on and settled, the stage copies its
// input bit for bit. MIX 0 does the same while the card is on.
bool testOffExact() {
  const Signal in = vowel(kSungHz, 2 * kRate);
  const Signal fresh = run(in, cv::PitchCardParams{});
  size_t differs = 0;
  for (size_t i = 0; i < in.size(); ++i) differs += fresh[i] != in[i] ? 1u : 0u;
  bool ok = report("off exact, fresh", differs == 0, "%.0f of %.0f samples differ (0)", static_cast<double>(differs),
                   static_cast<double>(in.size()));

  const Signal long3 = vowel(kSungHz, 3 * kRate);
  const Signal after = runSteps(long3, formantOn(kShift), formantOff(), kRate);
  const bool settled = gFx.formantFade() == 0.0f;
  differs = 0;
  for (int i = 2 * kRate; i < 3 * kRate; ++i) differs += after[static_cast<size_t>(i)] != long3[static_cast<size_t>(i)] ? 1u : 0u;
  ok &= report("off exact, after on", settled && differs == 0,
               "crossfade settled at 0: %.0f (1); %.0f of the last second's samples differ (0)", settled ? 1.0 : 0.0,
               static_cast<double>(differs));

  const Signal mixZero = run(in, formantOn(-7, 0.0f));
  differs = 0;
  for (size_t i = 0; i < in.size(); ++i) differs += mixZero[i] != in[i] ? 1u : 0u;
  ok &= report("mix 0 exact", differs == 0, "%.0f of %.0f samples differ (0)", static_cast<double>(differs),
               static_cast<double>(in.size()));

  // On noise the card runs on the stand-in the whole second it is on, and settles off on a plain copy all the same.
  const Signal hiss = testutil::noise(static_cast<size_t>(3 * kRate), 0.3f);
  for (bool placed : {true, false}) {
    auto fx = std::make_unique<PitchSeries>(placed);
    Signal out(hiss.size());
    for (int i = 0; i < 3 * kRate; i += cv::kBlock) {
      const size_t k = static_cast<size_t>(i);
      fx->process(&hiss[k], &out[k], cv::kBlock, i < kRate ? formantOn(kShift) : formantOff());
    }
    differs = 0;
    for (int i = 2 * kRate; i < 3 * kRate; ++i) differs += out[static_cast<size_t>(i)] != hiss[static_cast<size_t>(i)] ? 1u : 0u;
    ok &= report(placed ? "off exact, after the stand-in, behind Autotune" : "off exact, after the stand-in, own tracker",
                 fx->formantFade() == 0.0f && differs == 0, "on noise: %.0f of the last second's samples differ (0)",
                 static_cast<double>(differs));
  }
  return ok;
}

// SHIFT 0 at MIX 100 % hands back the input's spectrum.
bool testShiftZero() {
  const Signal in = sawtooth(kSungHz, 3 * kRate);
  const Signal out = run(in, formantOn(0));
  const int from = 2 * kRate;
  const double cIn = centroidHz(harmonics(in, from, kSungHz, 26), kSungHz);
  const double cOut = centroidHz(harmonics(out, from, kSungHz, 26), kSungHz);
  const double err = cOut / cIn - 1.0;
  return report("shift 0 centroid", std::fabs(err) <= 0.001, "centroid %.1f Hz against the input's %.1f Hz, off by %.3f %% (+-0.1)",
                cOut, cIn, 100.0 * err);
}

// A SHIFT of st moves the envelope's first peak by 2^(st / 12). The grain grid sits on the period
// grid at no fixed place against the waveform, and two input harmonics that land on one output
// harmonic add with a phase that follows that place. The harmonic powers are therefore averaged over
// eight placements, the waveform started 40 samples apart over its 320 sample period.
bool testEnvelope() {
  constexpr int kPlacements = 8;
  constexpr int kHarmonics = 26;
  const int from = 2 * kRate;
  const Signal inRef = vowel(kSungHz, 3 * kRate);
  const double inPeak = envelopePeakHz(harmonics(inRef, from, kSungHz, kHarmonics), kSungHz);
  bool ok = true;
  for (int st : {-7, -3, 3, 7}) {
    std::vector<double> power(kHarmonics, 0.0);
    for (int p = 0; p < kPlacements; ++p) {
      const Signal out = run(vowel(kSungHz, 3 * kRate, p * 40), formantOn(st));
      const std::vector<double> m = harmonics(out, from, kSungHz, kHarmonics);
      for (size_t k = 0; k < m.size(); ++k) power[k] += m[k] * m[k] / kPlacements;
    }
    for (double& v : power) v = std::sqrt(v);
    const double peak = envelopePeakHz(power, kSungHz);
    const double want = std::exp2(st / 12.0);
    const double got = peak / inPeak;
    char name[40];
    std::snprintf(name, sizeof name, "envelope peak, %+d st", st);
    ok &= report(name, std::fabs(got / want - 1.0) <= 0.05,
                 "peak %.0f Hz from %.0f Hz is x%.4f against x%.4f (+-5 %%)", peak, inPeak, got, want);
  }
  return ok;
}

// The output pitch holds at every SHIFT: on the input's with Autotune off, on the tuned note with it on.
bool testPitch() {
  const Signal in = vowel(kSungHz, 3 * kRate);
  const int from = kRate + kRate / 2;
  bool ok = true;
  for (int pass = 0; pass < 2; ++pass) {
    const double wantHz = pass == 0 ? kSungHz : kTunedHz;
    const double wantPeriod = kRate / wantHz;
    double worst = 0.0;
    int worstSt = 0;
    for (int st = -7; st <= 7; ++st) {
      cv::PitchCardParams p = formantOn(st);
      if (pass == 1) autotuneOn(p);
      const Signal out = run(in, p);
      const double err = std::fabs(cents(wantPeriod / periodOf(out, from, wantPeriod)));
      if (err > worst) {
        worst = err;
        worstSt = st;
      }
    }
    ok &= report(pass == 0 ? "pitch holds, autotune off" : "pitch holds, autotune on", worst <= 0.05,
                 "worst %.3f cents (+-0.05) at SHIFT %+.0f st, against %.2f Hz", worst, static_cast<double>(worstSt), wantHz);
  }
  return ok;
}

// How far, in samples, the Formant voice (SHIFT 0, MIX 100 %, Autotune on) sits from Autotune's corrected
// voice alone, over the second after 2 s. The Formant voice cuts from Autotune's input on Autotune's grid, so
// the two land together. The cross-correlation is searched within 8 samples either way.
double lagToAutotune(const Signal& in) {
  cv::PitchCardParams tuned;
  autotuneOn(tuned);
  cv::PitchCardParams both = formantOn(0);
  autotuneOn(both);
  const Signal a = run(in, tuned);
  const Signal b = run(in, both);
  return bestLagFine(a, b, 2 * kRate, kRate, 8);
}

// With Autotune on and SHIFT 0 the Formant voice is Autotune's output, with no lag of its own. With Autotune
// off the formant voice lags the input by the grain delay plus one period.
bool testAlignment() {
  const Signal in = irregular(kSungHz, 4 * kRate);
  const int from = 2 * kRate;
  const double lag = lagToAutotune(in);
  bool ok = report("aligned with autotune", std::fabs(lag) <= 1.5,
                   "cross-correlation peaks %.2f samples from Autotune's own voice (0, +-1.5)", lag);

  const Signal plain = run(in, formantOn(0));
  const double want = static_cast<double>(cv::PsolaVoice::kGrainDelay) + kRate / kSungHz;
  const int reach = static_cast<int>(want) + 8;
  const int dry = bestLag(in, plain, from, kRate, reach);
  ok &= report("lag behind the input", std::fabs(dry - want) <= 1.0,
               "peaks at lag %.0f samples against grain delay + period %.1f (+-1)", static_cast<double>(dry), want);
  return ok;
}

// A quick off and on keeps the running voice: once the crossfade is back at 1 the output equals the
// run that never stopped, bit for bit.
bool testQuickToggleKeepsVoice() {
  const Signal in = irregular(kSungHz, 4 * kRate);
  const cv::PitchCardParams on = formantOn(kShift);
  const Signal steady = run(in, on);
  gFx.reset();
  Signal out(in.size());
  const int offAt = kRate;
  const int onAt = kRate + kRate / 33;  // 30 ms off: the crossfade falls to a fifth, not to 0
  for (int i = 0; i < static_cast<int>(in.size()); i += cv::kBlock) {
    const size_t k = static_cast<size_t>(i);
    gFx.process(&in[k], &out[k], cv::kBlock, i >= offAt && i < onAt ? formantOff() : on);
  }
  size_t differs = 0;
  for (int i = 3 * kRate; i < 4 * kRate; ++i) differs += out[static_cast<size_t>(i)] != steady[static_cast<size_t>(i)] ? 1u : 0u;
  return report("quick toggle keeps the voice", differs == 0,
                "%.0f of the last second's samples differ from the run that never stopped (0)", static_cast<double>(differs));
}

// Steady-state curvature across a step: the peak second difference in 100 ms after the step against the
// larger peak of the two settled settings, as knob_step_test measures it.
double stepRatio(const Signal& in, const cv::PitchCardParams& a, const cv::PitchCardParams& b) {
  const int stepAt = 2 * kRate;
  const int total = 4 * kRate;
  const Signal out = runSteps(in, a, b, stepAt);
  const double steady = std::max(peakCurvature(out, stepAt - kRate / 2, stepAt), peakCurvature(out, total - kRate / 2, total));
  const double step = peakCurvature(out, stepAt, stepAt + kRate / 10);
  return steady > 0.0 ? step / steady : (step > 0.0 ? 1e9 : 0.0);
}

// MIX 0 settles the stage off, so it sits out like a card that is switched off. Leaving it by a touch
// or a jump starts the voice clean: no click on a steady tone.
//
// The gate is the worst ratio measured, x1.0298 (MIX 0 to 100 %), plus 0.005. A 1 % jump in level
// on this tone reads 12 times the steady curvature, so the margin does not hide a click. The 3 % is the
// level gain. The MIX glide passes through the middle of its range, where the base and the voice of a pure tone at
// -3 st add in power and the gain lifts the sum (x1.12 at 29 ms), and the sum of two unrelated sines
// peaks above its power. With the gain held at 1 the same step reads x0.9999. The voice's own ripple on
// this tone is 1.1 % over the input and is already in the steady figure.
bool testMixLeavesZero() {
  constexpr double kGate = 1.035;
  const Signal in = sine(4 * kRate);
  double worst = 0.0;
  for (float m : {0.015f, 0.5f, 1.0f}) worst = std::max(worst, stepRatio(in, formantOn(kShift, 0.0f), formantOn(kShift, m)));
  return report("mix leaves 0", worst <= kGate, "peak curvature after MIX 0 to 1.5, 50, 100 %%: x%.4f of steady state (<= 1.035)", worst);
}

// The windows of kPeriodSamples after the step, against the same length of steady output before it.
constexpr int kPeriodSamples = 320;  // one period of kSungHz

// With Autotune on and MIX at 100 % the corrected voice is multiplied by 0, so it sits out. MIX
// leaving 100 % brings it back clean. The level over the first 20 ms, in windows of one period,
// stays within a dB of the level before the step, at the default SHIFT and at 0, where the two
// voices are one waveform.
bool testMixLeavesFull() {
  const Signal in = vowel(kSungHz, 4 * kRate);
  const int stepAt = 2 * kRate;
  double worst = 0.0;
  for (int shift : {kShift, 0}) {
    for (float m : {0.9f, 0.5f}) {
      cv::PitchCardParams a = formantOn(shift, 1.0f);
      cv::PitchCardParams b = formantOn(shift, m);
      autotuneOn(a);
      autotuneOn(b);
      const Signal out = runSteps(in, a, b, stepAt);
      const double ref = rms(out, stepAt - 10 * kPeriodSamples, stepAt);
      for (int w = 0; w < 3; ++w) {
        const int from = stepAt + w * kPeriodSamples;
        worst = std::max(worst, std::fabs(db(rms(out, from, from + kPeriodSamples) / ref)));
      }
    }
  }
  return report("mix leaves 100 %", worst <= 1.0, "level of the first 20 ms after MIX 100 to 90 and 50 %% is within %.2f dB of before (1)", worst);
}

// The toggle's crossfade, in both directions, on the 220 Hz sine. The dry sine and the shifted voice
// are different signals, so the crossfade may pass above both settled peaks; the number is reported
// next to the knob steps.
bool testToggleSteps() {
  const Signal in = sine(4 * kRate);
  const double up = stepRatio(in, formantOff(), formantOn(kShift));
  const double down = stepRatio(in, formantOn(kShift), formantOff());
  return report("toggle steps", up <= 1.01 && down <= 1.01,
                "peak curvature after the step: off to on x%.4f, on to off x%.4f of steady state (<= 1.01)", up, down);
}

// MIX holds the input's level whether the two voices are one waveform or unrelated. At SHIFT 0 with
// Autotune off the shifted voice is the input delayed by the grain delay plus one period.
// 1. A 208 sample period (230.8 Hz) makes that delay 1248 samples, six whole periods, so the voices are
//    one waveform and the linear gains give (1 - m) + m = 1 of the input's level.
// 2. A 150 Hz sine makes the delay 1360 samples, 4.25 cycles, so the voices sit a quarter cycle apart and
//    add in power. Linear gains alone read 1/sqrt(2) at MIX 50 %; the level gain restores 1.
bool testMixLaw() {
  constexpr double kHz = static_cast<double>(kRate) / 208.0;
  bool ok = true;
  for (int pass = 0; pass < 2; ++pass) {
    const Signal in = pass == 0 ? vowel(kHz, 3 * kRate) : tone(kSungHz, 3 * kRate);
    const double inRms = rms(in, kRate, 3 * kRate);
    double worst = 0.0;
    for (float m : {0.25f, 0.5f, 0.75f}) {
      worst = std::max(worst, std::fabs(db(rms(run(in, formantOn(0, m)), kRate, 3 * kRate) / inRms)));
    }
    ok &= report(pass == 0 ? "mix level, one waveform" : "mix level, quarter cycle apart", worst <= 0.02,
                 "level over the input at MIX 25, 50, 75 %% is within %.3f dB of 0 dB (0.02)", worst);
  }
  return ok;
}

// On the program at SHIFT -3 with the shipped trim, MIX 25, 50 and 75 % read within 1 dB of MIX 100 %,
// Autotune off and on. The voices sit anywhere from correlated to unrelated here, so a fixed linear or
// equal-power law leaves the middle of the knob 1 to 3 dB off.
bool testMixHoldsLevel() {
  const Signal in = program(3);
  bool ok = true;
  for (int pass = 0; pass < 2; ++pass) {
    auto level = [&](float m) {
      cv::PitchCardParams p;
      p.formant.on = true;
      p.formant.mix = m;
      if (pass == 1) autotuneOn(p);
      return rms(run(in, p), kRate, 3 * kRate);
    };
    const double top = level(1.0f);
    double worst = 0.0;
    for (float m : {0.25f, 0.5f, 0.75f}) worst = std::max(worst, std::fabs(db(level(m) / top)));
    ok &= report(pass == 0 ? "mix holds level, autotune off" : "mix holds level, autotune on", worst <= 1.0,
                 "MIX 25, 50, 75 %% read within %.2f dB of MIX 100 %% on the program at SHIFT -3 (1)", worst);
  }
  return ok;
}

// The tuning's trim scales the shifted voice by its dB.
bool testTrim() {
  const Signal in = irregular(kSungHz, 3 * kRate);
  cv::PitchCardParams loud = formantOn(kShift);
  loud.formant.tuning.trimDb.fill(6.0f);
  const double a = rms(run(in, formantOn(kShift)), kRate, 3 * kRate);
  const double b = rms(run(in, loud), kRate, 3 * kRate);
  return report("trim", std::fabs(db(b / a) - 6.0) <= 0.01, "trim +6 dB reads %.3f dB (+-0.01)", db(b / a));
}

// process() takes any n. At SHIFT 0 the voice is the input delayed, whatever the grain grid does, so
// calls of 1 to 4096 samples return the input's level; at SHIFT -3 they stay finite and in range.
bool testAnyLength() {
  const Signal in = irregular(kSungHz, 3 * kRate);
  const double inRms = rms(in, kRate, 3 * kRate);
  double worst = 0.0;
  bool sane = true;
  for (int block : {1, 7, 37, 64, 200, 1000, 4096}) {
    worst = std::max(worst, std::fabs(db(rms(run(in, formantOn(0), block), kRate, 3 * kRate) / inRms)));
    for (float x : run(in, formantOn(kShift), block)) sane &= std::isfinite(x) && std::fabs(x) < 2.0f;
  }
  return report("any call length", sane && worst <= 0.06,
                "SHIFT 0 level within %.3f dB of the input's (0.06), SHIFT -3 finite and under 2: %.0f (1)", worst, sane ? 1.0 : 0.0);
}

// The Formant voice told how many exact zeros sit ahead of each chunk returns, bit for bit, what the
// voice that plays every tap returns. `heard` is what the ring receives and `told` is what the zero
// count sees; they are one signal unless a check makes the caller lie. Returns how many output
// samples differ.
size_t skipDiffers(const Signal& heard, const Signal& told, float ratio, float rate) {
  cv::VoiceRing ring{};
  cv::formant_detail::FormantPsolaVoice skip;
  cv::formant_detail::FormantPsolaVoice plain;
  skip.reset();
  plain.reset();
  const float period = static_cast<float>(kRate / kSungHz);
  const float delay = static_cast<float>(cv::PsolaVoice::kGrainDelay) + period;
  int head = 0;
  int zeros = cv::kVoiceRingLen;
  size_t differs = 0;
  for (size_t i = 0; i + cv::kBlock <= heard.size(); i += cv::kBlock) {
    int at = head;
    for (int j = 0; j < cv::kBlock; ++j) {
      ring[static_cast<size_t>(at)] = heard[i + static_cast<size_t>(j)];
      at = at + 1 == cv::kVoiceRingLen ? 0 : at + 1;
    }
    skip.prepare(period, ratio, rate, delay, cv::kBlock);
    plain.prepare(period, ratio, rate, delay, cv::kBlock);
    std::array<float, cv::kBlock> a{};
    std::array<float, cv::kBlock> b{};
    skip.render(ring, head, cv::kBlock, a.data(), zeros);
    plain.render(ring, head, cv::kBlock, b.data());
    for (size_t j = 0; j < a.size(); ++j) differs += a[j] != b[j] ? 1u : 0u;
    int run = 0;
    while (run < cv::kBlock && told[i + static_cast<size_t>(cv::kBlock - 1 - run)] == 0.0f) ++run;
    zeros = run < cv::kBlock ? run : std::min(zeros + cv::kBlock, cv::kVoiceRingLen);
    head = at;
  }
  return differs;
}

// Skipping the taps of grains that read only zeros changes nothing: across runs of exact zeros of
// several lengths and the edge where the vowel returns, with grains in flight on the zeros, the
// skipping voice returns the plain voice's samples bit for bit. The edge sits inside a chunk. The
// second half of the check tells the voice the stretch is zeros while the ring holds a constant, and
// the outputs must then differ, so the first half is not passing without ever skipping.
bool testSilenceSkip() {
  struct Setting {
    float ratio;
    float rate;
  };
  size_t worst = 0;
  size_t lied = 0;
  for (int gap : {300, 1000, 2500, 5000}) {
    Signal heard = vowel(kSungHz, 6400);
    heard.insert(heard.end(), static_cast<size_t>(gap), 0.0f);
    const Signal tail = vowel(kSungHz, 6400, 123);
    heard.insert(heard.end(), tail.begin(), tail.end());
    Signal liar = heard;
    for (size_t i = 6400; i < 6400 + static_cast<size_t>(gap); ++i) liar[i] = 0.25f;
    for (const Setting s : {Setting{1.0f, 0.8409f}, Setting{0.9789f, 1.1892f}}) {
      worst = std::max(worst, skipDiffers(heard, heard, s.ratio, s.rate));
      lied += skipDiffers(liar, heard, s.ratio, s.rate);
    }
  }
  return report("silence skip", worst == 0 && lied > 0,
                "%.0f samples differ from the plain voice across the zeros and the edge (0); with a false zero count %.0f differ (> 0)",
                static_cast<double>(worst), static_cast<double>(lied));
}

// The parameters of second `sec` in testShiftOnSwitchOn's script: on at +5, off with the knob moved to
// -5, on at -5, a step to +3, on at MIX 0 with the knob moved to +6, then MIX 100 % at -6.
cv::PitchCardParams shiftScript(int sec) {
  switch (sec) {
    case 0: return formantOn(5);
    case 1: {
      cv::PitchCardParams p = formantOff();
      p.formant.shiftSt = -5;
      return p;
    }
    case 2: return formantOn(-5);
    case 3: return formantOn(3);
    case 4: return formantOn(6, 0.0f);
    default: return formantOn(-6);
  }
}

// SHIFT set while the card is off, or on at MIX 0, does not glide in from an older value: the card
// comes on at the knob. A SHIFT change while it is on glides.
bool testShiftOnSwitchOn() {
  const Signal in = vowel(kSungHz, 6 * kRate);
  Signal out(in.size());
  gFx.reset();
  float fadeBefore = 1.0f;
  float onFirst = 0.0f;
  float mixFirst = 0.0f;
  float stepFirst = 0.0f;
  float stepLast = 0.0f;
  for (int i = 0; i < 6 * kRate; i += cv::kBlock) {
    const int sec = i / kRate;
    gFx.process(&in[static_cast<size_t>(i)], &out[static_cast<size_t>(i)], cv::kBlock, shiftScript(sec));
    const bool first = i % kRate == 0;
    const bool last = (i + cv::kBlock) % kRate == 0;
    if (sec == 1 && last) fadeBefore = gFx.formantFade();
    if (sec == 3 && first) stepFirst = gFx.shiftSemis();
    if (sec == 3 && last) stepLast = gFx.shiftSemis();
    // The card comes up once the tracker has a period, a few calls after the edge.
    const bool up = gFx.formantFade() > 0.0f;
    if (sec == 2 && up && onFirst == 0.0f) onFirst = gFx.shiftSemis();
    if (sec == 5 && up && mixFirst == 0.0f) mixFirst = gFx.shiftSemis();
  }
  const bool ok = fadeBefore == 0.0f && onFirst == -5.0f && mixFirst == -6.0f && stepFirst > -5.0f && stepFirst < 3.0f &&
                  std::fabs(stepLast - 3.0f) < 0.001f;
  return report("shift on switch-on", ok,
                "when the card comes up: SHIFT %.2f (-5) off to on, %.2f (-6) MIX 0 to 100 %%; a step from -5 to +3 reads %.2f (between) then %.3f (3)",
                static_cast<double>(onFirst), static_cast<double>(mixFirst), static_cast<double>(stepFirst),
                static_cast<double>(stepLast));
}

// The Formant voice reads Autotune's output, so a Formant Shift that starts beside a running Autotune lines up
// with it. At SHIFT 0 and MIX 50 % the level is one voice's when the base and the voice line up and falls
// where they miss by a fraction of a period. Formant Shift starting beside a running Autotune reads the level of
// the two starting together.
bool testLateStart() {
  const Signal in = vowel(kSungHz, 5 * kRate);
  const int stepAt = 2 * kRate;
  cv::PitchCardParams both = formantOn(0, 0.5f);
  autotuneOn(both);
  cv::PitchCardParams autotuneOnly = formantOff();
  autotuneOn(autotuneOnly);
  const double ref = rms(run(in, both), 3 * kRate, 4 * kRate);
  const double worst = std::fabs(db(rms(runSteps(in, autotuneOnly, both, stepAt), 3 * kRate, 4 * kRate) / ref));
  return report("late start lines up", worst <= 0.05,
                "level within %.3f dB (Formant Shift beside Autotune) of both starting together (0.05)", worst);
}

// A voiced frame on the tracker's edge or past it reads the edge, not the note. The card stays on through it,
// on the last period it read inside the range, or on the stand-in when it has read none.
// 1. From a fresh card, a note the tracker reads on the edge or past it (50, 70, 1000 and 1500 Hz) and kicks
//    gliding from 150 to 50 Hz: once the ring holds the stand-in's deepest read and the card has risen (150 ms),
//    the fade never leaves 1 and the output is never the input. On the card's own tracker and behind Autotune.
// 2. A 110 Hz vowel, 0.4 s of a 70 or 1500 Hz note, the vowel again: the fade never leaves 1, and from 40 ms
//    into the note to its end the period holds still (the vowel's through 70 Hz, the note's in-range onset
//    estimate through 1500 Hz) and the voice reads no further back than its lag, two periods and a block.
bool testRangeFlags() {
  constexpr int kRisen = kRate * 15 / 100;
  bool ok = true;
  std::vector<Signal> notes;
  for (double hz : {50.0, 70.0, 1000.0, 1500.0}) notes.push_back(sawtooth(hz, 2 * kRate));
  notes.push_back(drums::kicks(2.0));
  const char* names[] = {"50 Hz", "70 Hz", "1000 Hz", "1500 Hz", "kicks 150 to 50 Hz"};
  for (size_t k = 0; k < notes.size(); ++k) {
    for (bool placed : {false, true}) {
      const Signal& in = notes[k];
      auto fx = std::make_unique<PitchSeries>(placed);
      Signal out(in.size());
      float low = 1.0f;
      size_t same = 0;
      for (int i = 0; i + cv::kBlock <= static_cast<int>(in.size()); i += cv::kBlock) {
        const size_t at = static_cast<size_t>(i);
        fx->process(&in[at], &out[at], cv::kBlock, formantOn(kShift));
        if (i < kRisen) continue;
        low = std::min(low, fx->formantFade());
        for (size_t j = at; j < at + cv::kBlock; ++j) same += out[j] == in[j] && in[j] != 0.0f ? 1u : 0u;
      }
      char name[80];
      std::snprintf(name, sizeof name, "range flags, %s, %s", names[k], placed ? "behind Autotune" : "own tracker");
      ok &= report(name, low == 1.0f && same < static_cast<size_t>(kRate / 100),
                   "card on through the note: lowest fade from 150 ms %.4f (1), %.0f samples equal a sounding input (< 480)",
                   static_cast<double>(low), static_cast<double>(same));
    }
  }

  constexpr double kBackHz = 110.0;
  for (double hz : {70.0, 1500.0}) {
    Signal in = vowel(kBackHz, kRate);
    const Signal edge = sawtooth(hz, kRate * 2 / 5);
    in.insert(in.end(), edge.begin(), edge.end());
    const Signal back = vowel(kBackHz, kRate);
    in.insert(in.end(), back.begin(), back.end());
    auto fx = std::make_unique<cv::FormantFx>();
    cv::FormantParams fp;
    fp.on = true;
    fp.shiftSt = -5;
    fp.mix = 1.0f;
    Signal out(cv::kBlock);
    float low = 1.0f;
    float held = 0.0f;
    bool still = true;
    int worst = -cv::kBlock;
    for (int i = 0; i + cv::kBlock <= static_cast<int>(in.size()); i += cv::kBlock) {
      fx->process(&in[static_cast<size_t>(i)], out.data(), cv::kBlock, fp);
      if (i < kRisen) continue;
      low = std::min(low, fx->fade());
      if (i < kRate + kRate / 25 || i >= kRate * 7 / 5) continue;
      if (held == 0.0f) held = fx->periodForTest();
      still = still && fx->periodForTest() == held;
      const float reach = fx->lagForTest() + 2.0f * fx->periodForTest() + cv::kBlock;
      worst = std::max(worst, fx->voiceReachForTest() - static_cast<int>(reach));
    }
    char name[48];
    std::snprintf(name, sizeof name, "range hold, %.0f Hz", hz);
    ok &= report(name, low == 1.0f && still && worst <= 0,
                 "lowest fade %.4f (1); period through the note %.1f samples, held still: %.0f (1); voice reads %.0f samples past its lag, two periods and a block (<= 0)",
                 static_cast<double>(low), static_cast<double>(held), still ? 1.0 : 0.0, static_cast<double>(worst));
  }
  return ok;
}

// The series' output with the card switched on at `onAt` (off before it), and the same series with the card
// never on, which is the card's input. `autotune` puts Autotune on ahead.
struct SwitchRun {
  Signal out;
  Signal ref;
  float periodAt = 0.0f;  // the period the card cut on 30 ms after the toggle
};

SwitchRun switchOn(const Signal& in, int onAt, bool placed, bool autotune) {
  auto fx = std::make_unique<PitchSeries>(placed);
  auto dry = std::make_unique<PitchSeries>(placed);
  cv::PitchCardParams on = formantOn(kShift);
  cv::PitchCardParams off = formantOff();
  if (autotune) {
    autotuneOn(on);
    autotuneOn(off);
  }
  SwitchRun r{Signal(in.size()), Signal(in.size())};
  for (int i = 0; i + cv::kBlock <= static_cast<int>(in.size()); i += cv::kBlock) {
    const size_t k = static_cast<size_t>(i);
    fx->process(&in[k], &r.out[k], cv::kBlock, i < onAt ? off : on);
    dry->process(&in[k], &r.ref[k], cv::kBlock, off);
    if (i == onAt + kRate * 3 / 100 / cv::kBlock * cv::kBlock) r.periodAt = fx->formant.periodForTest();
  }
  return r;
}

// Switched on over sound the tracker reads no period from, white noise and a drum pattern, the card cuts on the
// stand-in at once: its output leaves its input (the series with the card never on) within kMaxMs of the toggle,
// on its own tracker, behind a settled-off Autotune and behind a running one. On noise it still cuts on the
// stand-in 30 ms on.
bool testStandInSwitchOn() {
  constexpr double kMaxMs = 30.0;
  const int onAt = kRate;
  const Signal hiss = testutil::noise(static_cast<size_t>(2 * kRate), 0.3f);
  const Signal kit = drums::pattern(2.0);
  bool ok = true;
  for (int input = 0; input < 2; ++input) {
    for (int ahead = 0; ahead < 3; ++ahead) {  // own tracker, behind Autotune off, behind Autotune on
      const SwitchRun r = switchOn(input == 0 ? hiss : kit, onAt, ahead > 0, ahead == 2);
      const double ms = drums::effectMs(r.ref, r.out, static_cast<size_t>(onAt), static_cast<size_t>(onAt + kRate / 2));
      const bool standIn = input == 1 || r.periodAt == cv::formant_detail::kStandInPeriod;
      char name[96];
      std::snprintf(name, sizeof name, "stand-in switch-on, %s, %s", input == 0 ? "noise" : "drums",
                    ahead == 0 ? "own tracker" : ahead == 1 ? "behind Autotune off" : "behind Autotune on");
      ok &= report(name, ms >= 0.0 && ms <= kMaxMs && standIn, "effect %.0f ms after the toggle (<= 30), period at 30 ms %.1f samples",
                   ms, static_cast<double>(r.periodAt));
    }
  }
  return ok;
}

// A 150 Hz vowel that starts after 0.5 s of low-passed noise, the card on from the start: it cuts on the stand-in
// through the noise and hands over to the vowel's period once the tracker reads it. For 100 ms from the hand-over
// the output bends no harder than in its last half second on the vowel (the toggle's bound), and from 20 ms after
// the voice's lag has passed the noise no period-long window falls more than 1 dB under that half second's level.
bool testHandOverTone() {
  constexpr int kNoise = kRate / 2;
  constexpr int kTotal = 3 * kRate;
  Signal in(static_cast<size_t>(kTotal), 0.0f);
  const Signal hiss = testutil::noise(static_cast<size_t>(kNoise), 1.0f);
  float a = 0.0f;
  float b = 0.0f;
  for (int i = 0; i < kNoise; ++i) {
    a += 0.03f * (hiss[static_cast<size_t>(i)] - a);
    b += 0.03f * (a - b);
    const float fadeOut = i < kNoise - kRate / 50 ? 1.0f : static_cast<float>(kNoise - i) / static_cast<float>(kRate / 50);
    in[static_cast<size_t>(i)] = 0.3f * b * fadeOut;
  }
  const Signal note = vowel(kSungHz, kTotal - kNoise);
  for (int i = 0; i < kTotal - kNoise; ++i) {
    const float fadeIn = i < kRate / 50 ? static_cast<float>(i) / static_cast<float>(kRate / 50) : 1.0f;
    in[static_cast<size_t>(kNoise + i)] = note[static_cast<size_t>(i)] * fadeIn;
  }
  bool ok = true;
  for (bool placed : {false, true}) {
    auto fx = std::make_unique<PitchSeries>(placed);
    Signal out(in.size());
    int handOver = -1;
    float lag = 0.0f;
    for (int i = 0; i < kTotal; i += cv::kBlock) {
      const size_t k = static_cast<size_t>(i);
      fx->process(&in[k], &out[k], cv::kBlock, formantOn(kShift));
      if (handOver < 0 && fx->formant.periodForTest() != cv::formant_detail::kStandInPeriod) handOver = i;
      lag = fx->formant.lagForTest();
    }
    const double steady = peakCurvature(out, kTotal - kRate / 2, kTotal);
    const double level = testutil::rmsOf(out, static_cast<size_t>(kTotal - kRate / 2), static_cast<size_t>(kTotal));
    const double bend = handOver < 0 ? 1e9 : peakCurvature(out, handOver, handOver + kRate / 10) / steady;
    double dip = 0.0;
    const int from = kNoise + static_cast<int>(lag) + kRate / 50;
    for (int at = from; handOver >= 0 && at + kPeriodSamples <= handOver + kRate / 5; at += kPeriodSamples) {
      const double got = testutil::rmsOf(out, static_cast<size_t>(at), static_cast<size_t>(at + kPeriodSamples));
      dip = std::max(dip, 20.0 * std::log10(level / got));
    }
    char name[64];
    std::snprintf(name, sizeof name, "hand-over on a vowel after noise, %s", placed ? "behind Autotune" : "own tracker");
    ok &= report(name, handOver > kNoise && bend <= 1.01 && dip <= 1.0,
                 "hands over %.0f ms into the vowel; peak curvature x%.4f of steady state (<= 1.01), deepest period %.2f dB under the steady level (1)",
                 (handOver - kNoise) / (kRate / 1000.0), bend, dip);
  }
  return ok;
}

// A NaN in the input does not stay behind in the level gain's running powers: once the ring has
// flushed it, the output is finite and its level is the clean run's.
bool testNanGuard() {
  const Signal in = vowel(kSungHz, 5 * kRate);
  const cv::PitchCardParams p = formantOn(kShift, 0.5f);
  const Signal clean = run(in, p);
  gFx.reset();
  Signal out(in.size());
  const int poisonAt = 2 * kRate;
  for (int i = 0; i < 5 * kRate; i += cv::kBlock) {
    Signal block(in.begin() + i, in.begin() + i + cv::kBlock);
    if (i == poisonAt) block[5] = std::numeric_limits<float>::quiet_NaN();
    gFx.process(block.data(), &out[static_cast<size_t>(i)], cv::kBlock, p);
  }
  bool finite = true;
  for (size_t i = static_cast<size_t>(3 * kRate); i < out.size(); ++i) finite = finite && std::isfinite(out[i]);
  const double off = std::fabs(db(rms(out, 4 * kRate, 5 * kRate) / rms(clean, 4 * kRate, 5 * kRate)));
  return report("nan guard", finite && off <= 0.05, "output finite from 1 s after the NaN: %.0f (1); level %.3f dB from the clean run (0.05)",
                finite ? 1.0 : 0.0, off);
}

// Autotune's correction moves through a vibrato, and the Formant voice holds one ratio for each call
// of 64 samples. Read at the middle of the call, the ratio keeps the voice on Autotune's.
bool testAlignmentVibrato() {
  const double lag = lagToAutotune(vibratoVowel(kSungHz, 4 * kRate, 40.0));
  return report("aligned through vibrato", std::fabs(lag) <= 4.0,
                "cross-correlation peaks %.2f samples from Autotune's own voice under 5 Hz vibrato of +-40 cents (0, +-4)",
                lag);
}

// A sine of amplitude 0.25 that steps from hz1 to hz2 at sample stepAt with its phase unbroken.
Signal steppedSine(double hz1, double hz2, int stepAt, int n) {
  Signal x(static_cast<size_t>(n));
  double phase = 0.0;
  for (int i = 0; i < n; ++i) {
    x[static_cast<size_t>(i)] = static_cast<float>(0.25 * std::sin(phase));
    phase += 2.0 * kPi * (i < stepAt ? hz1 : hz2) / kRate;
  }
  return x;
}

// The positive-going zero crossings of x in [from, to), in samples. x goes through two one-poles at 300 Hz
// first, so the sung fundamental alone sets them, and a crossing counts once x has dipped under a tenth of
// its 0.25 peak below zero.
std::vector<double> crossings(const Signal& x, int from, int to) {
  const double a = 1.0 - std::exp(-2.0 * kPi * 300.0 / kRate);
  double s1 = 0.0;
  double s2 = 0.0;
  double prev = 0.0;
  bool armed = false;
  std::vector<double> t;
  for (int i = 0; i < to; ++i) {
    s1 += a * (x[static_cast<size_t>(i)] - s1);
    s2 += a * (s1 - s2);
    if (i >= from) {
      if (s2 < -0.025) armed = true;
      if (armed && prev < 0.0 && s2 >= 0.0) {
        t.push_back(i - 1 + (0.0 - prev) / (s2 - prev));
        armed = false;
      }
    }
    prev = s2;
  }
  return t;
}

// Where the pitch step of x lands, in samples: the crossings before it fall on one line of time against
// cycle count and the crossings after it on another, and the step is where the two lines meet. `stepAt` is
// the step in the input; the old pitch holds to stepAt + 1000 and the new one from stepAt + 2800.
double stepArrival(const Signal& x, int stepAt) {
  const std::vector<double> t = crossings(x, stepAt - 4000, stepAt + 7000);
  auto fit = [&](double lo, double hi, double& offset, double& period) {
    double n = 0.0, sk = 0.0, st = 0.0, skk = 0.0, skt = 0.0;
    for (size_t k = 0; k < t.size(); ++k) {
      if (t[k] < lo || t[k] >= hi) continue;
      const double kk = static_cast<double>(k);
      n += 1.0;
      sk += kk;
      st += t[k];
      skk += kk * kk;
      skt += kk * t[k];
    }
    period = (n * skt - sk * st) / (n * skk - sk * sk);
    offset = (st - period * sk) / n;
  };
  double aOff = 0.0, aPer = 1.0, bOff = 0.0, bPer = 1.0;
  fit(stepAt - 4000, stepAt + 1000, aOff, aPer);
  fit(stepAt + 2800, stepAt + 7000, bOff, bPer);
  const double k = (bOff - aOff) / (aPer - bPer);
  return aOff + aPer * k;
}

// A pitch step through Autotune on with the Formant Shift card behind it: the shifted voice arrives with Autotune's
// own, within one block, where cutting from its own input would put it a grain delay and a period later.
bool testGroupLatency() {
  constexpr double kFrom = 146.8323839587038;  // D3
  constexpr double kTo = 164.81377845643496;   // E3, the next note of C major
  const int stepAt = 3 * kRate / 2;
  const Signal in = steppedSine(kFrom, kTo, stepAt, 2 * kRate);
  cv::PitchCardParams tuned;
  autotuneOn(tuned);
  cv::PitchCardParams both = formantOn(3);
  autotuneOn(both);
  const double alone = stepArrival(run(in, tuned), stepAt);
  const double behind = stepArrival(run(in, both), stepAt);
  const double plain = stepArrival(run(in, formantOn(3)), stepAt);
  const double grain = cv::PsolaVoice::kGrainDelay + kRate / kTo;
  bool ok = report("group latency", std::fabs(behind - alone) <= cv::kBlock && alone - stepAt > 0.8 * grain,
                   "SHIFT +3 behind Autotune: the step lands %.0f samples from Autotune's own at %.0f after the input (+-64, "
                   "above %.0f)",
                   behind - alone, alone - stepAt, 0.8 * grain);
  ok &= report("group latency, Autotune off", std::fabs(plain - stepAt - grain) <= 0.25 * grain,
               "SHIFT +3 alone: the step lands %.0f samples after the input, the grain delay plus a period being %.0f (+-25 %%)",
               plain - stepAt, grain);
  return ok;
}

// Runs `in` with `b` from onAt to offAt and `a` outside, in blocks of kBlock.
Signal runToggled(const Signal& in, const cv::PitchCardParams& a, const cv::PitchCardParams& b, int onAt, int offAt) {
  gFx.reset();
  Signal out(in.size());
  for (int i = 0; i + cv::kBlock <= static_cast<int>(in.size()); i += cv::kBlock) {
    gInProcess = true;
    gFx.process(&in[static_cast<size_t>(i)], &out[static_cast<size_t>(i)], cv::kBlock, i >= onAt && i < offAt ? b : a);
    gInProcess = false;
  }
  return out;
}

// Largest |x[i] - x[i - 1]| over [from, to).
double largestStep(const Signal& x, int from, int to) {
  double worst = 0.0;
  for (int i = std::max(from, 1); i < to; ++i) {
    worst = std::max(worst, std::fabs(static_cast<double>(x[static_cast<size_t>(i)]) - x[static_cast<size_t>(i - 1)]));
  }
  return worst;
}

// How far, in cents, the frequency of x over [from, to) strays from hz: the phase of x against a carrier at hz,
// averaged over four periods, advances by the stray each four periods.
double strayCents(const Signal& x, double hz, int from, int to) {
  const int taps = 4 * static_cast<int>(std::lround(kRate / hz));
  const int hop = taps;
  std::vector<std::complex<double>> z(static_cast<size_t>(to));
  std::complex<double> sum = 0.0;
  std::vector<std::complex<double>> lp(static_cast<size_t>(to));
  for (int i = 0; i < to; ++i) {
    z[static_cast<size_t>(i)] = static_cast<double>(x[static_cast<size_t>(i)]) * std::polar(1.0, -2.0 * kPi * hz * i / kRate);
    sum += z[static_cast<size_t>(i)];
    if (i >= taps) sum -= z[static_cast<size_t>(i - taps)];
    lp[static_cast<size_t>(i)] = sum;
  }
  double worst = 0.0;
  for (int i = std::max(from, 2 * taps + hop); i < to; ++i) {
    const double dphi = std::arg(lp[static_cast<size_t>(i)] * std::conj(lp[static_cast<size_t>(i - hop)]));
    const double off = dphi / (2.0 * kPi) * kRate / hop;
    worst = std::max(worst, std::fabs(1200.0 * std::log2((hz + off) / hz)));
  }
  return worst;
}

// Autotune toggled on and off under the Formant Shift card, on a 440 Hz sine (A4, a note of C major, so the
// correction is 0 and any stray pitch is the toggle's). The voice moves from the card's input to Autotune's
// corrected voice with no jump in its read position, so for 300 ms after each toggle the largest step stays
// at the settled outputs' and the pitch stays within 5 cents of 440 Hz. The toggle fades of Autotune alone
// and of the Formant Shift card alone stray by tens of cents here, as a crossfade of two delays does.
bool testAutotuneToggleUnderFormantShift() {
  constexpr double kHz = 440.0;
  const int onAt = 3 * kRate / 2 / cv::kBlock * cv::kBlock;
  const int offAt = 2 * kRate / cv::kBlock * cv::kBlock;
  const int win = 300 * kRate / 1000;
  const Signal in = tone(kHz, 3 * kRate);
  bool ok = true;
  for (int shift : {kShift, 0}) {
    cv::PitchCardParams off = formantOn(shift);
    cv::PitchCardParams on = formantOn(shift);
    autotuneOn(on);
    const Signal settledOff = runToggled(in, off, off, 0, 0);
    const Signal settledOn = runToggled(in, on, on, 0, 0);
    const Signal toggled = runToggled(in, off, on, onAt, offAt);
    double step = 0.0;
    double stray = strayCents(settledOn, kHz, kRate, 2 * kRate);
    for (int edge : {onAt, offAt}) {
      const double ref = std::max(largestStep(settledOff, edge, edge + win), largestStep(settledOn, edge, edge + win));
      step = std::max(step, largestStep(toggled, edge, edge + win) / ref);
      stray = std::max(stray, strayCents(toggled, kHz, edge, edge + win));
    }
    char name[56];
    std::snprintf(name, sizeof name, "toggle under Formant Shift, SHIFT %+d", shift);
    ok &= report(name, step <= 1.05 && stray <= 5.0,
                 "440 Hz sine, both toggles: largest step x%.3f of the settled outputs' (<= 1.05), pitch within %.2f cents (5)", step,
                 stray);
  }
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok &= testOffExact();
  ok &= testShiftZero();
  ok &= testEnvelope();
  ok &= testPitch();
  ok &= testAlignment();
  ok &= testQuickToggleKeepsVoice();
  ok &= testMixLeavesZero();
  ok &= testMixLeavesFull();
  ok &= testToggleSteps();
  ok &= testMixLaw();
  ok &= testMixHoldsLevel();
  ok &= testTrim();
  ok &= testAnyLength();
  ok &= testSilenceSkip();
  ok &= testShiftOnSwitchOn();
  ok &= testLateStart();
  ok &= testRangeFlags();
  ok &= testStandInSwitchOn();
  ok &= testHandOverTone();
  ok &= testNanGuard();
  ok &= testAlignmentVibrato();
  ok &= testGroupLatency();
  ok &= testAutotuneToggleUnderFormantShift();
  std::printf("%s formant\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
