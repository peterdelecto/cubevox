// Checks the line the pot_log bench op prints: the 16 values, a dropped read, and the buffer bound.

#include "support.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/pot_log.h"

namespace {

void checkLine() {
  std::array<int16_t, kPotCount> counts{};
  for (int i = 0; i < kPotCount; ++i) counts[static_cast<size_t>(i)] = static_cast<int16_t>(i * 100 + 7);
  char buf[potlog::kMaxLineBytes];
  const size_t n = potlog::formatLine(buf, sizeof buf, 3, 123456, counts);
  const std::string want =
      "[pots] 3 123456 7 107 207 307 407 507 607 707 807 907 1007 1107 1207 1307 1407 1507\n";
  check(std::string(buf) == want && n == want.size(), "pot_log: one line of round, clock and 16 values in pot order");
}

void checkDropped() {
  std::array<int16_t, kPotCount> counts{};
  counts[0] = 0;
  counts[5] = potlog::kDroppedRead;
  counts[15] = 4095;
  char buf[potlog::kMaxLineBytes];
  potlog::formatLine(buf, sizeof buf, 0, 0, counts);
  check(std::string(buf) == "[pots] 0 0 0 0 0 0 0 - 0 0 0 0 0 0 0 0 0 4095\n", "pot_log: a dropped read prints as - and 0 as 0");
}

void checkBound() {
  std::array<int16_t, kPotCount> counts;
  counts.fill(4095);
  char buf[potlog::kMaxLineBytes + 8];
  std::memset(buf, 'X', sizeof buf);
  const size_t n = potlog::formatLine(buf, potlog::kMaxLineBytes, UINT32_MAX, UINT32_MAX, counts);
  check(n > 0 && n + 1 <= potlog::kMaxLineBytes && buf[n] == '\0' && buf[n - 1] == '\n',
        "pot_log: the widest line fits the buffer with its NUL");
  check(buf[potlog::kMaxLineBytes] == 'X' && buf[sizeof buf - 1] == 'X', "pot_log: the formatter writes nothing past the buffer");
  char small[potlog::kMaxLineBytes - 1];
  check(potlog::formatLine(small, sizeof small, 0, 0, counts) == 0, "pot_log: a too-small buffer is refused");
}

}  // namespace

void checkPotLog() {
  checkLine();
  checkDropped();
  checkBound();
}
