// Checks the runtime face end to end on the host. Covers the dissolve frames against the proof
// renderer, the readout flowing in and out and leaving with its card, the menu on top and the input
// it takes once the face draws, the tick gate, the burn-in walk, the DEBUG load figure, the voice at
// three levels and the input bar beside the output scope against the proof renderer. The proof
// PGMs go to build/oled-*.pgm.

#include "support.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/canvas.h"
#include "core/fonts.h"
#include "core/layout.h"
#include "core/level.h"
#include "core/panel.h"
#include "core/registry.h"
#include "core/scope.h"
#include "core/settings.h"
#include "ui/face.h"
#include "ui/gui.h"
#include "ui/menu.h"
#include "ui/screens.h"

namespace {

bool lit(const Canvas& c, int x, int y) { return ((c.page(y / 8)[x] >> (y % 8)) & 1) != 0; }

bool sameCanvas(const Canvas& a, const Canvas& b) {
  for (int p = 0; p < kCanvasPages; ++p) {
    if (std::memcmp(a.page(p), b.page(p), kCanvasWidth) != 0) return false;
  }
  return true;
}

// Each pixel of the new screen where its Bayer threshold is below `level` of 64, the rest from the
// old one. This is the per-pixel definition the per-byte masks must agree with.
Canvas blend(const Canvas& from, const Canvas& to, int level) {
  Canvas r;
  for (int y = 0; y < kCanvasHeight; ++y) {
    for (int x = 0; x < kCanvasWidth; ++x) r.setPixel(x, y, bayerLit(x, y, level) ? lit(to, x, y) : lit(from, x, y));
  }
  return r;
}

// Step 1 and step 2 of a 3-part dissolve light 21 and 43 of the 64 thresholds.
constexpr int kStep1Level = 21;
constexpr int kStep2Level = 43;

// The input meter, drawn from its definition. The box is columns 5 to 20 and rows 8 to 56, 1 px wide.
// Each segment is 2 rows tall at columns 6 to 19, the lowest on rows 54 and 55, with 1 row of gap
// above it. The range mark is columns 4 and 21 over rows 21 to 34. The walk moves the whole meter by
// (dx, dy).
void addMeterBox(Canvas& c, int dx = 0, int dy = 0) {
  c.fillRect(4 + dx, 21 + dy, 1, 14, true);
  c.fillRect(21 + dx, 21 + dy, 1, 14, true);
  c.fillRect(5 + dx, 8 + dy, 16, 1, true);
  c.fillRect(5 + dx, 56 + dy, 16, 1, true);
  c.fillRect(5 + dx, 8 + dy, 1, 49, true);
  c.fillRect(20 + dx, 8 + dy, 1, 49, true);
}

void addSegments(Canvas& c, int lit, int dx = 0, int dy = 0) {
  for (int n = 0; n < lit; ++n) c.fillRect(6 + dx, 54 - 3 * n + dy, 14, 2, true);
}

// The voice screen in silence, which is the horizon line from the scope's first column, column 24,
// to its last, column 126, and the empty meter box. The walk moves both.
Canvas lineScreen(int dx = 0, int dy = 0) {
  Canvas c;
  c.fillRect(24 + dx, 32 + dy, 103, 1, true);
  addMeterBox(c, dx, dy);
  return c;
}

// The silent voice screen with the banner of `role` over it.
Canvas lineBanner(TopSwitch role) {
  Canvas c = lineScreen();
  drawTopSwitchBanner(c, role, Walk{0, 0});
  return c;
}

Canvas fullScreen() {
  Canvas c;
  c.fillRect(0, 0, kCanvasWidth, kCanvasHeight, true);
  return c;
}

level::InputEnergy energyOfRms(float rms) {
  level::InputEnergy e;
  e.samples = 1920;  // one tick of audio at 48 kHz
  e.sumSquares = rms * rms * static_cast<float>(e.samples);
  return e;
}

float dbToLinear(float db) { return std::pow(10.0f, db / 20.0f); }

// Sample `n` of a 150 Hz tone of RMS `rms` at 48 kHz, which is 320 samples a cycle, so a UI tick of
// 1920 samples holds 6 whole cycles and its RMS is `rms`.
float toneSample(float rms, uint32_t n) {
  constexpr float kTwoPi = 6.28318530717958647692f;
  const float turns = static_cast<float>(n % 320u) / 320.0f;
  return 1.41421356f * rms * std::sin(kTwoPi * turns);
}

// The rows a 150 Hz tone of RMS `rmsDb` reaches against a scale of `scaleDb` (the sample magnitude on
// row 10 or 54, in dBFS): its peak over the scale, times 22 rows, rounded and clipped to 22.
int expectedRows(float rmsDb, float scaleDb) {
  const double peak = 1.41421356 * std::pow(10.0, static_cast<double>(rmsDb) / 20.0);
  const double scale = std::pow(10.0, static_cast<double>(scaleDb) / 20.0);
  return std::min(kScopeHalfRows, static_cast<int>(std::floor(kScopeHalfRows * peak / scale + 0.5)));
}

// The scale of a 150 Hz tone of RMS `rmsDb` in dBFS: its peak.
float peakDb(float rmsDb) { return rmsDb + 3.0103f; }

// The rows the trace reaches above and below the horizon, over columns 24 to 126.
struct Reach {
  int up = 0;
  int down = 0;
};

Reach traceReach(const Canvas& c) {
  Reach r;
  for (int x = 24; x <= 126; ++x) {
    for (int y = 0; y < kCanvasHeight; ++y) {
      if (!lit(c, x, y)) continue;
      if (y < 32) r.up = std::max(r.up, 32 - y);
      if (y > 32) r.down = std::max(r.down, y - 32);
    }
  }
  return r;
}

// Echo time of 160 ms, as a knob position.
const float kTime160 = std::log(160.0f / cv::Slapback::kTimeMinMs) / std::log(cv::Slapback::kTimeMaxMs / cv::Slapback::kTimeMinMs);

// The face with the state the sketch gives it.
struct FaceRig {
  Face face;
  Menu menu;
  Layout layout = defaultLayout();
  PanelReading panel;
  Settings settings;
  Canvas live;
  uint32_t now = 1000;
  bool switchOn = false;
  int loadPercent = 0;

  uint8_t heldMask = 0;

  UiContext ctx() const { return UiContext{layout, panel, settings, switchOn, loadPercent, heldMask}; }

