// Puts the guard in front of OpenBeken's web server: all pages, also OpenBeken's own.

#include "src/new_common.h"
#include "src/httpserver/new_http.h"
#include "src/logging/logging.h"
#include "src/quicktick.h"
#include "lwip/sockets.h"
#include "lsw3_guard.h"

#define HEADERS_WAIT	3000	// ms for headers that arrive in several parts
#define HEADERS_PAUSE	20
#define LOG_PAUSE		10000
#define LONGEST_PATH	48

int __real_HTTP_ProcessPacket(http_request_t* request);

static GuardVerdict Judge(const http_request_t* request)
{
	return LSW3_JudgeRequest(request->received, request->receivedLen > 0 ? (size_t)request->receivedLen : 0,
		Main_IsOpenAccessPointMode() != 0);
}

// OpenBeken takes what the first read gives. Long headers can need more than one packet, and must be complete to judge them.
static GuardVerdict JudgeWhenComplete(http_request_t* request)
{
	GuardVerdict verdict = Judge(request);
	for(int waited = 0; verdict == GUARD_INCOMPLETE && waited < HEADERS_WAIT; )
	{
		const int room = request->receivedLenmax - request->receivedLen;
		const int got = room > 0 ? recv(request->fd, request->received + request->receivedLen, room, MSG_DONTWAIT) : 0;
		if(got == 0)	// full, or the other side has left
			break;
		if(got < 0)
		{
			rtos_delay_milliseconds(HEADERS_PAUSE);
			waited += HEADERS_PAUSE;
			continue;
		}
		request->receivedLen += got;
		request->received[request->receivedLen] = 0;
		verdict = Judge(request);
	}
	return verdict;
}

static void LogRefusal(const http_request_t* request)
{
	static bool logged;
	static unsigned int loggedAt;
	if(logged && g_timeMs - loggedAt < LOG_PAUSE)
		return;
	logged = true;
	loggedAt = g_timeMs;
	const char* path = "";
	const size_t length = LSW3_PathOf(request->received, (size_t)request->receivedLen, &path);
	ADDLOG_WARN(LOG_FEATURE_HTTP, "Blocked a request from another website: %.*s", (int)(length < LONGEST_PATH ? length : LONGEST_PATH), path);
}

int __wrap_HTTP_ProcessPacket(http_request_t* request)
{
	if(request->received && JudgeWhenComplete(request) == GUARD_ALLOW)
		return __real_HTTP_ProcessPacket(request);
	if(request->received)
		LogRefusal(request);
	poststr(request, "HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\nX-Frame-Options: SAMEORIGIN\r\nConnection: close\r\n\r\n"
		"<!DOCTYPE html><title>Blocked</title><p>Blocked: this request came from another website, or from an address without its "
		"page. Open the logger's page first.</p><p><a href=\"/\">Open it</a></p>");
	poststr(request, NULL);
	return 0;
}
