// The web page at /solar, and the data it reads.

extern "C" {
#include "../new_common.h"
#include "../new_cfg.h"
#include "../quicktick.h"
#include "../hal/hal_wifi.h"
#include "../httpserver/new_http.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
size_t xPortGetFreeHeapSize();
int __real_http_fn_empty_url(http_request_t* request);
int __wrap_http_fn_empty_url(http_request_t* request);
}

#include "drv_inverter.h"
#include "drv_inverter_control.h"
#include "drv_inverter_messages.h"
#include "drv_inverter_net.h"
#include "drv_inverter_restart.h"
#include "drv_inverter_storage.h"
#include "drv_inverter_web.h"
#include "solar_page.h"
#include "inverter/controls.h"
#include "inverter/history.h"
#include "inverter/sections.h"
#include "inverter/web.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

const char* headerOf(const http_request_t* request, const char* name)
{
	const int length = static_cast<int>(strlen(name));
	for(int i = 0; i < request->numheaders; i++)
	{
		const char* line = request->headers[i];
		if(my_strnicmp(line, name, length) || line[length] != ':')
			continue;
		for(line += length + 1; *line == ' '; line++)
			;
		return line;
	}
	return nullptr;
}

// OpenBeken keeps the first 16 headers of what has arrived. Without an Origin among them there may still have been one.
bool isOurs(const http_request_t* request)
{
	const char* origin = headerOf(request, "Origin");
	const bool allHeadersSeen = request->bodystart && request->numheaders < MAX_HEADERS;
	return (origin || allHeadersSeen) && isOwnRequest(headerOf(request, "X-Requested-With"), origin, headerOf(request, "Host"));
}

// Builds a part of the answer while it has the monitor for itself, and sends it afterwards. A slow browser would otherwise
// hold up reading the inverter.
template <size_t Size, typename Fill>
bool sendPart(http_request_t* request, Fill fill)
{
	char* buffer = static_cast<char*>(os_malloc(Size));
	if(!buffer)
		return false;
	Text text(buffer, Size);
	const bool locked = DRV_Mutex_Take(1000);
	if(locked)
	{
		fill(text);
		DRV_Mutex_Free();
	}
	const bool good = locked && text.fits();
	if(good)
		poststr(request, buffer);
	os_free(buffer);
	return good;
}

int finish(http_request_t* request)
{
	poststr(request, NULL);
	return 0;
}

int sendPage(http_request_t* request)
{
	http_setup_gz(request, httpMimeTypeHTML);
	postany(request, reinterpret_cast<const char*>(SolarPage), sizeof(SolarPage));
	return finish(request);
}

int sendOverview(http_request_t* request)
{
	const LoggerFacts logger = InverterWeb_LoggerFacts();
	http_setup(request, httpMimeTypeJson);
	sendPart<3072>(request, [&](Text& out) { writeOverview(Inverter_Monitor(), logger, g_timeMs, out); });
	return finish(request);
}

int sendHistory(http_request_t* request)
{
	constexpr uint32_t StepsAtOnce = 48;
	uint32_t first = 0, end = 0;
	http_setup(request, httpMimeTypeJson);
	sendPart<96>(request, [&](Text& out)
	{
		const History& history = Inverter_History();
		first = history.begin();
		end = history.end();
		out.addFormat("{\"step_s\":%u,\"newest_age_s\":%u", static_cast<unsigned>(History::StepTime / 1000),
			end ? static_cast<unsigned>(history.newestAge(g_timeMs) / 1000) : 0);
	});
	for(int i = 0; i < static_cast<int>(History::Series::Count); i++)
	{
		const History::Series series = static_cast<History::Series>(i);
		hprintf255(request, ",\"%s\":[", nameOf(series));
		for(uint32_t step = first; step < end; step += StepsAtOnce)
			sendPart<512>(request, [&](Text& out)
			{
				writeHistory(Inverter_History(), series, first, step, step + StepsAtOnce < end ? step + StepsAtOnce : end, out);
			});
		poststr(request, "]");
	}
	poststr(request, "}");
	return finish(request);
}

int sendDetails(http_request_t* request)
{
	char from[12];
	size_t next = http_getArg(request->url, "from", from, sizeof(from)) ? static_cast<size_t>(strtoul(from, NULL, 10)) : 0;
	http_setup(request, httpMimeTypeJson);
	poststr(request, "{\"items\":[");
	if(!sendPart<2048>(request, [&](Text& out) { next = writeDetailRows(Inverter_Monitor(), next, out); }))
		next = 0;
	if(next)
		hprintf255(request, "],\"next\":%u}", static_cast<unsigned>(next));
	else
		poststr(request, "],\"next\":null}");
	return finish(request);
}

