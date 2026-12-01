#pragma once

// Signals and measurements the reverb tests share.

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "engine/common.h"

namespace testutil {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSr = cv::kSampleRate;

using Signal = std::vector<float>;

// Uniform white noise from a linear congruential generator, so a seed always gives the same signal.
inline Signal noise(size_t n, float peak, uint32_t seed = 0x2545F491u) {
  Signal x(n);
  uint32_t r = seed;
  for (float& v : x) {
    r = r * 1664525u + 1013904223u;
    v = peak * (static_cast<float>(r >> 8) / 8388608.0f - 1.0f);
  }
  return x;
}

// 16-bit mono PCM WAV, any chunks before data. Empty on a missing or other file.
inline Signal readWav(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0) return {};
  size_t pos = 12;
  while (pos + 8 <= b.size()) {
    uint32_t len;
    std::memcpy(&len, &b[pos + 4], 4);
    if (std::memcmp(&b[pos], "data", 4) == 0) {
      const size_t n = std::min<size_t>(len, b.size() - pos - 8) / 2;
      Signal x(n);
      for (size_t i = 0; i < n; ++i) {
        int16_t s;
        std::memcpy(&s, &b[pos + 8 + 2 * i], 2);
        x[i] = static_cast<float>(s) / 32768.0f;
      }
      return x;
    }
    pos += 8 + len + (len & 1);
  }
  return {};
}

inline Signal sine(size_t n, double hz, float peak) {
  Signal x(n);
  for (size_t i = 0; i < n; ++i)
    x[i] = peak * static_cast<float>(std::sin(2.0 * kPi * hz * static_cast<double>(i) / kSr));
  return x;
}

inline Signal impulse(size_t n) {
  Signal x(n, 0.0f);
  x[0] = 1.0f;
  return x;
}

inline double rmsOf(const Signal& x, size_t from, size_t to) {
  double s = 0.0;
  for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return std::sqrt(s / static_cast<double>(to - from));
}

inline float peakOf(const Signal& x) {
  float peak = 0.0f;
  for (const float v : x) peak = std::fmax(peak, std::fabs(v));
  return peak;
}

// 10 log10 of a power ratio.
inline double db(double ratio) { return 10.0 * std::log10(ratio < 1e-30 ? 1e-30 : ratio); }

// The amplitude ratio of a level in dB.
inline double dbToLin(double dbLevel) { return std::pow(10.0, dbLevel / 20.0); }

// Largest |second difference| of x over [from, to), from taken as 2 at the least: a cut in the
// waveform shows as a spike here.
inline double peakCurvature(const Signal& x, long from, long to) {
  double worst = 0.0;
  for (long i = std::max(from, 2L); i < to; ++i) {
    const size_t k = static_cast<size_t>(i);
    worst = std::max(worst, std::fabs(static_cast<double>(x[k]) - 2.0 * x[k - 1] + x[k - 2]));
  }
  return worst;
}

inline void fft(std::vector<std::complex<double>>& a) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const std::complex<double> w = std::polar(1.0, -2.0 * kPi / static_cast<double>(len));
    for (size_t i = 0; i < n; i += len) {
      std::complex<double> wk = 1.0;
      for (size_t k = 0; k < len / 2; ++k) {
        const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * wk;
        a[i + k] = u + v;
        a[i + k + len / 2] = u - v;
        wk *= w;
      }
    }
  }
}

// Welch power spectrum over [from, to), Hann window, half overlap. size is a power of two.
inline std::vector<double> spectrum(const Signal& x, size_t from, size_t to, size_t size) {
  std::vector<double> p(size / 2 + 1, 0.0);
  std::vector<std::complex<double>> buf(size);
  for (size_t s = from; s + size <= to; s += size / 2) {
    for (size_t i = 0; i < size; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(size));
      buf[i] = w * x[s + i];
    }
    fft(buf);
    for (size_t k = 0; k < p.size(); ++k) p[k] += std::norm(buf[k]);
  }
  return p;
}

