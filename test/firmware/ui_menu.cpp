// Checks the OLED menu on the host. Covers the input it drops before the face shows, the closed menu,
// the list, its scroll window and its click actions, the SLOT rows, OLED BRIGHT and DEBUG rows, the hold that closes
// the list, the settings and layout those clicks save and play, the chain and update screens, the starting screen, the timeout,
// redraw, the screenshot files, the text grid and the list's geometry. The screens shown while the
// menu is closed are checked in ui_screens.cpp and ui_face.cpp.

#include "support.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

#include "core/canvas.h"
#include "core/compose.h"
#include "core/display.h"
#include "core/fonts.h"
#include "core/layout.h"
#include "core/menu_button.h"
#include "core/panel.h"
#include "core/record.h"
#include "core/record_store.h"
#include "core/registry.h"
#include "core/settings.h"
#include "core/version.h"
#include "fake_flash.h"
#include "ui/actions.h"
#include "ui/menu.h"

namespace {

// Canvas page r holds text row r, so a row matches when its page equals the rendered text.
bool rowIs(const Canvas& canvas, int r, const char* text, bool inverted = false) {
  Canvas ref;
  ref.drawText(0, 0, font5x7(), text);
  for (int x = 0; x < kCanvasWidth; ++x) {
    const uint8_t want = inverted ? static_cast<uint8_t>(~ref.page(0)[x]) : ref.page(0)[x];
    if (canvas.page(r)[x] != want) return false;
  }
  return true;
}

// The list draws in Myrtle 7X12 on a 16 px pitch from y = 0 (owner 2026-10-30), so its rows do not
// line up with canvas pages. Row r spans pixel lines 16r to 16r + 15. The 12 px text starts at
// y = 16r + 1, the label's first ink is at x = 1 and the value's last ink at x = 126. The cursor bar
// covers lines 16r to 16r + 13 across the full width, 1 px clear above and below the ink (owner
// rule of 2026-10-12). These numbers are spelled out here, not read from the firmware.
constexpr int kListPitch = 16;
constexpr int kListTextTop = 1;
constexpr int kListBarHeight = 14;
constexpr int kLabelInkX = 1;
constexpr int kValueInkRightX = 126;

bool pixelOn(const Canvas& canvas, int x, int y) { return ((canvas.page(y / 8)[x] >> (y % 8)) & 1) != 0; }

// A list row matches when its 16 pixel lines equal the label at the left and the value at the right
// drawn in 7X12, with the bar inverted for the cursor row. The value is placed by its measured ink
// width so that its last ink column is x = 126.
bool listRowIs(const Canvas& canvas, int r, const char* label, const char* value, bool inverted = false) {
  Canvas ref;
  ref.drawText(kLabelInkX, kListTextTop, font7x12(), label);
  if (value[0] != '\0') {
    ref.drawText(kValueInkRightX + 1 - Canvas::textWidth(font7x12(), value), kListTextTop, font7x12(), value);
  }
  if (inverted) ref.invertRect(0, 0, kCanvasWidth, kListBarHeight);
  for (int line = 0; line < kListPitch; ++line) {
    for (int x = 0; x < kCanvasWidth; ++x) {
      if (pixelOn(canvas, x, r * kListPitch + line) != pixelOn(ref, x, line)) return false;
    }
  }
  return true;
}

// The lit pixels of the pixel lines [from, to] as bounds, with `any` false when none is lit.
struct Ink {
  bool any = false;
  int left = kCanvasWidth;
  int right = -1;
  int top = kCanvasHeight;
  int bottom = -1;
};

Ink inkIn(const Canvas& canvas, int from, int to) {
  Ink ink;
  for (int y = from; y <= to; ++y) {
    for (int x = 0; x < kCanvasWidth; ++x) {
      if (!pixelOn(canvas, x, y)) continue;
      ink.any = true;
      ink.left = x < ink.left ? x : ink.left;
      ink.right = x > ink.right ? x : ink.right;
      ink.top = y < ink.top ? y : ink.top;
      ink.bottom = y > ink.bottom ? y : ink.bottom;
    }
  }
  return ink;
}

// True when every pixel of line `y` has the state `on`.
bool lineIs(const Canvas& canvas, int y, bool on) {
  for (int x = 0; x < kCanvasWidth; ++x) {
    if (pixelOn(canvas, x, y) != on) return false;
  }
  return true;
}

bool sameCanvas(const Canvas& a, const Canvas& b) {
  for (int p = 0; p < kCanvasPages; ++p) {
    if (std::memcmp(a.page(p), b.page(p), kCanvasWidth) != 0) return false;
  }
  return true;
}

bool sameSettings(const Settings& a, const Settings& b) {
  return a.outputLevel == b.outputLevel && a.inputJack == b.inputJack &&
         a.cleanupEq == b.cleanupEq && a.topSwitch == b.topSwitch && a.brightness == b.brightness && a.debug == b.debug;
}

std::string chainRow(const Layout& layout, int slot) {
  char line[kDisplayCols + 1];
  std::snprintf(line, sizeof(line), "%d %s", slot + 1, cardDesc(layout.card[slot]).name);
  return line;
}

bool pagesClean(const Canvas& canvas) { return canvas.dirtyPages() == 0; }

// A menu as the face leaves it once it is on the panel, listening to the encoder.
struct MenuRig {
  Menu menu;
  Layout layout = defaultLayout();
  PanelReading panel;
  Settings settings;
  Canvas canvas;
  bool topSwitchOn = false;
  uint32_t nowMs = 100;

  MenuRig() { menu.listen(); }

  UiAction step(int detents, bool click, uint32_t advanceMs = 10) {
    nowMs += advanceMs;
    UiInput in;
    in.detents = detents;
    in.click = click;
    return menu.update(in, nowMs, layout);
  }
  UiAction hold(uint32_t advanceMs = 10) {
    nowMs += advanceMs;
    UiInput in;
    in.hold = true;
    return menu.update(in, nowMs, layout);
  }
  void draw() { menu.draw(UiContext{layout, panel, settings, topSwitchOn}, canvas); }

  // Opens the list and turns to `item` (see the Row constants). A SLOT row is named by its family, so
  // the cursor lands on wherever this rig's layout lists that family.
  void openListAt(int item);

  // The screen row `item` sits on when the cursor walked down to it, on this rig's layout.
  int row(int item) const;
};

// The list rows, top to bottom (specs 2026-10-24-polish-design.md and 2026-11-10-comp-removal-design.md).
// The list shows kVisible of them at a time and scrolls.
enum Row {
  kInput, kPitchFormant, kUnisonCrowd, kDistortionGrowl, kSlot7Card, kReverb, kCleanupEq, kOutput, kTopSwitch,
  kBrightness, kDebug, kUpdate, kExit, kRowCount
};
constexpr int kVisible = 4;

// The window top when the cursor jumps straight to the last item.
constexpr int kLastTop = kRowCount - kVisible;

// The slot the default layout gives Pitch Shift, zero-based, the slot it gives Unison, the slot it gives
// Gate, and the slot it gives the reverb card.
constexpr int kPitchShiftSlot = 2;
constexpr int kUnisonSlot = 3;
constexpr int kSlot6Slot = 5;
constexpr int kSlot7Slot = 6;
constexpr int kReverbSlot = 7;

// The screen row an item sits on when the cursor walked down to it one step at a time: the window
// scrolls only once the cursor passes the last visible row.
constexpr int rowOnScreen(int item) { return item < kVisible ? item : kVisible - 1; }

// The list position of `item` on `layout`. The five SLOT rows (kPitchFormant to kReverb, named by
// family) take the five positions after INPUT PAD in ascending order of the slot that holds their
// card, with a family no slot holds last, ties in family order. Written out here independently of the
// menu so the test checks the menu against it.
int listPos(const Layout& layout, int item) {
  if (item < kPitchFormant || item > kReverb) return item;
  const SwapSlot family[5] = {SwapSlot::PitchFormant, SwapSlot::UnisonMob, SwapSlot::DistortionDeepthroat, SwapSlot::Slot7,
                              SwapSlot::Reverb};
  int key[5];
  for (int i = 0; i < 5; ++i) {
    const int slot = swapSlotOf(layout, family[i]);
    key[i] = slot < 0 ? kSlotCount : slot;
  }
  const int me = item - kPitchFormant;
  int before = 0;
  for (int i = 0; i < 5; ++i) before += key[i] < key[me] || (key[i] == key[me] && i < me) ? 1 : 0;
  return kPitchFormant + before;
}

void MenuRig::openListAt(int item) {
  step(0, true);
  step(listPos(layout, item), false);
}

int MenuRig::row(int item) const { return rowOnScreen(listPos(layout, item)); }

// The label of each item, and the value it shows for the default settings and the default layout,
// which holds Pitch Shift in slot 3, Unison in slot 4, Distortion in slot 6, Gate in slot 7 and Spring in
// slot 8. Exit has no value and Update firmware shows a chevron.
const char* const kLabel[kRowCount] = {"INPUT PAD",   "SLOT 3", "SLOT 4", "SLOT 6",          "SLOT 7",
                                       "SLOT 8",      "CLEANUP EQ", "OUTPUT PAD", "TOP SWITCH",
                                       "OLED BRIGHT", "DEBUG",  "UPDATE FIRMWARE", "EXIT"};
const char* const kDefaultValue[kRowCount] = {"OFF", "PITCH", "UNISON", "DISTORTION", "GATE", "SPRING",
                                              "OFF", "OFF",    "MUTE",   "HIGH",       "OFF",  ">",      ""};

// The row as the test names it: the label, then the value after a space.
std::string rowName(int item, const char* value) {
  return std::string(kLabel[item]) + (value[0] != '\0' ? " " : "") + value;
}

// The list as the default settings draw it with `top` the first visible item and the cursor on item
// `cursor`. The window rows have their text at y 1, 17, 33 and 49, the label at x 1 and the value
// ending at x 126, and the cursor bar covers the 14 pixel lines from the row top.
Canvas listCanvas(int top, int cursor) {
  static const int kTextY[kVisible] = {1, 17, 33, 49};
  Canvas want;
  for (int k = 0; k < kVisible; ++k) {
    const int item = top + k;
    want.drawText(1, kTextY[k], font7x12(), kLabel[item]);
    if (kDefaultValue[item][0] != '\0') {
      want.drawText(127 - Canvas::textWidth(font7x12(), kDefaultValue[item]), kTextY[k], font7x12(), kDefaultValue[item]);
    }
  }
  want.invertRect(0, kTextY[cursor - top] - 1, kCanvasWidth, 14);
  return want;
}

// A closed menu draws nothing, so the runtime screens own the canvas.
void checkMenuClosed() {
  MenuRig m;
  check(!m.menu.open(), "menu: starts closed");
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: a closed menu leaves the canvas alone");
  m.step(0, true);
  check(m.menu.open(), "menu: a click opens it");
  m.draw();
  check(!pagesClean(m.canvas), "menu: an open menu draws");
  m.topSwitchOn = true;
  m.panel.lastMoved.slot = 5;
  m.draw();
  check(listRowIs(m.canvas, 0, "INPUT PAD", "OFF", true), "menu: the top switch and the last knob do not show in the menu");
}

void checkMenuList() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  check(kRowCount == 13, "menu: the list holds thirteen items");
  for (int r = 0; r < kVisible; ++r) {
    const std::string name = rowName(r, kDefaultValue[r]);
    check(listRowIs(m.canvas, r, kLabel[r], kDefaultValue[r], r == kInput), name.c_str());
  }
  check(kVisible * kListPitch <= kCanvasHeight, "menu: four rows with no title row fit the canvas on their pitch");

