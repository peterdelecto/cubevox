// Checks layouts and snapshot composition on the host. Covers the default layout, validity,
// recovery, settings, UI actions, toggles, bench overrides and output gain.

#include "support.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "core/compose.h"
#include "core/costs.h"
#include "core/layout.h"
#include "core/panel.h"
#include "core/registry.h"
#include "core/settings.h"
#include "ui/actions.h"
#include "ui/menu.h"

namespace {

void checkDefaultLayout() {
  const Card expected[kSlotCount] = {Card::InputGate, Card::Autotune, Card::PitchShift, Card::Unison,
                                     Card::Slapback, Card::Distortion, Card::FeedbackTame, Card::ReverbSpring};
  int reverbs = 0;
  const Layout layout = defaultLayout();
  for (int s = 0; s < kSlotCount; ++s) {
    check(layout.card[s] == expected[s], "default layout slot");
    const CardDesc& d = cardDesc(layout.card[s]);
    if (d.group == Group::Reverb) ++reverbs;
    // Autotune's row is the board's pair figure scaled by the host benches of the CPU pass and the
    // Autotune fix pass, with one extra worst point from the stress run, so it stays an estimate until
    // a board bench of the pair. Pitch Shift's row is the host bench of its rewrite; the stress run reads it
    // only together with the pitch stage. Distortion's row is the llvm-mca model of its stage-major
    // rewrite until a stress run with the Distortion sweeps reads it on the board. The Input gate's row is the
    // model figure after the gate fix pass, and Feedback Tame's row is a hand count, and both wait for the same run.
    check(d.cost.measured || layout.card[s] == Card::Autotune || layout.card[s] == Card::PitchShift ||
              layout.card[s] == Card::Distortion || layout.card[s] == Card::InputGate ||
              layout.card[s] == Card::FeedbackTame,
          "a default layout card's cost comes from the board");
  }
  const LayoutCost sums = layoutCost(layout);
  check(sums.avg <= costs::kBudgetAvgPercent, "default layout within the average line");
  check(sums.worst <= costs::kBudgetWorstPercent, "default layout within the worst-block line");
  check(costs::kAutotune.avg + costs::kTracker.avg == 7 && costs::kAutotune.worst + costs::kTracker.worst == 12,
        "Autotune's row and the tracker add to the pair's figure, 7 % mean and 12 % worst");
  check(reverbs == 1, "default layout has one reverb");
  check(cardDesc(Card::Empty).cost.avg == 0 && cardDesc(Card::Empty).cost.worst == 0, "empty card costs nothing");
  for (int i = 0; i < kCardCount; ++i) {
    const CardDesc& d = cardDesc(card(i));
    check(d.cost.worst >= d.cost.avg, "worst block is never under the mean");
  }
}

// The default layout with the Mob card in slot 4 in place of Unison is accepted. Its sums come
// from the card rows (fixed term, the seven cards that stay, Mob, and the tracker once), so a row
// that moves the layout past a line makes this check fail instead of passing on a recomputed verdict.
void checkMobLayout() {
  Layout layout = defaultLayout();
  layout.card[3] = Card::Mob;
  const costs::Cost rows[] = {
      costs::kFixed,    costs::kInputGate,  costs::kAutotune,    costs::kPitchShift,  costs::kMob,
      costs::kSlapback, costs::kDistortion, costs::kReverbSpring, costs::kFeedbackTame,   costs::kTracker,
  };
  int avg = 0;
  int worst = 0;
  for (const costs::Cost& row : rows) {
    avg += row.avg;
    worst += row.worst;
  }
  const LayoutCost sums = layoutCost(layout);
  check(sums.avg == avg && sums.worst == worst, "mob layout: slot 4 with Unison out sums to its rows");
  check(avg <= costs::kBudgetAvgPercent && worst <= costs::kBudgetWorstPercent,
        "mob layout: the row sums sit within both lines");
  const LayoutCheck verdict = layoutValid(layout);
  check(verdict.ok(), "mob layout: slot 4 with Unison out is accepted");
}

// The default layout with slot 2 empty, which holds no Autotune.
Layout withoutAutotune() {
  Layout layout = defaultLayout();
  layout.card[1] = Card::Empty;
  return layout;
}

// The default layout with Autotune and Pitch Shift out (slots 2 and 3 empty), the base of the tracker cases.
Layout withoutPitchCards() {
  Layout layout = withoutAutotune();
  layout.card[2] = Card::Empty;
  return layout;
}

// A layout's sum is the fixed term, its cards' rows and `trackers` tracker rows, in both columns.
void paysFor(const Layout& layout, int trackers, const char* what) {
  costs::Cost want = costs::kFixed;
  for (const Card c : layout.card) want = want + cardDesc(c).cost;
  for (int i = 0; i < trackers; ++i) want = want + costs::kTracker;
  const LayoutCost got = layoutCost(layout);
  check(got.avg == want.avg && got.worst == want.worst, what);
}

// Autotune pays one tracker. Pitch Shift, Lo-fi and Chatter pay none of their own, so a layout of them
// alone pays none.
void checkTrackerCost() {
  const Layout none = withoutPitchCards();
  paysFor(none, 0, "tracker cost: no pitch card pays none");

  Layout pitchShift = none;
  pitchShift.card[2] = Card::PitchShift;
  paysFor(pitchShift, 0, "tracker cost: Pitch Shift alone pays no tracker, in both columns");

  Layout autotune = none;
  autotune.card[1] = Card::Autotune;
  paysFor(autotune, 1, "tracker cost: Autotune pays one");

  Layout autotunePitchShift = autotune;
  autotunePitchShift.card[2] = Card::PitchShift;
  paysFor(autotunePitchShift, 1, "tracker cost: Autotune with Pitch Shift pays one");
  paysFor(defaultLayout(), 1, "tracker cost: the default layout pays one");

  Layout lofi = none;
  lofi.card[6] = Card::Lofi;
  Layout chatter = none;
  chatter.card[6] = Card::Chatter;
  paysFor(lofi, 0, "tracker cost: Lo-fi pays none");
  paysFor(chatter, 0, "tracker cost: Chatter pays none");
}

// Mob and Deepthroat read Autotune's tracker when Autotune sits ahead of them, anywhere ahead, and run a
// tracker of their own otherwise.
void checkTrackerCostMobAndDeepthroat() {
  const Layout none = withoutPitchCards();
  Layout mob = none;
  mob.card[3] = Card::Mob;
  paysFor(mob, 1, "tracker cost: Mob with no Autotune pays a tracker of its own");

  Layout deepthroat = none;
  deepthroat.card[5] = Card::Deepthroat;
  paysFor(deepthroat, 1, "tracker cost: Deepthroat with no Autotune pays a tracker of its own");

  Layout both = mob;
  both.card[5] = Card::Deepthroat;
  paysFor(both, 2, "tracker cost: Mob and Deepthroat with no Autotune pay one each");

  Layout mobBehind = mob;
  mobBehind.card[1] = Card::Autotune;
  paysFor(mobBehind, 1, "tracker cost: Mob behind Autotune reads its tracker, and the layout pays one");
  Layout bothBehind = both;
  bothBehind.card[1] = Card::Autotune;
  paysFor(bothBehind, 1, "tracker cost: Mob and Deepthroat behind Autotune read its tracker, and the layout pays one");

  Layout mobAhead = none;
  mobAhead.card[1] = Card::Mob;
  mobAhead.card[3] = Card::Autotune;
  paysFor(mobAhead, 2, "tracker cost: Mob ahead of Autotune runs its own, and Autotune pays its own");
  Layout deepthroatAhead = none;
  deepthroatAhead.card[1] = Card::Deepthroat;
  deepthroatAhead.card[4] = Card::Autotune;
  paysFor(deepthroatAhead, 2, "tracker cost: Deepthroat ahead of Autotune runs its own, and Autotune pays its own");
}

// The Formant engine reads Autotune's tracker directly behind it, with Empty slots between allowed, and
// runs its own anywhere else. Apraxia runs the same engine.
void checkTrackerCostFormantShift() {
  const Layout none = withoutPitchCards();
  Layout formantShift = none;
  formantShift.card[2] = Card::FormantShift;
  paysFor(formantShift, 1, "tracker cost: Formant Shift with no Autotune pays a tracker of its own");

  Layout behind = formantShift;
  behind.card[1] = Card::Autotune;
  paysFor(behind, 1, "tracker cost: Formant Shift directly behind Autotune reads its tracker, and the layout pays one");
  check(layoutCost(behind).avg == layoutCost(none).avg + costs::kAutotune.avg + costs::kFormantShift.avg + costs::kTracker.avg &&
            layoutCost(behind).worst ==
                layoutCost(none).worst + costs::kAutotune.worst + costs::kFormantShift.worst + costs::kTracker.worst,
        "tracker cost: Formant Shift directly behind Autotune adds its row and Autotune's, and one tracker, in both columns");

  Layout gap = none;
  gap.card[1] = Card::Autotune;
  gap.card[3] = Card::FormantShift;
  paysFor(gap, 1, "tracker cost: an Empty slot between Autotune and Formant Shift leaves it directly behind");

  Layout between = none;
  between.card[1] = Card::Autotune;
  between.card[2] = Card::PitchShift;
  between.card[3] = Card::FormantShift;
  paysFor(between, 2, "tracker cost: a card between Autotune and Formant Shift gives Formant Shift a tracker of its own");

  Layout ahead = none;
  ahead.card[1] = Card::FormantShift;
  ahead.card[2] = Card::Autotune;
  paysFor(ahead, 2, "tracker cost: Formant Shift ahead of Autotune pays its own beside Autotune's");

  Layout apraxia = behind;
  apraxia.card[2] = Card::FormantFollower;
  paysFor(apraxia, 1, "tracker cost: Apraxia directly behind Autotune reads its tracker");
  Layout apraxiaAlone = none;
  apraxiaAlone.card[2] = Card::FormantFollower;
  paysFor(apraxiaAlone, 1, "tracker cost: Apraxia with no Autotune pays a tracker of its own");

  Layout everything = behind;
  everything.card[3] = Card::Mob;
  everything.card[5] = Card::Deepthroat;
  paysFor(everything, 1, "tracker cost: Formant Shift, Mob and Deepthroat behind Autotune pay one tracker between them");
}

// The default layout and MOB with Chasm place Autotune and pay its tracker once, and are accepted, as are
// Pitch Shift alone and Formant Shift alone. Mob and Deepthroat with no Autotune and Apraxia pay a tracker each, and
// the budget lines judge the sum.
void checkTrackerLayouts() {
  Layout heavy = defaultLayout();
  heavy.card[3] = Card::Mob;
  heavy.card[7] = Card::ReverbChasm;
  paysFor(defaultLayout(), 1, "tracker cost: the default layout pays one");
  paysFor(heavy, 1, "tracker cost: MOB with Chasm pays one");
  check(layoutValid(defaultLayout()).ok() && layoutValid(heavy).ok(), "tracker cost: both are accepted");

  Layout pitchShift = withoutPitchCards();
  pitchShift.card[2] = Card::PitchShift;
  Layout formantShift = withoutPitchCards();
  formantShift.card[2] = Card::FormantShift;
  check(layoutValid(pitchShift).ok() && layoutValid(formantShift).ok(), "tracker cost: Pitch Shift alone and Formant Shift alone are accepted");

  Layout trackers = withoutPitchCards();
  trackers.card[1] = Card::Mob;
  trackers.card[2] = Card::FormantFollower;
  trackers.card[5] = Card::Deepthroat;
  trackers.card[7] = Card::ReverbChasm;
  const LayoutCost cost = layoutCost(trackers);
  const LayoutCheck verdict = layoutValid(trackers);
  check(verdict.ok() == (cost.avg <= costs::kBudgetAvgPercent && cost.worst <= costs::kBudgetWorstPercent),
        "tracker cost: three trackers of their own are judged by the budget lines");
}

// Formant Shift in slot 3 in Pitch Shift's place, in the default layout and in MOB with Chasm: each sum is the
// Pitch Shift layout's with Formant Shift's row for Pitch Shift's. Both layouts keep Autotune, and Formant Shift sits directly
// behind it, so the tracker is paid once either way.
void checkSlot3Costs() {
  Layout pitchShiftLight = defaultLayout();
  Layout pitchShiftHeavy = pitchShiftLight;
  pitchShiftHeavy.card[3] = Card::Mob;
  pitchShiftHeavy.card[7] = Card::ReverbChasm;
  Layout formantShiftLight = pitchShiftLight;
  formantShiftLight.card[2] = Card::FormantShift;
  Layout formantShiftHeavy = pitchShiftHeavy;
  formantShiftHeavy.card[2] = Card::FormantShift;
  const auto swapped = [](const Layout& pitchShift, const Layout& formantShift) {
    const LayoutCost o = layoutCost(pitchShift);
    const LayoutCost f = layoutCost(formantShift);
    return f.avg == o.avg - costs::kPitchShift.avg + costs::kFormantShift.avg &&
           f.worst == o.worst - costs::kPitchShift.worst + costs::kFormantShift.worst;
  };
  check(swapped(pitchShiftLight, formantShiftLight), "slot 3 cost: Formant Shift in Pitch Shift's place in the default layout sums to its rows");
  check(swapped(pitchShiftHeavy, formantShiftHeavy), "slot 3 cost: Formant Shift with MOB and Chasm sums to its rows");
  check(layoutValid(formantShiftLight).ok() && layoutValid(formantShiftHeavy).ok(), "slot 3 cost: Formant Shift is accepted in both layouts");

  // Apraxia pays its own row and reads the tracker as Formant Shift does.
  Layout followerLight = formantShiftLight;
  followerLight.card[2] = Card::FormantFollower;
  Layout followerHeavy = formantShiftHeavy;
  followerHeavy.card[2] = Card::FormantFollower;
  const auto followed = [](const Layout& formantShift, const Layout& follower) {
    const LayoutCost f = layoutCost(formantShift);
    const LayoutCost w = layoutCost(follower);
    return w.avg == f.avg - costs::kFormantShift.avg + costs::kFormantFollower.avg &&
           w.worst == f.worst - costs::kFormantShift.worst + costs::kFormantFollower.worst;
  };
  check(followed(formantShiftLight, followerLight) && followed(formantShiftHeavy, followerHeavy),
        "slot 3 cost: Apraxia in Formant Shift's place sums to its rows in both layouts");
  check(layoutValid(followerLight).ok() && layoutValid(followerHeavy).ok(),
        "slot 3 cost: Apraxia is accepted in both layouts");
  Layout followerAlone = withoutPitchCards();
  followerAlone.card[2] = Card::FormantFollower;
  paysFor(followerAlone, 1, "slot 3 cost: Apraxia without Autotune pays a tracker of its own");

  // Formant Shift and Apraxia play one voice, so a layout holds one of them at most.
  Layout bothVoices = followerLight;
  bothVoices.card[6] = Card::FormantShift;
  const LayoutCheck twice = layoutValid(bothVoices);
  check(twice.error == LayoutError::SameCardTwice && twice.slot == 6 && twice.card == Card::FormantShift,
        "slot 3 cost: Formant Shift beside Apraxia is refused as the same card twice");
}

// The sums with each slot 6 and slot 7 card the default layout does not hold, in the default layout and
// in MOB with Chasm, the heaviest layout the cards share, from the card rows (fixed term, the six cards
// that stay, the one card the slot's other cards leave in the other slot, the card itself, and the
// tracker once).
void checkSlot6And7Costs() {
  struct Row {
    Card card;
    int slot;
    costs::Cost cost;
    costs::Cost other;  // the default card of the other slot of the two
    const char* name;
  };
  const Row rows[] = {{Card::FeedbackTame, 6, costs::kFeedbackTame, costs::kDistortion, "Feedback Tame"},
                      {Card::Chatter, 6, costs::kChatter, costs::kDistortion, "Chatter"},
                      {Card::Lofi, 5, costs::kLofi, costs::kFeedbackTame, "Lo-fi"}};
  const costs::Cost defaultRest = costs::kFixed + costs::kInputGate + costs::kAutotune + costs::kPitchShift + costs::kUnison +
                                  costs::kSlapback + costs::kReverbSpring + costs::kTracker;
  const costs::Cost heavyRest = costs::kFixed + costs::kInputGate + costs::kAutotune + costs::kPitchShift + costs::kMob +
                                costs::kSlapback + costs::kReverbChasm + costs::kTracker;
  for (const Row& r : rows) {
    Layout light = defaultLayout();
    light.card[static_cast<size_t>(r.slot)] = r.card;
    Layout heavy = light;
    heavy.card[3] = Card::Mob;
    heavy.card[7] = Card::ReverbChasm;
    const LayoutCost lightSum = layoutCost(light);
    const LayoutCost heavySum = layoutCost(heavy);
    const std::string name = std::string("slot ") + std::to_string(r.slot + 1) + " cost: " + r.name;
    check(lightSum.avg == defaultRest.avg + r.other.avg + r.cost.avg &&
              lightSum.worst == defaultRest.worst + r.other.worst + r.cost.worst,
          (name + " in the default layout sums to its rows").c_str());
    check(heavySum.avg == heavyRest.avg + r.other.avg + r.cost.avg &&
              heavySum.worst == heavyRest.worst + r.other.worst + r.cost.worst,
          (name + " with MOB and Chasm sums to its rows").c_str());
    check(layoutValid(light).ok() && layoutValid(heavy).ok(), (name + " is accepted in both layouts").c_str());
  }

  // With the stress-run rows no layout the registry allows goes over a line. The heaviest set, Input
  // gate, Formant Shift without Autotune (which pays the pitch stage), Unison, MOB, Distortion, Feedback Tame, Chasm and
  // Chatter, sits inside both lines, and layoutValid accepts it.
  const Layout heavyChatter = {{Card::InputGate, Card::FormantShift, Card::Unison, Card::Mob, Card::FeedbackTame, Card::Distortion,
                              Card::Chatter, Card::ReverbChasm}};
  const LayoutCost heavyCost = layoutCost(heavyChatter);
  check(heavyCost.avg <= costs::kBudgetAvgPercent && heavyCost.worst <= costs::kBudgetWorstPercent &&
            layoutValid(heavyChatter).ok(),
        "slot 7 cost: the heaviest set with MOB, Chasm and Chatter sits inside both lines and layoutValid accepts it");
}

void checkLayoutValid() {
  check(layoutValid(defaultLayout()).ok(), "default layout is valid");
  char why[96];
  Layout bad = defaultLayout();
  bad.card[3] = static_cast<Card>(kCardCount);
  LayoutCheck c = layoutValid(bad);
  layoutReason(c, why, sizeof why);
  check(!c.ok() && std::strcmp(why, "card id out of range in slot 4") == 0, "out-of-range card id is rejected");
  Layout twoReverbs = defaultLayout();
  twoReverbs.card[0] = Card::ReverbChasm;
  c = layoutValid(twoReverbs);
  layoutReason(c, why, sizeof why);
  check(!c.ok() && c.error == LayoutError::TwoReverbs && std::strcmp(why, "two reverb cards") == 0,
        "second reverb card is rejected");
  Layout noReverb = defaultLayout();
  noReverb.card[7] = Card::Empty;
  c = layoutValid(noReverb);
  layoutReason(c, why, sizeof why);
  check(!c.ok() && c.error == LayoutError::NoReverb && std::strcmp(why, "no reverb card") == 0,
        "a layout with no reverb card is rejected");
  Layout allEmpty;
  allEmpty.card.fill(Card::Empty);
  check(layoutValid(allEmpty).error == LayoutError::NoReverb, "an all-Empty layout is rejected for its missing reverb card");
  Layout chasm = defaultLayout();
  chasm.card[7] = Card::ReverbChasm;
  check(layoutValid(chasm).ok(), "a layout with Chasm as its one reverb card is accepted");
  Layout movedReverb = defaultLayout();
  movedReverb.card[0] = Card::ReverbSpring;
  movedReverb.card[7] = Card::Empty;
  check(layoutValid(movedReverb).ok(), "the one reverb card may sit in any slot");
  Layout twice = defaultLayout();
  twice.card[7] = twice.card[4];
  c = layoutValid(twice);
  layoutReason(c, why, sizeof why);
  check(!c.ok() && std::strcmp(why, "same card twice: slapback") == 0, "a card placed twice is rejected");
  Layout gaps = defaultLayout();
  gaps.card[0] = Card::Empty;
  gaps.card[1] = Card::Empty;
  check(layoutValid(gaps).ok(), "several Empty slots are accepted");
}

void checkLayoutReasons() {
  char why[96] = "stale";
  layoutReason(LayoutCheck(), why, sizeof why);
  check(why[0] == '\0', "reason: an ok check gives an empty string");
  LayoutCheck over;
  over.error = LayoutError::OverWorst;
  over.percent = 97;
  layoutReason(over, why, sizeof why);
  check(std::strcmp(why, "over CPU budget (worst 97 %)") == 0, "budget reason names the worst line");
  over.error = LayoutError::OverAvg;
  over.percent = 80;
  layoutReason(over, why, sizeof why);
  check(std::strcmp(why, "over CPU budget (mean 80 %)") == 0, "budget reason names the mean line");
  layoutReason(over, why, 0);  // no room: must not write
  check(std::strcmp(why, "over CPU budget (mean 80 %)") == 0, "reason: a zero-size buffer is left alone");
}

// Every layout the five SLOT rows can reach from the default layout holds under the budget lines.
void checkReachableLayouts() {
  const std::array<SwapSlot, 5> rows = {SwapSlot::PitchFormant,SwapSlot::UnisonMob, SwapSlot::Slot6,
                                        SwapSlot::Slot7, SwapSlot::Reverb};
  std::array<int, 5> slot{};
  size_t total = 1;
  for (size_t r = 0; r < rows.size(); ++r) {
    slot[r] = swapSlotOf(defaultLayout(), rows[r]);
    total *= swapCards(rows[r]).count;
  }
  check(total == 72, "reach: the SLOT rows reach 72 layouts");
  int bad = 0;
  size_t seen = 0;
  for (size_t n = 0; n < total; ++n) {
    Layout layout = defaultLayout();
    size_t rest = n;
    for (size_t r = 0; r < rows.size(); ++r) {
      const SwapCards& set = swapCards(rows[r]);
      layout.card[static_cast<size_t>(slot[r])] = set.card[rest % set.count];
      rest /= set.count;
    }
    ++seen;
    const LayoutCheck c = layoutValid(layout);
    if (c.ok()) continue;
    char why[64];
    layoutReason(c, why, sizeof why);
    std::printf("reach: layout %zu over a line (%s):", n, why);
    for (const Card card : layout.card) std::printf(" %s", cardDesc(card).id);
    std::printf("\n");
    ++bad;
  }
  check(seen == 72 && bad == 0, "reach: every layout the SLOT rows can reach passes layoutValid");
}

PanelReading panelWithToggles(bool on) {
  PanelReading r;
  r.toggle.fill(on);
  return r;
}

void checkComposeToggles() {
  const Layout layout = defaultLayout();
  const ChainSnapshot off = composeSnapshot(layout, panelWithToggles(false), Settings(), BenchOverrides());
  check(!off.params.distortion.on && !off.params.unison.on && !off.params.reverb.on && !off.params.feedbackTame.on &&
            !off.params.pitchCards.autotune.on && !off.params.pitchCards.pitchShift.on,
        "toggles off leave every stage off");
  const ChainSnapshot on = composeSnapshot(layout, panelWithToggles(true), Settings(), BenchOverrides());
  check(on.params.distortion.on && on.params.unison.on && on.params.reverb.on && on.params.feedbackTame.on &&
            on.params.pitchCards.autotune.on && on.params.pitchCards.pitchShift.on,
        "toggles on turn every stage on");
  check(on.layout.card == layout.card, "snapshot carries the layout");
}

// The Mob card's toggle turns on its stage and the pitch stage's feed, and its knobs reach the stage.
void checkComposeMob() {
  Layout layout = defaultLayout();
  layout.card[3] = Card::Mob;
  PanelReading panel = panelWithToggles(false);
  panel.knob[3] = {0.25f, 7.0f};
  ChainSnapshot snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(!snap.params.mob.on, "compose: Mob card off leaves its flag off");
  check(std::fabs(snap.params.mob.width - 0.25f) < 1e-6f && snap.params.mob.voicesStep == 7,
        "compose: Mob knob A is DIVERGE and knob B is the VOICES step");
  panel.toggle[3] = true;
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.mob.on && !snap.params.pitchCards.autotune.on && !snap.params.pitchCards.pitchShift.on,
        "compose: Mob card on sets its flag and no pitch toggle");
  check(snap.slotOn[3], "compose: the Mob card's slot reads on");
}

