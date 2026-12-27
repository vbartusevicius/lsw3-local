#pragma once

// What the network server needs from its surroundings, so that the tests run the same server as the logger.

#include "inverter/monitor.h"

#if defined(__linux__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <lwip/inet.h>
#include <lwip/sockets.h>
#endif

namespace inverter {

class ServerPort
{
public:
	virtual Millis now() const = 0;
	virtual void pause(Millis time) = 0;
	virtual bool networkUp() const = 0;
	// Exclusive use of the monitor. False when it is not free in time.
	virtual Monitor* lockMonitor() = 0;
	virtual void unlockMonitor() = 0;

protected:
	~ServerPort() = default;
};

inline void makeNonBlocking(int socket)
{
#if defined(__linux__) || defined(__APPLE__)
	fcntl(socket, F_SETFL, O_NONBLOCK);
#else
	int on = 1;
	lwip_ioctl(socket, FIONBIO, &on);
#endif
}

}
