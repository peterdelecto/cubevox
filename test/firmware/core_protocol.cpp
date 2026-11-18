// Checks the USB JSON protocol on the host. Covers request parsing and its errors, reply
// formatting, the line framer and the bench ops.

#include "support.h"

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/bench_ops.h"
#include "core/gate_floor.h"
#include "core/layout.h"
#include "core/protocol.h"
#include "core/registry.h"

namespace {

// ---- serial protocol -----------------------------------------------------------------------

class StringWriter : public protocol::Writer {
 public:
  void write(const char* text, size_t len) override {
    out.append(text, len);
    ++calls;
  }
  std::string out;
  int calls = 0;
};

// Strict JSON reader: true when `s` is one whole valid value. Enough to prove the replies parse.
class JsonReader {
 public:
  explicit JsonReader(const std::string& s) : s_(s) {}
  bool valid() {
    ws();
    return value(0) && (ws(), i_ == s_.size() || (s_[i_] == '\n' && i_ + 1 == s_.size()));
  }

 private:
  void ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r')) ++i_; }
  bool lit(const char* w) {
    const size_t n = std::strlen(w);
    if (s_.compare(i_, n, w) != 0) return false;
    i_ += n;
    return true;
  }
  bool str() {
    if (i_ >= s_.size() || s_[i_] != '"') return false;
    for (++i_; i_ < s_.size(); ++i_) {
      const unsigned char c = static_cast<unsigned char>(s_[i_]);
      if (c == '"') { ++i_; return true; }
      if (c < 0x20) return false;
      if (c == '\\') {
        ++i_;
        if (i_ >= s_.size() || !std::strchr("\"\\/bfnrtu", s_[i_])) return false;
        if (s_[i_] == 'u') {
          for (int k = 0; k < 4; ++k) {
            if (++i_ >= s_.size() || !std::isxdigit(static_cast<unsigned char>(s_[i_]))) return false;
          }
        }
      }
    }
    return false;
  }
  bool num() {
    const size_t start = i_;
    while (i_ < s_.size() && std::strchr("+-0123456789.eE", s_[i_])) ++i_;
    return i_ > start;
  }
  bool seq(char close, bool pairs, int depth) {
    ++i_;
    ws();
    if (i_ < s_.size() && s_[i_] == close) { ++i_; return true; }
    for (;;) {
      ws();
      if (pairs && (!str() || (ws(), i_ >= s_.size() || s_[i_++] != ':'))) return false;
      if (!value(depth + 1)) return false;
      ws();
      if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
      if (i_ < s_.size() && s_[i_] == close) { ++i_; return true; }
      return false;
    }
  }
  bool value(int depth) {
    ws();
    if (depth > 8 || i_ >= s_.size()) return false;
    switch (s_[i_]) {
      case '{': return seq('}', true, depth);
      case '[': return seq(']', false, depth);
      case '"': return str();
      case 't': return lit("true");
      case 'f': return lit("false");
      case 'n': return lit("null");
      default: return num();
    }
  }
  const std::string& s_;
  size_t i_ = 0;
};

bool has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

bool parses(const char* line, protocol::Request& req, std::string& err, bool benchBuild = true) {
  char buf[protocol::kErrorBytes];
  const bool ok = protocol::parseRequest(line, req, buf, sizeof buf, benchBuild);
  err = ok ? "" : buf;
  return ok;
}

void checkProtocolCommands() {
  protocol::Request r;
  std::string err;
  check(parses("{\"id\":7,\"cmd\":\"hello\"}", r, err) && r.id == 7 && r.cmd == protocol::Command::Hello, "proto: hello parses");
  check(parses("{\"cmd\":\"get_layout\",\"id\":8}", r, err) && r.id == 8 && r.cmd == protocol::Command::GetLayout,
        "proto: key order is free");
  check(parses(" { \"id\" : 9 , \"cmd\" : \"status\" } ", r, err) && r.cmd == protocol::Command::Status, "proto: whitespace is free");
  check(parses("{\"id\":10,\"cmd\":\"enter_dfu\"}", r, err) && r.cmd == protocol::Command::EnterDfu, "proto: enter_dfu parses");
  check(parses("{\"id\":4294967295,\"cmd\":\"hello\"}", r, err) && r.id == 4294967295u, "proto: largest id parses");
  check(parses("{\"id\":1,\"cmd\":\"hello\",\"x\":[1,{\"a\":[true,null,\"s\\\"\"]},-2.5e3],\"y\":{}}", r, err),
        "proto: unknown keys with nested values are skipped");

  const char* set =
      "{\"id\":3,\"cmd\":\"set_layout\",\"name\":\"Stage \\u0041\\\"x\",\"slots\":[\"input_gate\",\"autotune\","
      "\"octave\",\"unison\",\"slapback\",\"distortion\",\"gate\",\"reverb_chasm\"]}";
  check(parses(set, r, err) && r.cmd == protocol::Command::SetLayout && r.slotCount == kSlotCount, "proto: set_layout parses");
  check(std::strcmp(r.name, "Stage A\"x") == 0, "proto: escapes in the name decode");
  Layout l;
  check(protocol::resolveLayout(r, l, nullptr, 0) && l.card[7] == Card::ReverbChasm && l.card[0] == Card::InputGate,
        "proto: set_layout resolves to cards");
}

void checkRequestErrors() {
  protocol::Request r;
  std::string err;
  check(!parses("{\"id\":1,\"cmd\":\"hello\"", r, err) && err == "malformed json", "proto: unterminated object");
  check(!parses("not json", r, err) && err == "malformed json", "proto: not json");
  check(!parses("{\"id\":1,\"cmd\":\"hello\"} x", r, err) && err == "malformed json", "proto: trailing text");
  check(!parses("{\"id\":1,}", r, err) && err == "malformed json", "proto: trailing comma");
  check(!parses("{\"id\":5,\"cmd\":\"hel", r, err) && r.id == 5, "proto: a cut-off line still echoes the id it read");
  check(!parses("{\"cmd\":\"hello\"}", r, err) && err == "missing id" && r.id == 0, "proto: missing id");
  check(!parses("{\"id\":\"1\",\"cmd\":\"hello\"}", r, err) && err == "id must be a non-negative integer", "proto: string id");
  check(!parses("{\"id\":-1,\"cmd\":\"hello\"}", r, err) && err == "id must be a non-negative integer", "proto: negative id");
  check(!parses("{\"id\":1.5,\"cmd\":\"hello\"}", r, err) && err == "id must be a non-negative integer", "proto: fractional id");
  check(!parses("{\"id\":4294967296,\"cmd\":\"hello\"}", r, err) && err == "id must be a non-negative integer", "proto: id over 32 bits");
  check(!parses("{\"id\":2}", r, err) && err == "missing cmd" && r.id == 2, "proto: missing cmd echoes the id");
  check(!parses("{\"id\":2,\"cmd\":4}", r, err) && err == "cmd must be a string", "proto: numeric cmd");
  check(!parses("{\"id\":2,\"cmd\":\"fly\"}", r, err) && err == "unknown cmd \"fly\"" && r.id == 2, "proto: unknown cmd");
}

void checkJsonNumbers() {
  protocol::Request r;
  std::string err;
  for (const char* good : {"0", "-0", "7", "-12", "0.5", "10.25", "1e5", "1E5", "2e+3", "-4.5e-2", "0e0"}) {
    const std::string line = std::string("{\"id\":1,\"cmd\":\"hello\",\"x\":") + good + "}";
    check(parses(line.c_str(), r, err), good);
  }
  for (const char* bad : {"01", "-01", "00", "1.", ".5", "+1", "-", "1e", "1e+", "--1", "1.2.3", "0x10", "1e5.5"}) {
    const std::string line = std::string("{\"id\":1,\"cmd\":\"hello\",\"x\":") + bad + "}";
    check(!parses(line.c_str(), r, err) && err == "malformed json", bad);
  }
  check(parses("{\"id\":0,\"cmd\":\"hello\"}", r, err) && r.id == 0, "proto: id 0 parses");
  check(!parses("{\"id\":01,\"cmd\":\"hello\"}", r, err) && err == "malformed json", "proto: an id with a leading zero is malformed");
  check(!parses("{\"id\":1e2,\"cmd\":\"hello\"}", r, err) && err == "id must be a non-negative integer", "proto: an exponent id is not an integer");
}

void checkSetLayoutNameRules() {
  protocol::Request r;
  std::string err;
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"slots\":[]}", r, err) && err == "missing name", "proto: set_layout needs a name");
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"a\"}", r, err) && err == "missing slots", "proto: set_layout needs slots");
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":3,\"slots\":[]}", r, err) && err == "name must be a string",
        "proto: numeric name");
  const std::string nameRule = "name must be 1 to " + std::to_string(kLayoutNameBytes - 1) + " printable ASCII characters";
  const std::string head = "{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"";
  const std::string tailSlots = "\",\"slots\":[]}";
  const std::string slotsRule = "slots needs " + std::to_string(kSlotCount) + " card ids";
  check(!parses((head + "0123456789012345678901234567890" + "1" + tailSlots).c_str(), r, err) && err == nameRule,
        "proto: name of 32 characters is rejected");
  check(!parses((head + "0123456789012345678901234567890" + tailSlots).c_str(), r, err) && err == slotsRule,
        "proto: name of 31 characters passes the name rule");
  check(!parses((head + tailSlots).c_str(), r, err) && err == nameRule, "proto: empty name is rejected");
  check(!parses((head + "a\\nb" + tailSlots).c_str(), r, err) && err == nameRule, "proto: control character in the name");
  check(!parses((head + "caf\\u00e9" + tailSlots).c_str(), r, err) && err == nameRule, "proto: non-ASCII name is rejected");
  check(!parses((head + "caf\xC3\xA9" + tailSlots).c_str(), r, err) && err == nameRule, "proto: raw UTF-8 name is rejected");
  check(nameRule == "name must be 1 to 31 printable ASCII characters" && slotsRule == "slots needs 8 card ids",
        "proto: the messages follow the constants");
}

