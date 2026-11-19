// MENU state machine and its OLED screens. Input events go in, actions come out, and the screens
// are drawn onto a Canvas that a Display backend pushes to the panel. The list draws in Myrtle 7X12
// with a label at the left edge and a value at the right; the confirm, chain and update screens
// draw 5x7 text rows. The code is pure. The screens shown while the menu is closed (voice, readout,
// muted) live in ui/screens, and ui/face picks between them.

#pragma once

#include <stdint.h>

#include <array>

#include "core/canvas.h"
#include "core/display.h"
#include "core/layout.h"
#include "core/panel.h"
#include "core/settings.h"

// What the encoder did since the last pass.
struct UiInput {
  int32_t detents = 0;  // signed turn steps
  bool click = false;   // the button went up after a press shorter than kMenuHoldMs
  bool hold = false;    // the button has been down for kMenuHoldMs; sent once per press
  bool press = false;   // the button went down; counts as activity
};

// What the sketch must do after an update. The menu never edits settings itself.
enum class UiAction : uint8_t {
  None,
  CycleCleanupEq,
  ToggleOutput,
  ToggleInputJack,
  CycleTopSwitch,
  CycleBrightness,
  ToggleDebug,
  SwapReverb,           // the layout's reverb card changes between Spring and Chasm
  SwapPitchFormant,     // the slot that holds Pitch Shift, Formant Shift or Apraxia takes the next of the three
  SwapUnisonMob,      // the slot that holds Unison or Mob takes the other card
  SwapDistortionDeepthroat,  // the slot that holds Distortion or Deepthroat takes the other
  CycleSlot7Card,       // the slot that holds Gate, Lo-fi or Chatter takes the next of the three
  EnterDfu,
};

// Read-only state the screens draw. `layout` names the cards, `panel` holds the knob readings and
// `settings` the menu values. `topSwitchOn` says the top switch sits in its engaged position,
// whether it mutes or bypasses. `loadPercent` is the audio load the voice screen shows while the
// DEBUG setting is on. `heldMask` is the load rule's held slots, bit s for slot s, which the voice
// screen's OVERLOAD row names.
struct UiContext {
  const Layout& layout;
  const PanelReading& panel;
  const Settings& settings;
  bool topSwitchOn;
  int loadPercent = 0;
  uint8_t heldMask = 0;
};

// The text of one screen: kDisplayRows rows of up to kDisplayCols characters, each NUL-terminated.
// A 5x7 screen draws its rows as they stand. The list keeps the value of each visible row in the
// first rows and the label of each in the rows after them, because a label can follow the layout.
using MenuFrame = std::array<std::array<char, kDisplayCols + 1>, kDisplayRows>;

class Menu {
 public:
  // Takes the encoder's input. Until listen() it drops every click, hold and turn. A hold closes the
  // list the way EXIT does, opens the list when the menu is closed the way a click does, and does
  // nothing on the other screens.
  // `layout` orders the five SLOT rows, so a click acts on the row the screen shows.
  UiAction update(const UiInput& in, uint32_t nowMs, const Layout& layout);

  // Lets input through. The face calls it on every tick, so a click or a turn during the boot splash,
  // when nobody could see the menu it opened, does nothing.
  void listen() { listening_ = true; }

  // True while a menu screen is up, which is until Exit or the timeout closes it, and from the
  // update's confirm click until the reset.
  bool open() const { return mode_ != Mode::Idle; }

  // Redraws the canvas when the screen differs from the last one drawn. Does nothing while the menu
  // is closed.
  void draw(const UiContext& ctx, Canvas& canvas);

  // Forgets the last frame, so the next draw repaints even if the content is unchanged. Call it
  // after something else drew on the canvas.
  void invalidate() { shownValid_ = false; }

  // Opens the read-only chain view. No list row opens it, so only the menu tests call this.
  void showChainView() { mode_ = Mode::ChainView; }

 private:
  enum class Mode : uint8_t { Idle, List, ChainView, ConfirmDfu, Starting };

  // Everything a draw puts on the canvas. A draw that builds the same screen as the last one is
  // skipped. The list sets cursor and top, which stay zero on the other screens.
  struct Drawn {
    Mode mode = Mode::Idle;
    uint8_t cursor = 0;
    uint8_t top = 0;
    MenuFrame text = {};

    bool operator==(const Drawn& o) const {
      return mode == o.mode && cursor == o.cursor && top == o.top && text == o.text;
    }
  };

  UiAction onClick(const Layout& layout);
  void onHold(const Layout& layout);
  void onTurn(int32_t detents);

  Mode mode_ = Mode::Idle;
  bool listening_ = false;
  uint8_t cursor_ = 0;  // the item under the cursor
  uint8_t top_ = 0;     // the first item the list shows; it scrolls to keep the cursor in view
  uint32_t lastActivityMs_ = 0;
  Drawn shown_ = {};
  bool shownValid_ = false;
};
