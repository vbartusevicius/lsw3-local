#ifndef DRV_INVERTER_MESSAGES_H
#define DRV_INVERTER_MESSAGES_H

// The messages with the inverter, recorded on the second flash chip while the owner wants that. It only listens.

#include <stddef.h>

namespace inverter { class Text; class FlashChip; class Recorder; struct Surroundings; }

// Under the driver mutex, after the recorder had its turn. It has to be working: it says what is on the chip
void InverterMessages_OnEverySecond(inverter::FlashChip& chip, const inverter::Recorder& recorder, const inverter::Surroundings& around);

// "record" forgets the old ones, "stop" keeps them, "delete". Takes the driver mutex itself. False when it is not possible now.
bool InverterMessages_Do(const char* what);

// The rest with the driver mutex.

// "off", "recording", "busy", "failed" or "no_chip"
const char* InverterMessages_State(void);
bool InverterMessages_IsEmpty(void);

// Where to read on. A page keeps it as text
struct MessagePosition
{
	unsigned long sequence;
	unsigned offset, inside;	// of the record in its sector, and of the message in the record
};
// "tail" for the newest ones, "" for the oldest that is kept
bool InverterMessages_Find(const char* ring, const char* from, MessagePosition& position);
// Writes as many as fit, with commas, and moves on. False when there are no more now
bool InverterMessages_Write(const char* ring, MessagePosition& position, const char*& separator, inverter::Text& out);

#endif
