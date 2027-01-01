// Which web requests the logger answers. The rules are in LSW3_JudgeRequest() at the end. No OpenBeken headers here, so that
// the tests run exactly this code.

#include "lsw3_guard.h"
#include <string.h>

typedef struct
{
	const char* text;	// NULL when absent
	size_t length;
} Part;

typedef struct
{
	Part method, target;
	Part host, origin, referer, agent;
} Request;

// Pages a browser may open from anywhere: an address typed in, a bookmark, the link in Home Assistant, and in Firefox also a
// reload, because OpenBeken's pages take the query out of their address. Without a query they only show something. Pages whose
// name ends in _set are not here: without values they store empty ones.
static const char* const HarmlessPages[] = {
	"/", "/index", "/about", "/ota", "/logs", "/app", "/api/info", "/favicon.ico", "/spiflash",
	"/solar", "/solar.json", "/solar/history.json", "/solar/details.json", "/solar/sections.json", "/solar/models.json", "/solar/control.json", "/solar/restarts",
	"/inverter", "/inverter_all",
	"/cfg", "/cfg_wifi", "/cfg_mqtt", "/cfg_generic", "/cfg_startup", "/cfg_name", "/cfg_ip", "/cfg_ping", "/cmd_tool",
	"/cfg_pins", "/cfg_mac", "/cfg_webapp", "/ha_cfg", "/startup_command",
};

// Endings of names that cannot belong to a website on the internet
static const char* const LocalEndings[] = { ".local", ".lan", ".home", ".home.arpa", ".internal", ".localdomain" };

static const char Scheme[] = "http://";
#define SCHEME_LENGTH (sizeof(Scheme) - 1)

static char Lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static bool SameText(const char* a, const char* b, size_t length)
{
	for(size_t i = 0; i < length; i++)
		if(Lower(a[i]) != Lower(b[i]))
			return false;
	return true;
}

static bool Is(Part part, const char* text)
{
	return part.length == strlen(text) && SameText(part.text, text, part.length);
}

static bool Contains(Part part, const char* text)
{
	const size_t length = strlen(text);
	for(size_t i = 0; i + length <= part.length; i++)
		if(!memcmp(part.text + i, text, length))
			return true;
	return false;
}

// The length of the request line and the headers, each line with its end. 0 while the empty line after them is missing.
static size_t HeadLength(const char* data, size_t length)
{
	for(size_t i = 0; i + 4 <= length; i++)
		if(!memcmp(data + i, "\r\n\r\n", 4))
			return i + 2;
	return 0;
}

static bool TakeWord(Part* line, Part* word)
{
	const char* space = line->length ? (const char*)memchr(line->text, ' ', line->length) : NULL;
	if(!space || space == line->text)
		return false;
	word->text = line->text;
	word->length = (size_t)(space - line->text);
	line->text += word->length + 1;
	line->length -= word->length + 1;
	return true;
}

// OpenBeken accepts nearly anything as a request line, and so does this. Without a target it is no request of a browser.
static void ReadRequestLine(Part line, Request* request)
{
	Part method, target;
	if(!TakeWord(&line, &method) || !TakeWord(&line, &target) || line.length < 5 || memcmp(line.text, "HTTP/", 5))
		return;
	request->method = method;
	request->target = target;
}

static bool ReadHeader(Part line, Request* request)
{
	const char* colon = (const char*)memchr(line.text, ':', line.length);
	if(!colon || colon == line.text || line.text[0] == ' ' || line.text[0] == '\t' || colon[-1] == ' ' || colon[-1] == '\t')
		return false;
	const Part name = { line.text, (size_t)(colon - line.text) };
	Part value = { colon + 1, line.length - name.length - 1 };
	while(value.length && (value.text[0] == ' ' || value.text[0] == '\t'))
	{
		value.text++;
		value.length--;
	}
	while(value.length && (value.text[value.length - 1] == ' ' || value.text[value.length - 1] == '\t'))
		value.length--;
	Part* known = Is(name, "Host") ? &request->host : Is(name, "Origin") ? &request->origin : Is(name, "Referer") ? &request->referer
		: Is(name, "User-Agent") ? &request->agent : NULL;
	if(!known)
		return true;
	if(known->text)
		return false;	// twice, so nobody can say which one counts
	*known = value;
	return true;
}