  m.step(-1, false);
  m.draw();
  check(listRowIs(m.canvas, kVisible - 1, "EXIT", "", true) && listRowIs(m.canvas, 0, "OLED BRIGHT", "HIGH"),
        "menu: turning back from 0 wraps to the last item, which scrolls in at the bottom");
  m.step(1, false);
  m.draw();
  check(listRowIs(m.canvas, 0, "INPUT PAD", "OFF", true), "menu: turning forward wraps to 0 and the window returns to the top");
}

// The geometry of the list, measured on the pixels. The label's first ink is at x = 1 and the value's
// last at x = 126, the text spans lines 16r + 1 to 16r + 12, the cursor bar is 14 lines tall and
// full width, and a row without a value or a chevron in front of the cursor item shows neither.
void checkMenuListGeometry() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  // The cursor row is inverted: the bar is lit, the ink dark. The bar is 14 lines from the row top
  // and full width, with the two lines under it dark.
  check(lineIs(m.canvas, 0, true) && lineIs(m.canvas, 13, true), "menu: the cursor bar's first and last lines are lit across the full width");
  bool edges = true;
  for (int y = 0; y <= 13; ++y) edges = edges && pixelOn(m.canvas, 0, y) && pixelOn(m.canvas, 127, y);
  check(edges, "menu: the cursor bar covers x 0 to 127 on each of its 14 lines");
  check(lineIs(m.canvas, 14, false) && lineIs(m.canvas, 15, false), "menu: the 2 lines under the bar are dark");
  check(!pixelOn(m.canvas, 1, 1) && !pixelOn(m.canvas, 6, 12), "menu: the cursor item's label starts at x 1 with no mark in front of it");

  m.step(2, false);
  m.draw();
  check(lineIs(m.canvas, 31, false) && lineIs(m.canvas, 32, true) && lineIs(m.canvas, 45, true) && lineIs(m.canvas, 46, false) &&
            lineIs(m.canvas, 47, false) && lineIs(m.canvas, 48, false),
        "menu: a bar on row 2 covers lines 32 to 45 and no line beside them");

  // Every item shown on a row without the bar, so its ink is measured as lit pixels. Seven views,
  // each a cursor position and the window top it gives, put each of the thirteen items on such a row.
  struct View {
    int jumpTo;
    int thenStep;
    int top;
  };
  const View views[] = {{kInput, 0, 0},
                        {kPitchFormant, 0, 0},
                        {kCleanupEq, 0, kCleanupEq - (kVisible - 1)},
                        {kTopSwitch, 0, kTopSwitch - (kVisible - 1)},
                        {kBrightness, 0, kBrightness - (kVisible - 1)},
                        {kExit, 0, kLastTop},
                        {kExit, -1, kLastTop}};
  bool seen[kRowCount] = {};
  for (const View& v : views) {
    MenuRig row;
    row.openListAt(v.jumpTo);
    if (v.thenStep != 0) row.step(v.thenStep, false);
    row.draw();
    const int cursor = v.jumpTo + v.thenStep;
    for (int r = 0; r < kVisible; ++r) {
      const int item = v.top + r;
      if (item == cursor) continue;
      seen[item] = true;
      const Ink ink = inkIn(row.canvas, r * kListPitch, r * kListPitch + kListPitch - 1);
      const bool hasValue = kDefaultValue[item][0] != '\0';
      const std::string name = "menu: " + rowName(item, kDefaultValue[item]) + " has its ink from x 1 to " +
                               (hasValue ? "126" : "its label's end") + " and from line 16r + 1 to 16r + 12 on row " + std::to_string(r);
      check(ink.any && ink.left == 1 && (hasValue ? ink.right == 126 : ink.right <= 30) && ink.top == r * kListPitch + 1 &&
                ink.bottom == r * kListPitch + 12,
            name.c_str());
    }
  }
  bool allSeen = true;
  for (bool s : seen) allSeen = allSeen && s;
  check(allSeen, "menu: the views measured all thirteen items");
  // Every value an item can show clears the label by 7 px or more. The tightest are TOP SWITCH
  // BYPASS and UPDATE FIRMWARE >.
  struct Values {
    int item;
    std::array<const char*, 4> value;
  };
  const Values all[] = {
      {kInput, {"OFF", "ON"}},
      {kPitchFormant, {"PITCH", "FORMANT", "APRAXIA"}},
      {kUnisonCrowd, {"UNISON", "MOB"}},
      {kDistortionGrowl, {"DISTORTION", "DEEPTHROAT"}},
      {kSlot7Card, {"GATE", "LO-FI", "CHATTER"}},
      {kReverb, {"SPRING", "CHASM"}},
      {kCleanupEq, {"OFF", "LIGHT", "STRONG"}},
      {kOutput, {"OFF", "ON"}},
      {kTopSwitch, {"MUTE", "BYPASS"}},
      {kBrightness, {"LOW", "MID", "HIGH", "MAX"}},
      {kDebug, {"ON", "OFF"}},
      {kUpdate, {">"}},
  };
  int tightest = 999;
  for (const Values& v : all) {
    const int labelRight = kLabelInkX + Canvas::textWidth(font7x12(), kLabel[v.item]) - 1;
    for (const char* text : v.value) {
      if (text == nullptr) continue;
      const int valueLeft = kValueInkRightX + 1 - Canvas::textWidth(font7x12(), text);
      tightest = valueLeft - labelRight - 1 < tightest ? valueLeft - labelRight - 1 : tightest;
    }
  }
  check(tightest == 7, "menu: the tightest label to value gap is 7 px");
}

// The window starts at the top and moves only when the cursor leaves it, by one row for a step.
// Going down it scrolls at items 4 to 12; coming back up it holds until the cursor passes its top
// row, so it scrolls at items 8 to 0. The window top runs from 0 to 9. Each expected canvas is
// composed from literal y values.
void checkMenuScroll() {
  static const int kTopGoingDown[kRowCount] = {0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  static const int kTopComingBack[kRowCount] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 9};

  MenuRig m;
  m.step(0, true);
  for (int cursor = 0; cursor < kRowCount; ++cursor) {
    if (cursor > 0) m.step(1, false);
    m.draw();
    const std::string name = "menu: going down, the cursor on item " + std::to_string(cursor) + " shows the window from item " +
                             std::to_string(kTopGoingDown[cursor]);
    check(sameCanvas(m.canvas, listCanvas(kTopGoingDown[cursor], cursor)), name.c_str());
  }
  for (int cursor = kRowCount - 2; cursor >= 0; --cursor) {
    m.step(-1, false);
    m.draw();
    const std::string name = "menu: coming back, the cursor on item " + std::to_string(cursor) + " shows the window from item " +
                             std::to_string(kTopComingBack[cursor]);
    check(sameCanvas(m.canvas, listCanvas(kTopComingBack[cursor], cursor)), name.c_str());
  }

  m.step(-1, false);  // 0 back one wraps to the last item
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(kLastTop, kExit)), "menu: a turn back from item 0 wraps to Exit with the window at its end");
  m.step(1, false);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(0, kInput)), "menu: a turn forward from Exit wraps to item 0 with the window at its start");

  m.step(2, false);
  m.step(3, false);  // one pass of three steps leaves the window just far enough to show item 5
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(2, kReverb)), "menu: a multi-step turn past the bottom scrolls only as far as the cursor needs");
  m.step(-2, false);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(2, kDistortionGrowl)), "menu: and a multi-step turn back inside the window leaves it where it is");

  MenuRig jump;
  jump.openListAt(kExit);
  jump.draw();
  check(sameCanvas(jump.canvas, listCanvas(kLastTop, kExit)), "menu: a jump straight to Exit puts it on the last row");
}

// The cursor and the window start over each time the menu opens.
void checkMenuScrollResets() {
  MenuRig m;
  m.openListAt(kExit);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(kLastTop, kExit)), "menu: the list is scrolled to Exit");
  check(m.step(0, true) == UiAction::None && !m.menu.open(), "menu: Exit closes the scrolled list");
  m.step(0, true);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(0, kInput)), "menu: the list opens again with the cursor on item 0 and the window at the top");

  MenuRig timeout;
  timeout.openListAt(kExit);
  timeout.step(0, false, 15001);
  check(!timeout.menu.open(), "menu: the scrolled list times out");
  timeout.step(0, true);
  timeout.draw();
  check(sameCanvas(timeout.canvas, listCanvas(0, kInput)), "menu: after a timeout the list opens at the top again");
}

// The list draws its four visible rows on a 16 px pitch (owner 2026-10-30). Each 12 px text starts
// 1 px below its row top, so the cursor bar, 14 px tall, keeps 1 px clear above and below the text
// (owner 2026-10-12). The last two pixel lines stay blank, in the scrolled window as well.
void checkMenuListPitch() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(0, kInput)), "menu: the list text starts at y 1, 17, 33 and 49");
  m.step(kVisible - 1, false);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(0, kVisible - 1)), "menu: the cursor bar follows to the last visible row, lines 48 to 61");
  m.step(kExit - (kVisible - 1), false);
  m.draw();
  check(sameCanvas(m.canvas, listCanvas(kLastTop, kExit)), "menu: the scrolled window keeps the same pitch and the bar on its last row");
  check(lineIs(m.canvas, 62, false) && lineIs(m.canvas, 63, false), "menu: the last two pixel lines stay blank");
}

