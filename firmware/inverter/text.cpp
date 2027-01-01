#include "text.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace inverter {

bool parseWhole(const char* text, int32_t& number)
{
	constexpr size_t MostDigits = 9;	// always fits the type
	const bool negative = *text == '-';
	const char* digits = text + negative;
	const size_t length = strlen(digits);
	if(!length || length > MostDigits || strspn(digits, "0123456789") != length)
		return false;
	int32_t value = 0;
	for(const char* c = digits; *c; c++)
		value = value * 10 + (*c - '0');
	number = negative ? -value : value;
	return true;
}

Text::Text(char* buffer, size_t capacity) : buffer(buffer), capacity(capacity)
{
	buffer[0] = 0;
}

Text& Text::add(const char* text)
{
	return addFormat("%s", text);
}

Text& Text::addFormat(const char* format, ...)
{
	// Nothing may follow a part that is missing
	if(!complete)
		return *this;
	va_list args;
	va_start(args, format);
	const int wanted = vsnprintf(buffer + used, capacity - used, format, args);
	va_end(args);
	if(wanted < 0 || static_cast<size_t>(wanted) >= capacity - used)
	{
		buffer[used] = 0;
		complete = false;
	}
	else
		used += static_cast<size_t>(wanted);
	return *this;
}

Text& Text::addSafe(const char* text)
{
	for(; *text; text++)
	{
		const bool risky = static_cast<unsigned char>(*text) < ' ' || *text == '"' || *text == '\\';
		addFormat("%c", risky ? '_' : *text);
	}
	return *this;
}

}
