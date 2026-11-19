// Checks the tallies behind the noise bench op: pot spread and input level, with the floor for silence.

#include "support.h"

#include <cmath>
#include <cstdint>

#include "core/noise_tally.h"

namespace {

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }
bool near(float a, double b, double tol) { return near(static_cast<double>(a), b, tol); }

void checkPotTally() {
  noise::PotTally t;
  check(t.stats(1.0).reads == 0 && t.stats(1.0).rms == 0.0, "noise: an empty pot tally reads zero");
  for (int i = 0; i < 100; ++i) t.add(1272);
  noise::PotStats s = t.stats(1.0);
  check(s.reads == 100 && s.min == 1272.0 && s.max == 1272.0 && s.mean == 1272.0, "noise: constant reads give their value");
  check(s.rms == 0.0, "noise: constant reads give rms 0");

  noise::PotTally two;
  for (int i = 0; i < 50; ++i) {
    two.add(1000);
    two.add(1002);
  }
  s = two.stats(1.0);
  check(s.min == 1000.0 && s.max == 1002.0 && near(s.mean, 1001.0, 1e-9), "noise: two-value sequence min, max and mean");
  check(near(s.rms, 1.0, 1e-9), "noise: two-value sequence rms is half the gap");

  s = two.stats(0.25);  // a 14-bit ADC read on the 12-bit scale
  check(near(s.mean, 250.25, 1e-9) && near(s.rms, 0.25, 1e-9), "noise: counts scale to the 12-bit scale");

  noise::PotTally big;  // a long window of full-scale 16-bit reads must not wrap
  for (int i = 0; i < 100000; ++i) big.add(i % 2 ? 65535u : 65533u);
  check(near(big.stats(1.0).rms, 1.0, 1e-6), "noise: long window of large reads keeps its rms");
}

void checkInputTally() {
  noise::InputTally t;
  const noise::InputStats none = t.stats(48000.0f);
  check(none.blocks == 0 && none.rmsDbfs == noise::kFloorDbfs && none.peakDbfs == noise::kFloorDbfs && !none.clipped,
        "noise: an empty input window reads the floor");

  float silent[64] = {};
  for (int b = 0; b < 10; ++b) t.addBlock(silent, 64, false);
  noise::InputStats s = t.stats(48000.0f);
  check(s.peakDbfs == noise::kFloorDbfs && s.rmsDbfs == noise::kFloorDbfs && std::isfinite(s.rmsDbfs),
        "noise: silence reads the floor, never -inf or nan");
  check(s.blocks == 10 && near(s.seconds, 640.0 / 48000.0, 1e-6), "noise: blocks and window length");

  noise::InputTally sq;  // alternating +0.5 and -0.5 gives peak 0.5 and rms 0.5
  float block[64];
  for (int i = 0; i < 64; ++i) block[i] = i % 2 ? -0.5f : 0.5f;
  sq.addBlock(block, 64, false);
  sq.addBlock(block, 64, true);
  s = sq.stats(48000.0f);
  check(near(s.peakDbfs, -6.0206, 1e-3) && near(s.rmsDbfs, -6.0206, 1e-3), "noise: known block gives its peak and rms");
  check(s.clipped, "noise: a clipped block raises the flag");

  float spike[64] = {};
  spike[7] = -0.25f;
  noise::InputTally sp;
  sp.addBlock(spike, 64, false);
  check(near(sp.stats(48000.0f).peakDbfs, -12.0412, 1e-3), "noise: peak takes the magnitude of a negative sample");

  check(noise::dbfs(std::nan("")) == noise::kFloorDbfs && noise::dbfs(0.0) == noise::kFloorDbfs, "noise: dbfs floors 0 and NaN");
}

}  // namespace

void checkNoise() {
  checkPotTally();
  checkInputTally();
}