// Every screen but the list keeps its text rows 8 px apart, one per canvas page. The expected
// canvases are composed from literal y values.
void checkOtherScreensKeepGrid() {
  MenuRig chain;
  chain.step(0, true);
  chain.menu.showChainView();
  chain.draw();
  Canvas wantChain;
  for (int s = 0; s < kSlotCount; ++s) wantChain.drawText(0, 8 * s, font5x7(), chainRow(chain.layout, s).c_str());
  check(sameCanvas(chain.canvas, wantChain), "menu: the chain view keeps the 8 px grid");

  MenuRig confirm;
  confirm.openListAt(kUpdate);
  confirm.step(0, true);
  confirm.draw();
  const std::string have = std::string("You have ") + kFirmwareVersion + ".";
  Canvas wantConfirm;
  wantConfirm.drawText(0, 0, font5x7(), "Update the firmware?");
  wantConfirm.drawText(0, 16, font5x7(), have.c_str());
  wantConfirm.drawText(0, 32, font5x7(), "Click to start.");
  wantConfirm.drawText(0, 48, font5x7(), "Turn to cancel.");
  check(sameCanvas(confirm.canvas, wantConfirm), "menu: the confirm screen keeps the 8 px grid");
}

// A row with the cursor on it: the label of `item` and `value`, the bar inverted.
bool cursorRowIs(const Canvas& canvas, int r, int item, const char* value) {
  return listRowIs(canvas, r, kLabel[item], value, true);
}

// The Unison and Crowd row and the slot 7 row swap or cycle cards instead of flipping a value, so they
// have their own checks below. What a click on each of the eight rows that flip a value asks for, what
// applying it reports, and the value the row shows once the click is applied and once a second click
// undoes it. The Pitch Shift and Formant Shift row cycles three cards, so its second click moves on to APRAXIA;
// its own checks below walk the whole cycle. The rows are in list order. The reverb and Pitch Shift and
// Formant Shift clicks change the layout, so they report LayoutChanged. The others change a setting.
struct Click {
  int item;
  UiAction action;
  ui::ApplyResult result;
  const char* after;
  const char* back;
};

const std::array<Click, 6> kClicks = {{
    {kInput, UiAction::ToggleInputJack, ui::ApplyResult::SettingsChanged, "ON", "OFF"},
    {kPitchFormant, UiAction::SwapPitchFormant, ui::ApplyResult::LayoutChanged, "FORMANT", "APRAXIA"},
    {kReverb, UiAction::SwapReverb, ui::ApplyResult::LayoutChanged, "CHASM", "SPRING"},
    {kOutput, UiAction::ToggleOutput, ui::ApplyResult::SettingsChanged, "ON", "OFF"},
    {kTopSwitch, UiAction::CycleTopSwitch, ui::ApplyResult::SettingsChanged, "BYPASS", "MUTE"},
    {kDebug, UiAction::ToggleDebug, ui::ApplyResult::SettingsChanged, "ON", "OFF"},
}};

// Opens the list and clicks each row of kClicks once, top to bottom, applying each action. The
// cursor walks down from item 0, so a row past the fourth sits on the last list row, rowOnScreen(item).
// Returns the settings the clicks left; the layout stays in `m`.
Settings clickEveryRow(MenuRig& m) {
  m.step(0, true);
  int at = kInput;
  for (const Click& c : kClicks) {
    if (c.item != at) m.step(c.item - at, false);
    at = c.item;
    const UiAction a = m.step(0, true);
    const std::string name = rowName(c.item, c.after);
    check(a == c.action && ui::applyAction(a, m.settings, m.layout) == c.result, name.c_str());
    m.draw();
    check(cursorRowIs(m.canvas, rowOnScreen(c.item), c.item, c.after), name.c_str());
  }
  return m.settings;
}

// Each row of kClicks asks for its action, applying it flips the row's setting or swaps the reverb
// card or the Pitch Shift and Formant Shift card, and a second click flips it back.
void checkMenuClicks() {
  MenuRig m;
  const Settings flipped = clickEveryRow(m);
  check(flipped.cleanupEq == CleanupEq::Off && flipped.outputLevel == OutputLevel::Mic &&
            flipped.inputJack == InputJack::Line && flipped.topSwitch == TopSwitch::Bypass && flipped.debug,
        "menu: four clicks flipped the four two-state settings");
  check(m.layout.card[kReverbSlot] == Card::ReverbChasm, "menu: the reverb click swapped the reverb card");
  check(m.layout.card[kPitchShiftSlot] == Card::FormantShift, "menu: the Pitch Shift and Formant Shift click swapped Pitch Shift for Formant Shift");
  int at = kDebug;
  const int topAtDebug = kDebug - (kVisible - 1);  // the window the walk down left
  for (int i = static_cast<int>(kClicks.size()) - 1; i >= 0; --i) {
    const Click& c = kClicks[i];
    if (c.item != at) m.step(c.item - at, false);
    at = c.item;
    const UiAction a = m.step(0, true);
    ui::applyAction(a, m.settings, m.layout);
    m.draw();
    const int row = c.item > topAtDebug ? c.item - topAtDebug : 0;  // the window holds until the cursor passes its top
    check(cursorRowIs(m.canvas, row, c.item, c.back), rowName(c.item, c.back).c_str());
  }
  Layout followed = defaultLayout();
  followed.card[kPitchShiftSlot] = Card::FormantFollower;
  check(m.settings.cleanupEq == CleanupEq::Off && m.settings.outputLevel == OutputLevel::Line &&
            m.settings.inputJack == InputJack::Mic && m.settings.topSwitch == TopSwitch::Mute && !m.settings.debug &&
            m.layout == followed,
        "menu: a second click on each row restores the defaults, and slot 3 moves on to Apraxia");
}

// The SLOT 8 row reads the layout, so its label follows the slot that holds the reverb card and its
// value follows the card.
void checkMenuReverbValue() {
  struct Case {
    const char* name;
    Layout layout;
    const char* label;
    const char* value;
  };
  Layout chasm = defaultLayout();
  chasm.card[7] = Card::ReverbChasm;
  Layout moved = defaultLayout();  // the reverb card in slot 1, with Empty where it was
  moved.card[0] = Card::ReverbChasm;
  moved.card[7] = Card::Empty;
  Layout none = defaultLayout();  // never valid; the row still names a card
  none.card[7] = Card::Empty;
  const Case cases[] = {
      {"Spring in slot 8", defaultLayout(), "SLOT 8", "SPRING"},
      {"Chasm in slot 8", chasm, "SLOT 8", "CHASM"},
      {"Chasm in slot 1", moved, "SLOT 1", "CHASM"},
      {"a layout with no reverb card", none, "SLOT -", "SPRING"},
  };
  for (const Case& c : cases) {
    MenuRig m;
    m.layout = c.layout;
    m.openListAt(kReverb);
    m.draw();
    const std::string name = std::string("menu: the reverb row reads ") + c.label + " " + c.value + " for " + c.name;
    check(listRowIs(m.canvas, m.row(kReverb), c.label, c.value, true), name.c_str());
  }
}

// A click on SLOT 8 swaps the card in the slot that holds it, between Spring and Chasm, and leaves
// every other slot alone.
void checkMenuReverbClick() {
  MenuRig m;
  m.openListAt(kReverb);
  const Layout before = m.layout;
  const UiAction a = m.step(0, true);
  check(a == UiAction::SwapReverb && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::LayoutChanged,
        "menu: a click on SLOT 8 asks for the swap and the layout changes");
  bool othersSame = true;
  for (int s = 0; s < kSlotCount; ++s) othersSame = othersSame && (s == 7 || m.layout.card[s] == before.card[s]);
  check(m.layout.card[7] == Card::ReverbChasm && othersSame, "menu: Spring becomes Chasm in its slot, the other slots stay");
  check(layoutValid(m.layout).ok(), "menu: the swapped layout passes the placement rules");
  m.draw();
  check(cursorRowIs(m.canvas, m.row(kReverb), kReverb, "CHASM"), "menu: the row shows CHASM after the swap");

  check(ui::applyAction(m.step(0, true), m.settings, m.layout) == ui::ApplyResult::LayoutChanged &&
            m.layout == before,
        "menu: a second click swaps Chasm back to Spring");

  MenuRig moved;
  moved.layout.card[0] = Card::ReverbChasm;
  moved.layout.card[7] = Card::Empty;
  moved.openListAt(kReverb);
  check(ui::applyAction(moved.step(0, true), moved.settings, moved.layout) == ui::ApplyResult::LayoutChanged &&
            moved.layout.card[0] == Card::ReverbSpring && moved.layout.card[7] == Card::Empty,
        "menu: the card swaps in the slot that holds it");
}

// The Pitch Shift and Formant Shift row reads the layout, so its label follows the slot that holds the card and its
// value follows the card. With neither card placed it reads SLOT - and PITCH, the default.
void checkMenuPitchFormantValue() {
  struct Case {
    const char* name;
    Layout layout;
    const char* label;
    const char* value;
  };
  Layout formantShift = defaultLayout();
  formantShift.card[kPitchShiftSlot] = Card::FormantShift;
  Layout moved = defaultLayout();  // Pitch Shift in slot 1, with Empty where it was
  moved.card[0] = Card::PitchShift;
  moved.card[kPitchShiftSlot] = Card::Empty;
  Layout movedFormantShift = moved;
  movedFormantShift.card[0] = Card::FormantShift;
  Layout none = defaultLayout();
  none.card[kPitchShiftSlot] = Card::Empty;
  Layout follower = defaultLayout();
  follower.card[kPitchShiftSlot] = Card::FormantFollower;
  const Case cases[] = {
      {"Pitch Shift in slot 3", defaultLayout(), "SLOT 3", "PITCH"},
      {"Formant Shift in slot 3", formantShift, "SLOT 3", "FORMANT"},
      {"Apraxia in slot 3", follower, "SLOT 3", "APRAXIA"},
      {"Pitch Shift in slot 1", moved, "SLOT 1", "PITCH"},
      {"Formant Shift in slot 1", movedFormantShift, "SLOT 1", "FORMANT"},
      {"a layout with neither card", none, "SLOT -", "PITCH"},
  };
  for (const Case& c : cases) {
    MenuRig m;
    m.layout = c.layout;
    m.openListAt(kPitchFormant);
    m.draw();
    const std::string name = std::string("menu: the Pitch Shift and Formant Shift row reads ") + c.label + " " + c.value + " for " + c.name;
    check(listRowIs(m.canvas, m.row(kPitchFormant), c.label, c.value, true), name.c_str());
  }
}

