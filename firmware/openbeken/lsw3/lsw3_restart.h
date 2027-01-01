#ifndef LSW3_RESTART_H
#define LSW3_RESTART_H

#include <stddef.h>
#include <stdint.h>

// Why the logger started again. Kept in a part of the memory that neither the bootloader nor our start clears.
typedef enum
{
	RESTART_NOTHING,	// still running, or it ended without a trace
	RESTART_ASKED,		// from the web page, a command, or after an update
	RESTART_BUTTON,
	RESTART_NETWORK,	// the logger's own network did not start
	RESTART_CRASH,		// the processor reported a fault
	RESTART_HALTED,		// the operating system or a library gave up
	RESTART_STUCK,		// the main program stood still until the watchdog came
	RESTART_POWER,		// nothing was kept: the power was off, this is another firmware, or the button was held for 5 s
} RestartCause;

#define RESTART_TRACE	12
#define RESTART_LINE	440		// the longest line, with its end
#define RESTART_LOG		2048	// all lines together

typedef struct
{
	uint32_t magic;
	uint32_t cause;
	uint32_t seconds, time, freeMemory;	// at the last round of the main program. No time is 0.
	uint32_t at, from;					// where in the program, and what called it
	uint32_t thread;					// the first function of the thread that was running
	uint32_t code[3];					// of a crash CFSR, HFSR and BFAR; otherwise the message and two of its values
	uint32_t check;
	uint32_t trace[RESTART_TRACE];		// the return addresses found on the stack, 0 = no more
	// Written with every tick of the system, a thousandth of a second. Like all after check not checked: where the program was last
	uint32_t late;						// ticks since the last round of the main program
	uint32_t lastAt, lastFrom, lastThread;
} RestartRecord;

void LSW3_Restart_Seal(RestartRecord* record);
// The cause, also of a record that is damaged or was never written
RestartCause LSW3_Restart_Cause(const RestartRecord* record);
// A word for programs, such as the web page
const char* LSW3_Restart_Name(RestartCause cause);
// One line, with its line feed. Returns the length.
size_t LSW3_Restart_Line(const RestartRecord* record, const char* version, char* line, size_t size);
// Puts the line behind the older ones, and forgets the oldest that do not fit any more. log has RESTART_LOG bytes.
void LSW3_Restart_Append(char* log, const char* line);

#endif
