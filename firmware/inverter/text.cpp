#include "text.h"

#include <stdarg.h>
#include <stdio.h>

namespace inverter {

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