// Band loudness of x[from, to). Frames of 4096 samples, Hann window, hop 2048; a frame counts when its
// plain RMS is above -60 dBFS. Each frame's power spectrum sums into 24 critical bands, a band's loudness
// is its power to the 0.23, and a frame's loudness is the sum over the bands. The result is the mean over
// the counted frames, 0 when none count.
inline double bandLoudness(const Signal& x, size_t from, size_t to) {
  constexpr size_t kFrame = 4096, kHop = 2048;
  constexpr double kExponent = 0.23, kFloorRms = 1e-3;
  constexpr double kEdgesHz[] = {20,   100,  200,  300,  400,  510,  630,  770,  920,  1080,  1270,  1480, 1720,
                                 2000, 2320, 2700, 3150, 3700, 4400, 5300, 6400, 7700, 9500, 12000, 15500};
  constexpr size_t kBands = sizeof(kEdgesHz) / sizeof(kEdgesHz[0]) - 1;
  std::vector<int> bandOf(kFrame / 2 + 1, -1);
  for (size_t k = 0; k < bandOf.size(); ++k) {
    const double hz = static_cast<double>(k) * kSr / static_cast<double>(kFrame);
    for (size_t b = 0; b < kBands; ++b)
      if (hz >= kEdgesHz[b] && hz < kEdgesHz[b + 1]) bandOf[k] = static_cast<int>(b);
  }
  std::vector<std::complex<double>> buf(kFrame);
  double sum = 0.0;
  size_t frames = 0;
  for (size_t s = from; s + kFrame <= to; s += kHop) {
    if (rmsOf(x, s, s + kFrame) <= kFloorRms) continue;
    for (size_t i = 0; i < kFrame; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(kFrame));
      buf[i] = w * x[s + i];
    }
    fft(buf);
    double power[kBands] = {};
    for (size_t k = 0; k < bandOf.size(); ++k)
      if (bandOf[k] >= 0) power[bandOf[k]] += std::norm(buf[k]);
    for (double p : power) sum += std::pow(p, kExponent);
    ++frames;
  }
  return frames > 0 ? sum / static_cast<double>(frames) : 0.0;
}

// The broadband gain in dB that would make loudness n0 equal n1: a gain of g dB multiplies every band's
// power^0.23 by 10^(0.023 g).
inline double loudnessDb(double n1, double n0) { return std::log10(n1 / n0) / 0.023; }

// RBJ band-pass, 0 dB peak.
inline Signal bandPass(const Signal& x, double hz, double q) {
  const double w0 = 2.0 * kPi * hz / kSr;
  const double alpha = std::sin(w0) / (2.0 * q);
  const double a0 = 1.0 + alpha;
  const double b0 = alpha / a0, b2 = -alpha / a0;
  const double a1 = -2.0 * std::cos(w0) / a0, a2 = (1.0 - alpha) / a0;
  Signal y(x.size());
  double z1 = 0.0, z2 = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double v = b0 * x[i] + z1;
    z1 = -a1 * v + z2;
    z2 = b2 * x[i] - a2 * v;
    y[i] = static_cast<float>(v);
  }
  return y;
}

// Zero-phase RMS envelope: a one-pole on the square, run forward then backward.
inline Signal envelope(const Signal& x, double sec) {
  const double a = 1.0 - std::exp(-1.0 / (sec * kSr));
  std::vector<double> p(x.size());
  double s = 0.0;
  for (size_t i = 0; i < x.size(); ++i) p[i] = s += a * (static_cast<double>(x[i]) * x[i] - s);
  s = 0.0;
  for (size_t i = x.size(); i-- > 0;) p[i] = s += a * (p[i] - s);
  Signal e(x.size());
  for (size_t i = 0; i < x.size(); ++i) e[i] = static_cast<float>(std::sqrt(p[i]));
  return e;
}

// First local maximum in [0, to) within 3 dB of the window's largest value, or -1.
inline long firstPeak(const Signal& e, size_t to) {
  float top = 0.0f;
  for (size_t i = 0; i < to; ++i) top = e[i] > top ? e[i] : top;
  for (size_t i = 1; i + 1 < to; ++i)
    if (e[i] >= 0.708f * top && e[i] >= e[i - 1] && e[i] > e[i + 1]) return static_cast<long>(i);
  return -1;
}

}  // namespace testutil
