// Runs the guard of the logger's web pages: its rules, and the wrapped entrance of OpenBeken's web server.
extern "C" {
#include "src/new_common.h"
#include "src/httpserver/new_http.h"
#include "lsw3_guard.h"
int __wrap_HTTP_ProcessPacket(http_request_t* request);
}

#include <memory>
#include <random>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

// In memory of exactly this size, so that the sanitizer sees every read past the end
static GuardVerdict judge(const std::string& request, bool openSetup = false)
{
	const std::unique_ptr<char[]> data(new char[request.size()]);
	memcpy(data.get(), request.data(), request.size());
	return LSW3_JudgeRequest(data.get(), request.size(), openSetup);
}

static const std::string Browser = "User-Agent: Mozilla/5.0 (X11; Linux x86_64)\r\n", Host = "Host: 192.168.1.2\r\n";
static const std::string OwnOrigin = "Origin: http://192.168.1.2\r\n", OwnReferer = "Referer: http://192.168.1.2/index\r\n";

static std::string ask(const std::string& line, const std::string& headers) { return line + " HTTP/1.1\r\n" + headers + "\r\n"; }

static void expect(int line, const std::string& request, bool allowed, bool openSetup = false)
{
	const GuardVerdict verdict = judge(request, openSetup);
	if(verdict == (allowed ? GUARD_ALLOW : GUARD_REFUSE))
		return;
	failures++;
	printf("FAIL %s:%d verdict %d for %s\n", __FILE__, line, verdict, request.c_str());
}
#define ALLOWED(...) expect(__LINE__, ask(__VA_ARGS__), true)
#define REFUSED(...) expect(__LINE__, ask(__VA_ARGS__), false)

static const char* const Changes[] = { "GET /cmd_tool?cmd=reboot", "GET /cm?cmnd=reboot", "POST /api/cmnd", "POST /api/ota", "POST /api/reboot",
	"POST /api/lfs/battery.cfg", "GET /api/del/battery.cfg", "GET /api/run/x", "GET /index?restart=1", "GET /cfg_wifi_set", "GET /cfg_mqtt_set",
	"GET /cfg_wifi_set?open=1", "GET /cfg_name?name=x", "GET /cfg_pins?r1=1", "GET /ha_discovery?prefix=x", "GET /ha_discovery", "GET /ota_exec?host=x",
	"GET /pmntp?EPOCH=1", "GET /startup_command?data=x&startup_cmd=1", "POST /solar/control?key=control&value=on", "POST /inverter_all?use=auto",
	"GET /inverter_test?time=600000", "GET /lograw", "PUT /index", "GET /unknown" };

static void otherWebsites()
{
	for(const char* line : Changes)
	{
		REFUSED(line, Host + Browser);	// an image or a link on a https page
		REFUSED(line, Host + Browser + "Referer: https://evil.example/\r\n");
		REFUSED(line, Host + Browser + "Referer: http://evil.example/http://192.168.1.2/\r\n");
		REFUSED(line, Host + Browser + "Origin: http://evil.example\r\n");
		REFUSED(line, Host + Browser + "Origin: null\r\n");
		REFUSED(line, Host + "Origin: http://evil.example\r\n");	// whatever it calls itself
		REFUSED(line, Host + "Referer: http://evil.example/\r\n");
		REFUSED(line, Host + Browser + OwnReferer + "Origin: http://evil.example\r\n");
		ALLOWED(line, Host + Browser + OwnOrigin);
		ALLOWED(line, Host + Browser + OwnReferer);
		ALLOWED(line, Host + Browser + OwnReferer + OwnOrigin);
		ALLOWED(line, Host);			// a program
		ALLOWED(line, Host + "User-Agent: curl/8.7.1\r\nAccept: */*\r\n");
		ALLOWED(line, Host + "User-Agent: HomeAssistant/2026.12 aiohttp/3.11 Python/3.13\r\n");
	}
	for(const char* origin : { "", "http://", "http://192.168.1.2/", "https://192.168.1.2", "http://192.168.1.2:80", "http://192.168.1.20", "http://192.168.1.",
		"http://192.168.1.2.evil.example", "http://evil.example/http://192.168.1.2", "http://192.168.1.2 http://192.168.1.2", "192.168.1.2" })
		for(const char* line : { "GET /", "POST /", "OPTIONS /api/ota", "GET /solar.json" })
			REFUSED(line, Host + Browser + "Origin: " + origin + "\r\n");
	for(const char* referer : { "", "http://192.168.1.2", "https://192.168.1.2/", "http://192.168.1.2@evil.example/", "http://192.168.1.2:81/", "http://192.168.1.20/",
		"http://192.168.1.2.evil.example/", "about:blank" })
		REFUSED("GET /cm?cmnd=x", Host + Browser + "Referer: " + referer + "\r\n");
	REFUSED("OPTIONS /api/cmnd", Host + Browser + "Origin: http://evil.example\r\nAccess-Control-Request-Headers: user-agent\r\n");
	REFUSED("POST /api/cmnd", Browser + OwnOrigin);					// no Host at all
	REFUSED("POST /api/cmnd", "Host:\r\n" + Browser + "Origin: http://\r\n");
}

