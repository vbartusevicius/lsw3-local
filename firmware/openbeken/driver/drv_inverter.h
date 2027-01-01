#ifndef DRV_INVERTER_H
#define DRV_INVERTER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
	INVERTER_LINK_OFF,		// the driver is not running
	INVERTER_LINK_SILENT,
	INVERTER_LINK_UNKNOWN,	// something answers, but it is not a supported inverter
	INVERTER_LINK_ONLINE
} InverterLink;

InverterLink Inverter_GetLink(void);
bool Inverter_HasFault(void);
// Since the start
unsigned int Inverter_AnswerCount(void);
// True only while this driver is sending one of its own read requests
bool Inverter_IsSending(void);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
namespace inverter { class Monitor; class History; }
// Take the driver mutex before using these
inverter::Monitor& Inverter_Monitor();
inverter::History& Inverter_History();
// An id from the list of models, or "auto"
bool Inverter_Choose(const char* id);
// How often the power values are read, in seconds: one of inverter/reading_pace.h
bool Inverter_SetPace(const char* seconds);
#endif

#endif
