// The runtime screens are the voice scope, the knob readout and the muted word. Each draws a whole
// frame onto a canvas it clears first. The code is pure. Spec: docs/specs/2026-10-24-oled-gui-design.md.

#pragma once

#include <stdint.h>

#include <array>

#include "core/canvas.h"
#include "core/display.h"
#include "core/layout.h"
#include "core/registry.h"
#include "core/scope.h"
#include "core/settings.h"
#include "ui/gui.h"

// Text keeps this many pixels clear of the panel edge.
constexpr int kScreenPad = 1;

// Readout rows. A lit title bar spans the full width over rows 0 to kReadoutBarHeight - 1. The slot
// number and card name sit on it in black 7X12, centred, with their top at kReadoutTitleY and 1 px
// of bar above and below the 12 px glyphs. The parameter name is 9X12 centred with its top at
// kReadoutNameY, and the value is 16X24, centred on what is drawn, with its top at kReadoutValueY.
constexpr int kReadoutTitleY = kScreenPad;
constexpr int kReadoutBarHeight = 12 + 2 * kScreenPad;
constexpr int kReadoutNameY = 16;
constexpr int kReadoutValueY = 34;

// The scope's trace runs about the horizon row from kScopeLeftX to kScopeRightX, one column to each
// column run of the frame, and the last column of the panel stays blank. The trace reaches
// kScopeHalfRows above and below the horizon (rows 10 to 54).
constexpr int kScopeHorizonY = kCanvasHeight / 2;
constexpr int kScopeLeftX = 24;
constexpr int kScopeRightX = kCanvasWidth - 2;
static_assert(kScopeRightX - kScopeLeftX + 1 == kScopeColumns, "one column run to each scope column");

// The input level meter is a 1 px outline box at the left edge with 16 segments inside, like a
// thermometer without the bulb. The box stands on the voice screen in silence too. Its sides are
// columns kMeterBoxLeftX and kMeterBoxRightX and its top and bottom are rows kMeterBoxTopY and
// kMeterBoxBottomY. The interior is columns 6 to 19, rows 9 to 55. Each segment is 2 rows tall with
// 1 row of gap above it, and the lowest one sits on the interior's last row. A steady range mark
// thickens the box's side walls outward to 2 px over segments 8 to 12 (rows 21 to 34), in columns 4
// and 21. Columns 22 and 23, between the mark and the trace, stay blank.
constexpr int kMeterBoxLeftX = 5;
constexpr int kMeterBoxRightX = 20;
constexpr int kMeterBoxTopY = 8;
constexpr int kMeterBoxBottomY = 56;
constexpr int kMeterX = kMeterBoxLeftX + 1;
constexpr int kMeterWidth = kMeterBoxRightX - kMeterBoxLeftX - 1;
constexpr int kMeterTopY = kMeterBoxTopY + 1;
constexpr int kMeterRows = kMeterBoxBottomY - kMeterBoxTopY - 1;
constexpr int kMeterSegments = 16;
constexpr int kMeterSegmentRows = 2;
constexpr int kMeterSegmentGap = 1;
static_assert(kMeterRows == kMeterSegments * kMeterSegmentRows + (kMeterSegments - 1) * kMeterSegmentGap,
              "the segments and their gaps fill the box exactly");

// Segments count from 1 at the bottom. The top row of segment n.
constexpr int meterSegmentTopY(int n) {
  return kMeterTopY + kMeterRows - n * kMeterSegmentRows - (n - 1) * kMeterSegmentGap;
}

constexpr int kMeterRangeLow = 8;
constexpr int kMeterRangeHigh = 12;
constexpr int kMeterRangeTopY = meterSegmentTopY(kMeterRangeHigh);
constexpr int kMeterRangeBottomY = meterSegmentTopY(kMeterRangeLow) + kMeterSegmentRows - 1;
constexpr int kMeterRangeLeftX = kMeterBoxLeftX - 1;
constexpr int kMeterRangeRightX = kMeterBoxRightX + 1;
static_assert(kMeterRangeTopY == 21 && kMeterRangeBottomY == 34, "the range mark covers rows 21 to 34");
static_assert(kMeterRangeLeftX == 4 && kMeterRangeRightX == 21, "the range mark stands in columns 4 and 21");
static_assert(kScopeLeftX - kMeterRangeRightX - 1 == 2, "two blank columns lie between the range mark and the trace");
static_assert(kMeterRangeLeftX - 1 >= kScreenPad, "the range mark stays inside the screen pad when the walk shifts it 1 px left");
static_assert(kScopeLeftX - kMeterBoxRightX - 1 == 3, "three blank columns lie between the box and the trace");
static_assert(kMeterWidth == 14, "the interior is 14 columns wide");

// The clip mark is a solid block above the meter box, as wide as the meter's interior, rows 4 to 6.
// Row 7 stays blank between the mark and the box top.
constexpr int kClipMarkTopY = 4;
constexpr int kClipMarkRows = 3;
static_assert(kMeterBoxTopY - (kClipMarkTopY + kClipMarkRows) == 1, "one blank row lies between the clip mark and the box");