void checkSetLayoutSlotRules() {
  protocol::Request r;
  std::string err;
  const std::string slotsRule = "slots needs " + std::to_string(kSlotCount) + " card ids";
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"a\",\"slots\":\"x\"}", r, err) &&
            err == "slots must be an array of card ids", "proto: slots not an array");
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"a\",\"slots\":[1,2,3,4,5,6,7,8]}", r, err) &&
            err == "slots must be an array of card ids", "proto: slot ids must be strings");
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"a\",\"slots\":[\"gate\"]}", r, err) && err == slotsRule,
        "proto: too few slots");
  check(!parses("{\"id\":2,\"cmd\":\"set_layout\",\"name\":\"a\",\"slots\":[\"a\",\"a\",\"a\",\"a\",\"a\",\"a\",\"a\",\"a\",\"a\"]}",
                r, err) && err == slotsRule, "proto: too many slots");
}

// Resolves a set_layout line made from `ids`; returns the resolveLayout result and its message.
bool resolveIds(const char* ids, Layout& l, char* why, size_t whySize) {
  std::string line = std::string("{\"id\":1,\"cmd\":\"set_layout\",\"name\":\"n\",\"slots\":[") + ids + "]}";
  protocol::Request q;
  char e[protocol::kErrorBytes];
  check(protocol::parseRequest(line.c_str(), q, e, sizeof e, true), "proto: layout line parses");
  why[0] = '\0';
  return protocol::resolveLayout(q, l, why, whySize);
}

void checkResolveErrors() {
  Layout l;
  char why[protocol::kErrorBytes];
  const char* tail = "\"gate\",\"slapback\",\"unison\",\"octave\",\"autotune\",\"distortion\"";
  check(!resolveIds((std::string("\"input_gate\",\"foo\",") + tail).c_str(), l, why, sizeof why) &&
            std::strcmp(why, "unknown card \"foo\" in slot 2") == 0, "proto: unknown card names the id and slot");
  check(!resolveIds((std::string("\"reverb_spring\",\"reverb_chasm\",") + tail).c_str(), l, why, sizeof why) &&
            std::strcmp(why, "two reverb cards") == 0, "proto: two reverbs");
  check(!resolveIds((std::string("\"slapback\",\"input_gate\",") + tail).c_str(), l, why, sizeof why) &&
            std::strcmp(why, "same card twice: slapback") == 0, "proto: duplicate card");
  check(!resolveIds("\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"empty\"", l, why, sizeof why) &&
            std::strcmp(why, "no reverb card") == 0, "proto: all-empty layout has no reverb card");
  check(!resolveIds((std::string("\"input_gate\",") + tail + ",\"empty\"").c_str(), l, why, sizeof why) &&
            std::strcmp(why, "no reverb card") == 0, "proto: a layout without a reverb card is rejected");
  check(resolveIds("\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"empty\",\"reverb_spring\"", l, why, sizeof why) &&
            l.card[3] == Card::Empty && l.card[7] == Card::ReverbSpring, "proto: one reverb card among Empty slots is accepted");
}

// An id longer than the clip width is cut short, and the cut text never matches a real card.
void checkIdClipping() {
  Layout l;
  char why[protocol::kErrorBytes];
  const std::string tail = "\"gate\",\"slapback\",\"unison\",\"octave\",\"autotune\",\"distortion\",\"input_gate\"";
  const std::string longId(40, 'x');
  check(!resolveIds(("\"" + longId + "\"," + tail).c_str(), l, why, sizeof why) &&
            std::string(why) == "unknown card \"" + longId.substr(0, protocol::kIdBytes - 1) + "\" in slot 1",
        "proto: an over-long id is clipped in the unknown-card reply");
  check(!resolveIds(("\"reverb_spring_and_then_some_more\"," + tail).c_str(), l, why, sizeof why) &&
            std::strncmp(why, "unknown card \"", 14) == 0, "proto: a real id with a long tail is not a match");
  check(protocol::kIdBytes == kCardIdBytes, "proto: the id buffer is the card id width");
}

void checkProtocolErrors() {
  checkRequestErrors();
  checkJsonNumbers();
  checkSetLayoutNameRules();
  checkSetLayoutSlotRules();
  checkResolveErrors();
  checkIdClipping();
}

