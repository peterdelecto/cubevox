#include "core/pot_log.h"

#include <string.h>

namespace potlog {

namespace {

constexpr char kPrefix[] = "[pots]";
constexpr size_t kMaxDigits = 10;  // uint32_t

// Appends the decimal digits of `n`; the caller has checked the room.
char* putNumber(char* p, uint32_t n) {
  char digits[kMaxDigits];
  size_t count = 0;
  do {
    digits[count++] = static_cast<char>('0' + n % 10);
    n /= 10;
  } while (n != 0);
  while (count != 0) *p++ = digits[--count];
  return p;
}

}  // namespace

size_t formatLine(char* out, size_t cap, uint32_t round, uint32_t us, const std::array<int16_t, kPotCount>& counts) {
  if (cap < kMaxLineBytes) return 0;
  char* p = out;
  memcpy(p, kPrefix, sizeof(kPrefix) - 1);
  p += sizeof(kPrefix) - 1;
  *p++ = ' ';
  p = putNumber(p, round);
  *p++ = ' ';
  p = putNumber(p, us);
  for (const int16_t v : counts) {
    *p++ = ' ';
    if (v < 0) {
      *p++ = '-';
    } else {
      p = putNumber(p, static_cast<uint32_t>(v) > 9999u ? 9999u : static_cast<uint32_t>(v));
    }
  }
  *p++ = '\n';
  *p = '\0';
  return static_cast<size_t>(p - out);
}

}  // namespace potlog