static void openedFromAnywhere()
{
	for(const char* page : { "/", "/index", "/about", "/ota", "/logs", "/app", "/api/info", "/favicon.ico", "/spiflash", "/solar", "/solar.json",
		"/solar/history.json", "/solar/details.json", "/solar/sections.json", "/solar/models.json", "/solar/control.json", "/solar/restarts", "/inverter", "/inverter_all", "/cfg", "/cfg_wifi",
		"/cfg_mqtt", "/cfg_generic", "/cfg_startup", "/cfg_name", "/cfg_ip", "/cfg_ping", "/cmd_tool", "/cfg_pins", "/cfg_mac", "/cfg_webapp", "/ha_cfg",
		"/startup_command" })
	{
		const std::string address = page;
		ALLOWED("GET " + address, Host + Browser);
		ALLOWED("GET " + address, Host + Browser + "Referer: http://homeassistant.local:8123/\r\n");
		REFUSED("GET " + address, Host + Browser + "Origin: http://homeassistant.local:8123\r\n");	// a script that wants to read it
		for(const std::string& other : { "GET " + address + "?", "GET " + address + "?a=1", "GET " + address + "x", "GET " + address + "#", "POST " + address,
			"GET /" + address, "get " + address, "HEAD " + address, "PUT " + address })
			REFUSED(other, Host + Browser);
	}
	REFUSED("GET /./cfg", Host + Browser);
	REFUSED("GET http://192.168.1.2/", Host + Browser);
}

static void namesOfTheLogger()
{
	const auto both = [](const std::string& host, bool allowed)
	{
		expect(__LINE__, ask("GET /", "Host: " + host + "\r\n" + Browser), allowed);
		expect(__LINE__, ask("POST /api/cmnd", "Host: " + host + "\r\n" + Browser + "Origin: http://" + host + "\r\n"), allowed);
		expect(__LINE__, ask("GET /cm?cmnd=x", "Host: " + host + "\r\n" + Browser + "Referer: http://" + host + "/index\r\n"), allowed);
		expect(__LINE__, ask("GET /cm?cmnd=x", "Host: " + host + "\r\n"), true);	// a program may call it what it wants
	};
	for(const char* host : { "192.168.1.2", "192.168.1.2:80", "10.0.0.1:8080", "0.0.0.0", "255.255.255.255", "logger", "LOGGER", "OpenRDA5981_1234ABCD", "logger:81",
		"logger.local", "Logger.LAN", "a.b.home", "logger.home.arpa", "logger.internal", "logger.localdomain", "logger.lan:8080" })
		both(host, true);
	for(const char* host : { "evil.example", "evil.example:80", "192.168.1.2.evil.example", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.", "1.2.3.4.", "1..2.3", ".1.2.3",
		"evil.locals", "evillan", "x.lan.evil.example", "logger.local.", ".lan", ".home.arpa", "home.arpa", "logger.lan:80:80", "logger.lan:", "logger.lan:x", ":80",
		"[fe80::1]", "logger lan", "a/b.lan", "a@b.lan", "logger.fritz.box" })
		if(strcmp(host, "evillan"))
			both(host, false);
	both("evillan", true);	// no dot, so it is no website
}