  ScopeRing ring;
  uint32_t sampleAt = 0;  // the next sample of the output tone

  // Writes one tick of the chain output into the ring: 30 blocks of a 150 Hz tone at `rms`, or
  // silence for 0. The tone keeps its phase from tick to tick.
  void writeTick(float rms) {
    constexpr int kBlocksPerTick = kUiTickMs * cv::kSampleRate / 1000 / cv::kBlock;
    for (int b = 0; b < kBlocksPerTick; ++b) {
      if (!(rms > 0.0f)) {
        ring.writeSilence();
        sampleAt += cv::kBlock;
        continue;
      }
      std::array<float, cv::kBlock> block;
      for (float& v : block) {
        v = toneSample(rms, sampleAt++);
      }
      ring.write(block.data());
    }
  }

  // One UI tick, 40 ms on, with the output at `outRms` (the scope) and the input at `inRms` (the bar).
  void tick(float outRms = 0.0f, float inRms = 0.0f) {
    now += kUiTickMs;
    writeTick(outRms);
    face.tick(now, ctx(), energyOfRms(inRms), ring, menu, live);
  }

  void ticks(int n, float outRms = 0.0f, float inRms = 0.0f) {
    for (int i = 0; i < n; ++i) tick(outRms, inRms);
  }

  // Ticks until the next one would land `ms` after `since`.
  void runUntil(uint32_t since, uint32_t ms) {
    while (now + kUiTickMs - since < ms) tick();
  }

  // Moves a knob to `reading` (0..1, or a step index) and tells the face.
  void turn(int slot, int knob, float reading) {
    panel.knob[static_cast<size_t>(slot)][static_cast<size_t>(knob)] = reading;
    LastMoved moved;
    moved.slot = static_cast<int8_t>(slot);
    moved.knobB = knob == 1;
    face.knobMoved(layout, panel, moved, now);
  }

