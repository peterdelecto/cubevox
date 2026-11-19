// The line the pot_log bench op prints for one round of the 16-pot scan. The code is pure.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "core/slots.h"

namespace potlog {

// A read that was dropped (conversion timeout or start failure).
constexpr int16_t kDroppedRead = -1;

// "[pots] " + a 10-digit round + a 10-digit clock + 16 values of a space and 4 digits + newline +
// NUL, rounded up.
constexpr size_t kMaxLineBytes = 120;

// Writes "[pots] <round> <us> v01 ... v16\n" into `out` (NUL-terminated); a dropped read prints as
// "-". `counts` are in pot-number order, pot 01 first. Returns the length without the NUL, or 0
// when `cap` is too small.
size_t formatLine(char* out, size_t cap, uint32_t round, uint32_t us, const std::array<int16_t, kPotCount>& counts);

}  // namespace potlog