static void openSetupNetwork()
{
	const std::string captive = "Host: captive.apple.com\r\n" + Browser;
	expect(__LINE__, ask("GET /hotspot-detect.html", captive), true, true);
	expect(__LINE__, ask("GET /hotspot-detect.html", captive), false, false);
	expect(__LINE__, ask("GET /cfg_wifi_set?ssid=x", Host + Browser), true, true);
	expect(__LINE__, ask("GET /cfg_wifi_set?ssid=x", Host + Browser + "Origin: http://evil.example\r\n"), false, true);
	expect(__LINE__, ask("GET /cfg_wifi_set?ssid=x", Host + Browser + "Origin: null\r\n"), false, true);
	CHECK(judge("GET / HTTP/1.1\r\n", true) == GUARD_INCOMPLETE);
}

static void howHeadersAreWritten()
{
	const std::string line = "GET /cm?cmnd=x", foreign = "http://evil.example\r\n";
	for(const char* name : { "Origin:", "origin:", "ORIGIN:", "oRiGiN: ", "Origin: \t ", "Origin:\t" })
	{
		REFUSED(line, Host + name + foreign);
		ALLOWED(line, "hOST:192.168.1.2  \r\n" + Browser + name + "http://192.168.1.2 \t\r\n");
	}
	REFUSED(line, "HOST: 192.168.1.2\r\nuser-agent: Mozilla/5.0\r\n");
	ALLOWED(line, "HOST: 192.168.1.2\r\nuser-agent: Mozilla/5.0\r\nreferer: HTTP://192.168.1.2/\r\n");
	ALLOWED(line, "Host: Logger.lan\r\n" + Browser + "Origin: http://logger.lan\r\n");
	ALLOWED(line, Host + "X-Origin: http://evil.example\r\nOrigins: x\r\nMy: Origin: http://evil.example\r\n");
	// Twice, in any way
	for(const std::string& twice : { OwnOrigin + OwnOrigin, OwnOrigin + "origin: " + foreign, "Origin: " + foreign + OwnOrigin, OwnReferer + OwnReferer, Host,
		std::string("Host: evil.example\r\n"), Browser, std::string("User-Agent: curl\r\n") })
		REFUSED(line, Host + Browser + OwnOrigin + twice);
	// What OpenBeken could read in another way
	for(const std::string& odd : { std::string("Origin : " + foreign), std::string("Origin\t: " + foreign), std::string(" Origin: " + foreign), std::string("\tfolded\r\n"),
		std::string("no colon\r\n"), std::string(": empty\r\n"), std::string("A: b\nOrigin: " + foreign), std::string("A: b\rOrigin: " + foreign),
		std::string("A: b\0c\r\n", 8), std::string("A: \x1b[0m\r\n"), std::string("A: \x7f\r\n") })
	{
		REFUSED(line, Host + odd);
		REFUSED(line, Host + Browser + OwnOrigin + odd);
	}
	ALLOWED(line, Host + Browser + OwnOrigin + "A: caf\xc3\xa9\r\n");
	// The body is no header
	const std::string body = "Origin: http://evil.example\r\nHost: x\r\n\r\n";
	CHECK(judge(ask("POST /api/cmnd", Host + Browser + OwnOrigin) + body) == GUARD_ALLOW);
	CHECK(judge(ask("POST /api/ota", Host + Browser) + OwnOrigin + "\r\n") == GUARD_REFUSE);
	CHECK(judge(ask("POST /api/ota", Host) + std::string("\0\xff\r\n\r\n\n", 7)) == GUARD_ALLOW);
	// A request line that is none
	for(const std::string& start : { std::string("GET"), std::string("GET /"), std::string("GET  / HTTP/1.1"), std::string(" GET / HTTP/1.1"), std::string("GET / FTP"), std::string() })
		CHECK(judge(start + "\r\n" + Host + Browser + OwnOrigin + "\r\n") == GUARD_REFUSE);
	CHECK(judge("GET / HTTP/1.0\r\n\r\n") == GUARD_ALLOW);
}