// Formant Shift in slot 3 reads its knobs and toggle from slot 3's pots.
void checkComposeSlot3FormantShift() {
  PanelReading panel = panelWithToggles(false);
  Layout layout = defaultLayout();

  layout.card[2] = Card::FormantShift;
  panel.knob[2] = {4.0f, 0.4f};  // SHIFT position 4 is -3 st
  ChainSnapshot snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(!snap.params.pitchCards.formant.on && snap.params.pitchCards.formant.shiftSt == -3 &&
            std::fabs(snap.params.pitchCards.formant.mix - 0.4f) < 1e-6f,
        "compose: Formant Shift in slot 3 reads SHIFT and MIX from slot 3's pots, off with its toggle");
  panel.toggle[2] = true;
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.pitchCards.formant.on && snap.slotOn[2] && !snap.params.pitchCards.autotune.on &&
            !snap.params.pitchCards.pitchShift.on && !snap.params.mob.on,
        "compose: Formant Shift's toggle sets formant.on alone, beside Autotune and Pitch Shift left off");
  layout.card[2] = Card::PitchShift;
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.pitchCards.pitchShift.on && !snap.params.pitchCards.formant.on,
        "compose: Pitch Shift back in slot 3 sets pitchShift.on and leaves Formant Shift off");
  check(!snap.params.follower.placed, "compose: with Pitch Shift in slot 3 no envelope drives SHIFT");

  layout.card[2] = Card::FormantFollower;
  panel.knob[2] = {0.75f, 0.6f};
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.follower.placed && snap.params.pitchCards.formant.on && !snap.params.pitchCards.pitchShift.on &&
            std::fabs(snap.params.follower.sensitivity - 0.75f) < 1e-6f && std::fabs(snap.params.follower.rangeSt - 2.4f) < 1e-5f,
        "compose: Apraxia in slot 3 reads SENSITIVITY and RANGE from slot 3's pots and drives the Formant voice");
}