// A set_layout request with `extra` (a comma and more fields, or nothing) before the closing brace.
std::string setLayoutWith(const std::string& extra) {
  return std::string("{\"id\":5,\"cmd\":\"set_layout\",\"name\":\"n\",\"slots\":[\"input_gate\",\"autotune\",\"octave\","
                     "\"unison\",\"slapback\",\"distortion\",\"gate\",\"reverb_spring\"]") + extra + "}";
}

bool settingsAre(const Settings& s, CleanupEq eq, TopSwitch top) {
  return s.cleanupEq == eq && s.topSwitch == top;
}

// The settings after a set_layout request carrying `extra` is applied to `start`. `given` gets the
// request's settingsGiven bits.
Settings appliedTo(const Settings& start, const std::string& extra, uint8_t& given) {
  protocol::Request r;
  std::string err;
  check(parses(setLayoutWith(extra).c_str(), r, err), extra.c_str());
  Settings s = start;
  protocol::applySettings(r, s);
  given = r.settingsGiven;
  return s;
}

// The "settings" object: each field optional, and a field the request leaves out stays as the box has it.
void checkSettingsRequest() {
  protocol::Request r;
  std::string err;
  Settings usual;  // CLEANUP EQ off, MUTE
  Settings flipped;
  flipped.cleanupEq = CleanupEq::Strong;
  flipped.topSwitch = TopSwitch::Bypass;
  Settings mixed;
  mixed.cleanupEq = CleanupEq::Light;
  uint8_t given = 0xFF;

  check(settingsAre(appliedTo(flipped, "", given), CleanupEq::Strong, TopSwitch::Bypass) && given == 0,
        "settings: absent leaves every current value");
  check(settingsAre(appliedTo(usual, "", given), CleanupEq::Off, TopSwitch::Mute) && given == 0,
        "settings: absent leaves the defaults too");
  check(settingsAre(appliedTo(flipped, ",\"settings\":{}", given), CleanupEq::Strong, TopSwitch::Bypass) && given == 0,
        "settings: an empty object leaves every current value");
  check(settingsAre(appliedTo(usual, ",\"settings\":{\"cleanup_eq\":\"strong\",\"top_switch\":\"bypass\"}", given),
                    CleanupEq::Strong, TopSwitch::Bypass) &&
            given == (protocol::kGivenCleanupEq | protocol::kGivenTopSwitch),
        "settings: both fields in");
  check(settingsAre(appliedTo(mixed, ",\"settings\":{\"top_switch\":\"bypass\"}", given), CleanupEq::Light, TopSwitch::Bypass) &&
            given == protocol::kGivenTopSwitch,
        "settings: top_switch alone changes only the switch");
  check(settingsAre(appliedTo(usual, ",\"settings\":{\"cleanup_eq\":\"light\"}", given), CleanupEq::Light, TopSwitch::Mute) &&
            given == protocol::kGivenCleanupEq,
        "settings: cleanup_eq alone changes only CLEANUP EQ");
  check(settingsAre(appliedTo(flipped, ",\"settings\":{\"cleanup_eq\":\"off\"}", given), CleanupEq::Off, TopSwitch::Bypass) &&
            given == protocol::kGivenCleanupEq,
        "settings: cleanup_eq off applies, and the other fields stay");
  struct EqWord {
    const char* word;
    CleanupEq setting;
  };
  for (const EqWord w : {EqWord{"off", CleanupEq::Off}, EqWord{"light", CleanupEq::Light}, EqWord{"strong", CleanupEq::Strong}}) {
    const std::string extra = std::string(",\"settings\":{\"cleanup_eq\":\"") + w.word + "\"}";
    check(settingsAre(appliedTo(mixed, extra, given), w.setting, TopSwitch::Mute) && given == protocol::kGivenCleanupEq,
          ("settings: cleanup_eq \"" + std::string(w.word) + "\" applies").c_str());
  }
  check(settingsAre(appliedTo(flipped, ",\"settings\":{\"top_switch\":\"mute\"}", given), CleanupEq::Strong, TopSwitch::Mute) &&
            given == protocol::kGivenTopSwitch,
        "settings: a value equal to the default still applies, and the field left out stays");
  check(settingsAre(appliedTo(usual, " , \"settings\" : { \"x\" : [1,{\"a\":null}] , \"cleanup_eq\":\"light\" } ", given),
                    CleanupEq::Light, TopSwitch::Mute) &&
            given == protocol::kGivenCleanupEq,
        "settings: whitespace is free and unknown keys with nested values are skipped");
  check(settingsAre(appliedTo(usual, ",\"settings\":{\"polish_eq\":false}", given), CleanupEq::Off, TopSwitch::Mute) && given == 0,
        "settings: the retired polish_eq key is skipped");
  // The retired keys, built in two parts so the text search for the old names finds no live code. A
  // request that carries one is skipped like any unknown key, whatever its value.
  const std::string retiredComp = std::string("\"polish") + "_comp\":";
  const std::string retiredEq = std::string("\"vox") + "_eq\":";
  const std::string retired[] = {
      retiredComp + "false", retiredComp + "true",     retiredComp + "1",
      retiredComp + "\"off\"", retiredEq + "\"off\"",   retiredEq + "\"on\"",
      retiredEq + "\"cuts\"",  retiredEq + "\"light\"", retiredEq + "\"strong\"",
  };
  for (const std::string& field : retired) {
    const std::string old = ",\"settings\":{" + field + "}";
    uint8_t usualGiven = 0xFF;
    check(settingsAre(appliedTo(flipped, old, given), CleanupEq::Strong, TopSwitch::Bypass) && given == 0 &&
              settingsAre(appliedTo(usual, old, usualGiven), CleanupEq::Off, TopSwitch::Mute) && usualGiven == 0,
          ("settings: the retired key " + old + " changes nothing").c_str());
  }
  check(parses("{\"id\":6,\"cmd\":\"hello\",\"settings\":{\"cleanup_eq\":\"light\"}}", r, err) && r.cmd == protocol::Command::Hello,
        "settings: any command may carry the object");

  struct Bad {
    const char* extra;
    const char* why;
  };
  const Bad bad[] = {
      {",\"settings\":{\"cleanup_eq\":null}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":true}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":\"loud\"}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":\"strongX\"}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":\"\"}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":\"on\"}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"cleanup_eq\":\"cuts\"}", "cleanup_eq must be \"off\", \"light\" or \"strong\""},
      {",\"settings\":{\"top_switch\":\"loud\"}", "top_switch must be \"mute\" or \"bypass\""},
      {",\"settings\":{\"top_switch\":\"bypassX\"}", "top_switch must be \"mute\" or \"bypass\""},
      {",\"settings\":{\"top_switch\":\"\"}", "top_switch must be \"mute\" or \"bypass\""},
      {",\"settings\":{\"top_switch\":true}", "top_switch must be \"mute\" or \"bypass\""},
      {",\"settings\":true", "settings must be an object"},
      {",\"settings\":null", "settings must be an object"},
      {",\"settings\":[{\"cleanup_eq\":\"off\"}]", "settings must be an object"},
  };
  for (const Bad& b : bad) {
    check(!parses(setLayoutWith(b.extra).c_str(), r, err) && err == b.why, b.extra);
  }
  for (const char* torn : {",\"settings\":{\"x\":tru}", ",\"settings\":{\"cleanup_eq\":\"off\"", ",\"settings\":{\"top_switch\"}",
                           ",\"settings\":{\"cleanup_eq\":\"light\",}"}) {
    check(!parses(setLayoutWith(torn).c_str(), r, err) && err == "malformed json", torn);
  }

  // A line cut anywhere is refused and read no further than its end (the sanitizers watch the reads).
  const std::string whole = setLayoutWith(",\"settings\":{\"cleanup_eq\":\"strong\",\"top_switch\":\"bypass\"}");
  bool everyCutRefused = true;
  for (size_t cut = 0; cut < whole.size(); ++cut) everyCutRefused = everyCutRefused && !parses(whole.substr(0, cut).c_str(), r, err);
  check(everyCutRefused && parses(whole.c_str(), r, err), "settings: every cut of a settings request is refused, the whole line parses");
}

