// The parts of OpenBeken that the driver uses, pretended. The test looks at what the driver did to them.
#pragma once

#include "src/new_common.h"
#include "src/hal/hal_ota.h"
#include "src/httpserver/new_http.h"
#include "src/mqtt/new_mqtt.h"
#include "src/cmnds/cmd_public.h"
#include "src/driver/drv_ntp.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"

#include <stdarg.h>

#include <map>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

unsigned g_timeMs = 0;
int g_secondsElapsed = 0;

struct Message { std::string topic, text; bool retained; };
static std::vector<Message> published;
static bool mqttConnected = true, publishFails = false;
static int mqttConnections = 1, mqttErrors = 0;
static uint32_t deviceTime = 0;	// at the start, 0 while unknown
static unsigned timeAnswers = 0;
static tcp_pcb connection = { 1608 };
static mqtt_client_t client = { &connection, nullptr, { 0, 0 } };
static bool coreLocked = false;
mqtt_client_t* mqtt_client = &client;
static std::string clientId = "logger1", subscribed;
static int subscriptions = 0;
static mqtt_callback_fn subscriber = nullptr;
static bool fileSystem = false, fileSystemFails = false;
static std::map<std::string, std::string> files;
struct PowerCut {};
static int cutAfter = -1;			// so many steps of writing files, -1 = never
static bool closingFails = false;	// which OpenBeken does not tell
static int fileWrites = 0, otaProgress = -1;
static bool locked = false;
static std::map<std::string, commandHandler_t> commands;
static std::map<std::pair<std::string, int>, http_callback_fn> pages;	// by address and method
extern "C" {

// Like a mutex that is not recursive: taking it twice fails
bool DRV_Mutex_Take(int)
{
	const bool taken = !locked;
	locked = true;
	return taken;
}
void DRV_Mutex_Free() { CHECK(locked); locked = false; }

int Main_HasMQTTConnected() { return mqttConnected; }
int Main_HasWiFiConnected() { return 1; }
const char* CFG_GetMQTTClientId() { return clientId.c_str(); }
const char* CFG_GetMQTTHost() { return "broker"; }
const char* CFG_GetDeviceName() { return "Logger_1"; }
const char* CFG_GetShortDeviceName() { return "logger1"; }
const char* HAL_GetMyIPString() { return "192.168.1.2"; }
int HAL_GetWifiStrength() { return -60; }
size_t xPortGetFreeHeapSize() { return 100000; }
int OTA_GetProgress() { return otaProgress; }

int MQTT_Publish(const char* topic, const char* channel, const char* text, int flags)
{
	CHECK(locked && mqttConnected && !coreLocked);
	if(publishFails)
	{
		mqttErrors++;
		return OBK_PUBLISH_MEM_FAIL;
	}
	published.push_back({ std::string(topic) + "/" + channel, text, (flags & OBK_PUBLISH_FLAG_RETAIN) != 0 });
	return OBK_PUBLISH_OK;
}
int MQTT_RegisterCallback(const char* base, const char* topic, int, mqtt_callback_fn callback)
{
	CHECK(topic == std::string(base) + "+");
	subscriptions += subscribed != topic;
	subscribed = topic;
	subscriber = callback;
	return 0;
}

int MQTT_GetConnectEvents(void) { return mqttConnections; }
int MQTT_GetPublishErrorCounter(void) { return mqttErrors; }
void LOCK_TCPIP_CORE() { CHECK(!coreLocked); coreLocked = true; }
void UNLOCK_TCPIP_CORE() { CHECK(coreLocked); coreLocked = false; }
unsigned int NTP_GetSyncCount() { return timeAnswers; }
uint32_t TIME_GetCurrentTimeWithoutOffset() { return deviceTime ? deviceTime + static_cast<uint32_t>(g_secondsElapsed) : 0; }

int lfs_present() { return fileSystem; }
byte* LFS_ReadFile(const char* name)
{
	CHECK(fileSystem);
	return files.count(name) ? reinterpret_cast<byte*>(strdup(files[name].c_str())) : nullptr;
}
int LFS_WriteFile(const char* name, const byte* data, int length, bool)
{
	const auto step = [] { if(!cutAfter--) throw PowerCut(); };
	fileWrites++;
	fileSystem = true;
	step();
	files.erase(name);	// the real one does that first
	step();
	if(fileSystemFails)
		return 1;
	files[name] = "";
	step();
	if(closingFails)
		return length;
	files[name] = std::string(reinterpret_cast<const char*>(data), static_cast<size_t>(length));
	return length;
}
void* CMD_RegisterCommand(const char* name, commandHandler_t handler, void*)
{
	commands[name] = handler;
	return nullptr;
}

const char httpMimeTypeJson[] = "json", httpMimeTypeHTML[] = "html", httpMimeTypeText[] = "text";
static std::string answer;
int HTTP_RegisterCallback(const char* url, int method, http_callback_fn callback, int withPassword)
{
	CHECK(withPassword == 1);
	pages[{ url, method }] = callback;
	return 0;
}
void http_setup(http_request_t*, const char*) {}
void http_setup_gz(http_request_t*, const char*) {}
int poststr(http_request_t*, const char* text) { answer += text ? text : ""; return 0; }
int postany(http_request_t*, const char* data, int length) { answer.append(data, static_cast<size_t>(length)); return 0; }
void http_html_start(http_request_t*, const char*) {}
void http_html_end(http_request_t*) {}
const char htmlFooterReturnToMainPage[] = "";
int hprintf255(http_request_t*, const char* format, ...)
{
	char text[256];
	va_list list;
	va_start(list, format);
	CHECK(vsnprintf(text, 255, format, list) < 255);	// OpenBeken cuts off more
	va_end(list);
	answer += text;
	return 0;
}
int my_strnicmp(const char* a, const char* b, int length) { return strncasecmp(a, b, static_cast<size_t>(length)); }
int http_getArg(const char* url, const char* name, char* value, int size)
{
	const char* found = strstr(url, (std::string(name) + "=").c_str());
	const size_t length = found ? strcspn(found + strlen(name) + 1, "&") : 0;
	std::string text;
	for(size_t i = 0; i < length; i++)
	{
		const char* c = found + strlen(name) + 1 + i;
		text += *c == '%' ? static_cast<char>(std::stoi(std::string(c + 1, 2), nullptr, 16)) : *c;
		i += *c == '%' ? 2 : 0;
	}
	snprintf(value, static_cast<size_t>(size), "%s", text.c_str());
	return static_cast<int>(text.length());
}
int __real_http_fn_empty_url(http_request_t*) { return 0; }

}

static bool command(const char* name, const char* arguments) { return commands[name](nullptr, name, arguments, 0) == CMD_RES_OK; }

// Returns the response code. The page is in `answer`.
static int ask(int method, const char* page, const char* url, std::vector<std::string> headers, bool complete = true)
{
	http_request_t request = {};
	std::string address = url;
	char body[] = "";
	request.url = &address[0];
	request.bodystart = complete ? body : nullptr;
	request.responseCode = 200;
	for(std::string& header : headers)
		request.headers[request.numheaders++] = &header[0];
	answer.clear();
	CHECK(pages.count({ page, method }) == 1);
	pages[{ page, method }](&request);
	CHECK(!locked);
	return request.responseCode;
}
