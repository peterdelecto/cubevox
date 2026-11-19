// Layout record, schema v2 (spec 2026-10-12-layout-record-design.md). Pure codec: no flash access.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "core/flash_io.h"
#include "core/layout.h"
#include "core/settings.h"
#include "core/slots.h"

constexpr size_t kRecordBytes = 256;
constexpr size_t kCardFieldReservedBytes = 8;
constexpr size_t kRecordCardFieldBytes = kCardIdBytes + kCardFieldReservedBytes;  // wire id, then reserved

// Byte offsets of the fields, in file order.
constexpr size_t kOffMagic = 0;
constexpr size_t kOffSchema = 4;
constexpr size_t kOffSequence = 8;
constexpr size_t kOffName = 12;
constexpr size_t kRecordNameBytes = 32;  // the retired layout name: written as zeros, ignored on read
constexpr size_t kOffSlots = kOffName + kRecordNameBytes;
constexpr size_t kOffSettings = kOffSlots + kSlotCount * kRecordCardFieldBytes;
constexpr size_t kSettingsBytes = 16;  // output level, input jack, 2 retired, top switch, debug, 2 retired, brightness, CLEANUP EQ, 6 reserved
constexpr size_t kOffCrc = kOffSettings + kSettingsBytes;

// Byte offsets of the settings, in file order. A v1 record has the first two.
constexpr size_t kOffOutputLevel = kOffSettings;
constexpr size_t kOffInputJack = kOffSettings + 1;
constexpr size_t kOffRetiredComp = kOffSettings + 2;  // written 0, ignored on read whatever it holds; earlier firmware reads 0 as OFF
constexpr size_t kOffRetiredPolishEq = kOffSettings + 3;  // the retired POLISH EQ's ON/OFF; written 0, ignored on read
constexpr size_t kOffTopSwitch = kOffSettings + 4;
constexpr size_t kOffDebug = kOffSettings + 5;  // a record written before it existed holds 0 here, which reads as OFF

// Bytes 6 and 7 are retired. They are written 0 and ignored on read, so a record from earlier
// firmware loads here, and earlier firmware reads the 0 as its default.
constexpr size_t kOffRetired = kOffSettings + 6;
constexpr size_t kRetiredBytes = 2;

// The brightness is the level's index plus one, so a record written before the byte existed holds 0,
// which reads as the default level.
constexpr size_t kOffBrightness = kOffSettings + 8;

// CLEANUP EQ is the setting's value: 0 OFF, 1 LIGHT, 2 STRONG. Every record written before the
// byte existed holds 0 here, which reads as OFF, whatever its retired POLISH EQ byte says.
constexpr size_t kOffCleanupEq = kOffSettings + 9;

constexpr uint16_t kRecordSchema = 2;
constexpr uint16_t kRecordSchemaV1 = 1;  // still read; the v2 settings take their defaults

static_assert(kOffCrc + 4 == kRecordBytes, "record fields must add up to 256 bytes");
static_assert(kOffBrightness >= kOffRetired + kRetiredBytes && kOffBrightness < kOffCrc,
              "the brightness byte sits after the retired pair, inside the settings");
static_assert(kOffCleanupEq == kOffBrightness + 1 && kOffCleanupEq < kOffCrc, "the CLEANUP EQ byte follows the brightness byte, inside the settings");
static_assert(kRecordBytes % kFlashWordBytes == 0, "record must be a whole number of flash words");

struct RecordData {
  Layout layout = defaultLayout();
  Settings settings;
  uint32_t sequence = 0;
  bool unknownCard = false;  // set by decodeRecord when a card id matched no card and became Empty
};

using RecordBytes = std::array<uint8_t, kRecordBytes>;

RecordBytes encodeRecord(const RecordData& rec);

// False when magic, schema, CRC or a settings byte is wrong. A v1 record decodes with the later
// settings at their defaults; encodeRecord always writes v2. Unknown card ids decode to Card::Empty and set
// `out.unknownCard`.
bool decodeRecord(const uint8_t* bytes, RecordData& out);

// True when two encoded records hold the same bytes everywhere but the sequence and the CRC, so
// writing the second would store nothing new.
bool sameRecordContent(const uint8_t* a, const uint8_t* b);

// True when the magic and the CRC are good, whatever the schema and the settings hold, and sets
// `sequence`. Every schema keeps the magic, the sequence at byte 8 and the CRC over bytes 0 to 251,
// so this also reads a record a later build wrote.
bool recordSealed(const uint8_t* bytes, uint32_t& sequence);

// One record-sized entry of a sector's append log.
enum class EntryState : uint8_t { Blank, Valid, Torn };

// Blank is all 0xFF (erased). Valid decodes. Anything else is a record cut off mid-write.
EntryState classifyRecordEntry(const uint8_t* bytes);

struct RecordFound {
  RecordData rec;
  int sector = 0;
  int entry = 0;
};

// The valid record with the highest sequence across the sector views, each `sectorBytes` long.
bool newestRecord(const uint8_t* const* sectors, int sectorCount, size_t sectorBytes, RecordFound& out);