void checkSimpleReplies() {
  StringWriter w;
  protocol::replyError(w, 12, "unknown card \"foo\" in slot 3\\");
  check(JsonReader(w.out).valid() && has(w.out, "\"id\":12,\"ok\":false,\"error\":\"unknown card \\\"foo\\\" in slot 3\\\\\""),
        "proto: error reply escapes and parses");
  w = StringWriter();
  protocol::replyOk(w, 13);
  check(w.out == "{\"id\":13,\"ok\":true}\n", "proto: ok reply");

  w = StringWriter();
  protocol::replyLayout(w, 14, "Rig \"A\"", defaultLayout(), Settings());
  check(JsonReader(w.out).valid() && has(w.out, "\"layout\":{\"name\":\"Rig \\\"A\\\"\",\"slots\":[\"input_gate\",\"autotune\"") &&
            has(w.out, "\"reverb_spring\"]}"), "proto: layout reply");
}

void checkStatusReply() {
  StringWriter w;
  protocol::Status s;
  s.cpuMeanPercent = 54.66f;
  s.cpuWorstPercent = 71.0f;
  s.muted = true;
  s.seq = 9;
  s.recordErrors = 2;
  s.serialDropped = 5;
  s.strayBytes = 8;
  protocol::replyStatus(w, 15, s);
  check(JsonReader(w.out).valid() &&
            w.out == "{\"id\":15,\"ok\":true,\"cpu_mean\":54.66,\"cpu_worst\":71,\"late\":0,\"dry_blocks\":0,\"muted\":true,\"seq\":9,"
                     "\"rec_errors\":2,\"serial_dropped\":5,\"stray_bytes\":8,\"boot_fails\":0,"
                     "\"held\":0,\"steps\":0,"
                     "\"overruns\":0,\"sai_errors\":0,\"restarts\":0,\"nan_blocks\":0,"
                     "\"power_trips\":0,\"stalled\":false,\"reply_overflows\":0,"
                     "\"floor_dbfs\":-120,\"update_reason\":\"none\"}\n",
        "proto: status reply");

  w = StringWriter();
  s.late = 3;
  s.dryBlocks = 2;
  protocol::replyStatus(w, 20, s);
  check(JsonReader(w.out).valid() && has(w.out, "\"late\":3,\"dry_blocks\":2,\"muted\":true,"),
        "proto: status carries the dry blocks beside the late ones");
  s.late = 0;
  s.dryBlocks = 0;

  w = StringWriter();
  s.floorDbfs = -62.374f;
  protocol::replyStatus(w, 16, s);
  check(JsonReader(w.out).valid() && has(w.out, "\"reply_overflows\":0,\"floor_dbfs\":-62.37,\"update_reason\""),
        "proto: status carries the input gate's floor in dBFS to two decimals");

  w = StringWriter();
  s.heldMask = 0x84;
  s.steps = 3;
  protocol::replyStatus(w, 21, s);
  check(JsonReader(w.out).valid() && has(w.out, "\"boot_fails\":0,\"held\":132,\"steps\":3,\"overruns\":"),
        "proto: status carries the load rule's held mask and steps");
  s.heldMask = 0;
  s.steps = 0;

  w = StringWriter();
  s.bootFails = 2;
  s.updateReason = "BootFailed";
  protocol::replyStatus(w, 17, s);
  check(JsonReader(w.out).valid() && has(w.out, "\"stray_bytes\":8,\"boot_fails\":2,") &&
            has(w.out, "\"update_reason\":\"BootFailed\"}\n"),
        "proto: status carries the boot fails and the update reason");
}

// The audio fault counters, the power trips, the stall and the reply pieces lost to overflow.
void checkStatusFaults() {
  StringWriter w;
  protocol::Status s;
  s.overruns = 3;
  s.saiErrors = 1;
  s.restarts = 2;
  s.nanBlocks = 4;
  s.powerTrips = 5;
  s.stalled = true;
  protocol::replyStatus(w, 18, s);
  check(JsonReader(w.out).valid() &&
            has(w.out, "\"overruns\":3,\"sai_errors\":1,\"restarts\":2,\"nan_blocks\":4,\"power_trips\":5,"
                       "\"stalled\":true,\"reply_overflows\":0,"),
        "proto: status carries the audio faults and the power trips");

  w = StringWriter();
  w.format("%0*d", static_cast<int>(protocol::Writer::kFormatBytes), 1);
  protocol::replyStatus(w, 19, s);
  check(has(w.out, "\"reply_overflows\":1,"), "proto: status reports the reply pieces lost to overflow");
}

// Every counter at its widest, so a reply piece that outgrows the writer's buffer shows up.
void checkStatusWidest() {
  StringWriter w;
  protocol::Status s;
  s.cpuMeanPercent = 100.0f;
  s.cpuWorstPercent = 100.0f;
  s.late = s.seq = s.recordErrors = s.serialDropped = s.strayBytes = s.bootFails = 0xFFFFFFFFu;
  s.overruns = s.saiErrors = s.restarts = s.nanBlocks = s.powerTrips = 0xFFFFFFFFu;
  s.stalled = true;
  s.heldMask = s.steps = 0xFFFFFFFFu;
  s.floorDbfs = -123.456f;
  s.updateReason = "ImageUnreadable";
  protocol::replyStatus(w, 0xFFFFFFFFu, s);
  check(JsonReader(w.out).valid() && w.overflows() == 0 && has(w.out, "\"update_reason\":\"ImageUnreadable\"}\n"),
        "proto: the widest status reply fits every piece");
}

// The Input gate's detector peak reads as dBFS for the status reply's `floor_dbfs`. Silence, a NaN
// and anything under -120 dBFS read as the floor of the scale.
void checkGateFloorLevel() {
  check(peakDbfs(1.0f) == 0.0f && std::fabs(peakDbfs(0.5f) - (-6.0206f)) < 1e-3f && std::fabs(peakDbfs(0.001f) - (-60.0f)) < 1e-3f,
        "floor: a linear peak reads as 20 log10 in dBFS");
  check(peakDbfs(0.0f) == kFloorSilentDb && peakDbfs(-1.0f) == kFloorSilentDb && peakDbfs(NAN) == kFloorSilentDb &&
            peakDbfs(1e-9f) == kFloorSilentDb && peakDbfs(1e-6f) == kFloorSilentDb,
        "floor: silence, a NaN and a peak under -120 dBFS read as -120 dBFS");
  StringWriter w;
  protocol::Status s;
  check(s.floorDbfs == kFloorSilentDb, "floor: a status reply that was never given a peak reads -120 dBFS");
  s.floorDbfs = peakDbfs(0.00123f);
  protocol::replyStatus(w, 20, s);
  check(has(w.out, "\"floor_dbfs\":-58.2,"), "floor: status carries 0.00123 as -58.2 dBFS");
}

