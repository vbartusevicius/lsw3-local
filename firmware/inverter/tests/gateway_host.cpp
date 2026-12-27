// Runs the logger's own network server on this computer, with a simulated inverter behind it.
// For tests/test_gateway_host.py and tools/check_solarman.py.
#include "inverter_server.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace inverter;

// A simulated inverter that answers function 3/4 and refuses everything else.
class SimInverter : public SerialPort
{
public:
	std::map<std::pair<int, int>, uint16_t> registers;
	std::atomic<bool> on{ true };
	size_t longest = 125;
	std::vector<uint8_t> functionCodes, units;	// of every request the inverter saw

	void set(uint16_t address, uint16_t value, int function = 3)
	{
		registers[{ function, address }] = value;
	}

	void open(BaudRate) override {}
	void discardInput() override { line.clear(); }
	size_t received(uint8_t* data, size_t capacity) override
	{
		size_t n = line.size() < capacity ? line.size() : capacity;
		if(n) memcpy(data, line.data(), n);
		return n;
	}
	void transmit(const uint8_t* data, size_t length) override
	{
		(void)length;
		functionCodes.push_back(data[1]);
		units.push_back(data[0]);
		if(!on)
			return;
		if(data[1] != 3 && data[1] != 4)
		{
			line = { data[0], static_cast<uint8_t>(data[1] | 0x80), 1 };
			appendCrc(line);
			return;
		}
		const uint16_t start = static_cast<uint16_t>(data[2] << 8 | data[3]);
		const uint8_t count = data[5];
		if(count > longest)
		{
			line = { data[0], static_cast<uint8_t>(data[1] | 0x80), 2 };
			appendCrc(line);
			return;
		}
		line = { data[0], data[1], static_cast<uint8_t>(2 * count) };
		for(int i = 0; i < count; i++)
		{
			const auto it = registers.find({ data[1], static_cast<uint16_t>(start + i) });
			const uint16_t value = it == registers.end() ? 0 : it->second;
			line.push_back(static_cast<uint8_t>(value >> 8));
			line.push_back(static_cast<uint8_t>(value));
		}
		appendCrc(line);
	}

	// Print the function codes of all serial requests, and counts, at exit.
	void printSummary() const
	{
		std::map<int, int> counts;
		for(uint8_t fn : functionCodes)
			counts[fn]++;
		printf("serial_requests %zu\n", functionCodes.size());
		for(const auto& kv : counts)
			printf("fn %d: %d\n", kv.first, kv.second);
		for(uint8_t unit : units)
			if(unit != 1)
			{
				printf("unit %d\n", unit);
				break;
			}
	}

private:
	std::vector<uint8_t> line;

	static void appendCrc(std::vector<uint8_t>& frame)
	{
		const uint16_t crc = modbusCrc(frame.data(), frame.size());
		frame.push_back(static_cast<uint8_t>(crc));
		frame.push_back(static_cast<uint8_t>(crc >> 8));
	}
};

static std::mutex monitorMutex;

