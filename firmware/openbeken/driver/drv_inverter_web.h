#ifndef DRV_INVERTER_WEB_H
#define DRV_INVERTER_WEB_H

// The web page at /solar, and the data it reads
void InverterWeb_Init(void);
// Whether a posted form comes from the logger's own pages. Include httpserver/new_http.h first.
bool InverterWeb_IsOwnForm(const http_request_t* request);

#endif