static void incompleteAndLong()
{
	const std::string whole = ask("GET /cm?cmnd=x", Host + Browser + OwnOrigin);
	for(size_t length = 0; length < whole.size(); length++)
		CHECK(judge(whole.substr(0, length)) == GUARD_INCOMPLETE);
	CHECK(judge(whole) == GUARD_ALLOW && LSW3_JudgeRequest("", 0, false) == GUARD_INCOMPLETE);
	const std::string longText(100000, 'a');
	CHECK(judge(longText) == GUARD_INCOMPLETE);
	ALLOWED("GET /cm?cmnd=" + longText, Host + Browser + OwnOrigin + "Cookie: " + longText + "\r\n");
	REFUSED("GET /cm?cmnd=" + longText, Host + "Cookie: " + longText + "\r\n" + Browser);
	REFUSED("GET /", "Host: " + longText + ".example\r\n" + Browser);
	std::string many;
	for(int i = 0; i < 500; i++)	// OpenBeken keeps 16 of them
		many += "Accept: x\r\n";
	REFUSED("GET /cm", Host + many + "Origin: http://evil.example\r\n");
	const std::string dots = "Host: " + std::string(5000, '1') + ".1.1.1\r\n";
	REFUSED("GET /", dots + Browser);
}

// Random changes to good requests. What still passes for a browser must have been from the logger itself or a harmless page.
static void randomRequests()
{
	std::mt19937 random(20270101);
	const auto below = [&](size_t limit) { return static_cast<size_t>(random() % limit); };
	const std::vector<std::string> pieces = { "\r\n", "\r", "\n", ":", " ", "/", "Origin: ", "Origin: null\r\n", "Host: evil.example\r\n", Browser, Host, OwnOrigin, OwnReferer,
		"Referer: http://evil.example/\r\n", "GET / HTTP/1.1\r\n", "?", std::string(1, '\0'), "\xff", "http://", "192.168.1.2", "\r\n\r\n", ".lan", "127.0.0.1:80" };
	size_t verdicts[3] = {};
	for(int round = 0; round < 200000; round++)
	{
		std::string request = ask(Changes[below(sizeof(Changes) / sizeof(Changes[0]))], (below(4) ? Host : "") + (below(4) ? Browser : "")
			+ (below(2) ? OwnOrigin : "") + (below(2) ? OwnReferer : ""));
		for(size_t change = below(5); change; change--)
		{
			const size_t at = below(request.size() + 1);
			switch(below(4))
			{
				case 0: request.insert(at, pieces[below(pieces.size())]); break;
				case 1: request.erase(at, below(12)); break;
				case 2: request.resize(at); break;
				default: if(at < request.size()) request[at] = static_cast<char>(random()); break;
			}
			if(request.empty())
				request = "G";
		}
		const GuardVerdict verdict = judge(request, below(10) == 0);
		verdicts[verdict]++;
		const char* path;
		const size_t length = LSW3_PathOf(request.data(), request.size(), &path);
		CHECK(length <= request.size());
	}
	CHECK(verdicts[GUARD_ALLOW] > 10000 && verdicts[GUARD_REFUSE] > 10000 && verdicts[GUARD_INCOMPLETE] > 1000);
	for(int round = 0; round < 50000; round++)
	{
		std::string noise(below(200), ' ');
		for(char& c : noise)
			c = static_cast<char>(random());
		CHECK(judge(noise) != GUARD_ALLOW);
		CHECK(judge(noise + "\r\n\r\n") != GUARD_INCOMPLETE);
	}
}

static void pathForTheLog()
{
	const auto pathOf = [](const std::string& request)
	{
		const char* path = "";
		const size_t length = LSW3_PathOf(request.data(), request.size(), &path);
		return std::string(path, length);
	};
	CHECK(pathOf("GET /cfg_wifi_set?ssid=a&pass=secret HTTP/1.1\r\n") == "/cfg_wifi_set" && pathOf("POST / HTTP/1.1") == "/" && pathOf("GET /a\x01secret") == "/a");
	CHECK(pathOf("").empty() && pathOf("GET").empty() && pathOf("GET ").empty() && pathOf("GET x").empty() && pathOf("GET ?pass=x").empty());
}

// ---- The entrance

static std::string arriving, answer;	// later parts are separated by '|'
static int processed, logged, waited, openSetup;
static std::string lastLog;