// The row repaints when only its label changes, which happens when the card moves to another slot.
void checkMenuPitchFormantRedraw() {
  MenuRig m;
  m.openListAt(kPitchFormant);
  m.draw();
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: an unchanged Pitch Shift and Formant Shift row is not redrawn");
  std::swap(m.layout.card[kPitchShiftSlot], m.layout.card[kPitchShiftSlot - 1]);  // Pitch Shift to slot 2, ahead of every other family
  m.draw();
  check(!pagesClean(m.canvas) && listRowIs(m.canvas, m.row(kPitchFormant), "SLOT 2", "PITCH", true),
        "menu: moving Pitch Shift to slot 2 repaints the row with the new slot and the same value");
}

// A click on the Pitch Shift and Formant Shift row swaps the card in the slot that holds it and leaves every other
// slot and setting alone. The default layout has room for Formant Shift, so the first swap is taken. A swap
// is refused in a layout the box would not load, and the row then still reads the card the layout holds.
void checkMenuPitchFormantClick() {
  Layout formantShift = defaultLayout();
  formantShift.card[kPitchShiftSlot] = Card::FormantShift;
  MenuRig m;
  m.openListAt(kPitchFormant);
  const UiAction a = m.step(0, true);
  check(a == UiAction::SwapPitchFormant, "menu: a click on the Pitch Shift and Formant Shift row asks for the swap");
  check(ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::LayoutChanged && m.layout == formantShift,
        "menu: Pitch Shift becomes Formant Shift in its slot with the other slots as they were");
  m.draw();
  check(cursorRowIs(m.canvas, m.row(kPitchFormant), kPitchFormant, "FORMANT"),
        "menu: the row shows the card the layout holds after the click");
  check(sameSettings(m.settings, Settings()), "menu: the swap touches no setting");
  Layout follower = defaultLayout();
  follower.card[kPitchShiftSlot] = Card::FormantFollower;
  check(ui::applyAction(m.step(0, true), m.settings, m.layout) == ui::ApplyResult::LayoutChanged && m.layout == follower,
        "menu: a second click moves Formant Shift on to Apraxia");
  m.draw();
  check(cursorRowIs(m.canvas, m.row(kPitchFormant), kPitchFormant, "APRAXIA"),
        "menu: the row reads APRAXIA after the second click");
  check(ui::applyAction(m.step(0, true), m.settings, m.layout) == ui::ApplyResult::LayoutChanged &&
            m.layout == defaultLayout(),
        "menu: a third click brings Pitch Shift back");

  // No layout goes over a CPU line with the stress-run rows, so the swap is refused in a layout the box
  // would not load either way: two reverb cards.
  MenuRig tight;
  tight.layout = {{Card::InputGate, Card::ReverbSpring, Card::FormantShift, Card::Crowd, Card::Slapback, Card::Distortion,
                   Card::Unison, Card::ReverbChasm}};
  Layout pitchShift = tight.layout;
  pitchShift.card[kPitchShiftSlot] = Card::PitchShift;
  check(!layoutValid(tight.layout).ok() && !layoutValid(pitchShift).ok(),
        "menu: the layout with two reverb cards would not load with Formant Shift or with Pitch Shift");
  const Layout tightBefore = tight.layout;
  tight.openListAt(kPitchFormant);
  const UiAction refused = tight.step(0, true);
  check(refused == UiAction::SwapPitchFormant &&
            ui::applyAction(refused, tight.settings, tight.layout) == ui::ApplyResult::None && tight.layout == tightBefore,
        "menu: a swap the box would not load leaves the layout as it is");
  tight.draw();
  check(cursorRowIs(tight.canvas, tight.row(kPitchFormant), kPitchFormant, "FORMANT"),
        "menu: and the row still reads FORMANT");

  // Pitch Shift in slot 1 and Formant Shift in slot 3: the finder names slot 1 and Formant Shift would repeat.
  MenuRig both;
  both.layout.card[0] = Card::PitchShift;
  both.layout.card[kPitchShiftSlot] = Card::FormantShift;
  const Layout bothBefore = both.layout;
  both.openListAt(kPitchFormant);
  check(ui::applyAction(both.step(0, true), both.settings, both.layout) == ui::ApplyResult::None && both.layout == bothBefore,
        "menu: with Pitch Shift and Formant Shift both placed the click changes nothing");

  // With neither card placed the row reads SLOT - and a click changes nothing.
  MenuRig none;
  none.layout.card[kPitchShiftSlot] = Card::Empty;
  none.openListAt(kPitchFormant);
  none.draw();
  check(listRowIs(none.canvas, none.row(kPitchFormant), "SLOT -", "PITCH", true), "menu: the row reads SLOT - with no card to swap");
  const Layout noneBefore = none.layout;
  const UiAction nothing = none.step(0, true);
  check(nothing == UiAction::SwapPitchFormant && ui::applyAction(nothing, none.settings, none.layout) == ui::ApplyResult::None &&
            none.layout == noneBefore,
        "menu: a click on SLOT - on the Pitch Shift and Formant Shift row changes nothing");
}

// The Unison and Crowd row reads the layout, so its label follows the slot that holds the card and
// its value follows the card. With neither card placed it reads SLOT - and UNISON, the default.
void checkMenuUnisonCrowdValue() {
  struct Case {
    const char* name;
    Layout layout;
    const char* label;
    const char* value;
  };
  Layout crowd = defaultLayout();
  crowd.card[kUnisonSlot] = Card::Crowd;
  Layout moved = defaultLayout();  // Unison in slot 1, with Empty where it was
  moved.card[0] = Card::Unison;
  moved.card[kUnisonSlot] = Card::Empty;
  Layout movedCrowd = moved;
  movedCrowd.card[0] = Card::Crowd;
  Layout last = defaultLayout();  // Unison in slot 8, where the reverb card was; never valid, the row still names the slot
  last.card[kUnisonSlot] = Card::Empty;
  last.card[kReverbSlot] = Card::Unison;
  Layout none = defaultLayout();
  none.card[kUnisonSlot] = Card::Empty;
  const Case cases[] = {
      {"Unison in slot 4", defaultLayout(), "SLOT 4", "UNISON"},
      {"Mob in slot 4", crowd, "SLOT 4", "MOB"},
      {"Unison in slot 1", moved, "SLOT 1", "UNISON"},
      {"Mob in slot 1", movedCrowd, "SLOT 1", "MOB"},
      {"Unison in slot 8", last, "SLOT 8", "UNISON"},
      {"a layout with neither card", none, "SLOT -", "UNISON"},
  };
  for (const Case& c : cases) {
    MenuRig m;
    m.layout = c.layout;
    m.openListAt(kUnisonCrowd);
    m.draw();
    const std::string name = std::string("menu: the Unison and Crowd row reads ") + c.label + " " + c.value + " for " + c.name;
    check(listRowIs(m.canvas, m.row(kUnisonCrowd), c.label, c.value, true), name.c_str());
  }
}

// The row repaints when only its label changes, which happens when the card moves to another slot
// and keeps its kind.
void checkMenuUnisonCrowdRedraw() {
  MenuRig m;
  m.openListAt(kUnisonCrowd);
  m.draw();
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: an unchanged Unison and Crowd row is not redrawn");
  std::swap(m.layout.card[kUnisonSlot], m.layout.card[kUnisonSlot + 1]);  // Unison to slot 5, Echo to slot 4
  m.draw();
  check(!pagesClean(m.canvas) && listRowIs(m.canvas, m.row(kUnisonCrowd), "SLOT 5", "UNISON", true),
        "menu: moving Unison to slot 5 repaints the row with the new slot and the same value");
}

// A click on the Unison and Crowd row swaps the card in the slot that holds it and leaves every other
// slot alone. Whether the other card is accepted follows layoutValid, so each expected layout is
// derived from it and the checks hold under any cost row for Crowd.
void checkMenuUnisonCrowdClick() {
  const Layout start = defaultLayout();
  Layout swapped = start;
  swapped.card[kUnisonSlot] = Card::Crowd;
  const bool fits = layoutValid(swapped).ok();

  MenuRig m;
  m.openListAt(kUnisonCrowd);
  const UiAction a = m.step(0, true);
  check(a == UiAction::SwapUnisonCrowd, "menu: a click on the Unison and Crowd row asks for the swap");
  const ui::ApplyResult result = ui::applyAction(a, m.settings, m.layout);
  check(result == (fits ? ui::ApplyResult::LayoutChanged : ui::ApplyResult::None),
        "menu: the swap changes the layout when layoutValid accepts it and reports nothing when it does not");
  check(m.layout == (fits ? swapped : start), "menu: Unison becomes Mob in its slot with the other slots as they were, or stays");
  m.draw();
  check(cursorRowIs(m.canvas, m.row(kUnisonCrowd), kUnisonCrowd, fits ? "MOB" : "UNISON"),
        "menu: the row shows the card the layout holds after the click");
  check(sameSettings(m.settings, Settings()), "menu: the swap touches no setting");

  const ui::ApplyResult back = ui::applyAction(m.step(0, true), m.settings, m.layout);
  check(back == (fits ? ui::ApplyResult::LayoutChanged : ui::ApplyResult::None) && m.layout == start,
        "menu: a second click swaps Mob back to Unison, or leaves Unison where it was");

  // Mob placed first: the click asks for Unison, which layoutValid decides.
  MenuRig mob;
  mob.layout = swapped;
  mob.openListAt(kUnisonCrowd);
  const bool unisonFits = layoutValid(start).ok();
  check(ui::applyAction(mob.step(0, true), mob.settings, mob.layout) ==
                (unisonFits ? ui::ApplyResult::LayoutChanged : ui::ApplyResult::None) &&
            mob.layout == (unisonFits ? start : swapped),
        "menu: a click with Mob placed swaps it to Unison when layoutValid accepts it");

  // The card sits in slot 1 and slot 4 is empty: the swap happens in slot 1 and leaves slot 4 alone.
  MenuRig moved;
  moved.layout.card[0] = Card::Unison;
  moved.layout.card[kUnisonSlot] = Card::Empty;
  Layout movedNext = moved.layout;
  movedNext.card[0] = Card::Crowd;
  const bool movedFits = layoutValid(movedNext).ok();
  const Layout movedBefore = moved.layout;
  moved.openListAt(kUnisonCrowd);
  check(ui::applyAction(moved.step(0, true), moved.settings, moved.layout) ==
                (movedFits ? ui::ApplyResult::LayoutChanged : ui::ApplyResult::None) &&
            moved.layout == (movedFits ? movedNext : movedBefore),
        "menu: the card swaps in the slot that holds it");

  // Both cards placed: the finder names the first slot and the other card would repeat, so layoutValid refuses.
  MenuRig both;
  both.layout.card[1] = Card::Crowd;
  both.openListAt(kUnisonCrowd);
  const Layout bothBefore = both.layout;
  check(ui::applyAction(both.step(0, true), both.settings, both.layout) == ui::ApplyResult::None && both.layout == bothBefore,
        "menu: with Unison and Mob both placed the click changes nothing");
}