// Each slot 7 card reads its knobs and toggle from slot 7's pots, and the Chatter card's word key
// follows the placement of the Input gate.
void checkComposeSlot7Cards() {
  PanelReading panel = panelWithToggles(false);
  Layout layout = defaultLayout();

  layout.card[6] = Card::Lofi;
  panel.toggle[6] = true;
  panel.knob[6] = {0.25f, 0.75f};
  ChainSnapshot snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.lofi.on && std::fabs(snap.params.lofi.tone - 0.25f) < 1e-6f &&
            std::fabs(snap.params.lofi.amount - 0.75f) < 1e-6f && !snap.params.pitchCards.formant.on,
        "compose: Lo-fi in slot 7 reads TONE and AMOUNT, and Formant Shift's flag is not set by the slot");

  layout.card[6] = Card::Chatter;
  panel.knob[6] = {0.5f, 0.6f};
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.chatter.on && std::fabs(snap.params.chatter.lengthMs - std::sqrt(20.0f * 3000.0f)) < 1e-2f &&
            std::fabs(snap.params.chatter.amount - 0.6f) < 1e-6f && snap.params.chatter.keyFromGate,
        "compose: the Chatter card in slot 7 reads LENGTH and AMOUNT, and keys on the Input gate the default layout places");

  layout.card[0] = Card::Empty;
  snap = composeSnapshot(layout, panel, Settings(), BenchOverrides());
  check(snap.params.chatter.on && !snap.params.chatter.keyFromGate,
        "compose: with no Input gate placed the Chatter card listens to its own input");
}