static Millis millisNow()
{
	return static_cast<Millis>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

class HostPort final : public ServerPort
{
public:
	explicit HostPort(Monitor& monitor) : monitor(monitor) {}

	Millis now() const override { return millisNow(); }
	void pause(Millis time) override { std::this_thread::sleep_for(std::chrono::milliseconds(time)); }
	bool networkUp() const override { return network; }
	Monitor* lockMonitor() override { monitorMutex.lock(); return &monitor; }
	void unlockMonitor() override { monitorMutex.unlock(); }

	std::atomic<bool> network{ true };

private:
	Monitor& monitor;
};

int main(int argc, char** argv)
{
	if(argc < 3)
		return 1;
	signal(SIGPIPE, SIG_IGN);
	SimInverter g_inverter;
	// Set up the simulated inverter with the Sofar fingerprint and some registers.
	g_inverter.set(0x0404, 2, 3);
	g_inverter.set(0x0418, 25, 3);
	g_inverter.set(0x042B, 5000, 3);
	g_inverter.set(0x0445, 'S' << 8 | 'P', 3);
	g_inverter.set(0x0446, '1' << 8 | 'T', 3);
	g_inverter.set(0x0447, 'E' << 8 | 'S', 3);
	g_inverter.set(0x0448, 'T' << 8 | 'F', 3);
	g_inverter.set(0x0449, 'A' << 8 | 'K', 3);
	g_inverter.set(0x044A, 'E' << 8 | '0', 3);
	g_inverter.set(0x044B, '0' << 8 | '1', 3);
	g_inverter.set(0x0484, 5001, 3);
	g_inverter.set(0x0485, 0xFF9C, 3);
	g_inverter.set(0x0488, 0xFFF6, 3);
	g_inverter.set(0x04AF, 42, 3);
	g_inverter.set(0x0584, 4000, 3);
	g_inverter.set(0x0585, 250, 3);
	g_inverter.set(0x0586, 100, 3);
	g_inverter.set(0x0587, 3000, 3);
	g_inverter.set(0x0588, 100, 3);
	g_inverter.set(0x0589, 30, 3);
	g_inverter.set(0x0604, 5120, 3);
	g_inverter.set(0x0605, 0xFF38, 3);
	g_inverter.set(0x0606, 0xFF9C, 3);
	g_inverter.set(0x0607, 0xFFFB, 3);
	g_inverter.set(0x0608, 55, 3);
	g_inverter.set(0x0609, 99, 3);
	g_inverter.set(0x060A, 12, 3);
	g_inverter.set(0x0684, 0, 3);
	g_inverter.set(0x0685, 1234, 3);
	g_inverter.set(0x0686, 1, 3);
	g_inverter.set(0x1110, 3, 3);
	for(int i = 0; i < 125; i++)
		g_inverter.set(static_cast<uint16_t>(0x1000 + i), static_cast<uint16_t>(0x1000 + i), 3);
	g_inverter.set(0x0001, 0x1234, 3);
	g_inverter.set(0x0002, 0x5678, 3);

	Monitor monitor(g_inverter, detectableProfiles());
	HostPort port(monitor);
	InverterServer server(port, { static_cast<uint16_t>(atoi(argv[1])), static_cast<uint16_t>(atoi(argv[2])), 2000 });
	server.setOwnSerial(0x80000001);
	std::atomic<bool> running{ true };
	monitor.start(millisNow());	// before the threads, which share it
	std::thread ticks([&]
	{
		while(running)
		{
			{
				std::lock_guard<std::mutex> lock(monitorMutex);
				monitor.tick(millisNow());
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
	});
	std::thread serving([&]
	{
		while(running)
			server.serve();
		server.closeAll();
	});
	const auto isOnline = [&]
	{
		std::lock_guard<std::mutex> lock(monitorMutex);
		return monitor.link() == Link::Online;
	};
	for(int i = 0; i < 400 && !isOnline(); i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	puts(isOnline() ? "ready" : "not ready");
	fflush(stdout);
	// Commands from the test, one word per line. Each is answered with "ok".
	char line[32];
	while(fgets(line, sizeof(line), stdin))
	{
		const std::string command(line, strcspn(line, "\n"));
		if(command == "quit")
			break;
		if(command == "network-off" || command == "network-on")
			port.network = command == "network-on";
		else if(command == "server-off" || command == "server-on")
			server.enable(command == "server-on");
		else if(command == "inverter-off" || command == "inverter-on")
		{
			g_inverter.on = command == "inverter-on";
			for(int i = 0; i < 1200 && isOnline() != g_inverter.on; i++)
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		puts("ok");
		fflush(stdout);
	}
	running = false;
	ticks.join();
	serving.join();
	g_inverter.printSummary();
	return 0;
}