// With neither card placed the row reads SLOT - and a click asks for the swap but changes nothing.
void checkMenuUnisonCrowdNoSlot() {
  MenuRig m;
  m.layout.card[kUnisonSlot] = Card::Empty;
  m.openListAt(kUnisonCrowd);
  m.draw();
  check(listRowIs(m.canvas, m.row(kUnisonCrowd), "SLOT -", "UNISON", true), "menu: the row reads SLOT - with no card to swap");
  const Layout before = m.layout;
  const UiAction a = m.step(0, true);
  check(a == UiAction::SwapUnisonCrowd && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::None &&
            m.layout == before && sameSettings(m.settings, Settings()),
        "menu: a click on SLOT - changes nothing");
  m.draw();
  check(listRowIs(m.canvas, m.row(kUnisonCrowd), "SLOT -", "UNISON", true), "menu: the row still reads SLOT - after the click");
}

// The slot 7 row reads the layout, so its label follows the slot that holds Gate, Formant Shift, Lo-fi or
// Chatter and its value follows the card. With none of the four placed it reads SLOT - and GATE, the default.
void checkMenuSlot7Value() {
  struct Case {
    const char* name;
    Layout layout;
    const char* label;
    const char* value;
  };
  const auto with = [](Card c) {
    Layout l = defaultLayout();
    l.card[kSlot7Slot] = c;
    return l;
  };
  Layout moved = defaultLayout();  // Chatter in slot 1, with Empty where Gate was
  moved.card[0] = Card::Bloom;
  moved.card[kSlot7Slot] = Card::Empty;
  Layout none = defaultLayout();
  none.card[kSlot7Slot] = Card::Empty;
  const Case cases[] = {
      {"Gate in slot 7", defaultLayout(), "SLOT 7", "GATE"},
      {"Lo-fi in slot 7", with(Card::Lofi), "SLOT 7", "LO-FI"},
      {"Chatter in slot 7", with(Card::Bloom), "SLOT 7", "CHATTER"},
      {"Chatter in slot 1", moved, "SLOT 1", "CHATTER"},
      {"Formant Shift in slot 7, which is no slot 7 card", with(Card::FormantShift), "SLOT -", "GATE"},
      {"a layout with none of the three", none, "SLOT -", "GATE"},
  };
  for (const Case& c : cases) {
    MenuRig m;
    m.layout = c.layout;
    m.openListAt(kSlot7Card);
    m.draw();
    const std::string name = std::string("menu: the slot 7 row reads ") + c.label + " " + c.value + " for " + c.name;
    check(listRowIs(m.canvas, m.row(kSlot7Card), c.label, c.value, true), name.c_str());
  }
}

// The row repaints when only its label changes, which happens when the card moves to another slot, and
// when only its value changes.
void checkMenuSlot7Redraw() {
  MenuRig m;
  m.layout.card[kSlot6Slot] = Card::Empty;  // no Distortion, so Gate moving to slot 6 keeps its place in the list
  m.openListAt(kSlot7Card);
  m.draw();
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: an unchanged slot 7 row is not redrawn");
  std::swap(m.layout.card[kSlot7Slot], m.layout.card[kSlot7Slot - 1]);  // Gate to slot 6
  m.draw();
  check(!pagesClean(m.canvas) && listRowIs(m.canvas, m.row(kSlot7Card), "SLOT 6", "GATE", true),
        "menu: moving Gate to slot 6 repaints the row with the new slot and the same value");
  clearAllDirty(m.canvas);
  m.layout.card[kSlot7Slot - 1] = Card::Bloom;
  m.draw();
  check(!pagesClean(m.canvas) && listRowIs(m.canvas, m.row(kSlot7Card), "SLOT 6", "CHATTER", true),
        "menu: a new card in the same slot repaints the row with the new value");
}

// A click on the slot 7 row asks for the cycle. Applying it takes Gate to Lo-fi to Chatter and back to Gate,
// with every other slot and setting as they were, and the row shows each card. The layout with each card
// survives a save and a reload.
void checkMenuSlot7Click() {
  const Card order[] = {Card::Lofi, Card::Bloom, Card::Gate};
  const char* const values[] = {"LO-FI", "CHATTER", "GATE"};
  MenuRig m;
  m.openListAt(kSlot7Card);
  for (size_t i = 0; i < 3; ++i) {
    const UiAction a = m.step(0, true);
    check(a == UiAction::CycleSlot7Card, "menu: a click on the slot 7 row asks for the cycle");
    check(ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::LayoutChanged && m.layout.card[kSlot7Slot] == order[i],
          (std::string("menu: the cycle moves slot 7 on to ") + values[i]).c_str());
    m.draw();
    check(cursorRowIs(m.canvas, m.row(kSlot7Card), kSlot7Card, values[i]),
          (std::string("menu: the row shows ") + values[i] + " after the click").c_str());
    RecordData saved;
    saved.settings = m.settings;
    saved.layout = m.layout;
    RecordData loaded;
    check(decodeRecord(encodeRecord(saved).data(), loaded) && loaded.layout == m.layout,
          (std::string("menu: a layout with ") + values[i] + " in slot 7 survives a save and a reload").c_str());
  }
  check(m.layout == defaultLayout() && sameSettings(m.settings, Settings()),
        "menu: three clicks come round to the default layout and touch no setting");

  // A card the layout would refuse is passed over: Chatter already sits in slot 8, so the layout refuses a
  // second one, and the click on Lo-fi lands on Gate. No layout goes over a CPU line with the
  // stress-run rows, so a repeat is the refusal that remains.
  MenuRig tight;
  tight.layout = {{Card::ReverbSpring, Card::InputGate, Card::Unison, Card::Crowd, Card::Slapback, Card::Distortion,
                   Card::Lofi, Card::Bloom}};
  Layout bloom = tight.layout;
  bloom.card[kSlot7Slot] = Card::Bloom;
  check(layoutValid(tight.layout).ok() && !layoutValid(bloom).ok(), "menu: the layout fits with Lo-fi and refuses a second Chatter");
  tight.openListAt(kSlot7Card);
  check(ui::applyAction(tight.step(0, true), tight.settings, tight.layout) == ui::ApplyResult::LayoutChanged &&
            tight.layout.card[kSlot7Slot] == Card::Gate,
        "menu: the click passes over the card the layout refuses");
  tight.draw();
  check(cursorRowIs(tight.canvas, tight.row(kSlot7Card), kSlot7Card, "GATE"), "menu: and the row reads the card the cycle landed on");
}

// With none of the three placed the row reads SLOT - and a click asks for the cycle but changes nothing.
void checkMenuSlot7NoSlot() {
  MenuRig m;
  m.layout.card[kSlot7Slot] = Card::Empty;
  m.openListAt(kSlot7Card);
  const Layout before = m.layout;
  const UiAction a = m.step(0, true);
  check(a == UiAction::CycleSlot7Card && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::None &&
            m.layout == before && sameSettings(m.settings, Settings()),
        "menu: a click on SLOT - on the slot 7 row changes nothing");
  m.draw();
  check(listRowIs(m.canvas, m.row(kSlot7Card), "SLOT -", "GATE", true), "menu: the slot 7 row still reads SLOT - GATE after the click");
}

// The OLED BRIGHT row sits below TOP SWITCH and above DEBUG, shows HIGH by default, and each click
// steps to the next value and wraps from MAX to LOW. A click asks for CycleBrightness, and applying
// it reports a settings change.
void checkMenuBrightnessRow() {
  MenuRig m;
  m.openListAt(kBrightness);
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kBrightness), kBrightness, "HIGH") && m.settings.brightness == Brightness::High,
        "menu: OLED BRIGHT starts at HIGH");
  check(kBrightness == kTopSwitch + 1 && kDebug == kBrightness + 1,
        "menu: the OLED BRIGHT row sits after TOP SWITCH and before DEBUG");

  const struct {
    Brightness level;
    const char* value;
  } steps[] = {{Brightness::Max, "MAX"}, {Brightness::Low, "LOW"}, {Brightness::Mid, "MID"}, {Brightness::High, "HIGH"}};
  for (const auto& step : steps) {
    const UiAction a = m.step(0, true);
    check(a == UiAction::CycleBrightness && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::SettingsChanged &&
              m.settings.brightness == step.level,
          (std::string("menu: a click on OLED BRIGHT steps to ") + step.value).c_str());
    m.draw();
    check(cursorRowIs(m.canvas, rowOnScreen(kBrightness), kBrightness, step.value),
          (std::string("menu: the row shows ") + step.value).c_str());
  }
  check(m.layout == defaultLayout() && sameSettings(m.settings, Settings()), "menu: a lap of clicks leaves the layout and the other settings alone");
}

// The DEBUG row toggles its setting, shows OFF by default and sits below OLED BRIGHT.
void checkMenuDebugRow() {
  MenuRig m;
  m.openListAt(kDebug);
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kDebug), kDebug, "OFF") && !m.settings.debug, "menu: DEBUG starts OFF");
  const UiAction a = m.step(0, true);
  check(a == UiAction::ToggleDebug && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::SettingsChanged &&
            m.settings.debug,
        "menu: a click on DEBUG turns it ON");
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kDebug), kDebug, "ON"), "menu: the row shows ON");
  ui::applyAction(m.step(0, true), m.settings, m.layout);
  check(!m.settings.debug, "menu: a second click turns it OFF");
}

