#include "inverter_server.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint8_t IllegalFunction = 1, NoAnswer = 0x0B;
constexpr uint8_t AnyUnit = 0, NoUnit = 255;	// clients use these when there is only one device

void closeSocket(int& socket)
{
	if(socket >= 0)
		close(socket);
	socket = -1;
}

int openListener(uint16_t number)
{
	int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if(listener < 0)
		return -1;
	const int reuse = 1;
	setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
	struct sockaddr_in address;
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_port = htons(number);
	address.sin_addr.s_addr = htonl(INADDR_ANY);
	if(bind(listener, reinterpret_cast<struct sockaddr*>(&address), sizeof(address)) < 0 || listen(listener, 2) < 0)
		closeSocket(listener);
	else
		makeNonBlocking(listener);
	return listener;
}

}

InverterServer::InverterServer(ServerPort& port, const Settings& settings) : port(port), settings(settings), gateway(0)
{
}

void InverterServer::drop(Client& client)
{
	closeSocket(client.socket);
	client.used = 0;
}

void InverterServer::closeAll()
{
	for(int& listener : listeners)
		closeSocket(listener);
	for(Client& client : clients)
		drop(client);
	clientsNow = 0;
}

bool InverterServer::openListeners()
{
	const uint16_t numbers[ListenerCount] = { settings.firstPort, settings.secondPort };
	bool all = true;
	for(int i = 0; i < ListenerCount; i++)
	{
		if(listeners[i] < 0)
			listeners[i] = openListener(numbers[i]);
		all = all && listeners[i] >= 0;
	}
	return all;
}

void InverterServer::serve()
{
	if(!enabled || !port.networkUp() || !openListeners())
	{
		closeAll();
		port.pause(DownPause);
		return;
	}
	fd_set readable;
	FD_ZERO(&readable);
	int highest = 0;
	const auto watch = [&](int socket)
	{
		if(socket < 0)
			return;
		FD_SET(socket, &readable);
		highest = socket > highest ? socket : highest;
	};
	for(const int listener : listeners)
		watch(listener);
	for(const Client& client : clients)
		watch(client.socket);
	struct timeval limit;
	limit.tv_sec = 0;
	limit.tv_usec = SelectMicroseconds;
	const int ready = select(highest + 1, &readable, nullptr, nullptr, &limit);
	if(ready < 0)
	{
		closeAll();
		port.pause(DownPause);
		return;
	}
	unsigned count = 0;
	for(Client& client : clients)
	{
		if(client.socket >= 0 && ready && FD_ISSET(client.socket, &readable))
			receiveFrom(client);
		else if(client.socket >= 0 && port.now() - client.lastSeen > settings.idleLimit)
			drop(client);
		count += client.socket >= 0;
	}
	clientsNow = count;
	// Last, because a new client can take over the socket number of one that just left
	for(const int listener : listeners)
		if(ready && FD_ISSET(listener, &readable))
			acceptFrom(listener);
}

// A free seat, or that of the client idle longest
InverterServer::Client& InverterServer::seatFor(Millis now)
{
	Client* best = &clients[0];
	for(Client& client : clients)
	{
		if(client.socket < 0)
			return client;
		if(now - client.lastSeen > now - best->lastSeen)
			best = &client;
	}
	return *best;
}

void InverterServer::acceptFrom(int listener)
{
	const int socket = accept(listener, nullptr, nullptr);
	if(socket < 0)
		return;
	makeNonBlocking(socket);
	Client& client = seatFor(port.now());
	drop(client);
	client.socket = socket;
	client.lastSeen = port.now();
}

void InverterServer::receiveFrom(Client& client)
{
	const int got = static_cast<int>(recv(client.socket, client.buffer + client.used, sizeof(client.buffer) - client.used, 0));
	if(got <= 0)
	{
		drop(client);
		return;
	}
	client.used += static_cast<size_t>(got);
	while(client.used)
	{
		NetRequest request = {};
		const ParseResult result = gateway.parseRequest(client.buffer, client.used, request);
		if(result.status == ParseStatus::NeedMore)
			break;
		if(result.status == ParseStatus::Bad || !answer(client, request))
		{
			drop(client);
			return;
		}
		client.used -= result.consumed;
		memmove(client.buffer, client.buffer + result.consumed, client.used);
	}
	client.lastSeen = port.now();
}

// False when the client does not take the answer. Waiting for it would keep the others waiting.
bool InverterServer::answer(Client& client, const NetRequest& request)
{
	uint8_t out[Gateway::MaxAnswer];
	size_t length;
	uint8_t refusal = 0;
	uint16_t values[RegisterRange::MaxCount];
	const GuestState result = request.reject ? GuestState::Refused : ask(request, values, refusal);
	if(result == GuestState::Answered)
	{
		length = gateway.writeAnswer(request, values, out, sizeof(out));
		reads++;
	}
	else if(result == GuestState::Refused)
		length = gateway.writeException(request, request.reject ? request.reject : refusal ? refusal : IllegalFunction, out, sizeof(out));
	else
		length = gateway.writeException(request, NoAnswer, out, sizeof(out));
	return length && send(client.socket, out, length, 0) == static_cast<int>(length);
}

GuestState InverterServer::ask(const NetRequest& request, uint16_t* values, uint8_t& refusal)
{
	Monitor* monitor = port.lockMonitor();
	if(!monitor)
		return GuestState::Failed;
	const bool own = request.unit.value == AnyUnit || request.unit.value == NoUnit;
	const UnitAddress unit = own && monitor->profile() ? monitor->profile()->unit() : request.unit;
	const bool seated = monitor->seatGuest({ unit,
		{ static_cast<FunctionCode>(request.function), request.start, static_cast<uint8_t>(request.count) } });
	port.unlockMonitor();
	if(!seated)
		return GuestState::Failed;
	for(const Millis since = port.now();;)
	{
		port.pause(AnswerPause);
		monitor = port.lockMonitor();
		if(!monitor)
			continue;	// the seat is ours and has to be freed
		const GuestState state = monitor->guest();
		const bool finished = state != GuestState::Waiting || port.now() - since > AnswerLimit;
		if(state == GuestState::Answered)
			memcpy(values, monitor->guestValues(), sizeof(uint16_t) * request.count);
		refusal = monitor->guestRefusal();
		if(finished)
			monitor->dismissGuest();
		port.unlockMonitor();
		if(finished)
			return state;
	}
}

}
