#pragma once

#include "message_log.h"

namespace inverter {

constexpr size_t LongestMessage = 1792;	// as writeMessage() writes it

// Writes the entry at `offset` of a record's body as one JSON object, and moves `offset` on to the next. False at the end, or when the rest
// is damaged.
//
//  b, u, t     number of the start, seconds since then, and since 1970 if that is known. With milliseconds
//  by          "logger", "web-page", "mqtt", "console" or an address
//  is          "ok", "refused", "no_answer", "damaged", or "started", "found", "lost", "missed" with a `text`
//  do          "read", "write" or "function"; at, n: the first register and how many
//  name, value of the setting, as far as they are known
//  error, ms   the exception of a refusal; how long it took
//  times, until  it stands for so many repeats of an earlier one
//  sent, got   the bytes
bool writeMessage(const Record& record, const uint8_t* body, size_t& offset, const char* separator, Text& out);

}