// The thirteen rows in list order, with the labels written out and the cursor walked down one step at
// a time. The input filters are not on the list, the five SLOT rows run in slot order from SLOT 3 to
// SLOT 8 between INPUT PAD and CLEANUP EQ, and OLED BRIGHT sits between TOP SWITCH and DEBUG.
void checkMenuRowOrder() {
  static const char* const kSpecOrder[kRowCount] = {"INPUT PAD",   "SLOT 3", "SLOT 4",          "SLOT 6",     "SLOT 7",
                                                    "SLOT 8",      "CLEANUP EQ", "OUTPUT PAD",  "TOP SWITCH",
                                                    "OLED BRIGHT", "DEBUG",  "UPDATE FIRMWARE", "EXIT"};
  MenuRig m;
  m.step(0, true);
  bool inOrder = true;
  for (int cursor = 0; cursor < kRowCount; ++cursor) {
    if (cursor > 0) m.step(1, false);
    m.draw();
    inOrder = inOrder && listRowIs(m.canvas, rowOnScreen(cursor), kSpecOrder[cursor], kDefaultValue[cursor], true);
  }
  check(inOrder && kRowCount == 13,
        "menu: the rows run INPUT PAD, SLOT 3, SLOT 4, SLOT 6, SLOT 7, SLOT 8, CLEANUP EQ, OUTPUT PAD, "
        "TOP SWITCH, OLED BRIGHT, DEBUG, UPDATE FIRMWARE, EXIT");
}

// A valid layout with the swappable families out of enum order: the reverb in slot 3, Unison in slot 4,
// Gate in slot 7, Pitch Shift in slot 8 and no Distortion family card at all.
Layout reorderedLayout() {
  Layout l = defaultLayout();
  std::swap(l.card[kPitchShiftSlot], l.card[kReverbSlot]);
  l.card[kSlot6Slot] = Card::Empty;
  return l;
}

// The five SLOT rows follow the slot that holds each family's card, lowest first, with SLOT - last, and
// stay in the five positions after INPUT PAD.
void checkMenuSlotRowsInSlotOrder() {
  struct Row {
    const char* label;
    const char* value;
    UiAction click;
    int slot;  // zero-based slot the click must change, -1 when no slot holds the card
    SwapSlot family;
  };
  const Row rows[] = {{"SLOT 3", "SPRING", UiAction::SwapReverb, kPitchShiftSlot, SwapSlot::Reverb},
                      {"SLOT 4", "UNISON", UiAction::SwapUnisonCrowd, kUnisonSlot, SwapSlot::UnisonMob},
                      {"SLOT 7", "GATE", UiAction::CycleSlot7Card, kSlot7Slot, SwapSlot::Slot7},
                      {"SLOT 8", "PITCH",UiAction::SwapPitchFormant, kReverbSlot, SwapSlot::PitchFormant},
                      {"SLOT -", "DISTORTION", UiAction::SwapDistortionGrowl, -1, SwapSlot::DistortionDeepthroat}};

  check(layoutValid(reorderedLayout()).ok(), "menu: the reordered test layout passes the placement rules");

  MenuRig walk;
  walk.layout = reorderedLayout();
  walk.step(0, true);
  walk.draw();
  check(listRowIs(walk.canvas, 0, "INPUT PAD", "OFF", true), "menu: on a reordered layout INPUT PAD still leads");
  bool ordered = true;
  for (int i = 0; i < 5; ++i) {
    walk.step(1, false);
    walk.draw();
    ordered = ordered && listRowIs(walk.canvas, rowOnScreen(kPitchFormant + i), rows[i].label, rows[i].value, true);
    if (i == 3) writePgm(walk.canvas, "oled-menu-slot-order.pgm");
  }
  check(ordered, "menu: the SLOT rows read SLOT 3, 4, 7, 8, then SLOT -, in slot order");
  walk.step(1, false);
  walk.draw();
  check(listRowIs(walk.canvas, rowOnScreen(kCleanupEq), "CLEANUP EQ", "OFF", true), "menu: CLEANUP EQ follows the five SLOT rows");

  for (int i = 0; i < 5; ++i) {
    MenuRig m;
    m.layout = reorderedLayout();
    m.step(0, true);
    m.step(kPitchFormant + i, false);  // list position i of the SLOT rows, not a family
    const Layout before = m.layout;
    const UiAction a = m.step(0, true);
    const ui::ApplyResult r = ui::applyAction(a, m.settings, m.layout);
    const std::string name = std::string("menu: a click on ") + rows[i].label + " acts on the family in that slot";
    bool acted = a == rows[i].click;
    if (rows[i].slot >= 0) {
      bool othersSame = true;
      for (int s = 0; s < kSlotCount; ++s) othersSame = othersSame && (s == rows[i].slot || m.layout.card[s] == before.card[s]);
      acted = acted && r == ui::ApplyResult::LayoutChanged && m.layout.card[rows[i].slot] != before.card[rows[i].slot] && othersSame;
    } else {
      acted = acted && r == ui::ApplyResult::None && m.layout == before;
    }
    check(acted, name.c_str());
    // The swap keeps the family in its slot, so the cursor stays on the same label.
    m.draw();
    const std::string stays = std::string("menu: after the click the cursor is still on ") + rows[i].label;
    check(listRowIs(m.canvas, rowOnScreen(kPitchFormant + i), rows[i].label, swapWord(m.layout, rows[i].family), true),
          stays.c_str());
  }
}

// The CLEANUP EQ row starts at OFF and steps OFF, LIGHT, STRONG and back to OFF. LIGHT runs the stage
// without the cuts and STRONG runs it with them, the record keeps the setting, and a reload shows the row.
void checkMenuCleanupEqSavedAndPlayed() {
  MenuRig m;
  m.openListAt(kCleanupEq);
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kCleanupEq), kCleanupEq, "OFF"), "menu: the CLEANUP EQ row starts at OFF");
  ChainSnapshot snap = composeSnapshot(m.layout, m.panel, m.settings, BenchOverrides());
  check(!snap.params.eq.on, "menu: at OFF the stage does not run");

  struct Step {
    const char* value;
    bool on;
    bool cuts;
  };
  const Step steps[] = {{"LIGHT", true, false}, {"STRONG", true, true}};
  for (const Step& s : steps) {
    const UiAction a = m.step(0, true);
    check(a == UiAction::CycleCleanupEq && ui::applyAction(a, m.settings, m.layout) == ui::ApplyResult::SettingsChanged,
          "menu: a click on CLEANUP EQ asks for the next setting");
    m.draw();
    check(cursorRowIs(m.canvas, rowOnScreen(kCleanupEq), kCleanupEq, s.value),
          (std::string("menu: the CLEANUP EQ row reads ") + s.value).c_str());
    snap = composeSnapshot(m.layout, m.panel, m.settings, BenchOverrides());
    check(snap.params.eq.on == s.on && (!s.on || snap.params.eq.cuts == s.cuts),
          (std::string("menu: at ") + s.value + " the snapshot carries the stage and the cuts as set").c_str());
  }

  // m now sits at STRONG.
  RecordData saved;
  saved.settings = m.settings;
  saved.layout = m.layout;
  const RecordBytes bytes = encodeRecord(saved);
  RecordData loaded;
  check(decodeRecord(bytes.data(), loaded) && loaded.settings.cleanupEq == CleanupEq::Strong,
        "menu: the record keeps CLEANUP EQ at STRONG");

  MenuRig again;
  again.settings = loaded.settings;
  again.openListAt(kCleanupEq);
  again.draw();
  check(cursorRowIs(again.canvas, rowOnScreen(kCleanupEq), kCleanupEq, "STRONG"),
        "menu: after the reload the CLEANUP EQ row reads STRONG");
  again.step(0, true);
  ui::applyAction(UiAction::CycleCleanupEq, again.settings, again.layout);
  again.draw();
  check(cursorRowIs(again.canvas, rowOnScreen(kCleanupEq), kCleanupEq, "OFF"), "menu: one more step from STRONG reads OFF");

  // Through the flash store, the way the sketch saves after the debounce.
  FakeFlash flash;
  RecordStore store(flash);
  RecordData booted;
  store.begin(booted);
  store.request(m.layout, m.settings, 1000);
  uint32_t t = 1000 + kSaveDebounceMs;
  for (int i = 0; i < 100 && store.status().busy; ++i) store.poll(t++);
  FakeFlash rebooted;
  std::memcpy(rebooted.mem[0].data(), flash.mem[0].data(), kRecordBytes);
  RecordStore reboot(rebooted);
  RecordData out;
  check(reboot.begin(out) && out.settings.cleanupEq == CleanupEq::Strong, "menu: the next boot loads CLEANUP EQ at STRONG");
}

// What the box saves and plays is what the menu showed.
void checkMenuClicksSavedAndPlayed() {
  MenuRig m;
  const Settings flipped = clickEveryRow(m);
  RecordData saved;
  saved.settings = flipped;
  saved.layout = m.layout;
  RecordData loaded;
  check(decodeRecord(encodeRecord(saved).data(), loaded) &&
            loaded.settings.cleanupEq == flipped.cleanupEq && loaded.settings.outputLevel == flipped.outputLevel &&
            loaded.settings.inputJack == flipped.inputJack && loaded.settings.topSwitch == flipped.topSwitch &&
            loaded.settings.debug && loaded.layout == m.layout && loaded.layout.card[7] == Card::ReverbChasm,
        "menu: the flipped settings and the swapped reverb card survive a save and a reload");
  const ChainSnapshot snap = composeSnapshot(m.layout, m.panel, flipped, BenchOverrides());
  check(!snap.params.eq.on && snap.outputGain < 0.3f,
        "menu: the flipped settings reach the audio snapshot");
  check(snap.params.reverb.engine == cv::kReverbChasm && snap.layout == m.layout,
        "menu: the swapped reverb card reaches the audio snapshot");
  const ChainSnapshot fresh = composeSnapshot(m.layout, m.panel, Settings(), BenchOverrides());
  check(!fresh.params.eq.on && fresh.outputGain == 1.0f, "menu: the default snapshot has CLEANUP EQ off");
}