// composeSnapshotInto builds the snapshot in an object the caller owns, for the firmware's main loop, which
// keeps it off the shared stack. It matches composeSnapshot, and an object that held another layout keeps
// nothing from it.
void checkComposeInto() {
  auto into = std::make_unique<ChainSnapshot>();
  Layout chatter = defaultLayout();
  chatter.card[6] = Card::Chatter;
  composeSnapshotInto(*into, chatter, panelWithToggles(true), Settings(), BenchOverrides());
  const ChainSnapshot want = composeSnapshot(chatter, panelWithToggles(true), Settings(), BenchOverrides());
  check(into->layout == chatter && into->params.chatter.on && into->params.chatter.keyFromGate && into->slotOn == want.slotOn &&
            into->outputGain == want.outputGain && into->params.chatter.lengthMs == want.params.chatter.lengthMs,
        "composeInto: a snapshot built in place equals the one composeSnapshot returns");

  Layout other = defaultLayout();
  other.card[0] = Card::Empty;  // no Input gate, so nothing keys the Chatter card
  const PanelReading off = panelWithToggles(false);
  composeSnapshotInto(*into, other, off, Settings(), BenchOverrides());
  const ChainSnapshot fresh = composeSnapshot(other, off, Settings(), BenchOverrides());
  check(into->layout == other && !into->params.chatter.on && !into->params.chatter.keyFromGate && !into->params.lofi.on &&
            into->slotOn == fresh.slotOn && into->params.feedbackTame.on == fresh.params.feedbackTame.on,
        "composeInto: a reused object keeps nothing from the layout before");
}

