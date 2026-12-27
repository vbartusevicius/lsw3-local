#ifndef LSW3_GUARD_H
#define LSW3_GUARD_H

#include <stdbool.h>
#include <stddef.h>

typedef enum
{
	GUARD_ALLOW,
	GUARD_INCOMPLETE,	// the end of the headers has not arrived yet
	GUARD_REFUSE,
} GuardVerdict;

// Decides from the raw request whether a web page of somebody else could have made it. A browser cannot hide itself, and a
// page cannot lie about where it comes from. Everything that is not a browser is allowed.
// openSetup: the logger runs its own open network, where phones ask for all kinds of addresses to find a login page.
GuardVerdict LSW3_JudgeRequest(const char* data, size_t length, bool openSetup);

// The path of the request without its query, which may hold passwords. Returns its length, 0 when there is none.
size_t LSW3_PathOf(const char* data, size_t length, const char** path);

#endif