// False for anything OpenBeken could read in another way than this does
static bool ReadHead(const char* data, size_t length, Request* request)
{
	memset(request, 0, sizeof(*request));
	for(size_t i = 0; i < length; i++)
	{
		const unsigned char c = (unsigned char)data[i];
		const bool endsLine = c == '\r' ? data[i + 1] == '\n' : c == '\n' && i && data[i - 1] == '\r';
		if((c < ' ' && c != '\t' && !endsLine) || c == 0x7F)
			return false;
	}
	bool first = true;
	for(size_t start = 0; start < length; first = false)
	{
		const char* end = (const char*)memchr(data + start, '\r', length - start);
		const Part line = { data + start, (size_t)(end - data) - start };
		if(first)
			ReadRequestLine(line, request);
		else if(!ReadHeader(line, request))
			return false;
		start += line.length + 2;
	}
	return true;
}

// "http://<host>", and nothing else unless something may follow
static bool IsFromHost(Part address, Part host, bool mayContinue)
{
	const size_t length = SCHEME_LENGTH + host.length;
	return host.length && address.length >= length && SameText(address.text, Scheme, SCHEME_LENGTH)
		&& SameText(address.text + SCHEME_LENGTH, host.text, host.length)
		&& (mayContinue ? address.length > length && address.text[length] == '/' : address.length == length);
}

static bool IsDigit(char c) { return c >= '0' && c <= '9'; }

static bool IsAddress(Part host)
{
	int numbers = 0;
	for(size_t i = 0; i < host.length; i++)
	{
		int value = 0, digits = 0;
		for(; i < host.length && IsDigit(host.text[i]) && digits < 4; i++, digits++)
			value = value * 10 + host.text[i] - '0';
		if(!digits || value > 255 || (i < host.length && host.text[i] != '.') || i + 1 == host.length)
			return false;
		numbers++;
	}
	return numbers == 4;
}

// A website can let its own name point to the logger, and then it is "the same page" for the browser. So a name has to be one
// that only exists at home.
static bool IsLocal(Part host)
{
	size_t digits = 0;
	while(digits < host.length && IsDigit(host.text[host.length - 1 - digits]))
		digits++;
	if(digits && digits < host.length && host.text[host.length - 1 - digits] == ':')
		host.length -= digits + 1;
	if(!host.length)
		return false;
	bool hasDot = false;
	for(size_t i = 0; i < host.length; i++)
	{
		const char c = Lower(host.text[i]);
		if(!(c >= 'a' && c <= 'z') && !IsDigit(c) && c != '-' && c != '_' && c != '.')
			return false;
		hasDot = hasDot || c == '.';
	}
	if(!hasDot || IsAddress(host))
		return true;
	for(size_t i = 0; i < sizeof(LocalEndings) / sizeof(LocalEndings[0]); i++)
	{
		const size_t length = strlen(LocalEndings[i]);
		if(host.length > length && SameText(host.text + host.length - length, LocalEndings[i], length))
			return true;
	}
	return false;
}

static bool IsHarmless(const Request* request)
{
	if(!request->method.text || request->method.length != 3 || memcmp(request->method.text, "GET", 3))
		return false;
	for(size_t i = 0; i < sizeof(HarmlessPages) / sizeof(HarmlessPages[0]); i++)
		if(request->target.length == strlen(HarmlessPages[i]) && !memcmp(request->target.text, HarmlessPages[i], request->target.length))
			return true;
	return false;
}

GuardVerdict LSW3_JudgeRequest(const char* data, size_t length, bool openSetup)
{
	Request request;
	const size_t head = HeadLength(data, length);
	if(!head)
		return GUARD_INCOMPLETE;
	if(!ReadHead(data, head, &request))
		return GUARD_REFUSE;
	// Only browsers send it, and always with a POST and with a script's request to another website
	if(request.origin.text && !IsFromHost(request.origin, request.host, false))
		return GUARD_REFUSE;
	const bool isBrowser = Contains(request.agent, "Mozilla/") || request.origin.text || request.referer.text;
	if(!isBrowser || openSetup)
		return GUARD_ALLOW;
	if(!request.target.text || !IsLocal(request.host))
		return GUARD_REFUSE;
	// A link or an image on a https page comes without a Referer, so none of them does not mean "typed in"
	return IsHarmless(&request) || request.origin.text || IsFromHost(request.referer, request.host, true) ? GUARD_ALLOW : GUARD_REFUSE;
}

size_t LSW3_PathOf(const char* data, size_t length, const char** path)
{
	const char* start = length ? (const char*)memchr(data, ' ', length) : NULL;
	size_t count = 0;
	if(!start || ++start == data + length || *start != '/')
		return 0;
	while(start + count < data + length && start[count] > ' ' && start[count] < 0x7F && start[count] != '?')
		count++;
	*path = start;
	return count;
}