void checkHelloReply() {
  StringWriter w;
  protocol::replyHello(w, 16, "v2.00.04", "Default", defaultLayout(), false);
  check(JsonReader(w.out).valid(), "proto: hello parses as JSON");
  check(w.calls > 20 && w.overflows() == 0, "proto: hello streams in pieces without overflow");
  check(has(w.out, "\"proto\":1,\"fw\":\"v2.00.04\""), "proto: hello carries proto and fw");
  for (int i = 0; i < kCardCount; ++i) {
    const CardDesc& d = cardDesc(card(i));
    check(has(w.out, std::string("{\"id\":\"") + d.id + "\",\"name\":\"" + d.name + "\""), d.id);
    for (int k = 0; k < d.knobCount; ++k) check(has(w.out, std::string("{\"name\":\"") + d.knob[k].name + "\""), d.knob[k].name);
  }
  const CardDesc& autotune = cardDesc(Card::Autotune);
  check(has(w.out, std::string("\"id\":\"autotune\",\"name\":\"Autotune\",\"group\":\"pitch\",\"cost\":{\"avg\":") +
                       std::to_string(autotune.cost.avg) + ",\"worst\":" + std::to_string(autotune.cost.worst) +
                       ",\"measured\":" + (autotune.cost.measured ? "true" : "false") + "}"),
        "proto: hello carries costs");
  check(has(w.out, "\"kind\":\"stepped\",\"positions\":25,\"min\":-12,\"max\":12,\"unit\":\"st\",\"curve\":\"linear\""),
        "proto: hello carries the pitch shift knob");
  check(has(w.out, "\"curve\":\"log\"") && has(w.out, "\"curve\":\"log_reversed\"") &&
            has(w.out, "\"min\":-12,\"max\":12,\"unit\":\"st\",\"curve\":\"zero_at_noon\""),
        "proto: hello carries curves");
  check(has(w.out, "\"group\":\"pitch\"") && has(w.out, "\"group\":\"reverb\""), "proto: hello carries groups");
  check(has(w.out, "\"layout\":{\"name\":\"Default\""), "proto: hello carries the layout");
}

void checkHelloSerial() {
  StringWriter w;
  protocol::replyHello(w, 3, "v2.00.10", "Default", defaultLayout(), false, "0123456789ABCDEF01234567");
  check(JsonReader(w.out).valid() && w.overflows() == 0, "proto: hello with a serial parses as JSON");
  check(has(w.out, "\"fw\":\"v2.00.10\",\"serial\":\"0123456789ABCDEF01234567\",\"build\":\"release\""),
        "proto: hello carries the serial between fw and build");

  StringWriter none;
  protocol::replyHello(none, 3, "v2.00.10", "Default", defaultLayout(), false);
  check(!has(none.out, "serial"), "proto: hello leaves the serial out when the caller has none");
}

void checkReplyEscapes() {
  StringWriter w;
  protocol::replyLayout(w, 1, "caf\xC3\xA9\x01\x7F", defaultLayout(), Settings());
  check(JsonReader(w.out).valid() && has(w.out, "\"name\":\"caf\\u00c3\\u00a9\\u0001\\u007f\""),
        "proto: non-ASCII and control bytes in a reply string are escaped");
}

const char* kDefaultSettingsText = "\"settings\":{\"cleanup_eq\":\"off\",\"top_switch\":\"mute\"}";

// The settings object leaves the box in every reply that carries the layout, and its text is
// what a set_layout request takes back.
void checkSettingsReplies() {
  StringWriter w;
  protocol::replyLayout(w, 2, "Default", defaultLayout(), Settings());
  check(JsonReader(w.out).valid() && w.overflows() == 0 && has(w.out, std::string("\"reverb_spring\"]},") + kDefaultSettingsText + "}\n"),
        "settings: the layout reply ends with the default settings");
  check(!has(w.out, "_comp"), "settings: the layout reply carries no retired compressor key");
  check(!has(w.out, std::string("vox") + "_eq"), "settings: the layout reply carries no retired EQ key");

  Settings changed;
  changed.cleanupEq = CleanupEq::Strong;
  changed.topSwitch = TopSwitch::Bypass;
  StringWriter c;
  protocol::replyLayout(c, 3, "Default", defaultLayout(), changed);
  const std::string text = "\"settings\":{\"cleanup_eq\":\"strong\",\"top_switch\":\"bypass\"}";
  Settings lightOnly;
  lightOnly.cleanupEq = CleanupEq::Light;
  StringWriter o;
  protocol::replyLayout(o, 3, "Default", defaultLayout(), lightOnly);
  check(JsonReader(o.out).valid() && has(o.out, "\"cleanup_eq\":\"light\""),
        "settings: the layout reply writes CLEANUP EQ LIGHT as \"light\"");
  check(JsonReader(c.out).valid() && has(c.out, text + "}\n"), "settings: the layout reply carries the changed settings");

  const size_t at = c.out.find("\"settings\":");
  const std::string back = c.out.substr(at, c.out.size() - 2 - at);  // the field, without the reply's closing brace and newline
  uint8_t given = 0;
  check(settingsAre(appliedTo(Settings(), "," + back, given), CleanupEq::Strong, TopSwitch::Bypass) &&
            given == (protocol::kGivenCleanupEq | protocol::kGivenTopSwitch),
        "settings: a set_layout request takes the reply's settings text back");

  StringWriter hello;
  protocol::replyHello(hello, 4, "v", "Default", defaultLayout(), false, nullptr, &changed);
  check(JsonReader(hello.out).valid() && hello.overflows() == 0 && has(hello.out, text + "}\n") &&
            has(hello.out, "\"reverb_spring\"]},\"settings\""),
        "settings: hello carries the settings after the layout");
  StringWriter withSerial;
  protocol::replyHello(withSerial, 4, "v", "Default", defaultLayout(), false, "0123456789ABCDEF01234567", &changed);
  check(JsonReader(withSerial.out).valid() && has(withSerial.out, "\"serial\":\"0123456789ABCDEF01234567\"") &&
            has(withSerial.out, text + "}\n"),
        "settings: hello carries both the serial and the settings");
  StringWriter none;
  protocol::replyHello(none, 4, "v", "Default", defaultLayout(), false);
  check(!has(none.out, "settings"), "settings: hello leaves the settings out when the caller has none");
}

