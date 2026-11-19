// Tallies for the noise bench op. One window of raw pot reads and one window of input blocks, each
// reduced to the numbers the op prints. The code is pure.

#pragma once

#include <stdint.h>

namespace noise {

// What a window of one pot's raw ADC reads comes to, in counts of a 12-bit scale (0..4095).
struct PotStats {
  uint32_t reads = 0;
  double min = 0.0;
  double max = 0.0;
  double mean = 0.0;
  double rms = 0.0;  // rms deviation from the mean
};

// Integer sums of raw reads in the ADC's own counts. The 64-bit sums hold hours of reads.
struct PotTally {
  uint32_t reads = 0;
  uint32_t min = 0;
  uint32_t max = 0;
  uint64_t sum = 0;
  uint64_t sumSquares = 0;

  void add(uint32_t counts);

  // `toTwelveBit` scales the ADC's counts to the 12-bit scale (1.0 for a 12-bit ADC).
  PotStats stats(double toTwelveBit) const;
};

// What a window of input blocks comes to.
struct InputStats {
  float peakDbfs = 0.0f;
  float rmsDbfs = 0.0f;
  uint32_t blocks = 0;
  float seconds = 0.0f;
  bool clipped = false;
};

// Tallied by the audio interrupt: a few compares and adds per block, no heap, no calls out.
struct InputTally {
  float peak = 0.0f;  // largest |x|, full scale 1.0
  double sumSquares = 0.0;
  uint32_t samples = 0;
  uint32_t blocks = 0;
  bool clipped = false;

  // Takes one block of `n` input samples and whether the clip detector fired on it.
  void addBlock(const float* in, int n, bool clip);

  InputStats stats(float sampleRateHz) const;
};

// dB relative to full scale for an amplitude. An amplitude at or below 1e-10, or NaN, reads kFloorDbfs.
constexpr float kFloorDbfs = -200.0f;
float dbfs(double amplitude);

}  // namespace noise