int sendSections(http_request_t* request)
{
	http_setup(request, httpMimeTypeJson);
	poststr(request, "{\"sections\":");
	if(!sendPart<3072>(request, [](Text& out) { writeSections(Inverter_Monitor(), out); }))
		poststr(request, "[]");
	poststr(request, ",\"settings\":[");
	const char* separator = "";
	bool more = InverterControl_IsOn();
	for(size_t i = 0; more; i++)
		more = sendPart<LongestSetting>(request, [&](Text& out)
		{
			const Monitor& monitor = Inverter_Monitor();
			more = monitor.isRecognised() && i < monitor.profile()->settings().size();
			if(more && writeSetting(monitor, i, separator, out))
				separator = ",";
		}) && more;
	poststr(request, "],\"saver\":[");
	more = true;
	for(size_t i = 0; more; i++)
		more = sendPart<320>(request, [&](Text& out) { more = InverterControl_WritePlan(i, i ? "," : "", out); }) && more;
	poststr(request, "]");
	sendPart<320>(request, [](Text& out)
	{
		if(const char* advice = InverterControl_Advice())
			out.addFormat(",\"advice\":\"%s\"", advice);
	});
	poststr(request, ",\"rules\":");
	if(!sendPart<LongestRules>(request, [](Text& out) { InverterControl_WriteRules(out); }))
		poststr(request, "{}");
	poststr(request, "}");
	return finish(request);
}

int sendModels(http_request_t* request)
{
	http_setup(request, httpMimeTypeJson);
	sendPart<160>(request, [](Text& out)
	{
		const Monitor& monitor = Inverter_Monitor();
		const auto id = [&](const Profile* profile) { out.add(profile ? "\"" : "null").add(profile ? profile->id() : "").add(profile ? "\"" : ""); };
		id((out.add("{\"current\":"), monitor.profile()));
		id((out.add(",\"chosen\":"), monitor.choice()));
		out.add(",\"items\":[");
	});
	const ProfileList profiles = allProfiles();
	for(size_t i = 0; i < profiles.size(); i++)
		sendPart<192>(request, [&](Text& out) { writeModel(*profiles[i], out.add(i ? "," : "")); });
	poststr(request, "]}");
	return finish(request);
}

// Which model it is, or how often its power is read
int changeReading(http_request_t* request)
{
	char value[48];
	const bool good = isOurs(request) && (http_getArg(request->url, "use", value, sizeof(value)) ? Inverter_Choose(value)
		: http_getArg(request->url, "interval", value, sizeof(value)) && Inverter_SetPace(value));
	if(!good)
		request->responseCode = 400;
	http_setup(request, httpMimeTypeJson);
	poststr(request, good ? "{\"ok\":true}" : "{\"ok\":false}");
	return finish(request);
}

int allowNetwork(http_request_t* request)
{
	char access[24];
	const bool good = isOurs(request) && http_getArg(request->url, "access", access, sizeof(access)) && InverterNetwork_Allow(access);
	if(!good)
		request->responseCode = 400;
	http_setup(request, httpMimeTypeJson);
	poststr(request, good ? "{\"ok\":true}" : "{\"ok\":false}");
	return finish(request);
}

// A few kB at a time: the whole log would keep the web server and the browser busy for minutes
int sendMessages(http_request_t* request)
{
	constexpr int PartsAtOnce = 12;
	char ring[8], from[32];
	if(!http_getArg(request->url, "ring", ring, sizeof(ring)))
		ring[0] = 0;
	if(!http_getArg(request->url, "from", from, sizeof(from)))
		from[0] = 0;
	MessagePosition position = {};
	bool more = false, isBusy = false;
	http_setup(request, httpMimeTypeJson);
	sendPart<128>(request, [&](Text& out)
	{
		more = InverterMessages_Find(ring, from, position);
		isBusy = strcmp(InverterMessages_State(), "no_chip") && strcmp(InverterMessages_State(), "failed");
		out.addFormat("{\"state\":\"%s\",\"empty\":%s,\"items\":[", InverterMessages_State(), InverterMessages_IsEmpty() ? "true" : "false");
	});
	const bool isReady = more;
	const char* separator = "";
	for(int i = 0; more && i < PartsAtOnce; i++)
	{
		MessagePosition next = position;
		const char* nextSeparator = separator;
		bool isMore = false;
		if(!sendPart<4096>(request, [&](Text& out) { isMore = InverterMessages_Write(ring, next, nextSeparator, out); }))
			break;	// the same again with the next question
		position = next;
		separator = nextSeparator;
		more = isMore;
	}
	if(isReady)
		hprintf255(request, "],\"next\":\"%lu.%u.%u\",\"more\":%s}", position.sequence, position.offset, position.inside, more ? "true" : "false");
	else	// the chip has no time now
		hprintf255(request, "],\"next\":null,\"more\":%s}", isBusy ? "true" : "false");
	return finish(request);
}

