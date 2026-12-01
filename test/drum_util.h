#pragma once

// Drum-machine stand-ins for the checks of the cards that cut grains on the tracker's period: a kick that
// glides from 150 to 50 Hz, a noisy snare and a closed hat, laid on a 120 BPM pattern, from a fixed seed so a
// run repeats bit for bit. The tracker reads a period from a few kicks and none from the hat or the snare.

#include <cmath>
#include <cstdint>
#include <vector>

#include "engine/common.h"

namespace drums {

using Signal = std::vector<float>;
constexpr double kPi = 3.14159265358979323846;
constexpr double kRate = cv::kSampleRate;

// Uniform noise in -1..1 from a 32-bit LCG.
struct Noise {
  uint32_t state = 0x13579BDFu;
  float next() {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8) * (1.0f / 8388608.0f) - 1.0f;
  }
};

// A sine gliding from f0 to f1 with time constant `glide` seconds under a decay of `decay` seconds, added at `at`.
inline void addKick(Signal& x, size_t at, double f0 = 150.0, double f1 = 50.0, double glide = 0.04, double decay = 0.08) {
  double phase = 0.0;
  for (size_t i = 0; i < static_cast<size_t>(5.0 * decay * kRate) && at + i < x.size(); ++i) {
    const double t = static_cast<double>(i) / kRate;
    phase += 2.0 * kPi * (f1 + (f0 - f1) * std::exp(-t / glide)) / kRate;
    x[at + i] += static_cast<float>(std::sin(phase) * std::exp(-t / decay));
  }
}

// Noise three times a 200 Hz body, 150 ms.
inline void addSnare(Signal& x, size_t at, Noise& r) {
  for (size_t i = 0; i < static_cast<size_t>(0.15 * kRate) && at + i < x.size(); ++i) {
    const double t = static_cast<double>(i) / kRate;
    x[at + i] += static_cast<float>(0.9 * r.next() * std::exp(-t / 0.05) + 0.3 * std::sin(2.0 * kPi * 200.0 * t) * std::exp(-t / 0.03));
  }
}

// High-passed noise, 40 ms.
inline void addHat(Signal& x, size_t at, Noise& r) {
  float p1 = 0.0f;
  float p2 = 0.0f;
  for (size_t i = 0; i < static_cast<size_t>(0.04 * kRate) && at + i < x.size(); ++i) {
    const double t = static_cast<double>(i) / kRate;
    const float n = r.next();
    x[at + i] += static_cast<float>(0.25 * (n - 2.0f * p1 + p2) * std::exp(-t / 0.012));
    p2 = p1;
    p1 = n;
  }
}

// `seconds` of the pattern at 120 BPM in eighth notes: a hat on each, kicks on 1, 4 and 5 of each bar, snares
// on 3 and 7. Peak at `peak`.
inline Signal pattern(double seconds, float peak = 0.5f) {
  Signal x(static_cast<size_t>(seconds * kRate), 0.0f);
  Noise r;
  const size_t step = static_cast<size_t>(kRate / 4.0);
  for (size_t k = 0; k * step < x.size(); ++k) {
    const size_t at = k * step;
    const size_t beat = k % 8;
    addHat(x, at, r);
    if (beat == 0 || beat == 3 || beat == 4) addKick(x, at);
    if (beat == 2 || beat == 6) addSnare(x, at, r);
  }
  float top = 0.0f;
  for (float v : x) top = std::fmax(top, std::fabs(v));
  for (float& v : x) v *= peak / top;
  return x;
}

// Kicks alone, two a second, gliding from 150 to 50 Hz, at peak `peak`.
inline Signal kicks(double seconds, float peak = 0.5f) {
  Signal x(static_cast<size_t>(seconds * kRate), 0.0f);
  for (size_t at = 0; at < x.size(); at += static_cast<size_t>(kRate / 2.0)) addKick(x, at);
  float top = 0.0f;
  for (float v : x) top = std::fmax(top, std::fabs(v));
  for (float& v : x) v *= peak / top;
  return x;
}

// The first 10 ms window from `from` where the output differs from the input by at least 30 % of the
// input's RMS, as a time in ms after `from`; -1 when none does before `to`. Windows under -60 dBFS are skipped.
inline double effectMs(const Signal& in, const Signal& out, size_t from, size_t to) {
  const size_t w = static_cast<size_t>(kRate / 100.0);
  for (size_t at = from; at + w <= to; at += w) {
    double e = 0.0;
    double d = 0.0;
    for (size_t i = at; i < at + w; ++i) {
      e += static_cast<double>(in[i]) * in[i];
      d += (static_cast<double>(out[i]) - in[i]) * (static_cast<double>(out[i]) - in[i]);
    }
    if (e / static_cast<double>(w) > 1e-6 && d >= 0.09 * e) return 1000.0 * static_cast<double>(at - from) / kRate;
  }
  return -1.0;
}

}  // namespace drums