// A click that changes the layout, OLED BRIGHT or DEBUG leaves a record in flash that the next boot
// loads, the way the sketch's save does after the debounce.
void checkMenuSavedThroughStore() {
  MenuRig m;
  m.openListAt(kReverb);
  ui::applyAction(m.step(0, true), m.settings, m.layout);
  m.step(kBrightness - kReverb, false);
  ui::applyAction(m.step(0, true), m.settings, m.layout);
  m.step(kDebug - kBrightness, false);
  ui::applyAction(m.step(0, true), m.settings, m.layout);

  FakeFlash flash;
  RecordStore store(flash);
  RecordData booted;
  store.begin(booted);
  store.request(m.layout, m.settings, 1000);
  uint32_t t = 1000 + kSaveDebounceMs;
  for (int i = 0; i < 100 && store.status().busy; ++i) store.poll(t++);
  check(store.status().sequence == 1 && flash.programs == kWordsPerRecord, "menu: the click's layout and settings write one record");

  FakeFlash again;
  std::memcpy(again.mem[0].data(), flash.mem[0].data(), kRecordBytes);
  RecordStore reboot(again);
  RecordData out;
  check(reboot.begin(out) && out.layout.card[7] == Card::ReverbChasm && out.settings.debug &&
            out.settings.brightness == Brightness::Max,
        "menu: the next boot loads Chasm, OLED BRIGHT MAX and DEBUG ON");
}

// Until the face is on the panel, nobody can see the menu, so a click or a turn must do nothing.
void checkMenuDeafUntilListening() {
  Menu menu;
  const Layout layout = defaultLayout();
  UiInput click;
  click.click = true;
  UiInput turn;
  turn.detents = 3;
  check(menu.update(click, 100, layout) == UiAction::None && menu.update(turn, 110, layout) == UiAction::None && !menu.open(),
        "menu: before listen() a click and a turn open nothing");
  check(menu.update(click, 120, layout) == UiAction::None && !menu.open(), "menu: a second click before listen() flips no setting");
  menu.listen();
  check(menu.update(click, 130, layout) == UiAction::None && menu.open(), "menu: once listening, a click opens the list");
  check(menu.update(click, 140, layout) == UiAction::ToggleInputJack, "menu: and the list starts on its first row, untouched by the dropped turn");
}

void checkMenuWrapAndCombo() {
  MenuRig m;
  m.openListAt(kRowCount + kCleanupEq);  // a full lap and more detents lands on CLEANUP EQ
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kCleanupEq), kCleanupEq, "OFF"), "menu: a lap and six detents wraps around the list");
  m.step(-(kRowCount + kCleanupEq), false);  // back by the same lands on item 0
  m.draw();
  check(cursorRowIs(m.canvas, kInput, kInput, "OFF"), "menu: a lap and six detents back wraps the other way");

  MenuRig n;
  n.openListAt(0);
  check(n.step(1, true) == UiAction::SwapPitchFormant, "menu: a turn and a click in one pass act on the new cursor");
}

void checkMenuScreens() {
  MenuRig m;
  m.step(0, true);
  m.menu.showChainView();
  m.draw();
  check(rowIs(m.canvas, 0, chainRow(m.layout, 0).c_str()), "menu: chain view starts at slot 1");
  check(rowIs(m.canvas, kDisplayRows - 1, chainRow(m.layout, 7).c_str()), "menu: chain view shows slot 8");
  check(m.step(0, true) == UiAction::None, "menu: a click in the chain view has no action");
  m.draw();
  check(cursorRowIs(m.canvas, 0, kInput, "OFF"), "menu: click leaves the chain view for the list");

  m.step(kUpdate, false);
  m.step(0, true);
  m.draw();
  const std::string have = std::string("You have ") + kFirmwareVersion + ".";
  check(rowIs(m.canvas, 0, "Update the firmware?") && rowIs(m.canvas, 2, have.c_str()),
        "menu: confirm screen asks and names the version on the box");
  check(rowIs(m.canvas, 4, "Click to start.") && rowIs(m.canvas, 6, "Turn to cancel."),
        "menu: confirm screen says a click starts and a turn cancels");
  check(rowIs(m.canvas, 1, "") && rowIs(m.canvas, 3, "") && rowIs(m.canvas, 5, "") && rowIs(m.canvas, 7, ""),
        "menu: confirm screen keeps a blank row between sentences");
  m.step(1, false);
  m.draw();
  check(cursorRowIs(m.canvas, rowOnScreen(kUpdate), kUpdate, ">"),
        "menu: turn cancels the confirm and returns to the list, still scrolled to Update");
  m.step(0, true);
  check(m.step(0, true) == UiAction::EnterDfu, "menu: click on confirm enters DFU");
}

// From the confirm click to the reset the glass says the update is starting, takes no input and
// never times out, because the reset waits on the flash.
void checkMenuUpdateStarting() {
  MenuRig m;
  m.openListAt(kUpdate);
  m.step(0, true);
  check(m.step(0, true) == UiAction::EnterDfu, "menu: the confirm click starts the update");
  m.draw();
  check(rowIs(m.canvas, 0, "Starting the update.") && rowIs(m.canvas, 2, "Wait a moment.") && rowIs(m.canvas, 4, "") &&
            rowIs(m.canvas, 6, ""),
        "menu: the starting screen replaces the confirm screen");
  check(m.step(1, false) == UiAction::None && m.step(0, true) == UiAction::None && m.menu.open(),
        "menu: turns and clicks leave the starting screen up");
  m.step(0, false, 60000);
  check(m.menu.open(), "menu: the starting screen stays up until the reset");
  writePgm(m.canvas, "oled-update-starting.pgm");
}

void checkMenuExit() {
  MenuRig m;
  m.openListAt(kExit);
  m.draw();
  check(cursorRowIs(m.canvas, kVisible - 1, kExit, ""), "menu: the cursor sits on Exit, the last visible row");
  check(m.step(0, true) == UiAction::None, "menu: Exit click has no action");
  check(!m.menu.open(), "menu: Exit closes the menu");
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: a closed menu draws nothing after Exit");
}

// A hold closes the open list from any row, as the EXIT row does, and flips nothing on the way. It
// opens a closed menu as a click does, and it does nothing on the confirm, chain or starting screens.
void checkMenuHold() {
  for (const int row : {static_cast<int>(kInput), static_cast<int>(kReverb), static_cast<int>(kDebug)}) {
    MenuRig m;
    m.openListAt(row);
    const UiAction a = m.hold();
    const std::string name = std::string("menu: a hold on ") + kLabel[row] + " closes the menu and flips nothing";
    check(a == UiAction::None && !m.menu.open() && sameSettings(m.settings, Settings()) && m.layout == defaultLayout(),
          name.c_str());
  }

  MenuRig reopen;
  reopen.openListAt(kExit);
  reopen.hold();
  reopen.step(0, true);
  reopen.draw();
  check(sameCanvas(reopen.canvas, listCanvas(0, kInput)), "menu: after a hold the list opens again at the top");

  MenuRig closed;
  check(closed.hold() == UiAction::None && closed.menu.open(), "menu: a hold with the menu closed opens the list as a click does");
  closed.draw();
  check(sameCanvas(closed.canvas, listCanvas(0, kInput)), "menu: and the list it opens starts at the top");

  MenuRig confirm;
  confirm.openListAt(kUpdate);
  confirm.step(0, true);
  check(confirm.hold() == UiAction::None && confirm.menu.open(), "menu: a hold on the update confirm starts nothing and closes nothing");
  confirm.draw();
  const std::string have = std::string("You have ") + kFirmwareVersion + ".";
  check(rowIs(confirm.canvas, 0, "Update the firmware?") && rowIs(confirm.canvas, 2, have.c_str()),
        "menu: and the confirm screen stays up");

  MenuRig chain;
  chain.step(0, true);
  chain.menu.showChainView();
  check(chain.hold() == UiAction::None && chain.menu.open(), "menu: a hold in the chain view closes nothing");

  MenuRig starting;
  starting.openListAt(kUpdate);
  starting.step(0, true);
  starting.step(0, true);
  starting.hold();
  check(starting.menu.open(), "menu: a hold on the starting screen closes nothing");

  MenuRig timeout;
  timeout.openListAt(kUpdate);
  timeout.step(0, true);
  timeout.step(0, false, 14000);
  timeout.hold();
  timeout.step(0, false, 14000);
  check(timeout.menu.open(), "menu: a hold counts as activity for the 15 s timeout");

  Menu deaf;
  UiInput held;
  held.hold = true;
  check(deaf.update(held, 100, defaultLayout()) ==UiAction::None && !deaf.open(), "menu: before listen() a hold opens nothing");
}

void checkMenuTimeout() {
  MenuRig m;
  m.step(0, true);
  m.step(0, false, 14000);
  m.draw();
  check(cursorRowIs(m.canvas, 0, kInput, "OFF") && m.menu.open(), "menu: still open before the timeout");
  m.step(0, false, 1500);
  check(!m.menu.open(), "menu: 15 s without input closes it");

  MenuRig chain;
  chain.step(0, true);
  chain.menu.showChainView();
  chain.step(0, false, 15001);
  check(!chain.menu.open(), "menu: the chain view times out");

  MenuRig dfu;
  dfu.openListAt(kUpdate);
  dfu.step(0, true);
  dfu.step(0, false, 15001);
  check(!dfu.menu.open(), "menu: the DFU confirm times out without acting");
}

// Feeds the MENU button into the menu pass by pass, 1 ms apart, up to `endMs`, with the button down
// from `downMs` until `upMs`. Returns the last action the menu gave.
UiAction pressThrough(MenuRig& m, uint32_t downMs, uint32_t upMs, uint32_t endMs) {
  MenuButton button;
  button.reset(false);
  UiAction last = UiAction::None;
  for (uint32_t t = m.nowMs + 1; t <= endMs; ++t) {
    const MenuButtonEvent ev = button.update(t >= downMs && t < upMs, t);
    UiInput in;
    in.click = ev.click;
    in.hold = ev.hold;
    in.press = ev.press;
    const UiAction a = m.menu.update(in, t, m.layout);
    if (a != UiAction::None) last = a;
  }
  m.nowMs = endMs;
  return last;
}

// A press that starts before the 15 s timeout keeps the list open until the button acts.
void checkMenuPressAcrossTimeout() {
  MenuRig click;
  click.openListAt(kInput);
  const uint32_t t = click.nowMs;
  const UiAction a = pressThrough(click, t + 14700, t + 15100, t + 15200);
  check(a == UiAction::ToggleInputJack && click.menu.open(),
        "menu: a click pressed at 14.7 s and released at 15.1 s acts on its row");

  MenuRig hold;
  hold.openListAt(kOutput);
  const uint32_t h = hold.nowMs;
  pressThrough(hold, h + 14700, h + 15500, h + 15600);
  check(!hold.menu.open(), "menu: a hold pressed at 14.7 s and held past 15 s closes the menu");
}