  // Flips a slot's toggle and tells the face.
  void flip(int slot, bool on) {
    panel.toggle[static_cast<size_t>(slot)] = on;
    face.toggleFlipped(layout, ToggleFlip{static_cast<int8_t>(slot), on}, now);
  }
};

// The toggle readout screen of `slot`.
Canvas toggleScreen(const Layout& layout, int slot, bool on) {
  ReadoutView v;
  v.slot = slot;
  v.card = cardDesc(layout.card[static_cast<size_t>(slot)]).name;
  v.toggle = true;
  v.on = on;
  Canvas screen;
  renderReadout(screen, v);
  return screen;
}

// The readout screen of `slot` and `knob` at `shown`.
Canvas readoutScreen(const Layout& layout, int slot, int knob, float shown) {
  const Card c = layout.card[static_cast<size_t>(slot)];
  ReadoutView v;
  v.slot = slot;
  v.card = cardDesc(c).name;
  v.knob = knobDesc(c, knob);
  v.shown = shown;
  v.target = static_cast<int>(std::lround(shown));
  Canvas screen;
  renderReadout(screen, v);
  return screen;
}

void checkMuteShowsBanner() {
  FaceRig r;
  r.tick();
  check(sameCanvas(r.live, lineScreen()), "face: a silent voice is the horizon line");
  r.switchOn = true;
  r.ticks(3);
  check(sameCanvas(r.live, lineBanner(TopSwitch::Mute)), "face: mute shows the banner over the voice screen");
  r.ticks(10);
  check(sameCanvas(r.live, lineBanner(TopSwitch::Mute)), "face: the MUTED banner holds still on the voice screen");
}

void checkReadoutReplacedAgainstProof() {
  FaceRig r;
  r.tick();
  r.turn(4, 0, kTime160);
  r.ticks(5);
  check(sameCanvas(r.live, readoutScreen(r.layout, 4, 0, 160.0f)), "face: the first readout settles on 160 MS");

  r.turn(2, 0, 12.0f);  // pitch shift semitones, step 12 is 0 ST
  r.tick();
  check(matchesGolden(r.live, "switch-1"), "face: one slot's readout replaced by another's, step 1 matches the proof frame");
  r.tick();
  check(matchesGolden(r.live, "switch-2"), "face: that replacement, step 2 matches the proof frame");
  r.tick();
  check(matchesGolden(r.live, "switch-3"), "face: that replacement ends on the new readout");
}

// The per-byte masks against the per-pixel definition, and step 2 mixing from the old screen.
void checkReadoutInAndOut() {
  FaceRig r;
  r.ticks(3);
  const Canvas voice = r.live;
  r.turn(4, 0, kTime160);
  const uint32_t touched = r.now;
  const Canvas readout = readoutScreen(r.layout, 4, 0, 160.0f);
  r.tick();
  check(sameCanvas(r.live, blend(voice, readout, kStep1Level)), "face: readout in, step 1 lights 21 of 64 thresholds of the new screen");
  r.tick();
  check(sameCanvas(r.live, blend(voice, readout, kStep2Level)), "face: readout in, step 2 mixes from the old screen, not from step 1");
  r.tick();
  check(sameCanvas(r.live, readout), "face: readout in ends on the readout");
  writePgm(r.live, "oled-readout-160ms.pgm");

  r.runUntil(touched, kReadoutHoldMs);
  check(r.now - touched == kReadoutHoldMs - kUiTickMs && sameCanvas(r.live, readout), "face: the readout is still up 1960 ms after the move");
  r.tick();
  check(sameCanvas(r.live, blend(readout, lineScreen(), kStep1Level)), "face: readout out, step 1 at 2000 ms");
  r.tick();
  check(sameCanvas(r.live, blend(readout, lineScreen(), kStep2Level)), "face: readout out, step 2");
  r.tick();
  check(sameCanvas(r.live, lineScreen()), "face: readout out ends on the voice");
}

// Slot 6 is Distortion in the default layout. A flip dissolves the readout in, the next flip on
// the same slot changes the word in place, and the hold ends on the voice.
void checkToggleAgainstProof() {
  FaceRig r;
  r.ticks(3);
  r.flip(5, true);
  const Canvas on = toggleScreen(r.layout, 5, true);
  r.tick();
  check(sameCanvas(r.live, blend(lineScreen(), on, kStep1Level)), "face: a flip dissolves the ON readout in, step 1");
  r.tick();
  check(sameCanvas(r.live, blend(lineScreen(), on, kStep2Level)), "face: a flip dissolves the ON readout in, step 2");
  r.tick();
  check(matchesGolden(r.live, "toggle-on"), "face: the ON readout matches the proof frame");
  check(sameCanvas(r.live, on), "face: the ON readout is the renderer's toggle screen");

  r.ticks(10);
  r.flip(5, false);
  const uint32_t flipped = r.now;
  r.tick();
  check(matchesGolden(r.live, "toggle-off"), "face: a second flip on the slot shows OFF in place, matching the proof frame");

  r.runUntil(flipped, kReadoutHoldMs);
  check(matchesGolden(r.live, "toggle-off"), "face: OFF is still up 1960 ms after the flip");
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: the toggle readout leaves for the voice 2 s after the flip");
}

void checkToggleOverMuted() {
  FaceRig r;
  r.switchOn = true;
  r.ticks(5);
  const Canvas word = r.live;
  r.flip(3, false);
  const uint32_t flipped = r.now;
  r.ticks(3);
  check(sameCanvas(r.live, toggleScreen(r.layout, 3, false)), "face: a flip while muted shows its readout");
  r.runUntil(flipped, kReadoutHoldMs);
  r.ticks(3);
  check(sameCanvas(r.live, word), "face: the toggle readout falls back to the voice screen with the MUTED banner");
}

void checkToggleGuards() {
  FaceRig r;
  r.ticks(3);
  r.layout.card[3] = Card::Empty;
  r.flip(3, true);
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: a flip on a slot with no card raises no readout");

  const ToggleFlip none;  // slot -1
  r.face.toggleFlipped(r.layout, none, r.now);
  r.face.toggleFlipped(r.layout, ToggleFlip{static_cast<int8_t>(kSlotCount), true}, r.now);
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: a flip with no slot or a slot past the panel raises no readout");

  r.layout = defaultLayout();
  r.flip(5, true);
  r.ticks(4);
  const Canvas readout = r.live;
  r.layout.card[2] = Card::Unison;
  r.ticks(2);
  check(sameCanvas(r.live, readout), "face: a new card in another slot leaves the toggle readout up");
  r.layout.card[5] = Card::FeedbackTame;
  r.tick();
  check(sameCanvas(r.live, blend(readout, lineScreen(), kStep1Level)), "face: a new card in the toggle's slot dissolves the readout away at once");
  r.ticks(2);
  check(sameCanvas(r.live, lineScreen()), "face: and the voice settles with no readout of the new card");
}

void checkMutedReadout() {
  FaceRig r;
  r.switchOn = true;
  r.ticks(5);
  check(sameCanvas(r.live, lineBanner(TopSwitch::Mute)), "face: muted rests on the voice screen with the banner");
  const Canvas word = r.live;
  r.turn(6, 0, 0.5f);
  const uint32_t touched = r.now;
  r.ticks(3);
  check(sameCanvas(r.live, readoutScreen(r.layout, 6, 0, -35.0f)), "face: a knob turned while muted shows its readout");
  r.runUntil(touched, kReadoutHoldMs);
  r.ticks(3);
  check(sameCanvas(r.live, word), "face: the readout falls back to the voice screen with the MUTED banner");
}

bool meterShows(const Canvas& c, int segments);

// The drive of checkFaceBanner: a tone at -12 dBFS on the scope and -23 dBFS on the meter.
constexpr int kBannerSettleTicks = 10;

// A rig on `role`, settled on the drive with the switch at `engaged`.
void driveBannerRig(FaceRig& r, TopSwitch role, bool engaged, int ticks) {
  r.settings.topSwitch = role;
  r.switchOn = engaged;
  r.ticks(ticks, dbToLinear(-12.0f), dbToLinear(-23.0f));
}

// The switch on keeps the voice screen: the meter, the clip mark and the trace stay live and the banner
// covers only its bar and the dark row under it. It comes and goes by the dissolve. Runs for `role`.
void checkFaceBanner(TopSwitch role, const char* pgm) {
  const std::string name = std::string("banner (") + topSwitchWord(role) + "): ";
  FaceRig off;
  driveBannerRig(off, role, false, kBannerSettleTicks);
  FaceRig on;
  driveBannerRig(on, role, false, kBannerSettleTicks);
  const Canvas before = on.live;
  check(sameCanvas(before, off.live), (name + "with the switch off the role shows the plain voice screen").c_str());

  // The dissolve from the voice to the banner, 2 frames and then settled.
  on.switchOn = true;
  on.tick(dbToLinear(-12.0f), dbToLinear(-23.0f));
  FaceRig target;
  driveBannerRig(target, role, false, kBannerSettleTicks);
  target.switchOn = true;
  target.ticks(3, dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(sameCanvas(on.live, blend(before, target.live, kStep1Level)), (name + "the banner's first dissolve frame blends the voice toward the banner").c_str());
  on.tick(dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(sameCanvas(on.live, blend(before, target.live, kStep2Level)), (name + "the second dissolve frame blends further").c_str());
  on.tick(dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(sameCanvas(on.live, target.live), (name + "the dissolve ends on the banner frame").c_str());
  on.ticks(10, dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(sameCanvas(on.live, target.live), (name + "the banner holds still").c_str());

  // Same drive without the switch: the banner changes only the bar and the dark row under it.
  off.ticks(14, dbToLinear(-12.0f), dbToLinear(-23.0f));
  bool outside = true;
  bool wordLit = false;
  bool barEdgeDark = true;
  for (int y = 0; y < kCanvasHeight; ++y) {
    for (int x = 0; x < kCanvasWidth; ++x) {
      const bool inBand = x >= kScopeLeftX && x <= kScopeRightX && y >= kBannerTopY && y <= kBannerTopY + kBannerBarRows;
      if (!inBand) outside = outside && lit(on.live, x, y) == lit(off.live, x, y);
      if (!inBand) continue;
      if (lit(on.live, x, y)) {
        wordLit = true;
        barEdgeDark = barEdgeDark && y > kBannerTopY && y < kBannerTopY + kBannerBarRows - 1;
      }
    }
  }
  check(outside && wordLit && barEdgeDark, (name + "outside the bar and its dark row the frame is the one without the banner").c_str());
  check(meterShows(on.live, 9), (name + "the meter box and its 9 segments stay live").c_str());
  check(traceReach(on.live).down == expectedRows(-12.0f, peakDb(-12.0f)) && traceReach(on.live).up >= kBannerTopY, (name + "the trace stays live").c_str());

  // The banner leaves by the dissolve and the voice screen returns.
  on.switchOn = false;
  on.tick(dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(!sameCanvas(on.live, target.live) && !sameCanvas(on.live, off.live), (name + "leaving starts a dissolve").c_str());
  on.ticks(2, dbToLinear(-12.0f), dbToLinear(-23.0f));
  check(sameCanvas(on.live, off.live), (name + "the voice screen returns once the dissolve ends").c_str());
  writePgm(target.live, pgm);
}

// A knob readout covers the banner and gives it back. Runs for `role`.
void checkBannerUnderReadout(TopSwitch role, const char* pgm) {
  const std::string name = std::string("banner (") + topSwitchWord(role) + "): ";
  FaceRig r;
  driveBannerRig(r, role, true, kBannerSettleTicks);
  const uint32_t touched = r.now;
  r.turn(4, 0, kTime160);
  r.ticks(3);
  check(sameCanvas(r.live, readoutScreen(r.layout, 4, 0, 160.0f)), (name + "a readout covers the voice screen and its banner").c_str());
  r.runUntil(touched, kReadoutHoldMs);
  r.ticks(4, dbToLinear(-12.0f), dbToLinear(-23.0f));
  FaceRig want;
  driveBannerRig(want, role, true, kBannerSettleTicks + 4);
  // The trace never reaches the bar's pixels, so the bar and its dark row are the same in both frames.
  bool band = true;
  for (int y = kBannerTopY; y <= kBannerTopY + kBannerBarRows; ++y) {
    for (int x = kScopeLeftX; x <= kScopeRightX; ++x) band = band && lit(r.live, x, y) == lit(want.live, x, y);
  }
  bool wordBack = false;
  for (int y = kBannerTopY; y < kBannerTopY + kBannerBarRows; ++y) {
    for (int x = kScopeLeftX; x <= kScopeRightX; ++x) wordBack = wordBack || lit(r.live, x, y);
  }
  check(band && wordBack && !lit(r.live, kScopeLeftX, kBannerTopY), (name + "after the readout the voice screen returns with the banner").c_str());

  // With an OVERLOAD held the banner drops one blank row under the row and the meter box stays whole.
  FaceRig held;
  driveBannerRig(held, role, true, kBannerSettleTicks);
  held.heldMask = 1u << 7;
  held.ticks(4, dbToLinear(-12.0f), dbToLinear(-23.0f));
  bool barRows = true;
  for (int y = kBannerLoweredTopY; y < kBannerLoweredTopY + kBannerBarRows; ++y) {
    barRows = barRows && !lit(held.live, kScopeLeftX, y) && !lit(held.live, kScopeRightX, y);
  }
  bool wordLit = false;
  for (int y = kBannerLoweredTopY; y < kBannerLoweredTopY + kBannerBarRows; ++y) {
    for (int x = kScopeLeftX; x <= kScopeRightX; ++x) wordLit = wordLit || lit(held.live, x, y);
  }
  barRows = barRows && wordLit;
  bool darkRow = true;
  for (int x = kScopeLeftX; x <= kScopeRightX; ++x) darkRow = darkRow && !lit(held.live, x, kBannerLoweredTopY + kBannerBarRows);
  bool boxWhole = true;
  for (int y = kMeterBoxTopY; y <= kMeterBoxBottomY; ++y) boxWhole = boxWhole && lit(held.live, kMeterBoxLeftX, y) && lit(held.live, kMeterBoxRightX, y);
  check(barRows && darkRow && boxWhole, (name + "with an OVERLOAD held the bar sits on rows 9 to 22 and the meter stays whole").c_str());
  Canvas rowOnly;
  rowOnly.drawText(1, 1, font5x7(), "OVERLOAD: SPRING");
  bool rowShows = true;
  for (int y = 1; y <= 7; ++y) {
    for (int x = 1; x < 1 + Canvas::textWidth(font5x7(), "OVERLOAD: SPRING"); ++x) rowShows = rowShows && lit(held.live, x, y) == lit(rowOnly, x, y);
  }
  check(rowShows, (name + "with an OVERLOAD held the row stays on rows 1 to 7").c_str());
  writePgm(held.live, pgm);
}

UiInput clickInput() {
  UiInput click;
  click.click = true;
  return click;
}

// Opens the menu over a settled readout and returns the frame the face must then show, which `ref`
// draws from the same input. `readout` gets the frame the panel held before.
Canvas openMenuOverReadout(FaceRig& r, Menu& ref, Canvas& readout) {
  ref.listen();
  r.ticks(3);
  r.turn(4, 0, kTime160);
  r.ticks(4);
  readout = r.live;
  r.menu.update(clickInput(), r.now, r.layout);
  ref.update(clickInput(), r.now, r.layout);
  Canvas menuScreen;
  ref.draw(r.ctx(), menuScreen);
  return menuScreen;
}

void checkMenuOnTop() {
  FaceRig r;
  Menu ref;
  Canvas readout;
  const Canvas menuScreen = openMenuOverReadout(r, ref, readout);
  r.tick();
  check(sameCanvas(r.live, blend(readout, menuScreen, kStep1Level)), "face: an open menu dissolves in over the readout, step 1");
  r.tick();
  check(sameCanvas(r.live, blend(readout, menuScreen, kStep2Level)), "face: an open menu dissolves in over the readout, step 2");
  r.tick();
  check(sameCanvas(r.live, menuScreen), "face: the open menu settles on the menu's own frame");
  writePgm(r.live, "oled-face-menu.pgm");

  // A knob under the open menu leaves it alone, and so does the hold running out.
  r.turn(4, 0, kTime160 + 0.1f);
  r.ticks(80);
  check(sameCanvas(r.live, menuScreen), "face: the menu stays while a knob moves and the hold runs out");
}

// The menu's own redraws show at the next tick, and closing it dissolves back to the voice.
void checkMenuMovesAndCloses() {
  FaceRig r;
  Menu ref;
  Canvas readout;
  const Canvas menuScreen = openMenuOverReadout(r, ref, readout);
  r.ticks(80);  // the readout's hold runs out under the menu

  UiInput down;
  down.detents = 1;
  r.menu.update(down, r.now, r.layout);
  ref.update(down, r.now, r.layout);
  Canvas moved;
  ref.draw(r.ctx(), moved);
  r.tick();
  check(sameCanvas(r.live, moved) && !sameCanvas(moved, menuScreen), "face: a cursor move shows at the next tick, with no dissolve");

  UiInput toExit;
  toExit.detents = 11;  // from the second item to Exit, the thirteenth
  r.menu.update(toExit, r.now, r.layout);
  r.menu.update(clickInput(), r.now, r.layout);
  check(!r.menu.open(), "face: Exit closed the menu");
  const Canvas lastMenu = r.live;
  r.tick();
  check(sameCanvas(r.live, blend(lastMenu, lineScreen(), kStep1Level)), "face: the closed menu dissolves back to the voice");
  r.ticks(2);
  check(sameCanvas(r.live, lineScreen()), "face: and the voice settles");
}

// The menu listens once the face has drawn. Before that the boot splash is up and nobody could see
// what a click opened.
void checkMenuListensOnceFaceDraws() {
  FaceRig r;
  check(r.menu.update(clickInput(), r.now, r.layout) == UiAction::None && !r.menu.open(), "face: before its first tick a click opens no menu");
  r.tick();
  r.menu.update(clickInput(), r.now, r.layout);
  check(r.menu.open(), "face: after its first tick a click opens the menu");
}

// A readout belongs to the card its knob was on. When a new layout puts another card in that slot, the
// readout leaves at the next tick instead of showing the old number under the new card's name.
void checkReadoutLeavesWithItsCard() {
  FaceRig r;
  r.ticks(3);
  r.turn(4, 0, kTime160);
  r.ticks(4);
  const Canvas readout = r.live;
  r.layout.card[2] = Card::Unison;
  r.ticks(2);
  check(sameCanvas(r.live, readout), "face: a new card in another slot leaves the readout up");
  r.layout.card[4] = Card::Distortion;
  r.tick();
  check(sameCanvas(r.live, blend(readout, lineScreen(), kStep1Level)), "face: a new card in the readout's slot dissolves it away at once");
  r.ticks(2);
  check(sameCanvas(r.live, lineScreen()), "face: and the voice settles with no readout of the new card");
}

// The menu caches its last frame. Reopening it after another screen drew in between must still show it.
void checkMenuReopens() {
  FaceRig r;
  Menu ref;
  ref.listen();
  r.ticks(3);
  UiInput click;
  click.click = true;
  UiInput toExit;
  toExit.detents = 12;  // from the first item to Exit, the thirteenth
  for (int round = 0; round < 3; ++round) {
    r.menu.update(click, r.now, r.layout);
    ref.update(click, r.now, r.layout);
    Canvas menuScreen;
    ref.invalidate();
    ref.draw(r.ctx(), menuScreen);
    r.ticks(4);
    check(sameCanvas(r.live, menuScreen), "face: the menu shows again each time it opens");

    r.menu.update(toExit, r.now, r.layout);
    r.menu.update(click, r.now, r.layout);
    ref.update(toExit, r.now, r.layout);
    ref.update(click, r.now, r.layout);
    r.ticks(4);
    check(!r.menu.open() && sameCanvas(r.live, lineScreen()), "face: the voice shows again each time it closes");
  }
}

void checkTickGate() {
  FaceRig r;
  check(!r.face.due(10, r.live), "face: no tick while the panel still has pages to send");
  clearAllDirty(r.live);
  check(!r.face.due(10, r.live), "face: no tick before 40 ms have passed");
  check(r.face.due(40, r.live), "face: a tick is due 40 ms in once the pages are sent");
  check(!r.face.due(41, r.live) && !r.face.due(79, r.live), "face: one tick per 40 ms");
  r.live.fillRect(0, 0, 4, 4, true);
  check(!r.face.due(80, r.live), "face: a due tick waits while a page is dirty");
  clearAllDirty(r.live);
  check(r.face.due(81, r.live), "face: and runs as soon as the page is sent");
}

void checkQuietFrames() {
  FaceRig r;
  r.ticks(5);
  clearAllDirty(r.live);
  r.ticks(3);
  check(r.live.dirtyPages() == 0, "face: a silent voice sends no page to the panel");

  r.turn(4, 0, kTime160);
  r.ticks(4);
  clearAllDirty(r.live);
  r.ticks(10);
  check(r.live.dirtyPages() == 0, "face: a settled readout sends no page to the panel");
}

void checkInvalidate() {
  FaceRig r;
  r.ticks(4);
  const Canvas other = fullScreen();  // something else drew on the panel
  r.live.copyFrom(other);
  r.face.invalidate();
  r.tick();
  check(sameCanvas(r.live, blend(other, lineScreen(), kStep1Level)), "face: invalidate dissolves from what the other owner left, step 1");
  r.tick();
  check(sameCanvas(r.live, blend(other, lineScreen(), kStep2Level)), "face: invalidate, step 2");
  r.tick();
  check(sameCanvas(r.live, lineScreen()), "face: and the dissolve ends on the voice");
}

void checkKnobMovedGuards() {
  FaceRig r;
  r.ticks(3);
  r.layout.card[3] = Card::Empty;
  r.turn(3, 0, 0.5f);
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: a slot with no card raises no readout");

  const LastMoved none;  // slot -1
  r.face.knobMoved(r.layout, r.panel, none, r.now);
  LastMoved far;
  far.slot = kSlotCount;
  r.face.knobMoved(r.layout, r.panel, far, r.now);
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: a move with no slot or a slot past the panel raises no readout");

  r.layout = defaultLayout();
  r.turn(2, 0, 24.0f);  // +12 ST
  r.ticks(4);
  check(sameCanvas(r.live, readoutScreen(r.layout, 2, 0, 12.0f)), "face: a stepped knob reads its step as a signed number");
}

// The scale falls 3 dB a frame, not by real time, so a tick that comes late draws the same as one on
// time. After a loud tick at 0 dBFS RMS (peak +3 dBFS), a tone at -6 dBFS RMS draws against a scale
// 3 dB under that peak.
void checkLateTick() {
  FaceRig onTime;
  FaceRig late;
  onTime.ticks(3);
  late.ticks(3);
  onTime.tick(1.0f);
  late.tick(1.0f);
  onTime.tick(dbToLinear(-6.0f));
  late.now += 440;  // this tick lands 480 ms after the loud one
  late.tick(dbToLinear(-6.0f));

  const auto reaches = [](const Canvas& c, int h) {
    const Reach r = traceReach(c);
    return r.up == h && r.down == h;
  };
  const int rows = expectedRows(-6.0f, peakDb(0.0f) - 3.0f);
  check(rows < kScopeHalfRows && reaches(onTime.live, rows),
        ("face: 40 ms after a loud tick, a tone 3 dB quieter reaches " + std::to_string(rows) + " rows").c_str());
  check(reaches(late.live, rows),
        ("face: 480 ms after it, when the tick came late, the same tone reaches the same " + std::to_string(rows) + " rows").c_str());
}

void checkWalkOnPanel() {
  FaceRig r;
  r.ticks(10);
  check(sameCanvas(r.live, lineScreen()), "face: the voice starts unshifted");
  r.ticks(static_cast<int>(kWalkStepMs / kUiTickMs) + 10);
  check(sameCanvas(r.live, lineScreen(1, 0)), "face: after 60 s the voice and its meter box move 1 px, with no dissolve");
  r.ticks(static_cast<int>(kWalkStepMs / kUiTickMs));
  check(sameCanvas(r.live, lineScreen(1, 1)), "face: after 120 s they move 1 px more");
}

// Pixels of `a` that differ from `b`, as the box (x0, y0, x1, y1) that holds them all, or false when
// the canvases are the same. Lets a test say where a figure went without drawing it again.
bool diffBox(const Canvas& a, const Canvas& b, int& x0, int& y0, int& x1, int& y1) {
  x0 = kCanvasWidth;
  y0 = kCanvasHeight;
  x1 = -1;
  y1 = -1;
  for (int y = 0; y < kCanvasHeight; ++y) {
    for (int x = 0; x < kCanvasWidth; ++x) {
      if (lit(a, x, y) == lit(b, x, y)) continue;
      x0 = x < x0 ? x : x0;
      y0 = y < y0 ? y : y0;
      x1 = x > x1 ? x : x1;
      y1 = y > y1 ? y : y1;
    }
  }
  return x1 >= 0;
}

// The DEBUG load figure on the voice screen: its text in 5x7 with the last column at 126 and the top
// row at 56, so it keeps 1 px from the right and bottom edges. The text goes at literal places, x 116,
// 110 and 104 for 7%, 42% and 100%, which are 11, 17 and 23 px wide on the 6 px pitch.
void checkLoadFigure() {
  struct Case {
    int percent;
    const char* text;
    int x;
  };
  const Case cases[] = {{7, "7%", 116}, {42, "42%", 110}, {100, "100%", 104}};
  const Canvas line = lineScreen();

  FaceRig r;
  r.settings.debug = true;
  r.ticks(3);
  for (const Case& c : cases) {
    r.loadPercent = c.percent;
    r.tick();  // the same screen, so the new figure shows at once with no dissolve
    Canvas want = line;
    want.drawText(c.x, 56, font5x7(), c.text);
    const std::string what = std::string("face: DEBUG ON, ") + c.text;
    check(sameCanvas(r.live, want), (what + " shows at its place on the next tick").c_str());

    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    check(diffBox(r.live, line, x0, y0, x1, y1) && x0 >= c.x && x1 <= 126 && y0 >= 56 && y1 <= 62,
          (what + " lies inside columns " + std::to_string(c.x) + " to 126 and rows 56 to 62").c_str());
    writePgm(r.live, (std::string("oled-voice-load-") + std::to_string(c.percent) + ".pgm").c_str());
  }

  r.loadPercent = 42;
  r.ticks(static_cast<int>(kWalkStepMs / kUiTickMs) + 10);
  Canvas shifted = lineScreen(1, 0);
  shifted.drawText(110, 56, font5x7(), "42%");
  check(sameCanvas(r.live, shifted), "face: the voice walks 1 px after 60 s and the figure stays where it was");
}

// With DEBUG off nothing is drawn, and with it on only the voice screen shows the figure. The readout,
// the toggle readout and the menu keep their own frames.
void checkLoadFigureAbsent() {
  FaceRig off;
  off.loadPercent = 42;
  off.ticks(4);
  check(sameCanvas(off.live, lineScreen()), "face: with DEBUG off the voice has no figure");

  FaceRig knob;
  knob.settings.debug = true;
  knob.loadPercent = 42;
  knob.ticks(3);
  knob.turn(4, 0, kTime160);
  knob.ticks(4);
  check(sameCanvas(knob.live, readoutScreen(knob.layout, 4, 0, 160.0f)), "face: the knob readout has no figure with DEBUG on");

  FaceRig toggle;
  toggle.settings.debug = true;
  toggle.loadPercent = 42;
  toggle.ticks(3);
  toggle.flip(5, true);
  toggle.ticks(4);
  check(sameCanvas(toggle.live, toggleScreen(toggle.layout, 5, true)), "face: the toggle readout has no figure with DEBUG on");

  for (const TopSwitch role : {TopSwitch::Mute, TopSwitch::Bypass}) {
    FaceRig banner;
    banner.settings.debug = true;
    banner.settings.topSwitch = role;
    banner.loadPercent = 42;
    banner.switchOn = true;
    banner.ticks(5);
    FaceRig bannerNoFigure;
    bannerNoFigure.settings.topSwitch = role;
    bannerNoFigure.switchOn = true;
    bannerNoFigure.ticks(5);
    Canvas withFigure = bannerNoFigure.live;
    drawLoad(withFigure, 42);
    check(sameCanvas(banner.live, withFigure),
          (std::string("face: the voice screen with the ") + topSwitchWord(role) + " banner shows the figure with DEBUG on").c_str());
  }

  FaceRig menu;
  Menu ref;
  ref.listen();
  menu.settings.debug = true;
  menu.loadPercent = 42;
  menu.ticks(3);
  menu.menu.update(clickInput(), menu.now, menu.layout);
  ref.update(clickInput(), menu.now, menu.layout);
  Canvas menuScreen;
  ref.draw(menu.ctx(), menuScreen);
  menu.ticks(4);
  check(sameCanvas(menu.live, menuScreen), "face: the menu has no figure with DEBUG on");
}

// The OVERLOAD row shows on the voice screen from the next tick on, walks with the screen, leaves with
// the hold, and shows on no other screen.
void checkOverloadRow() {
  FaceRig r;
  r.ticks(3);
  check(sameCanvas(r.live, lineScreen()), "face: nothing held, no OVERLOAD row");

  r.heldMask = static_cast<uint8_t>(1u << 7);
  r.tick();
  Canvas want = lineScreen();
  want.drawText(1, 1, font5x7(), "OVERLOAD: SPRING");
  check(sameCanvas(r.live, want), "face: a held card shows as one 5x7 row at the top left");

  r.heldMask = static_cast<uint8_t>((1u << 7) | (1u << 2));
  r.tick();
  want = lineScreen();
  want.drawText(1, 1, font5x7(), "OVERLOAD: 2 CARDS");
  check(sameCanvas(r.live, want), "face: two held cards read the count");

  r.ticks(static_cast<int>(kWalkStepMs / kUiTickMs) + 10);
  Canvas shifted = lineScreen(1, 0);
  shifted.drawText(2, 1, font5x7(), "OVERLOAD: 2 CARDS");
  check(sameCanvas(r.live, shifted), "face: the OVERLOAD row walks with the voice screen");

  r.heldMask = 0;
  r.tick();
  check(sameCanvas(r.live, lineScreen(1, 0)), "face: a card released takes its row away");

  FaceRig toggle;
  toggle.heldMask = 1u << 7;
  toggle.ticks(3);
  toggle.flip(5, true);
  toggle.ticks(4);
  check(sameCanvas(toggle.live, toggleScreen(toggle.layout, 5, true)), "face: the toggle readout has no OVERLOAD row");
}

// True when the panel's last column, which the trace leaves blank, holds no lit pixel.
bool darkFrom127(const Canvas& c) {
  for (int y = 0; y < kCanvasHeight; ++y) {
    if (lit(c, 127, y)) return false;
  }
  return true;
}

// Columns 0 to 23 hold the meter box and `segments` lit segments, the lowest ones, and nothing else.
bool meterShows(const Canvas& c, int segments) {
  Canvas want;
  addMeterBox(want);
  addSegments(want, segments);
  bool ok = true;
  for (int y = 0; y < kCanvasHeight; ++y) {
    for (int x = 0; x < 24; ++x) ok = ok && lit(c, x, y) == lit(want, x, y);
  }
  return ok;
}

// The voice at three levels, through the whole path. The scale fits each frame, so a steady 150 Hz
// tone reaches rows 10 and 54 whatever its level. The input feeds the meter, which reads absolute dB
// from -50 to 0 on 16 segments.
void checkVoiceLevels() {
  struct Case {
    float outDb;
    float inDb;
    int segments;
    const char* pgm;
  };
  const Case cases[] = {
      {-26.0f, -40.0f, 3, "oled-voice-quiet.pgm"},
      {-20.0f, -30.0f, 6, "oled-voice-mid.pgm"},
      {-8.0f, -6.0f, 14, "oled-voice-loud.pgm"},
  };
  for (const Case& c : cases) {
    const int half = expectedRows(c.outDb, peakDb(c.outDb));
    const std::string out = std::to_string(static_cast<int>(c.outDb)) + " dBFS out";
    const std::string in = std::to_string(static_cast<int>(c.inDb)) + " dBFS in";
    check(meterSegments(level::displayLevel(dbToLinear(c.inDb))) == c.segments,
          ("voice: " + in + " reads " + std::to_string(c.segments) + " segments").c_str());

    FaceRig r;
    r.ticks(20);
    r.ticks(30, dbToLinear(c.outDb), dbToLinear(c.inDb));
    const Reach reach = traceReach(r.live);
    check(reach.up == half && reach.down == half && darkFrom127(r.live),
          ("voice: the trace at " + out + " reaches " + std::to_string(half) + " rows each side of the horizon and no more (up " +
           std::to_string(reach.up) + ", down " + std::to_string(reach.down) + ")").c_str());
    check(meterShows(r.live, c.segments),
          ("voice: the meter at " + in + " lights the lowest " + std::to_string(c.segments) + " segments inside its box").c_str());

    // The output goes silent: the scope is the line on the next tick, the meter releases over 14.
    r.ticks(14);
    check(sameCanvas(r.live, lineScreen()),
          ("voice: 14 ticks after " + out + " the scope is back on the line and the meter has released to its empty box").c_str());
    writePgm(r.live, c.pgm);
  }
}

// The input reaches the bar and the output reaches the scope, each alone.
void checkEachOwnsItsSource() {
  FaceRig inputOnly;
  inputOnly.ticks(10, 0.0f, dbToLinear(-6.0f));
  Canvas lit14 = lineScreen();
  addSegments(lit14, 14);
  check(sameCanvas(inputOnly.live, lit14), "face: an input with a silent output lights 14 segments and leaves the scope on the line");

  FaceRig outputOnly;
  outputOnly.ticks(10, dbToLinear(-6.0f), 0.0f);
  const Reach reach = traceReach(outputOnly.live);
  const int rows = expectedRows(-6.0f, peakDb(-6.0f));
  check(meterShows(outputOnly.live, 0) && reach.up == rows && reach.down == rows &&
            darkFrom127(outputOnly.live),
        "face: an output with a silent input draws the trace and leaves the meter an empty box");
}

// An output whose peak is under -46 dBFS draws no trace. A tone at -70 dBFS RMS leaves the screen as
// it is in silence.
void checkOutputHissIsSilence() {
  FaceRig r;
  r.ticks(70, dbToLinear(-70.0f), 0.0f);
  check(sameCanvas(r.live, lineScreen()), "face: an output hiss at -70 dBFS draws the horizon line and nothing else");
}

// A clipped tick lights the clip mark and it stays lit, unchanged, for 2 s of ticks (50 ticks of
// 40 ms) after the last clip.
void checkClipMarkHold() {
  FaceRig r;
  r.ticks(20);
  check(!lit(r.live, 10, 5), "face: the clip mark is dark before a clip");
  level::InputEnergy clipped = energyOfRms(0.5f);
  clipped.clipped = true;
  r.now += kUiTickMs;
  r.writeTick(0.0f);
  r.face.tick(r.now, r.ctx(), clipped, r.ring, r.menu, r.live);
  check(lit(r.live, 10, 5), "face: a clipped tick lights the clip mark at once");
  r.ticks(49, 0.0f, 0.5f);
  check(lit(r.live, 10, 5), "face: the clip mark is still lit 1960 ms after the clip");
  r.tick(0.0f, 0.5f);
  check(!lit(r.live, 10, 5), "face: the clip mark is out 2000 ms after the clip");
}

// The scope reads the ring only while the voice screen shows, and its scale restarts when the voice
// returns. After a loud tone and a readout, a tone at -26 dBFS fills the height at once, where a scale
// carried from the loud tone would draw it a few rows tall. The trace is fresh when the voice returns,
// with nothing of the tone from before the readout.
void checkScopeUnderReadout() {
  FaceRig r;
  r.ticks(10, dbToLinear(-8.0f), 0.0f);
  check(traceReach(r.live).up == kScopeHalfRows, "face: a tone at -8 dBFS draws before the readout");
  r.turn(4, 0, kTime160);
  r.ticks(62);
  check(sameCanvas(r.live, lineScreen()), "face: after the readout the voice returns on the line, with none of the earlier trace");
  r.tick(dbToLinear(-26.0f));
  const Reach reach = traceReach(r.live);
  check(expectedRows(-26.0f, peakDb(-8.0f) - 3.0f) < kScopeHalfRows && reach.up == kScopeHalfRows && reach.down == kScopeHalfRows,
        "face: the scale restarted under the readout, so a tone at -26 dBFS reaches 22 rows");
}

// The scripted drive of proof scene 12 in tools/oled-proof/oled_motion.cpp. The input holds
// -23 dBFS (9 segments) and the output is a 150 Hz tone that cycles through twelve levels, one per
// tick. The golden is the frame after tick 80, when the scale has followed the
// cycle for six periods.
constexpr float kScriptInDb = -23.0f;
constexpr float kScriptOutDb[12] = {-30.0f, -24.0f, -19.0f, -12.0f, -8.0f, -14.0f, -20.0f, -26.0f, -32.0f, -40.0f, -52.0f, -60.0f};
constexpr int kScriptTicks = 80;
constexpr int kLoudTicks = 77;  // the tick of the -8 dBFS level, where the trace is tallest

void checkScopeAgainstProof() {
  FaceRig r;
  for (int k = 0; k < kLoudTicks; ++k) r.tick(dbToLinear(kScriptOutDb[k % 12]), dbToLinear(kScriptInDb));
  check(matchesGolden(r.live, "voice-scope-loud"), "face: the tallest scope trace matches the proof frame");
  for (int k = kLoudTicks; k < kScriptTicks; ++k) r.tick(dbToLinear(kScriptOutDb[k % 12]), dbToLinear(kScriptInDb));
  check(matchesGolden(r.live, "voice-scope"), "face: the boxed meter beside the scope matches the proof frame");
  check(meterShows(r.live, 9), "face: that frame's meter lights 9 segments inside its box");
  writePgm(r.live, "oled-voice-meter.pgm");
}

// Screens off the voice carry no meter. Each settles to the same frame with a loud input as with a
// silent one, and the meter's place, columns 0 to 5 down to row 56, stays dark on the ones that leave
// it free. The readout and toggle screens light rows 0 to 13 with their title bar, so they leave the
// place free from row 14 down.
Canvas settledOff(void (*setUp)(FaceRig&), float inRms) {
  FaceRig r;
  r.ticks(4, 0.0f, inRms);
  setUp(r);
  r.ticks(6, 0.0f, inRms);
  return r.live;
}

bool meterPlaceDark(const Canvas& c, int fromRow = 8) {
  for (int y = fromRow; y <= 56; ++y) {
    for (int x = 0; x <= kMeterBoxLeftX; ++x) {
      if (lit(c, x, y)) return false;
    }
  }
  return true;
}

void checkNoBarOffTheVoice() {
  struct Scene {
    const char* name;
    void (*setUp)(FaceRig&);
    int freeFrom;  // first row from which the screen draws nothing of its own at the meter's columns, -1 for none
  };
  const Scene scenes[] = {
      {"readout", [](FaceRig& r) { r.turn(4, 0, kTime160); }, 14},
      {"toggle", [](FaceRig& r) { r.flip(5, true); }, 14},
      {"menu", [](FaceRig& r) { r.menu.update(clickInput(), r.now, r.layout); }, -1},
  };
  const float loud = dbToLinear(-6.0f);
  for (const Scene& s : scenes) {
    const Canvas withInput = settledOff(s.setUp, loud);
    const Canvas silent = settledOff(s.setUp, 0.0f);
    check(sameCanvas(withInput, silent), (std::string("face: the ") + s.name + " screen is the same with a loud input and a silent one").c_str());
    if (s.freeFrom >= 0) {
      check(meterPlaceDark(withInput, s.freeFrom),
            (std::string("face: the ") + s.name + " screen has nothing at the meter's columns from row " + std::to_string(s.freeFrom)).c_str());
    }
  }

  FaceRig voice;
  voice.ticks(4, 0.0f, loud);
  check(!meterPlaceDark(voice.live) && meterShows(voice.live, 14), "face: the same input does light 14 segments of the meter on the voice screen");
}

}  // namespace

void checkFace() {
  checkMuteShowsBanner();
  checkReadoutReplacedAgainstProof();
  checkReadoutInAndOut();
  checkToggleAgainstProof();
  checkToggleOverMuted();
  checkToggleGuards();
  checkMutedReadout();
  checkFaceBanner(TopSwitch::Bypass, "oled-bypass-face.pgm");
  checkFaceBanner(TopSwitch::Mute, "oled-muted-face.pgm");
  checkBannerUnderReadout(TopSwitch::Bypass, "oled-bypass-face-overload.pgm");
  checkBannerUnderReadout(TopSwitch::Mute, "oled-muted-face-overload.pgm");
  checkMenuOnTop();
  checkMenuMovesAndCloses();
  checkMenuListensOnceFaceDraws();
  checkReadoutLeavesWithItsCard();
  checkMenuReopens();
  checkTickGate();
  checkQuietFrames();
  checkInvalidate();
  checkKnobMovedGuards();
  checkLateTick();
  checkWalkOnPanel();
  checkLoadFigure();
  checkLoadFigureAbsent();
  checkOverloadRow();
  checkVoiceLevels();
  checkEachOwnsItsSource();
  checkOutputHissIsSilence();
  checkClipMarkHold();
  checkScopeUnderReadout();
  checkScopeAgainstProof();
  checkNoBarOffTheVoice();
}
