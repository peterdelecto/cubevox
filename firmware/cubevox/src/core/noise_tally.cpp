#include "core/noise_tally.h"

#include <math.h>

namespace noise {

namespace {

constexpr double kMinAmplitude = 1e-10;  // -200 dBFS

}  // namespace

float dbfs(double amplitude) {
  if (!(amplitude > kMinAmplitude)) return kFloorDbfs;  // also catches NaN
  return static_cast<float>(20.0 * log10(amplitude));
}

void PotTally::add(uint32_t counts) {
  if (reads == 0 || counts < min) min = counts;
  if (reads == 0 || counts > max) max = counts;
  ++reads;
  sum += counts;
  sumSquares += static_cast<uint64_t>(counts) * counts;
}

PotStats PotTally::stats(double toTwelveBit) const {
  PotStats out;
  out.reads = reads;
  if (reads == 0) return out;
  const double n = static_cast<double>(reads);
  const double mean = static_cast<double>(sum) / n;
  const double variance = static_cast<double>(sumSquares) / n - mean * mean;
  out.min = static_cast<double>(min) * toTwelveBit;
  out.max = static_cast<double>(max) * toTwelveBit;
  out.mean = mean * toTwelveBit;
  out.rms = variance > 0.0 ? sqrt(variance) * toTwelveBit : 0.0;
  return out;
}

void InputTally::addBlock(const float* in, int n, bool clip) {
  float blockSumSquares = 0.0f;
  for (int i = 0; i < n; ++i) {
    const float a = in[i] < 0.0f ? -in[i] : in[i];
    if (a > peak) peak = a;
    blockSumSquares += in[i] * in[i];
  }
  sumSquares += static_cast<double>(blockSumSquares);
  samples += static_cast<uint32_t>(n);
  ++blocks;
  if (clip) clipped = true;
}

InputStats InputTally::stats(float sampleRateHz) const {
  InputStats out;
  out.blocks = blocks;
  out.clipped = clipped;
  out.peakDbfs = dbfs(static_cast<double>(peak));
  if (samples == 0) {
    out.rmsDbfs = kFloorDbfs;
    return out;
  }
  out.rmsDbfs = dbfs(sqrt(sumSquares / static_cast<double>(samples)));
  out.seconds = static_cast<float>(samples) / sampleRateHz;
  return out;
}

}  // namespace noise