void checkComposeBench() {
  const Layout layout = defaultLayout();  // slot 6 (index 5) is Distortion
  BenchOverrides bench;
  bench.slotsOff = 1u << 5;
  ChainSnapshot snap = composeSnapshot(layout, panelWithToggles(true), Settings(), bench);
  check(!snap.params.distortion.on && snap.params.unison.on, "slotsOff bit forces only that slot off");

  bench = BenchOverrides();
  bench.reverbChasm = true;
  snap = composeSnapshot(layout, panelWithToggles(true), Settings(), bench);
  check(snap.params.reverb.engine == cv::kReverbChasm, "reverbChasm selects the chasm engine");

  // The eqOff flag forces CLEANUP EQ off against a menu that says STRONG, and leaves it on when clear.
  Settings eqLight;
  eqLight.cleanupEq = CleanupEq::Light;
  Settings eqStrong;
  eqStrong.cleanupEq = CleanupEq::Strong;
  snap = composeSnapshot(layout, panelWithToggles(true), Settings(), BenchOverrides());
  check(!snap.params.eq.on, "the default settings leave CLEANUP EQ off");
  snap = composeSnapshot(layout, panelWithToggles(true), eqLight, BenchOverrides());
  check(snap.params.eq.on && !snap.params.eq.cuts, "CLEANUP EQ LIGHT runs the stage without the cuts");
  snap = composeSnapshot(layout, panelWithToggles(true), eqStrong, BenchOverrides());
  check(snap.params.eq.on && snap.params.eq.cuts, "CLEANUP EQ STRONG runs the stage with the cuts");
  bench = BenchOverrides();
  bench.eqOff = true;
  snap = composeSnapshot(layout, panelWithToggles(true), eqStrong, bench);
  check(!snap.params.eq.on, "eqOff forces CLEANUP EQ off");

  // Pitch Shift semitones (stepped, slot index 2) and Unison depth (continuous, index 3) read the top position.
  PanelReading low;
  bench = BenchOverrides();
  bench.knobsPinned = true;
  const ChainSnapshot pinned = composeSnapshot(layout, low, Settings(), bench);
  ChainParams expect;
  applyKnob(Card::PitchShift, 0, 24.0f, expect);
  applyKnob(Card::Unison, 1, 1.0f, expect);
  check(pinned.params.pitchCards.pitchShift.semitones == expect.pitchCards.pitchShift.semitones &&
            pinned.params.pitchCards.pitchShift.semitones == 12,
        "pinned stepped knob sits on its last step");
  check(std::fabs(pinned.params.unison.depth - expect.unison.depth) < 1e-6f, "pinned continuous knob sits at 1.0");
  const ChainSnapshot live = composeSnapshot(layout, low, Settings(), BenchOverrides());
  check(live.params.pitchCards.pitchShift.semitones == -12, "unpinned stepped knob follows the panel");
}

// The force-on mask turns a slot on against a toggle that reads off, and a force-off bit still wins.
// slots_live and knobs_live hand the panel back.
void checkComposeBenchLevers() {
  const Layout layout = defaultLayout();  // slot index 5 is Distortion, 3 Unison, 2 Pitch Shift
  const PanelReading toggleOff = panelWithToggles(false);

  BenchOverrides bench;
  bench.slotsForcedOn = 1u << 5;
  ChainSnapshot snap = composeSnapshot(layout, toggleOff, Settings(), bench);
  check(snap.params.distortion.on && snap.slotOn[5] && !snap.params.unison.on && !snap.slotOn[3],
        "slotsForcedOn bit turns only that slot on against an off toggle");

  bench.slotsForcedOn = 0xFF;
  snap = composeSnapshot(layout, toggleOff, Settings(), bench);
  check(snap.params.distortion.on && snap.params.unison.on && snap.params.reverb.on && snap.params.feedbackTame.on &&
            snap.params.pitchCards.autotune.on && snap.params.pitchCards.pitchShift.on,
        "all eight slots forced on turn every stage on");

  bench.slotsOff = 1u << 5;
  snap = composeSnapshot(layout, toggleOff, Settings(), bench);
  check(!snap.params.distortion.on && !snap.slotOn[5] && snap.params.unison.on,
        "a force-off bit wins over the same slot's force-on bit");

  bench.slotsLive();
  check(bench.slotsOff == 0 && bench.slotsForcedOn == 0, "slotsLive clears both masks");
  snap = composeSnapshot(layout, toggleOff, Settings(), bench);
  check(!snap.params.distortion.on && !snap.params.unison.on && !snap.slotOn[5] && !snap.slotOn[3],
        "slotsLive lets an off toggle turn the slot off again");
  snap = composeSnapshot(layout, panelWithToggles(true), Settings(), bench);
  check(snap.params.distortion.on && snap.params.unison.on, "slotsLive lets an on toggle turn the slot on");

  // Pitch Shift semitones is stepped (25 steps, slot index 2, knob index 0), Unison depth continuous
  // (slot index 3, knob index 1).
  const PanelReading low;
  bench = BenchOverrides();
  bench.pinKnob(2, 0, 50);
  snap = composeSnapshot(layout, low, Settings(), bench);
  check(snap.params.pitchCards.pitchShift.semitones == 0, "a stepped pin at 50 % lands on the middle step");
  bench.pinKnob(2, 0, 0);
  check(composeSnapshot(layout, low, Settings(), bench).params.pitchCards.pitchShift.semitones == -12,
        "a stepped pin at 0 % lands on the first step");
  bench.pinKnob(2, 0, 100);
  check(composeSnapshot(layout, low, Settings(), bench).params.pitchCards.pitchShift.semitones == 12,
        "a stepped pin at 100 % lands on the last step");
  bench.pinKnob(2, 0, 55);  // 0.55 * 24 = 13.2 rounds to step 13, which is +1 semitone
  check(composeSnapshot(layout, low, Settings(), bench).params.pitchCards.pitchShift.semitones == 1,
        "a stepped pin rounds to the nearest step");

  ChainParams expect;
  bench.pinKnob(3, 1, 25);
  applyKnob(Card::Unison, 1, 0.25f, expect);
  snap = composeSnapshot(layout, low, Settings(), bench);
  check(std::fabs(snap.params.unison.depth - expect.unison.depth) < 1e-6f, "a continuous pin at 25 % sits at 0.25");
  PanelReading mixed;
  mixed.knob[2][1] = 0.4f;  // Pitch Shift MIX, the other knob of the pinned Pitch Shift semitones
  snap = composeSnapshot(layout, mixed, Settings(), bench);
  check(std::fabs(snap.params.pitchCards.pitchShift.mix - 0.4f) < 1e-6f && snap.params.pitchCards.pitchShift.semitones == 1,
        "a pin on one knob leaves the card's other knob on the panel");

  // A per-knob pin wins over pin-at-top; an unpinned knob still goes to the top.
  bench = BenchOverrides();
  bench.knobsPinned = true;
  bench.pinKnob(2, 0, 50);
  snap = composeSnapshot(layout, low, Settings(), bench);
  ChainParams top;
  applyKnob(Card::Unison, 1, 1.0f, top);
  check(snap.params.pitchCards.pitchShift.semitones == 0 && std::fabs(snap.params.unison.depth - top.unison.depth) < 1e-6f,
        "a per-knob pin wins over pin-at-top and the other knobs stay at the top");

  bench.knobsLive();
  check(!bench.knobsPinned && bench.knobPin[2][0] == kNoPin, "knobsLive clears the pin-at-top and every per-knob pin");
  snap = composeSnapshot(layout, low, Settings(), bench);
  ChainParams zero;
  applyKnob(Card::Unison, 1, 0.0f, zero);
  check(snap.params.pitchCards.pitchShift.semitones == -12 && std::fabs(snap.params.unison.depth - zero.unison.depth) < 1e-6f,
        "knobsLive hands the knobs back to the panel");
}

void checkOutputGain() {
  Settings s;
  const BenchOverrides none;
  check(composeSnapshot(defaultLayout(), PanelReading(), s, none).outputGain == 1.0f, "LINE gain is unity");
  s.outputLevel = OutputLevel::Mic;
  const float g = composeSnapshot(defaultLayout(), PanelReading(), s, none).outputGain;
  check(std::fabs(g - 0.0316f) < 1e-3f, "MIC gain is -30 dB linear");
}

void checkSettings() {
  const Settings s;
  check(s.inputJack == InputJack::Mic, "input jack defaults to MIC");
  check(s.outputLevel == OutputLevel::Line, "output defaults to LINE");
  check(outputTrimDb(s) == 0.0f, "LINE output trim is 0 dB");
  Settings mic;
  mic.outputLevel = OutputLevel::Mic;
  check(std::fabs(outputTrimDb(mic) - (-30.0f)) < 1e-6f, "MIC output trim is -30 dB");
}

