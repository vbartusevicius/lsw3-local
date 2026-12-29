#pragma once

#include <atomic>

#include "inverter_server_port.h"
#include "inverter/gateway/gateway.h"

namespace inverter {

// Modbus TCP and Solarman's protocol for a few network clients. What they may do is up to the monitor's guest access.
// Everything runs in the caller's thread.
class InverterServer
{
public:
	struct Settings
	{
		uint16_t firstPort;		// both ports speak both protocols
		uint16_t secondPort;
		Millis idleLimit;
	};

	InverterServer(ServerPort& port, const Settings& settings);

	void setOwnSerial(uint32_t serial) { gateway = Gateway(serial); }
	void enable(bool on) { enabled = on; }
	// One round: waits a moment for clients and serves them. Call it forever.
	void serve();
	void closeAll();

	unsigned clientCount() const { return clientsNow; }
	unsigned readCount() const { return reads; }

private:
	static constexpr int MaxClients = 3, ListenerCount = 2;
	static constexpr Millis AnswerLimit = 3000, AnswerPause = 10, DownPause = 500;
	static constexpr long SelectMicroseconds = 100000;

	struct Client
	{
		int socket = -1;
		IpAddress address = 0;
		Millis lastSeen = 0;
		size_t used = 0;
		uint8_t buffer[Gateway::MaxRequest];
	};

	struct Reply
	{
		uint8_t exception;	// 0 = answered
		size_t length;
		uint8_t pdu[LongestPdu];
	};

	bool openListeners();
	void acceptFrom(int listener);
	Client& seatFor(Millis now);
	void receiveFrom(Client& client);
	bool answer(Client& client, const NetRequest& request);
	Reply ask(const NetRequest& request, IpAddress from);
	static void drop(Client& client);

	ServerPort& port;
	const Settings settings;
	Gateway gateway;
	std::atomic<bool> enabled{ true };
	int listeners[ListenerCount] = { -1, -1 };
	Client clients[MaxClients];
	std::atomic<unsigned> clientsNow{ 0 };
	std::atomic<unsigned> reads{ 0 };
};

}
