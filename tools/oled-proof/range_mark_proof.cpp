// Range-mark proof. Draws three candidate marks for the input meter's range of segments 8 to 12
// through the firmware's own renderVoice, then adds each candidate's extra cells on the same
// canvas. Writes 1x PGMs and a manifest for range_mark_sheet.py. Exploration only.
//
//   clang++ -std=c++17 -O1 -I . -I firmware/cubevox/src -I tools/font-editor/fonts \
//     tools/oled-proof/range_mark_proof.cpp firmware/cubevox/src/core/canvas.cpp \
//     firmware/cubevox/src/core/fonts.cpp firmware/cubevox/src/core/registry.cpp \
//     firmware/cubevox/src/core/chain_params.cpp firmware/cubevox/src/core/unison_rate.cpp \
//     firmware/cubevox/src/core/layout.cpp firmware/cubevox/src/ui/screens.cpp \
//     -o build/range_mark_proof && build/range_mark_proof build \
//   && python3 -I tools/oled-proof/range_mark_sheet.py build tools/oled-proof/range-mark-proof.png

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "core/canvas.h"
#include "core/scope.h"
#include "ui/gui.h"
#include "ui/screens.h"

namespace {

// Segments 8 to 12, 1-based, sit on rows 21 to 34.
constexpr int kRangeTopRow = 21;
constexpr int kRangeRows = 14;

// Segment i, 0-based from the bottom, tops at the row drawMeterSegments uses.
int segmentTop(int i) {
  const int bottom = kMeterTopY + kMeterRows;
  return bottom - (i + 1) * kMeterSegmentRows - i * kMeterSegmentGap;
}

bool rangeRowsMatch() {
  const int segment12Top = segmentTop(11);
  const int segment8Bottom = segmentTop(7) + kMeterSegmentRows - 1;
  return segment12Top == kRangeTopRow && segment8Bottom == kRangeTopRow + kRangeRows - 1;
}

// Candidate marks: 0 is A0 (none), 1 is A1 (bracket), 2 is A2 (side walls).
void drawMark(Canvas& canvas, int mark, Walk walk) {
  const int top = kRangeTopRow + walk.y;
  if (mark == 1) {
    canvas.fillRect(2 + walk.x, top, 1, kRangeRows, true);
    canvas.fillRect(3 + walk.x, top, 1, 1, true);
    canvas.fillRect(3 + walk.x, top + kRangeRows - 1, 1, 1, true);
  } else if (mark == 2) {
    canvas.fillRect(4 + walk.x, top, 1, kRangeRows, true);
    canvas.fillRect(21 + walk.x, top, 1, kRangeRows, true);
  }
}

// A plain sine, three cycles across the columns, 17 rows either side of the horizon.
ScopeFrame sineFrame() {
  ScopeFrame frame;
  frame.scale = 1.0f;
  const float pi = 3.14159265f;
  int previous = 0;
  for (int c = 0; c < kScopeColumns; ++c) {
    const float phase = 2.0f * pi * 3.0f * static_cast<float>(c) / static_cast<float>(kScopeColumns);
    const int y = static_cast<int>(std::lround(-17.0f * std::sin(phase)));
    const int from = c == 0 ? y : previous;
    frame.column[static_cast<size_t>(c)].lo = static_cast<int8_t>(std::min(from, y));
    frame.column[static_cast<size_t>(c)].hi = static_cast<int8_t>(std::max(from, y));
    previous = y;
  }
  return frame;
}

bool writePgm(const Canvas& canvas, const std::string& path) {
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (!file) return false;
  std::fprintf(file, "P5\n%d %d\n255\n", kCanvasWidth, kCanvasHeight);
  for (int y = 0; y < kCanvasHeight; ++y) {
    for (int x = 0; x < kCanvasWidth; ++x) {
      const bool lit = (canvas.page(y / 8)[x] >> (y % 8)) & 1;
      std::fputc(lit ? 255 : 0, file);
    }
  }
  std::fclose(file);
  return true;
}

struct Shot {
  int segments;
  bool clip;
  bool sine;
  Walk walk;
  const char* description;
};

// Screens 1 to 4 at walk 0. Screen 5 (A1 and A2 only) shifts the whole meter by (-1, -1).
const Shot kShots[] = {
    {0, false, false, Walk{0, 0}, "silence, 0 segments"},
    {5, false, true, Walk{0, 0}, "5 segments"},
    {10, false, true, Walk{0, 0}, "10 segments"},
    {14, true, true, Walk{0, 0}, "14 segments, clip"},
    {10, false, true, Walk{-1, -1}, "10 segments, walk -1,-1"},
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: range_mark_proof <outdir>\n");
    return 2;
  }
  const std::string dir = argv[1];
  if (!rangeRowsMatch()) {
    std::fprintf(stderr, "[ERROR] meter rows do not match segments 8 to 12\n");
    return 1;
  }

  const std::string names[] = {"A0", "A1", "A2"};
  const std::string words[] = {"today", "bracket", "side walls"};
  const ScopeFrame sine = sineFrame();

  std::FILE* manifest = std::fopen((dir + "/range-mark-screens.txt").c_str(), "w");
  if (!manifest) {
    std::fprintf(stderr, "[ERROR] cannot write manifest in %s\n", dir.c_str());
    return 1;
  }

  for (int mark = 0; mark < 3; ++mark) {
    const int count = mark == 0 ? 4 : 5;
    for (int i = 0; i < count; ++i) {
      const Shot& shot = kShots[i];
      const ScopeFrame scope = shot.sine ? sine : ScopeFrame{};
      Canvas canvas;
      renderVoice(canvas, scope, shot.segments, shot.clip, shot.walk);
      drawMark(canvas, mark, shot.walk);

      const std::string stem = names[mark] + "-" + std::to_string(i + 1);
      if (!writePgm(canvas, dir + "/range-mark-" + stem + ".pgm")) {
        std::fprintf(stderr, "[ERROR] cannot write %s\n", stem.c_str());
        std::fclose(manifest);
        return 1;
      }
      std::fprintf(manifest, "%s|%s %s, %s\n", stem.c_str(), stem.c_str(), words[mark].c_str(), shot.description);
    }
  }
  std::fclose(manifest);
  std::printf("wrote 14 screens to %s\n", dir.c_str());
  return 0;
}