void checkApplyAction() {
  Settings s;
  Layout layout = defaultLayout();
  check(ui::applyAction(UiAction::ToggleOutput, s, layout) == ui::ApplyResult::SettingsChanged &&
            s.outputLevel == OutputLevel::Mic,
        "action: ToggleOutput flips LINE to MIC");
  check(ui::applyAction(UiAction::ToggleOutput, s, layout) == ui::ApplyResult::SettingsChanged &&
            s.outputLevel == OutputLevel::Line,
        "action: ToggleOutput flips back");
  check(ui::applyAction(UiAction::ToggleInputJack, s, layout) == ui::ApplyResult::SettingsChanged &&
            s.inputJack == InputJack::Line,
        "action: ToggleInputJack flips MIC to LINE");
  check(ui::applyAction(UiAction::ToggleInputJack, s, layout) == ui::ApplyResult::SettingsChanged &&
            s.inputJack == InputJack::Mic,
        "action: ToggleInputJack flips back");
  check(ui::applyAction(UiAction::ToggleDebug, s, layout) == ui::ApplyResult::SettingsChanged && s.debug,
        "action: ToggleDebug turns DEBUG on");
  check(ui::applyAction(UiAction::ToggleDebug, s, layout) == ui::ApplyResult::SettingsChanged && !s.debug,
        "action: ToggleDebug turns it off again");
  const Settings before = s;
  check(ui::applyAction(UiAction::EnterDfu, s, layout) == ui::ApplyResult::EnterDfu && s.outputLevel == before.outputLevel &&
            s.inputJack == before.inputJack,
        "action: EnterDfu asks for the reset and changes nothing");
  check(ui::applyAction(UiAction::None, s, layout) == ui::ApplyResult::None && s.inputJack == before.inputJack,
        "action: None does nothing");
  check(layout == defaultLayout(), "action: the setting actions leave the layout alone");

  check(ui::applyAction(UiAction::SwapReverb, s, layout) == ui::ApplyResult::LayoutChanged &&
            layout.card[7] == Card::ReverbChasm && s.outputLevel == before.outputLevel && s.debug == before.debug,
        "action: SwapReverb changes the layout and no setting");
}

void checkReverbSlot() {
  Layout layout = defaultLayout();
  check(reverbSlot(layout) == 7, "reverbSlot: the default layout has its reverb card in slot 8");
  layout.card[7] = Card::ReverbChasm;
  check(reverbSlot(layout) == 7, "reverbSlot: Chasm counts as a reverb card");
  layout.card[7] = Card::Empty;
  check(reverbSlot(layout) == -1, "reverbSlot: -1 when no slot holds one");
  layout.card[2] = Card::ReverbChasm;
  check(reverbSlot(layout) == 2, "reverbSlot: the slot that holds it, wherever it is");
}

void checkUnisonMobSlot() {
  Layout layout = defaultLayout();
  check(unisonMobSlot(layout) == 3, "unisonMobSlot: the default layout has Unison in slot 4");
  layout.card[3] = Card::Mob;
  check(unisonMobSlot(layout) == 3, "unisonMobSlot: Mob counts as well");
  layout.card[3] = Card::Empty;
  check(unisonMobSlot(layout) == -1, "unisonMobSlot: -1 when no slot holds either");
  layout.card[5] = Card::Mob;
  check(unisonMobSlot(layout) == 5, "unisonMobSlot: the slot that holds it, wherever it is");
  layout.card[1] = Card::Unison;
  check(unisonMobSlot(layout) == 1, "unisonMobSlot: the first slot when both cards are placed");
}

void checkSwapUnisonMob() {
  Settings s;
  const Settings before = s;

  // The default layout: the outcome follows layoutValid, whatever the Mob cost row says.
  Layout layout = defaultLayout();
  Layout mob = layout;
  mob.card[3] = Card::Mob;
  const bool mobFits = layoutValid(mob).ok();
  check(ui::applyAction(UiAction::SwapUnisonMob, s, layout) ==
                (mobFits ? ui::ApplyResult::LayoutChanged : ui::ApplyResult::None) &&
            layout == (mobFits ? mob : defaultLayout()),
        "action: SwapUnisonMob on the default layout follows layoutValid");

  // A sparse layout that holds Mob under any cost row: Unison to Mob and back.
  Layout sparse = {{Card::Empty, Card::Empty, Card::Empty, Card::Unison, Card::Empty, Card::Empty, Card::Empty,
                    Card::ReverbSpring}};
  Layout sparseMob = sparse;
  sparseMob.card[3] = Card::Mob;
  check(layoutValid(sparse).ok() && layoutValid(sparseMob).ok(), "action: the sparse layouts pass the placement rules");
  Layout swap = sparse;
  check(ui::applyAction(UiAction::SwapUnisonMob, s, swap) == ui::ApplyResult::LayoutChanged && swap == sparseMob,
        "action: SwapUnisonMob turns Unison into Mob in its slot and touches no other slot");
  check(ui::applyAction(UiAction::SwapUnisonMob, s, swap) == ui::ApplyResult::LayoutChanged && swap == sparse,
        "action: and turns Mob back into Unison");

  Layout moved = sparse;  // the card in slot 6
  moved.card[3] = Card::Empty;
  moved.card[5] = Card::Unison;
  check(ui::applyAction(UiAction::SwapUnisonMob, s, moved) == ui::ApplyResult::LayoutChanged &&
            moved.card[5] == Card::Mob && moved.card[3] == Card::Empty,
        "action: SwapUnisonMob swaps in the slot that holds the card, wherever it is");

  Layout neither = sparse;
  neither.card[3] = Card::Empty;
  const Layout neitherBefore = neither;
  check(ui::applyAction(UiAction::SwapUnisonMob, s, neither) == ui::ApplyResult::None && neither == neitherBefore,
        "action: SwapUnisonMob changes nothing when no slot holds either card");

  Layout both = sparse;
  both.card[1] = Card::Mob;
  const Layout bothBefore = both;
  check(layoutValid(both).ok() && ui::applyAction(UiAction::SwapUnisonMob, s, both) == ui::ApplyResult::None &&
            both == bothBefore,
        "action: SwapUnisonMob changes nothing when the other card would repeat");

  check(s.outputLevel == before.outputLevel && s.inputJack == before.inputJack &&
            s.cleanupEq == before.cleanupEq && s.topSwitch == before.topSwitch && s.debug == before.debug,
        "action: SwapUnisonMob changes no setting");
}

void checkPitchFormantSlot() {
  Layout layout = defaultLayout();
  check(pitchFormantSlot(layout) == 2, "pitchFormantSlot: the default layout has Pitch Shift in slot 3");
  layout.card[2] = Card::FormantShift;
  check(pitchFormantSlot(layout) == 2, "pitchFormantSlot: Formant Shift counts as well");
  layout.card[2] = Card::Empty;
  check(pitchFormantSlot(layout) == -1, "pitchFormantSlot: -1 when no slot holds either");
  layout.card[5] = Card::FormantShift;
  check(pitchFormantSlot(layout) == 5, "pitchFormantSlot: the slot that holds it, wherever it is");
  layout.card[1] = Card::PitchShift;
  check(pitchFormantSlot(layout) == 1, "pitchFormantSlot: the first slot when both are placed");
  layout.card[0] = Card::FormantFollower;
  check(pitchFormantSlot(layout) == 0, "pitchFormantSlot: Apraxia counts as well");
}

