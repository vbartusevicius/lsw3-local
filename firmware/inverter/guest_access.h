#pragma once

#include "stored_line.h"

#include <stdint.h>

namespace inverter {

using IpAddress = uint32_t;	// version 4, its first number in the highest byte. 0 is nobody's.

// What programs in the network may do through the logger. The owner's setting.
struct GuestAccess
{
	enum class Mode : uint8_t { Off, ReadOnly, ReadWrite };

	Mode mode = Mode::ReadOnly;
	IpAddress writer = 0;	// the only one who may write; 0 = everybody. An address can be faked: this stops mistakes, not attackers.

	// Whether somebody who may do something now could not do it any more
	bool takesAwayFrom(const GuestAccess& before) const
	{
		return mode < before.mode || (mode == Mode::ReadWrite && writer && writer != before.writer);
	}
	bool mayRead() const { return mode != Mode::Off; }
	bool mayWrite(IpAddress from) const { return mode == Mode::ReadWrite && (!writer || writer == from); }
};

void writeAddress(IpAddress address, Text& out);

// As people and commands say it: "off", "read", "write", or "write 192.168.1.5" for only that address. Before there was "write",
// it was "0" and "1", which still work. False, and nothing changed, for anything else.
bool parseAccess(const char* text, GuestAccess& access);
void writeAccess(const GuestAccess& access, Text& out);

// One line for storing. A damaged one gives the default, read only, and false.
void writeAccessLine(const GuestAccess& access, Text& out);
bool parseAccessLine(const char* line, GuestAccess& access);

}
