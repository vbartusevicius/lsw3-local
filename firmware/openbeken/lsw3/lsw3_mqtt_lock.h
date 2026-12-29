#ifndef LSW3_MQTT_LOCK_H
#define LSW3_MQTT_LOCK_H

// board.mk puts this in front of OpenBeken's new_mqtt.c. That file calls lwIP from the main thread and takes lwIP's lock for it,
// but on this chip it does not include the header that defines the lock, and then leaves it out without a word. The network
// thread changed the same lists meanwhile, and the logger crashed about every half hour.

#include "src/new_common.h"
#include "lwip/tcpip.h"
#include "lwip/dns.h"

#if !LWIP_TCPIP_CORE_LOCKING
#error "lwIP is built without its lock"
#endif

// The network thread holds lwIP's lock when it hands over a message, and then takes OpenBeken's. The main thread has to take
// them in the same order: otherwise each waits for the other, until OpenBeken gives up and the message is lost.
// The same thread may take either of them more than once. build.sh looks for this function in the finished firmware.
__attribute__((noinline)) static bool LSW3_TakeBoth(SemaphoreHandle_t mutex, uint32_t time)
{
	LOCK_TCPIP_CORE();
	if(xSemaphoreTake(mutex, time))
		return true;
	UNLOCK_TCPIP_CORE();
	return false;
}

static inline void LSW3_GiveBoth(SemaphoreHandle_t mutex)
{
	xSemaphoreGive(mutex);
	UNLOCK_TCPIP_CORE();
}

#undef xSemaphoreTake
#undef xSemaphoreGive
#define xSemaphoreTake LSW3_TakeBoth
#define xSemaphoreGive LSW3_GiveBoth

// Looking up the broker's name needs the lock too, and OpenBeken does not take it on any chip
static inline err_t LSW3_Resolve(const char* name, ip_addr_t* address, dns_found_callback found, void* context, u8_t type)
{
	LOCK_TCPIP_CORE();
	const err_t result = dns_gethostbyname_addrtype(name, address, found, context, type);
	UNLOCK_TCPIP_CORE();
	return result;
}

#define dns_gethostbyname_addrtype LSW3_Resolve

#endif
