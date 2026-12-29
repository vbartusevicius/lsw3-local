// Keeps log lines out of connections.

#include "src/new_common.h"
#include "src/httpserver/new_http.h"

// While a command from /cmd_tool runs, OpenBeken sends the log lines of all threads to that page. Some of them are written with
// lwIP's lock held. If the connection is full then, the thread waits for the network thread, which waits for the lock, and
// everything stands still. So the page only gets the result; the lines are in /logs. OpenBeken's command line over TCP would do
// the same, but is not in this firmware.
void __wrap_LOG_SetCommandHTTPRedirectReply(http_request_t* request) { (void)request; }