void checkMenuRedraw() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: an unchanged frame is not redrawn");

  // A change to anything the list shows repaints; a change to a row outside the window does not.
  m.settings.outputLevel = OutputLevel::Mic;  // OUTPUT PAD is item 8, outside the window of items 0 to 3
  m.draw();
  check(pagesClean(m.canvas), "menu: a value change outside the window is not redrawn");
  m.settings.inputJack = InputJack::Line;
  m.draw();
  check(!pagesClean(m.canvas) && cursorRowIs(m.canvas, 0, kInput, "ON"), "menu: a value change in the window repaints it");
  clearAllDirty(m.canvas);
  m.step(1, false);
  m.draw();
  check(!pagesClean(m.canvas) && listRowIs(m.canvas, 0, "INPUT PAD", "ON") && cursorRowIs(m.canvas, 1, kPitchFormant, "PITCH"),
        "menu: a cursor move repaints");
  clearAllDirty(m.canvas);
  m.step(3, false);  // the cursor passes the last row to item 4, so the window scrolls to start at item 1
  m.draw();
  check(!pagesClean(m.canvas) && cursorRowIs(m.canvas, 3, kSlot7Card, "GATE"), "menu: a scroll repaints");
  clearAllDirty(m.canvas);
  m.draw();
  check(pagesClean(m.canvas), "menu: and the scrolled window is then skipped when unchanged");
}

void checkMenuInvalidate() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  clearAllDirty(m.canvas);
  m.menu.invalidate();
  m.draw();
  check(!pagesClean(m.canvas), "menu: invalidate makes the next draw repaint");
}

void checkScreenshots() {
  MenuRig m;
  m.step(0, true);
  m.draw();
  bool listRows = true;
  for (int r = 0; r < kVisible; ++r) listRows = listRows && listRowIs(m.canvas, r, kLabel[r], kDefaultValue[r], r == kInput);
  check(listRows, "screens: menu rows");
  writePgm(m.canvas, "oled-menu.pgm");

  // The first page with the cursor on the Unison and Crowd row, once with each card.
  MenuRig unison;
  unison.openListAt(kUnisonCrowd);
  unison.draw();
  check(cursorRowIs(unison.canvas, kUnisonCrowd, kUnisonCrowd, "UNISON") &&
            listRowIs(unison.canvas, kInput, kLabel[kInput], kDefaultValue[kInput]) &&
            listRowIs(unison.canvas, kPitchFormant, kLabel[kPitchFormant], kDefaultValue[kPitchFormant]),
        "screens: menu rows with the cursor on SLOT 4 UNISON");
  writePgm(unison.canvas, "oled-menu-unison.pgm");

  // The Pitch Shift and Formant Shift row with the cursor on it, once with each card.
  for (const bool formant : {false, true}) {
    MenuRig pitchShift;
    pitchShift.layout.card[kPitchShiftSlot] = formant ? Card::FormantShift : Card::PitchShift;
    pitchShift.openListAt(kPitchFormant);
    pitchShift.draw();
    check(cursorRowIs(pitchShift.canvas, kPitchFormant, kPitchFormant, formant ? "FORMANT" : "PITCH") &&
              listRowIs(pitchShift.canvas, kInput, kLabel[kInput], kDefaultValue[kInput]) &&
              listRowIs(pitchShift.canvas, kUnisonCrowd, kLabel[kUnisonCrowd], kDefaultValue[kUnisonCrowd]),
          formant ? "screens: menu rows with the cursor on SLOT 3 FORMANT" : "screens: menu rows with the cursor on SLOT 3 PITCH");
    writePgm(pitchShift.canvas, formant ? "oled-menu-formant.pgm" : "oled-menu-pitch-shift.pgm");
  }

  MenuRig mob;
  mob.layout.card[kUnisonSlot] = Card::Crowd;
  mob.openListAt(kUnisonCrowd);
  mob.draw();
  check(cursorRowIs(mob.canvas, kUnisonCrowd, kUnisonCrowd, "MOB"), "screens: menu rows with the cursor on SLOT 4 MOB");
  writePgm(mob.canvas, "oled-menu-mob.pgm");

  // The slot 6 row with the cursor on it, once for each of its two cards. The window has scrolled one
  // row, so the cursor sits on the last visible row and the Unison and Crowd row above it.
  for (const Card card : {Card::Distortion, Card::Growl}) {
    MenuRig slot6;
    slot6.layout.card[kSlot6Slot] = card;
    slot6.openListAt(kDistortionGrowl);
    slot6.draw();
    const char* value = card == Card::Growl ? "DEEPTHROAT" : "DISTORTION";
    check(cursorRowIs(slot6.canvas, rowOnScreen(kDistortionGrowl), kDistortionGrowl, value) &&
              listRowIs(slot6.canvas, rowOnScreen(kDistortionGrowl) - 1, kLabel[kUnisonCrowd], kDefaultValue[kUnisonCrowd]),
          (std::string("screens: menu rows with the cursor on SLOT 6 ") + value).c_str());
  }

  // The slot 7 row with the cursor on it, once for each of the three cards. The window has scrolled one
  // row, so the cursor sits on the last visible row and the Distortion and Growl row above it.
  const struct {
    Card card;
    const char* value;
    const char* file;
  } slot7Shots[] = {{Card::Gate, "GATE", "oled-menu-slot7-gate.pgm"},
                    {Card::Lofi, "LO-FI", "oled-menu-slot7-lofi.pgm"},
                    {Card::Bloom, "CHATTER", "oled-menu-slot7-chatter.pgm"}};
  for (const auto& shot : slot7Shots) {
    MenuRig slot7;
    slot7.layout.card[kSlot7Slot] = shot.card;
    slot7.openListAt(kSlot7Card);
    slot7.draw();
    check(cursorRowIs(slot7.canvas, rowOnScreen(kSlot7Card), kSlot7Card, shot.value) &&
              listRowIs(slot7.canvas, rowOnScreen(kSlot7Card) - 1, kLabel[kDistortionGrowl], kDefaultValue[kDistortionGrowl]),
          (std::string("screens: menu rows with the cursor on SLOT 7 ") + shot.value).c_str());
    writePgm(slot7.canvas, shot.file);
  }

  MenuRig scrolled;
  scrolled.openListAt(kExit);
  scrolled.draw();
  check(sameCanvas(scrolled.canvas, listCanvas(kLastTop, kExit)), "screens: scrolled menu rows");
  writePgm(scrolled.canvas, "oled-menu-scrolled.pgm");

  // The CLEANUP EQ row with the cursor on it, directly below SLOT 8.
  MenuRig eq;
  eq.openListAt(kCleanupEq);
  eq.draw();
  check(cursorRowIs(eq.canvas, rowOnScreen(kCleanupEq), kCleanupEq, "OFF") &&
            listRowIs(eq.canvas, rowOnScreen(kCleanupEq) - 1, kLabel[kReverb], kDefaultValue[kReverb]),
        "screens: menu rows with the cursor on CLEANUP EQ, directly below SLOT 8");
  writePgm(eq.canvas, "oled-menu-cleanup-eq.pgm");

  // The CLEANUP EQ row at LIGHT and at STRONG with the cursor on SLOT 8 above it.
  const struct {
    CleanupEq setting;
    const char* value;
    const char* file;
  } eqShots[] = {{CleanupEq::Light, "LIGHT", "oled-menu-cleanup-eq-light.pgm"},
                 {CleanupEq::Strong, "STRONG", "oled-menu-cleanup-eq-strong.pgm"}};
  for (const auto& shot : eqShots) {
    MenuRig set;
    set.settings.cleanupEq = shot.setting;
    set.openListAt(kCleanupEq);
    set.step(-1, false);
    set.draw();
    check(cursorRowIs(set.canvas, rowOnScreen(kCleanupEq) - 1, kReverb, kDefaultValue[kReverb]) &&
              listRowIs(set.canvas, rowOnScreen(kCleanupEq), kLabel[kCleanupEq], shot.value),
          (std::string("screens: menu rows with the CLEANUP EQ row at ") + shot.value + " below the cursor").c_str());
    writePgm(set.canvas, shot.file);
  }

  m.menu.showChainView();
  m.draw();
  check(rowIs(m.canvas, 0, chainRow(m.layout, 0).c_str()) && rowIs(m.canvas, 7, chainRow(m.layout, 7).c_str()),
        "screens: chain rows");
  writePgm(m.canvas, "oled-chain.pgm");

  m.step(0, true);
  m.step(kUpdate, false);
  m.step(0, true);
  m.draw();
  check(rowIs(m.canvas, 0, "Update the firmware?") && rowIs(m.canvas, 6, "Turn to cancel."), "screens: confirm rows");
  writePgm(m.canvas, "oled-confirm.pgm");
}

void checkDisplayGrid() {
  check(kDisplayRows * kDisplayRowPx == kCanvasHeight, "display: the rows fill the canvas height");
  check(kDisplayCols * kFont5x7Advance <= kCanvasWidth && (kDisplayCols + 1) * kFont5x7Advance > kCanvasWidth,
        "display: the columns fill the canvas width at the 5x7 advance");
}

}  // namespace

void checkMenu() {
  checkMenuDeafUntilListening();
  checkMenuClosed();
  checkMenuList();
  checkMenuListGeometry();
  checkMenuScroll();
  checkMenuScrollResets();
  checkMenuListPitch();
  checkMenuClicks();
  checkMenuReverbValue();
  checkMenuReverbClick();
  checkMenuPitchFormantValue();
  checkMenuPitchFormantRedraw();
  checkMenuPitchFormantClick();
  checkMenuUnisonCrowdValue();
  checkMenuUnisonCrowdRedraw();
  checkMenuUnisonCrowdClick();
  checkMenuUnisonCrowdNoSlot();
  checkMenuSlot7Value();
  checkMenuSlot7Redraw();
  checkMenuSlot7Click();
  checkMenuSlot7NoSlot();
  checkMenuBrightnessRow();
  checkMenuDebugRow();
  checkMenuRowOrder();
  checkMenuSlotRowsInSlotOrder();
  checkMenuCleanupEqSavedAndPlayed();
  checkMenuClicksSavedAndPlayed();
  checkMenuSavedThroughStore();
  checkMenuWrapAndCombo();
  checkMenuScreens();
  checkMenuUpdateStarting();
  checkOtherScreensKeepGrid();
  checkMenuExit();
  checkMenuHold();
  checkMenuTimeout();
  checkMenuPressAcrossTimeout();
  checkMenuRedraw();
  checkMenuInvalidate();
  checkScreenshots();
  checkDisplayGrid();
}
