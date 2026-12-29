#include "guest_access.h"

#include <string.h>

namespace inverter {

namespace {

constexpr char LineVersion[] = "1 ";
constexpr char OnlyFrom[] = "write ";

// Four numbers up to 255, without signs, spaces or leading zeros
bool parseAddress(const char* text, IpAddress& address)
{
	IpAddress found = 0;
	for(int part = 0; part < 4; part++)
	{
		const size_t digits = strspn(text, "0123456789");
		if(!digits || digits > 3 || (digits > 1 && text[0] == '0'))
			return false;
		unsigned number = 0;
		for(size_t i = 0; i < digits; i++)
			number = number * 10 + static_cast<unsigned>(text[i] - '0');
		if(number > 255 || text[digits] != (part < 3 ? '.' : 0))
			return false;
		found = found << 8 | number;
		text += digits + (part < 3);
	}
	address = found;
	return found;
}

}

void writeAddress(IpAddress address, Text& out)
{
	out.addFormat("%u.%u.%u.%u", static_cast<unsigned>(address >> 24), static_cast<unsigned>(address >> 16 & 0xFF),
		static_cast<unsigned>(address >> 8 & 0xFF), static_cast<unsigned>(address & 0xFF));
}

bool parseAccess(const char* text, GuestAccess& access)
{
	GuestAccess found;
	if(!strcmp(text, "off") || !strcmp(text, "0"))
		found.mode = GuestAccess::Mode::Off;
	else if(!strncmp(text, "write", 5))
	{
		found.mode = GuestAccess::Mode::ReadWrite;
		if(text[5] && (strncmp(text, OnlyFrom, 6) || !parseAddress(text + 6, found.writer)))
			return false;
	}
	else if(strcmp(text, "read") && strcmp(text, "1"))
		return false;
	access = found;
	return true;
}

void writeAccess(const GuestAccess& access, Text& out)
{
	if(access.mode != GuestAccess::Mode::ReadWrite)
		out.add(access.mode == GuestAccess::Mode::Off ? "off" : "read");
	else if(access.writer)
		writeAddress(access.writer, out.add(OnlyFrom));
	else
		out.add("write");
}

void writeAccessLine(const GuestAccess& access, Text& out)
{
	const char* const start = out.c_str() + out.length();
	writeAccess(access, out.add(LineVersion));
	endLine(out, start);
}

bool parseAccessLine(const char* line, GuestAccess& access)
{
	constexpr size_t Before = sizeof(LineVersion) - 1;
	access = GuestAccess();
	const char* const check = strrchr(line, ' ');
	char words[24];
	if(!check || check < line + Before || static_cast<size_t>(check - line) - Before >= sizeof(words))
		return false;
	const size_t length = static_cast<size_t>(check - line) - Before;
	memcpy(words, line + Before, length);
	words[length] = 0;
	GuestAccess found;
	char buffer[LongestLine];
	Text again(buffer, sizeof(buffer));
	if(!parseAccess(words, found))
		return false;
	writeAccessLine(found, again);
	if(!again.fits() || strcmp(buffer, line))
		return false;
	access = found;
	return true;
}

}