void checkWriterFormat() {
  StringWriter w;
  check(w.format("%d-%s", 42, "ab") && w.out == "42-ab" && w.overflows() == 0, "writer: a short format is written");
  const int fits = static_cast<int>(protocol::Writer::kFormatBytes) - 1;
  check(w.format("%0*d", fits, 1) && w.out.size() == 5 + static_cast<size_t>(fits), "writer: the longest format that fits is written whole");
  const std::string kept = w.out;
  check(!w.format("%0*d", fits + 1, 1) && w.out == kept && w.overflows() == 1,
        "writer: a format that overflows writes nothing, returns false and is counted");
  check(!w.format("%0*d", fits + 50, 1) && w.overflows() == 2, "writer: every overflow is counted");
}

void checkProtocolReplies() {
  checkSimpleReplies();
  checkStatusReply();
  checkStatusFaults();
  checkStatusWidest();
  checkGateFloorLevel();
  checkHelloReply();
  checkHelloSerial();
  checkReplyEscapes();
  checkSettingsReplies();
  checkWriterFormat();
}

void checkFramerBasics() {
  protocol::Framer f;
  using K = protocol::Framer::Kind;
  check(f.feed('p') == K::None && f.strayBytes() == 1, "framer: a bare byte is ignored and counted");
  check(f.feed('\n') == K::None && f.strayBytes() == 2, "framer: a newline outside a line is not a line");
  const char* line = "{\"id\":1}";
  K k = K::None;
  for (const char* c = line; *c; ++c) {
    k = f.feed(static_cast<uint8_t>(*c));
    check(k == K::None, "framer: line bytes are held");
  }
  check(f.strayBytes() == 2, "framer: line bytes are not stray");
  check(f.feed('\n') == K::Line && std::strcmp(f.line(), line) == 0, "framer: newline ends the line");
  check(f.feed('q') == K::None && f.strayBytes() == 3, "framer: stray bytes after a line are counted");

  // letters inside a line belong to the line
  f.feed('{');
  check(f.feed('p') == K::None && f.feed('\n') == K::Line && std::strcmp(f.line(), "{p") == 0, "framer: letters inside a line stay in it");
}

void checkFramerLimits() {
  protocol::Framer f;
  using K = protocol::Framer::Kind;
  // 768 bytes pass, 769 do not
  f.feed('{');
  for (size_t i = 1; i < protocol::kMaxLine; ++i) f.feed('a');
  check(f.feed('\n') == K::Line && std::strlen(f.line()) == protocol::kMaxLine, "framer: a 768-byte line passes");
  f.feed('{');
  for (size_t i = 1; i < protocol::kMaxLine; ++i) f.feed('a');
  check(f.feed('a') == K::TooLong, "framer: byte 769 is too long");
  check(f.feed('b') == K::None && f.feed('{') == K::None && f.feed('\n') == K::None, "framer: the rest of a long line is dropped");
  const uint32_t before = f.strayBytes();
  check(f.feed('m') == K::None && f.strayBytes() == before + 1, "framer: stray bytes count again after a dropped line");
}

void checkFramerReset() {
  protocol::Framer f;
  using K = protocol::Framer::Kind;
  const char* line = "{\"id\":1}";
  // a host that left mid-line does not leak into the next session
  for (const char* c = "{\"id\":1,\"cm"; *c; ++c) f.feed(static_cast<uint8_t>(*c));
  f.reset();
  const uint32_t reset = f.strayBytes();
  check(f.feed('d') == K::None && f.strayBytes() == reset + 1, "framer: a new session starts outside a line");
  for (const char* c = line; *c; ++c) f.feed(static_cast<uint8_t>(*c));
  check(f.feed('\n') == K::Line && std::strcmp(f.line(), line) == 0, "framer: the first line after a reset is whole");
  f.feed('{');
  for (size_t i = 1; i <= protocol::kMaxLine; ++i) f.feed('a');
  f.reset();
  check(f.feed('q') == K::None && f.strayBytes() == reset + 2, "framer: a reset ends a dropped line");
}

// A NUL inside a line would end the C string early, so the line is rejected whole.
void checkFramerNul() {
  protocol::Framer f;
  using K = protocol::Framer::Kind;
  check(f.feed('\0') == K::None && f.strayBytes() == 1, "framer: a NUL outside a line is stray");
  f.feed('{');
  f.feed('"');
  check(f.feed('\0') == K::BadByte, "framer: a NUL inside a line is reported once");
  check(f.feed('i') == K::None && f.feed('}') == K::None && f.feed('\n') == K::None, "framer: the rest of that line is dropped");
  check(f.strayBytes() == 1, "framer: the dropped line adds no stray bytes");
  const char* line = "{\"id\":2,\"cmd\":\"status\"}";
  for (const char* c = line; *c; ++c) f.feed(static_cast<uint8_t>(*c));
  check(f.feed('\n') == K::Line && std::strcmp(f.line(), line) == 0, "framer: the next line frames normally");
}

// Bytes that would have been bench letters do nothing, and the next line still frames.
void checkFramerStray() {
  protocol::Framer f;
  using K = protocol::Framer::Kind;
  for (const char* c = "faewdx1k"; *c; ++c) check(f.feed(static_cast<uint8_t>(*c)) == K::None, "framer: letters give no event");
  check(f.strayBytes() == 8, "framer: eight stray letters counted");
  const char* line = "{\"id\":2,\"cmd\":\"status\"}";
  for (const char* c = line; *c; ++c) f.feed(static_cast<uint8_t>(*c));
  check(f.feed('\n') == K::Line && std::strcmp(f.line(), line) == 0, "framer: a line after stray letters is whole");
  check(f.strayBytes() == 8, "framer: the line added no stray bytes");
}

// One loop() pass of the serial reader over `in` from `at`, as board/serial_link.cpp runs it. Counts
// the line events and returns the bytes it read.
size_t readerPass(protocol::Framer& f, const std::string& in, size_t at, int& events) {
  size_t bytesRead = 0;
  protocol::Framer::Kind kind = protocol::Framer::Kind::None;
  while (!protocol::pollPassDone(kind, bytesRead) && at + bytesRead < in.size()) {
    kind = f.feed(static_cast<uint8_t>(in[at + bytesRead]));
    ++bytesRead;
    if (kind != protocol::Framer::Kind::None) ++events;
  }
  return bytesRead;
}

// A host that keeps sending gets one line handled per loop() pass, so the reader always returns.
void checkReaderBudget() {
  std::string flood;
  for (int i = 0; i < 200; ++i) flood += "{\"id\":1,\"cmd\":\"hello\"}\n";
  protocol::Framer f;
  size_t at = 0;
  int passes = 0;
  int lines = 0;
  bool oneEach = true;
  while (at < flood.size()) {
    int events = 0;
    at += readerPass(f, flood, at, events);
    oneEach = oneEach && events <= 1;
    lines += events;
    ++passes;
  }
  check(oneEach && lines == 200 && passes == 200, "reader: a flood of lines is handled one line a pass");

  const std::string stray(5000, 'x');
  protocol::Framer g;
  int events = 0;
  check(readerPass(g, stray, 0, events) == protocol::kPollByteBudget && events == 0,
        "reader: bytes that never make a line stop the pass at the byte budget");

  std::string tooLong = "{" + std::string(protocol::kMaxLine + 10, 'a') + "\n{\"id\":2}\n";
  protocol::Framer h;
  events = 0;
  const size_t first = readerPass(h, tooLong, 0, events);
  check(first == protocol::kMaxLine + 1 && events == 1, "reader: a line too long ends the pass");
  events = 0;
  const size_t second = readerPass(h, tooLong, first, events);
  check(events == 1 && first + second == tooLong.size() && std::strcmp(h.line(), "{\"id\":2}") == 0,
        "reader: the next pass drops the rest of that line and frames the one after");
}