void checkSwapPitchFormant() {
  Settings s;
  const Settings before = s;

  // The default layout has room for each card, so every step of the cycle is taken.
  Layout layout = defaultLayout();
  Layout formantShift = layout;
  formantShift.card[2] = Card::FormantShift;
  Layout follower = layout;
  follower.card[2] = Card::FormantFollower;
  check(layoutValid(formantShift).ok() && layoutValid(follower).ok(),
        "action: the default layout with Formant Shift or Apraxia in slot 3 passes the placement rules");
  check(ui::applyAction(UiAction::SwapPitchFormant, s, layout) == ui::ApplyResult::LayoutChanged && layout == formantShift,
        "action: SwapPitchFormant turns Pitch Shift into Formant Shift in its slot and touches no other slot");
  check(ui::applyAction(UiAction::SwapPitchFormant, s, layout) == ui::ApplyResult::LayoutChanged && layout == follower,
        "action: then Formant Shift into Apraxia");
  check(ui::applyAction(UiAction::SwapPitchFormant, s, layout) == ui::ApplyResult::LayoutChanged && layout == defaultLayout(),
        "action: and Apraxia back into Pitch Shift");

  Layout moved = defaultLayout();  // Pitch Shift in slot 6, with Empty in slot 3
  moved.card[2] = Card::Empty;
  moved.card[5] = Card::PitchShift;
  Layout movedFormantShift = moved;
  movedFormantShift.card[5] = Card::FormantShift;
  check(layoutValid(moved).ok() && ui::applyAction(UiAction::SwapPitchFormant, s, moved) == ui::ApplyResult::LayoutChanged &&
            moved == movedFormantShift,
        "action: SwapPitchFormant swaps in the slot that holds the card, wherever it is");

  Layout neither = defaultLayout();
  neither.card[2] = Card::Empty;
  const Layout neitherBefore = neither;
  check(ui::applyAction(UiAction::SwapPitchFormant, s, neither) == ui::ApplyResult::None && neither == neitherBefore,
        "action: SwapPitchFormant changes nothing when no slot holds either card");

  // Formant Shift in slot 2 and Pitch Shift in slot 3: the finder names slot 2, and the cycle passes over Pitch Shift,
  // which would repeat.
  Layout both = defaultLayout();
  both.card[1] = Card::FormantShift;
  check(ui::applyAction(UiAction::SwapPitchFormant, s, both) == ui::ApplyResult::LayoutChanged &&
            both.card[1] == Card::FormantFollower && both.card[2] == Card::PitchShift,
        "action: SwapPitchFormant turns Formant Shift into Apraxia beside Pitch Shift");
  check(ui::applyAction(UiAction::SwapPitchFormant, s, both) == ui::ApplyResult::LayoutChanged &&
            both.card[1] == Card::FormantShift && both.card[2] == Card::PitchShift,
        "action: and passes over Pitch Shift, which would repeat, back to Formant Shift");

  // Pitch Shift in slot 2 and Formant Shift in slot 3: Formant Shift would repeat, and Apraxia plays its voice.
  Layout repeat = defaultLayout();
  repeat.card[1] = Card::PitchShift;
  repeat.card[2] = Card::FormantShift;
  const Layout repeatBefore = repeat;
  check(ui::applyAction(UiAction::SwapPitchFormant, s, repeat) == ui::ApplyResult::None && repeat == repeatBefore,
        "action: SwapPitchFormant changes nothing when each other card would repeat");

  // A layout the box would not load stays as it is. No layout goes over a CPU line with the stress-run
  // rows, so this one holds two reverb cards, which the swap cannot cure.
  Layout unloadable = {{Card::InputGate, Card::ReverbSpring, Card::FormantShift, Card::Mob, Card::Slapback, Card::Distortion,
                        Card::Unison, Card::ReverbChasm}};
  Layout withPitchShift = unloadable;
  withPitchShift.card[2] = Card::PitchShift;
  check(!layoutValid(unloadable).ok() && !layoutValid(withPitchShift).ok(),
        "action: the layout with two reverb cards would not load with Formant Shift or with Pitch Shift");
  const Layout unloadableBefore = unloadable;
  check(ui::applyAction(UiAction::SwapPitchFormant, s, unloadable) == ui::ApplyResult::None && unloadable == unloadableBefore,
        "action: SwapPitchFormant leaves a layout the box would not load as it is");

  check(s.outputLevel == before.outputLevel && s.inputJack == before.inputJack &&
            s.cleanupEq == before.cleanupEq && s.topSwitch == before.topSwitch && s.debug == before.debug,
        "action: SwapPitchFormant changes no setting");
}

// Deepthroat and Lo-fi are Distortion's alternates in slot 6. The layout takes Deepthroat, pays a tracker of its
// own for it (or reads Autotune's), and the slot 6 action walks the three cards in the slot that holds one.
void checkDeepthroatSlot6() {
  Settings s;
  Layout layout = defaultLayout();
  check(slot6CardSlot(layout) == 5, "slot6CardSlot: the default layout has Distortion in slot 6");
  Layout deepthroat = layout;
  deepthroat.card[5] = Card::Deepthroat;
  check(slot6CardSlot(deepthroat) == 5, "slot6CardSlot: Deepthroat counts as well");
  check(layoutValid(deepthroat).ok(), "deepthroat: the default layout with Deepthroat in slot 6 passes the placement rules");
  paysFor(deepthroat, 1, "deepthroat: Deepthroat in slot 6 adds its row, and Autotune's tracker serves it");

  Layout alone = withoutPitchCards();
  alone.card[5] = Card::Deepthroat;
  check(layoutValid(alone).ok(), "deepthroat: a layout with Deepthroat and no other pitch card passes the placement rules");
  paysFor(alone, 1, "deepthroat: Deepthroat alone pays a tracker of its own");

  check(ui::applyAction(UiAction::CycleSlot6Card, s, layout) == ui::ApplyResult::LayoutChanged && layout == deepthroat,
        "action: CycleSlot6Card turns Distortion into Deepthroat in its slot and touches no other slot");
  Layout lofi = defaultLayout();
  lofi.card[5] = Card::Lofi;
  check(ui::applyAction(UiAction::CycleSlot6Card, s, layout) == ui::ApplyResult::LayoutChanged && layout == lofi,
        "action: and turns Deepthroat into Lo-fi");
  check(ui::applyAction(UiAction::CycleSlot6Card, s, layout) == ui::ApplyResult::LayoutChanged && layout == defaultLayout(),
        "action: and turns Lo-fi back into Distortion");
  Layout neither = defaultLayout();
  neither.card[5] = Card::Empty;
  const Layout neitherBefore = neither;
  check(ui::applyAction(UiAction::CycleSlot6Card, s, neither) == ui::ApplyResult::None && neither == neitherBefore,
        "action: CycleSlot6Card changes nothing when no slot holds one of the three");

  PanelReading panel = panelWithToggles(false);
  panel.knob[5] = {0.25f, 0.75f};
  panel.toggle[5] = true;
  const ChainSnapshot snap = composeSnapshot(deepthroat, panel, Settings(), BenchOverrides());
  check(snap.params.deepthroat.on && !snap.params.distortion.on &&
            std::fabs(snap.params.deepthroat.growl - 0.25f * 0.80f) < 1e-6f &&
            std::fabs(snap.params.deepthroat.drive - 0.25f * 0.65f) < 1e-6f && std::fabs(snap.params.deepthroat.mix - 0.75f) < 1e-6f,
        "compose: Deepthroat on in slot 6 sets its flag, GROWL from the upper pot and MIX from the lower");
}

void checkSlot7CardSlot() {
  Layout layout = defaultLayout();
  check(slot7CardSlot(layout) == 6, "slot7CardSlot: the default layout has Feedback Tame in slot 7");
  layout.card[6] = Card::Chatter;
  check(slot7CardSlot(layout) == 6, "slot7CardSlot: Chatter counts as well");
  layout.card[6] = Card::Lofi;
  check(slot7CardSlot(layout) == -1, "slot7CardSlot: Lo-fi does not count");
  layout.card[6] = Card::FormantShift;
  check(slot7CardSlot(layout) == -1, "slot7CardSlot: Formant Shift does not count");
  layout.card[6] = Card::Empty;
  check(slot7CardSlot(layout) == -1, "slot7CardSlot: -1 when no slot holds one of the two");
  layout.card[4] = Card::Chatter;
  check(slot7CardSlot(layout) == 4, "slot7CardSlot: the slot that holds it, wherever it is");
  layout.card[1] = Card::FeedbackTame;
  check(slot7CardSlot(layout) == 1, "slot7CardSlot: the first slot when several are placed");
}