int recordMessages(http_request_t* request)
{
	char what[12];
	const bool good = isOurs(request) && http_getArg(request->url, "do", what, sizeof(what)) && InverterMessages_Do(what);
	if(!good)
		request->responseCode = 400;
	http_setup(request, httpMimeTypeJson);
	poststr(request, good ? "{\"ok\":true}" : "{\"ok\":false}");
	return finish(request);
}

int sendRestarts(http_request_t* request)
{
	http_setup(request, httpMimeTypeText);
	poststr(request, InverterRestart_Log());
	return finish(request);
}

int sendControl(http_request_t* request)
{
	http_setup(request, httpMimeTypeJson);
	sendPart<1280>(request, [](Text& out) { InverterControl_WriteState(out); });
	return finish(request);
}

int changeControl(http_request_t* request)
{
	char key[24], value[72];
	const bool good = isOurs(request) && http_getArg(request->url, "key", key, sizeof(key))
		&& http_getArg(request->url, "value", value, sizeof(value)) && InverterControl_Command(key, value, Origin::WebPage);
	if(!good)
		request->responseCode = 400;
	http_setup(request, httpMimeTypeJson);
	poststr(request, good ? "{\"ok\":true}" : "{\"ok\":false}");
	return finish(request);
}

}

// OpenBeken's own page stays the first one while the logger is being set up
extern "C" int __wrap_http_fn_empty_url(http_request_t* request)
{
	if(Inverter_GetLink() == INVERTER_LINK_OFF || !Main_HasWiFiConnected())
		return __real_http_fn_empty_url(request);
	poststr(request, "HTTP/1.1 302 OK\nLocation: /solar\nConnection: close\n\n");
	return finish(request);
}

LoggerFacts InverterWeb_LoggerFacts(void)
{
	const char* mqtt = !CFG_GetMQTTHost()[0] ? "off" : Main_HasMQTTConnected() ? "connected" : "disconnected";
	return { CFG_GetShortDeviceName(), USER_SW_VER, mqtt, static_cast<uint32_t>(g_secondsElapsed),
		HAL_GetWifiStrength(), InverterNetwork_ClientCount(), InverterNetwork_ReadCount(), static_cast<unsigned>(xPortGetFreeHeapSize()),
		InverterStorage_State(), InverterStorage_IsBehind(), InverterStorage_Time(),
		InverterRestart_Name() };
}

void InverterWeb_Init(void)
{
	// OpenBeken takes the first one the address starts with, so the page itself comes last
	HTTP_RegisterCallback("/solar.json", HTTP_GET, sendOverview, 1);
	HTTP_RegisterCallback("/solar/history.json", HTTP_GET, sendHistory, 1);
	HTTP_RegisterCallback("/solar/details.json", HTTP_GET, sendDetails, 1);
	HTTP_RegisterCallback("/solar/sections.json", HTTP_GET, sendSections, 1);
	HTTP_RegisterCallback("/solar/models.json", HTTP_GET, sendModels, 1);
	HTTP_RegisterCallback("/solar/model", HTTP_POST, changeReading, 1);
	HTTP_RegisterCallback("/solar/control.json", HTTP_GET, sendControl, 1);
	HTTP_RegisterCallback("/solar/control", HTTP_POST, changeControl, 1);
	HTTP_RegisterCallback("/solar/network", HTTP_POST, allowNetwork, 1);
	HTTP_RegisterCallback("/solar/restarts", HTTP_GET, sendRestarts, 1);
	HTTP_RegisterCallback("/solar/messages.json", HTTP_GET, sendMessages, 1);
	HTTP_RegisterCallback("/solar/messages", HTTP_POST, recordMessages, 1);
	HTTP_RegisterCallback("/solar", HTTP_GET, sendPage, 1);
}

#endif