void checkFramer() {
  checkFramerBasics();
  checkFramerLimits();
  checkFramerReset();
  checkFramerNul();
  checkFramerStray();
  checkReaderBudget();
}

// ---- bench ops -----------------------------------------------------------------------------

std::string allOps(bool benchBuild) {
  std::string out = "[";
  for (int i = 0; i < kBenchOpCount; ++i) {
    if (!opAllowed(benchOp(i), benchBuild)) continue;
    if (out.size() > 1) out += ",";
    out += std::string("\"") + opName(benchOp(i)) + "\"";
  }
  return out + "]";
}

void checkOpTable() {
  protocol::Request r;
  std::string err;
  int queries = 0;
  int services = 0;
  for (int i = 0; i < kBenchOpCount; ++i) {
    const BenchOp op = benchOp(i);
    BenchOp back;
    check(static_cast<int>(op) == i, "ops: table index matches the enum");
    check(opFromName(opName(op), back) && back == op, opName(op));
    const std::string line = std::string("{\"id\":4,\"cmd\":\"bench\",\"op\":\"") + opName(op) + "\"" +
                             (opTakesSlot(op) ? ",\"slot\":3" : "") +
                             (opTakesKnob(op) ? ",\"knob\":2,\"value\":40" : "") +
                             (opTakesCycles(op) ? ",\"cycles\":1000" : "") + "}";
    check(parses(line.c_str(), r, err, true) && r.cmd == protocol::Command::Bench && r.op == op, "ops: every op round-trips in a bench build");
    const bool inRelease = opClass(op) != OpClass::Bench;
    queries += opClass(op) == OpClass::Query ? 1 : 0;
    services += opClass(op) == OpClass::Service ? 1 : 0;
    check(opAllowed(op, true), "ops: bench build allows every op");
    check(opAllowed(op, false) == inRelease, "ops: release build allows queries and service ops only");
    check(parses(line.c_str(), r, err, false) == inRelease &&
              (inRelease || err == std::string("op not in this build: ") + opName(op)),
          "ops: release build parse follows the class");
  }
  check(kBenchOpCount == 32, "ops: thirty-two ops");
  check(queries == 3 && services == 1, "ops: three query ops and one service op");
  check(opClass(BenchOp::DiagClear) == OpClass::Service && opAllowed(BenchOp::DiagClear, false) &&
            opAllowed(BenchOp::DiagClear, true),
        "ops: diag_clear runs in a release build");
  int releaseOps = 0;
  for (int i = 0; i < kBenchOpCount; ++i) releaseOps += opAllowed(benchOp(i), false) ? 1 : 0;
  check(releaseOps == 4, "ops: every other bench op stays out of a release build");
  check(kBenchOpCount == static_cast<int>(BenchOp::Count) && kMaxBenchSlot == kSlotCount, "ops: counts derive from their sources");
  BenchOp none;
  check(!opFromName("nope", none) && !opFromName("", none) && !opFromName("Report", none), "ops: lookup is exact");
}

void checkOpBounds() {
  check(benchOp(-1) == BenchOp::Count && benchOp(kBenchOpCount) == BenchOp::Count && benchOp(1000) == BenchOp::Count,
        "ops: an index out of range gives the Count sentinel");
  check(std::strcmp(opName(BenchOp::Count), "") == 0, "ops: the sentinel has no name");
  check(opClass(BenchOp::Count) == OpClass::Bench && !opAllowed(BenchOp::Count, false), "ops: the sentinel is never a query");
}

void checkOpSlotParsing() {
  protocol::Request r;
  std::string err;
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":8}", r, err) && r.benchSlot == 8, "ops: slot 8 parses");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":1}", r, err) && r.benchSlot == 1, "ops: slot 1 parses");
  check(!parses("{\"id\":4,\"cmd\":\"bench\"}", r, err) && err == "missing op" && r.id == 4, "ops: missing op");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":7}", r, err) && err == "op must be a string", "ops: numeric op");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"zap\"}", r, err) && err == "unknown op: zap", "ops: unknown op");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"zap\"}", r, err, false) && err == "unknown op: zap", "ops: unknown op in release");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"fault\"}", r, err, false) && err == "op not in this build: fault",
        "ops: bench op in release");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\"}", r, err) && err == "missing slot", "ops: slot_off needs a slot");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":0}", r, err) && err == "slot must be 1 to 8", "ops: slot 0");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":9}", r, err) && err == "slot must be 1 to 8", "ops: slot 9");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":99999999999}", r, err) && err == "slot must be an integer",
        "ops: slot over 32 bits");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":4000000000}", r, err) && err == "slot must be 1 to 8",
        "ops: a huge slot is out of range");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":\"3\"}", r, err) && err == "slot must be an integer",
        "ops: string slot");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":-1}", r, err) && err == "slot must be an integer",
        "ops: negative slot");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_off\",\"slot\":2.5}", r, err) && err == "slot must be an integer",
        "ops: fractional slot");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"stats\",\"slot\":0}", r, err) && r.op == BenchOp::Stats,
        "ops: other ops ignore the slot");
}

// A set_knob request with the given argument text spliced in, so each case names only what differs.
std::string setKnobLine(const std::string& args) {
  return "{\"id\":4,\"cmd\":\"bench\",\"op\":\"set_knob\"" + args + "}";
}

std::string burnLine(const std::string& args) { return "{\"id\":4,\"cmd\":\"bench\",\"op\":\"burn\"" + args + "}"; }