// The top switch banner is a dark bar over the scope's columns, kScopeLeftX to kScopeRightX, with the word
// in lit 7X12 centred in it. The bar is kBannerBarRows tall, the text height plus kScreenPad above and
// below, and its top row is kBannerTopY. While the OVERLOAD row shows (5x7, rows kScreenPad to
// kScreenPad + 6), the bar starts one blank row under it, at kBannerLoweredTopY. One dark row lies
// under the bar. The bar and that row are drawn over the trace and leave every other pixel alone. The
// walk moves 1 px each way, so the bar stays on the panel.
constexpr int kBannerTopY = 1;
constexpr int kBannerBarRows = 12 + 2 * kScreenPad;
constexpr int kBannerGapRows = 1;
constexpr int kBannerWalkMax = 1;
constexpr int kOverloadRows = 7;
constexpr int kBannerLoweredTopY = kScreenPad + kOverloadRows + 1;
static_assert(kBannerTopY - kBannerWalkMax >= 0, "the bar stays on the panel at the highest walk");
static_assert(kBannerLoweredTopY - kScreenPad - kOverloadRows == 1, "the lowered bar clears the OVERLOAD row by one row");
static_assert(kBannerLoweredTopY + kBannerBarRows + kBannerGapRows + kBannerWalkMax <= kCanvasHeight,
              "the lowered bar and its dark row stay on the panel at the lowest walk");
static_assert(kScopeRightX + kBannerWalkMax < kCanvasWidth, "the bar stays on the panel at the widest walk");

// The banner with the word of `role` (MUTED or BYPASS) over a drawn voice screen with its top row at
// `topY` (kBannerTopY or kBannerLoweredTopY), shifted by `walk`.
void drawTopSwitchBanner(Canvas& canvas, TopSwitch role, Walk walk, int topY = kBannerTopY);

// Lit segments of the level meter, 0 to kMeterSegments, for a level of 0..1.
int meterSegments(float level);

// The voice screen. Each column of `scope` lights the rows of its run about the horizon, shifted by
// `walk`; a frame of zeros is the horizon line alone. The meter box stands at the left edge with
// `segments` segments lit, held to 0..kMeterSegments, and its range mark steady beside it. The clip
// mark shows when `clip` is set. The box, the range mark, the segments, the clip mark and the trace
// walk together.
void renderVoice(Canvas& canvas, const ScopeFrame& scope, int segments, bool clip, Walk walk);

// What the readout needs, taken from the card table and the gui.
struct ReadoutView {
  int slot = 0;                    // 0-based; the screen shows slot + 1
  const char* card = "";           // card name
  const KnobDesc* knob = nullptr;  // null draws the title bar only
  float shown = 0.0f;              // the eased value, in the whole steps knobShown counts
  int target = 0;                  // where it settles; picks the name of a labelled knob
  bool toggle = false;             // the slot's toggle: no parameter row, ON or OFF as the value
  bool on = false;                 // the toggle's state
};

// The title bar with slot and card, the parameter name, and the value with its unit. Each digit
// that changes rolls vertically from the old glyph to the new one. The value row is centred on its
// field, which holds the cells of the wider of the two numbers the roll sits between, a space and
// the unit. A settled value is one number, so its field is that number's own width. Cells and unit
// stay put while numbers of one digit count roll, and the row re-centres by half a cell when a digit
// or a sign appears or vanishes. A labelled knob centres its name on the name's own width. A toggle
// keeps the bar, leaves the parameter row empty and centres ON or OFF on the value row.
void renderReadout(Canvas& canvas, const ReadoutView& view);

// The value row's unit with its leading space, as written (st, ms, dB, %), or "" for a knob without
// one. Returns the length written.
int unitText(const KnobDesc& knob, char* out, int size);

// Copies text in capitals. The 7X12, 9X12 and 16X24 fonts ink lowercase b, d, m, s and t as glyphs
// of their own, so prose that may hold them goes up before it is drawn.
int upperText(const char* in, char* out, int size);

// The word the top switch shows while it is engaged.
const char* topSwitchWord(TopSwitch role);

// The OVERLOAD row on the voice screen, in 5x7 on text row 0, rows 1 to 7. One held card reads
// `OVERLOAD: ` and its word (the menu's SLOT word, or the card's name in capitals when it has none),
// for example `OVERLOAD: DEEPTHROAT`. More than one reads `OVERLOAD: 3 CARDS`. It draws over the
// canvas without clearing it, and moves with `walk`. `held` is the load rule's mask, bit s for slot s;
// an empty mask draws nothing.
void drawOverload(Canvas& canvas, const Layout& layout, uint8_t held, Walk walk);

// The text of the OVERLOAD row for `held` and `layout`, "" when nothing is held.
void overloadText(const Layout& layout, uint8_t held, char* out, size_t size);

// The DEBUG load figure, for example 42%, in 5x7 at the bottom right. Its last column is 126 and its
// top row is 56, so it keeps kScreenPad from both edges. It draws over the canvas without clearing it,
// and blanks the box behind the text first. `percent` is held to 0 to kMaxLoadPercent.
void drawLoad(Canvas& canvas, int percent);
