#ifndef DRV_INVERTER_WEB_H
#define DRV_INVERTER_WEB_H

// The web page at /solar, and the data it reads
void InverterWeb_Init(void);

#ifdef __cplusplus
#include "inverter/logger_facts.h"
inverter::LoggerFacts InverterWeb_LoggerFacts(void);
#endif

#endif