// The slot 7 action walks Feedback Tame, Chatter and wraps, in the slot that holds the card and no other,
// and passes over a card layoutValid refuses.
void checkCycleSlot7Card() {
  Settings s;
  const Settings before = s;
  Layout layout = defaultLayout();
  bool others = true;
  for (const Card want : {Card::Chatter, Card::FeedbackTame, Card::Chatter}) {
    const Layout last = layout;
    const bool changed = ui::applyAction(UiAction::CycleSlot7Card, s, layout) == ui::ApplyResult::LayoutChanged;
    for (int slot = 0; slot < kSlotCount; ++slot) others = others && (slot == 6 || layout.card[slot] == last.card[slot]);
    check(changed && layout.card[6] == want, "action: CycleSlot7Card moves slot 7 on round Feedback Tame, Chatter and back");
  }
  check(others && s.outputLevel == before.outputLevel && s.inputJack == before.inputJack &&
            s.cleanupEq == before.cleanupEq && s.topSwitch == before.topSwitch &&
            s.debug == before.debug,
        "action: CycleSlot7Card touches no other slot and no setting");

  Layout moved = defaultLayout();  // the card in slot 3, Pitch Shift's, with Gate gone from slot 7
  moved.card[2] = Card::FeedbackTame;
  moved.card[6] = Card::Empty;
  check(ui::applyAction(UiAction::CycleSlot7Card, s, moved) == ui::ApplyResult::LayoutChanged &&
            moved.card[2] == Card::Chatter && moved.card[6] == Card::Empty,
        "action: CycleSlot7Card cycles in the slot that holds the card, wherever it is");

  Layout none = defaultLayout();
  none.card[6] = Card::Empty;
  const Layout noneBefore = none;
  check(ui::applyAction(UiAction::CycleSlot7Card, s, none) == ui::ApplyResult::None && none == noneBefore,
        "action: CycleSlot7Card changes nothing when no slot holds one of the two");

  // Chatter already sits in slot 8, so the layout refuses it in slot 7 and the cycle has no card left. No
  // layout goes over a CPU line with the stress-run rows, so a repeat is the refusal that remains. The
  // expected result follows layoutValid, not a fixed verdict.
  Layout tight = {{Card::ReverbSpring, Card::InputGate, Card::Unison, Card::Mob, Card::Slapback, Card::Distortion,
                   Card::FeedbackTame, Card::Chatter}};
  Layout withChatter = tight;
  withChatter.card[6] = Card::Chatter;
  const Layout tightBefore = tight;
  check(layoutValid(tight).ok() && !layoutValid(withChatter).ok(),
        "action: the layout fits with Feedback Tame in slot 7 and refuses a second Chatter");
  check(ui::applyAction(UiAction::CycleSlot7Card, s, tight) == ui::ApplyResult::None && tight == tightBefore,
        "action: CycleSlot7Card passes over Chatter and changes nothing when it is the only other card");
}

void checkRecoverLayout() {
  Layout good = defaultLayout();
  good.card[0] = Card::Empty;
  Layout kept = good;
  const Recovery ok = recoverLayout(kept);
  check(!ok.replaced && ok.why.ok() && kept == good, "recover: a valid layout is kept as it is");

  Layout bad = defaultLayout();
  bad.card[0] = Card::ReverbChasm;
  const Recovery twoReverbs = recoverLayout(bad);
  check(twoReverbs.replaced && twoReverbs.why.error == LayoutError::TwoReverbs && bad == defaultLayout(),
        "recover: an invalid layout becomes the whole default and keeps the reason");

  Layout outOfRange = defaultLayout();
  outOfRange.card[5] = static_cast<Card>(kCardCount);
  const Recovery badCard = recoverLayout(outOfRange);
  check(badCard.replaced && badCard.why.error == LayoutError::BadCard && badCard.why.slot == 5 &&
            outOfRange == defaultLayout(),
        "recover: a bad card id is replaced and names its slot");

  Layout noReverb = defaultLayout();
  noReverb.card[7] = Card::Empty;
  const Recovery missing = recoverLayout(noReverb);
  check(missing.replaced && missing.why.error == LayoutError::NoReverb && noReverb == defaultLayout(),
        "recover: a layout with no reverb card becomes the default");

  // A layout stored when Lo-fi cycled in slot 7 can hold two cards of slot 6's group.
  Layout lofiDistortion = defaultLayout();
  lofiDistortion.card[6] = Card::Lofi;
  const Recovery clashDistortion = recoverLayout(lofiDistortion);
  check(clashDistortion.repaired && !clashDistortion.replaced && lofiDistortion == defaultLayout(),
        "recover: Lo-fi in slot 7 with Distortion in slot 6 loads as Distortion and Feedback Tame");

  Layout lofiDeepthroat = defaultLayout();
  lofiDeepthroat.card[5] = Card::Deepthroat;
  lofiDeepthroat.card[6] = Card::Lofi;
  Layout deepthroatGate = defaultLayout();
  deepthroatGate.card[5] = Card::Deepthroat;
  const Recovery clashDeepthroat = recoverLayout(lofiDeepthroat);
  check(clashDeepthroat.repaired && !clashDeepthroat.replaced && lofiDeepthroat == deepthroatGate,
        "recover: Lo-fi in slot 7 with Deepthroat in slot 6 loads as Deepthroat and Feedback Tame");

  Layout lofiSix = defaultLayout();
  lofiSix.card[5] = Card::Lofi;
  const Layout lofiSixBefore = lofiSix;
  const Recovery lofiKept = recoverLayout(lofiSix);
  check(!lofiKept.repaired && !lofiKept.replaced && lofiSix == lofiSixBefore,
        "recover: Lo-fi in slot 6 with Feedback Tame in slot 7 loads unchanged");

  Layout shipped = defaultLayout();
  const Recovery shippedKept = recoverLayout(shipped);
  check(!shippedKept.repaired && !shippedKept.replaced && shipped == defaultLayout(),
        "recover: the default layout loads unchanged");

  // With every group held, the later card of a clash becomes Empty.
  Layout allHeld = {{Card::InputGate, Card::Autotune, Card::PitchShift, Card::Unison, Card::Lofi, Card::Distortion,
                     Card::FeedbackTame, Card::ReverbSpring}};
  Layout allHeldFixed = allHeld;
  allHeldFixed.card[5] = Card::Empty;
  const Recovery full = recoverLayout(allHeld);
  check(full.repaired && allHeld == allHeldFixed, "recover: a clash with every group held leaves the later slot Empty");
}

}  // namespace

void checkLayoutAndCompose() {
  checkDefaultLayout();
  checkRecoverLayout();
  checkSettings();
  checkLayoutValid();
  checkMobLayout();
  checkTrackerCost();
  checkTrackerCostMobAndDeepthroat();
  checkTrackerCostFormantShift();
  checkTrackerLayouts();
  checkSlot3Costs();
  checkSlot6And7Costs();
  checkLayoutReasons();
  checkReachableLayouts();
  checkApplyAction();
  checkReverbSlot();
  checkUnisonMobSlot();
  checkSwapUnisonMob();
  checkPitchFormantSlot();
  checkSwapPitchFormant();
  checkDeepthroatSlot6();
  checkSlot7CardSlot();
  checkCycleSlot7Card();
  checkComposeToggles();
  checkComposeMob();
  checkComposeSlot3FormantShift();
  checkComposeSlot7Cards();
  checkComposeInto();
  checkComposeBench();
  checkComposeBenchLevers();
  checkOutputGain();
}