extern "C" {

unsigned int g_timeMs = 0xFFFFFFFF - 5000;
int Main_IsOpenAccessPointMode() { return openSetup; }
int __real_HTTP_ProcessPacket(http_request_t* request)
{
	processed++;
	CHECK(request->received[request->receivedLen] == 0);
	return 7;
}
int recv(int socket, void* data, size_t size, int flags)
{
	CHECK(socket == 5 && flags == 0x40 && size > 0);
	if(arriving.empty())
		return -1;
	if(arriving[0] == '!')	// closed
		return 0;
	if(arriving[0] == '|')
	{
		arriving.erase(0, 1);
		return -1;
	}
	const size_t end = arriving.find_first_of("|!"), length = end < size ? end : arriving.size() < size ? arriving.size() : size;
	memcpy(data, arriving.data(), length);
	arriving.erase(0, length);
	return static_cast<int>(length);
}
void rtos_delay_milliseconds(int time) { waited += time; }
int poststr(http_request_t*, const char* text) { answer += text ? text : ""; return 0; }
void addLogAdv(int, int, const char* format, int length, const char* path)
{
	logged++;
	char line[256];
	snprintf(line, sizeof(line), format, length, path);
	lastLog = line;
}

}

static int enter(const std::string& first, const std::string& later = "", size_t room = 2046)
{
	const std::unique_ptr<char[]> buffer(new char[room + 1]);
	memcpy(buffer.get(), first.data(), first.size());
	buffer[first.size()] = 0;
	http_request_t request = {};
	request.fd = 5;
	request.received = buffer.get();
	request.receivedLen = static_cast<int>(first.size());
	request.receivedLenmax = static_cast<int>(room);
	arriving = later;
	answer.clear();
	processed = waited = 0;
	const int result = __wrap_HTTP_ProcessPacket(&request);
	CHECK(processed == (result == 7));
	CHECK(answer.empty() == (result == 7));
	CHECK(result == 7 || answer.find("HTTP/1.1 403 Forbidden\r\n") == 0);
	return result;
}

static void entrance()
{
	const std::string good = ask("GET /cm?cmnd=x", Host + Browser + OwnOrigin), bad = ask("GET /cm?cmnd=secret", Host + Browser);
	CHECK(enter(good) == 7 && waited == 0 && logged == 0);
	CHECK(enter(bad) == 0 && logged == 1 && lastLog.find("/cm") != std::string::npos && lastLog.find("secret") == std::string::npos);
	for(const char* part : { "text/html", "X-Frame-Options: SAMEORIGIN\r\n", "Connection: close\r\n\r\n", "came from another website", "<a href=\"/\">" })
		CHECK(answer.find(part) != std::string::npos);
	CHECK(answer.find("Access-Control") == std::string::npos && answer.find("secret") == std::string::npos);
	for(int i = 0; i < 9; i++, g_timeMs += 1000)	// the clock wraps here
		CHECK(enter(bad) == 0 && logged == 1);
	g_timeMs += 1000;
	CHECK(enter(ask("GET /" + std::string(500, 'x'), Host + Browser)) == 0 && logged == 2 && lastLog.size() < 120);
	openSetup = 1;
	CHECK(enter(bad) == 7);
	openSetup = 0;
	// Headers in several parts, cut at every place
	for(size_t cut = 1; cut < good.size(); cut++)
	{
		CHECK(enter(good.substr(0, cut), good.substr(cut)) == 7);
		if(cut < bad.size())
			CHECK(enter(bad.substr(0, cut), "||" + bad.substr(cut)) == 0 && waited == 40);
	}
	CHECK(enter(good.substr(0, 30), good.substr(30, 20) + "|" + good.substr(50, 9) + "|||" + good.substr(59)) == 7 && waited == 80);
	CHECK(enter(good.substr(0, 30)) == 0 && waited == 3000);			// the rest never comes
	CHECK(enter(good.substr(0, 30), "abc!") == 0 && waited == 0);		// closed
	CHECK(enter(good.substr(0, 30), good.substr(30), good.size() - 1) == 0);	// no room for the rest
	CHECK(enter(good.substr(0, 30), good.substr(30), good.size()) == 7);
	CHECK(enter("") == 0);
	http_request_t nothing = {};
	CHECK(__wrap_HTTP_ProcessPacket(&nothing) == 0);
}

int main()
{
	otherWebsites();
	openedFromAnywhere();
	namesOfTheLogger();
	openSetupNetwork();
	howHeadersAreWritten();
	incompleteAndLong();
	randomRequests();
	pathForTheLog();
	entrance();
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