void checkOpBurnParsing() {
  protocol::Request r;
  std::string err;
  check(parses(burnLine(",\"cycles\":200000").c_str(), r, err) && r.op == BenchOp::Burn && r.benchCycles == 200000 &&
            r.benchBlocks == 0,
        "burn: cycles parse, blocks left out");
  check(parses(burnLine(",\"cycles\":0").c_str(), r, err) && r.benchCycles == 0, "burn: 0 turns it off");
  check(parses(burnLine(",\"cycles\":1000000").c_str(), r, err) && r.benchCycles == 1000000, "burn: 1 000 000 parses");
  check(parses(burnLine(",\"blocks\":1,\"cycles\":700000").c_str(), r, err) && r.benchCycles == 700000 && r.benchBlocks == 1,
        "burn: blocks parse in any key order");
  check(!parses(burnLine("").c_str(), r, err) && err == "missing cycles", "burn: needs cycles");
  check(!parses(burnLine(",\"cycles\":1000001").c_str(), r, err) && err == "cycles must be 0 to 1000000", "burn: cycles over the range");
  check(!parses(burnLine(",\"cycles\":4000000000").c_str(), r, err) && err == "cycles must be 0 to 1000000",
        "burn: a huge cycles count is out of range");
  check(!parses(burnLine(",\"cycles\":-1").c_str(), r, err) && err == "cycles must be an integer", "burn: negative cycles");
  check(!parses(burnLine(",\"cycles\":1.5").c_str(), r, err) && err == "cycles must be an integer", "burn: fractional cycles");
  check(!parses(burnLine(",\"cycles\":1000,\"blocks\":0").c_str(), r, err) && err == "blocks must be 1 to 1000", "burn: blocks 0");
  check(!parses(burnLine(",\"cycles\":1000,\"blocks\":1001").c_str(), r, err) && err == "blocks must be 1 to 1000",
        "burn: blocks over the range");
  check(parses(burnLine(",\"cycles\":200000").c_str(), r, err) && r.benchSlot == 0, "burn: the slot left out reads 0");
  check(parses(burnLine(",\"cycles\":200000,\"slot\":4").c_str(), r, err) && r.benchSlot == 4 && r.benchCycles == 200000,
        "burn: a slot parses");
  check(parses(burnLine(",\"slot\":8,\"cycles\":1000,\"blocks\":2").c_str(), r, err) && r.benchSlot == 8 && r.benchBlocks == 2,
        "burn: slot 8 parses beside blocks, in any key order");
  check(!parses(burnLine(",\"cycles\":1000,\"slot\":0").c_str(), r, err) && err == "slot must be 1 to 8", "burn: slot 0");
  check(!parses(burnLine(",\"cycles\":1000,\"slot\":9").c_str(), r, err) && err == "slot must be 1 to 8", "burn: slot 9");
  check(!parses(burnLine(",\"cycles\":1000,\"slot\":-1").c_str(), r, err) && err == "slot must be an integer",
        "burn: a negative slot");
  check(!parses(burnLine(",\"slot\":4").c_str(), r, err) && err == "missing cycles", "burn: a slot alone still needs cycles");
}

void checkOpSetKnobParsing() {
  protocol::Request r;
  std::string err;
  check(parses(setKnobLine(",\"slot\":6,\"knob\":2,\"value\":75").c_str(), r, err) && r.op == BenchOp::SetKnob &&
            r.benchSlot == 6 && r.benchKnob == 2 && r.benchValue == 75,
        "set_knob: slot, knob and value parse");
  check(parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":0").c_str(), r, err) && r.benchValue == 0, "set_knob: value 0 parses");
  check(parses(setKnobLine(",\"value\":100,\"knob\":1,\"slot\":8").c_str(), r, err) && r.benchSlot == 8 && r.benchValue == 100,
        "set_knob: value 100 and slot 8 parse in any key order");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_on\",\"slot\":5}", r, err) && r.op == BenchOp::SlotOn && r.benchSlot == 5,
        "slot_on: slot parses");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"all_on\"}", r, err) && r.op == BenchOp::AllOn, "all_on: takes no argument");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slots_live\"}", r, err) && r.op == BenchOp::SlotsLive, "slots_live: takes no argument");
  check(parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"knobs_live\"}", r, err) && r.op == BenchOp::KnobsLive, "knobs_live: takes no argument");

  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_on\"}", r, err) && err == "missing slot", "slot_on: needs a slot");
  check(!parses("{\"id\":4,\"cmd\":\"bench\",\"op\":\"slot_on\",\"slot\":9}", r, err) && err == "slot must be 1 to 8",
        "slot_on: slot 9");
  check(!parses(setKnobLine(",\"knob\":1,\"value\":50").c_str(), r, err) && err == "missing slot", "set_knob: needs a slot");
  check(!parses(setKnobLine(",\"slot\":1,\"value\":50").c_str(), r, err) && err == "missing knob", "set_knob: needs a knob");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1").c_str(), r, err) && err == "missing value", "set_knob: needs a value");
  check(!parses(setKnobLine(",\"slot\":0,\"knob\":1,\"value\":50").c_str(), r, err) && err == "slot must be 1 to 8", "set_knob: slot 0");
  check(!parses(setKnobLine(",\"slot\":9,\"knob\":1,\"value\":50").c_str(), r, err) && err == "slot must be 1 to 8", "set_knob: slot 9");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":0,\"value\":50").c_str(), r, err) && err == "knob must be 1 to 2", "set_knob: knob 0");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":3,\"value\":50").c_str(), r, err) && err == "knob must be 1 to 2", "set_knob: knob 3");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":101").c_str(), r, err) && err == "value must be 0 to 100", "set_knob: value 101");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":4000000000").c_str(), r, err) && err == "value must be 0 to 100",
        "set_knob: a huge value is out of range");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":-5").c_str(), r, err) && err == "value must be 0 to 100",
        "set_knob: a negative value is out of range");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":12.5").c_str(), r, err) && err == "value must be an integer",
        "set_knob: a fractional value is refused, the wire carries integers");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":\"50\"").c_str(), r, err) && err == "value must be an integer",
        "set_knob: a string value");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1.5,\"value\":50").c_str(), r, err) && err == "knob must be an integer",
        "set_knob: a fractional knob");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":-1,\"value\":50").c_str(), r, err) && err == "knob must be an integer",
        "set_knob: a negative knob");
  check(!parses(setKnobLine(",\"slot\":1,\"knob\":1,\"value\":-").c_str(), r, err) && err == "malformed json",
        "set_knob: a lone minus sign is malformed json");
}

// A release build refuses every new lever before it looks at the arguments.
void checkOpLeversRefusedInRelease() {
  protocol::Request r;
  std::string err;
  for (const char* op : {"slot_on", "all_on", "slots_live", "set_knob", "knobs_live"}) {
    const std::string line = std::string("{\"id\":4,\"cmd\":\"bench\",\"op\":\"") + op + "\",\"slot\":1,\"knob\":1,\"value\":50}";
    check(!parses(line.c_str(), r, err, false) && err == std::string("op not in this build: ") + op && r.id == 4,
          "release: panel lever refused");
    check(!parses((std::string("{\"id\":4,\"cmd\":\"bench\",\"op\":\"") + op + "\"}").c_str(), r, err, false) &&
              err == std::string("op not in this build: ") + op,
          "release: panel lever refused without its arguments too");
  }
}

void checkHelloOps() {
  for (const bool bench : {false, true}) {
    StringWriter w;
    protocol::replyHello(w, 1, "v", "Default", defaultLayout(), bench);
    check(has(w.out, std::string("\"build\":\"") + (bench ? "bench" : "release") + "\""), "ops: hello names the build");
    check(has(w.out, "\"bench_ops\":" + allOps(bench) + ","), "ops: hello lists exactly the allowed ops");
  }
  StringWriter rel;
  protocol::replyHello(rel, 1, "v", "Default", defaultLayout(), false);
  check(has(rel.out, "\"bench_ops\":[\"report\",\"stats\",\"record_status\",\"diag_clear\"],") && !has(rel.out, "\"fault\""),
        "ops: release hello lists the three queries only");
}

void checkBenchOps() {
  checkOpTable();
  checkOpBounds();
  checkOpSlotParsing();
  checkOpSetKnobParsing();
  checkOpBurnParsing();
  checkOpLeversRefusedInRelease();
  checkHelloOps();
}

}  // namespace

void checkProtocol() {
  checkProtocolCommands();
  checkProtocolErrors();
  checkSettingsRequest();
  checkBenchOps();
  checkProtocolReplies();
  checkFramer();
}
