#include "line_test.h"

namespace inverter {

void LineTest::begin(BaudRate baud, const Request* request, Millis newDuration, Millis now)
{
	used = 0;
	firstAt = lastAt = 0;
	duration = newDuration;
	startedAt = now;
	active = true;
	port.open(baud);
	port.discardInput();
	if(!request)
		return;
	uint8_t frame[ReadRequestLength];
	buildReadRequest(*request, frame);
	port.transmit(frame, sizeof(frame));
}

void LineTest::tick(Millis now)
{
	if(!active)
		return;
	const size_t arrived = port.received(data + used, Capacity - used);
	if(arrived)
	{
		port.discardInput();
		if(!used)
			firstAt = now - startedAt;
		lastAt = now - startedAt;
		used += arrived;
	}
	if(now - startedAt >= duration || used == Capacity)
		active = false;
}

}
