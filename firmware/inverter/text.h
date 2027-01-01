#pragma once

#include <stddef.h>
#include <stdint.h>

namespace inverter {

// Appends to a fixed buffer. Never writes past its end, and remembers if something did not fit.
class Text
{
public:
	Text(char* buffer, size_t capacity);

	Text& add(const char* text);
	Text& addFormat(const char* format, ...) __attribute__((format(printf, 2, 3)));
	// For names people typed: quotes, backslashes and control characters become '_'
	Text& addSafe(const char* text);

	bool fits() const { return complete; }
	size_t length() const { return used; }
	size_t room() const { return complete ? capacity - used - 1 : 0; }
	const char* c_str() const { return buffer; }

private:
	char* buffer;
	size_t capacity;
	size_t used = 0;
	bool complete = true;
};

// Digits, perhaps after a minus. Nothing else: "12abc", "+5", "1.5" and " 5" are refused.
bool parseWhole(const char* text, int32_t& number);

}
