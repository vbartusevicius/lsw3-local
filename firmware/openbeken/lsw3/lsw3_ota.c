// Web updates for the LSW-3. Built instead of src/hal/rda5981/hal_ota_rda5981.c.

#include "src/new_common.h"
#include "src/new_cfg.h"
#include "src/logging/logging.h"
#include "src/httpserver/new_http.h"
#include "src/hal/hal_ota.h"
#include "lsw3.h"

int http_rest_post_flash(http_request_t* request, int startaddr, int maxaddr)
{
	int left = request->contentLength;
	int len = request->bodylen;
	char* data = request->bodystart;
	int ret = left > 0 ? LSW3_OTA_Begin(left) : LSW3_ERR_SIZE;

	while(!ret && left > 0)
	{
		if(len > 0)
		{
			ret = LSW3_OTA_Write((const uint8_t*)data, len);
			left -= len;
			delay_ms(5);
		}
		if(!ret && left > 0)
		{
			data = request->received;
			len = recv(request->fd, data, 1024, 0);
			if(len <= 0)
				ret = LSW3_ERR_SIZE;
		}
	}
	if(!ret)
		ret = LSW3_OTA_Finish();
	if(ret)
	{
		LSW3_OTA_Cancel();
		ADDLOG_ERROR(LOG_FEATURE_OTA, "OTA failed: %s", LSW3_ErrorText(ret));
		return http_rest_error(request, HTTP_RESPONSE_SERVER_ERROR, (char*)LSW3_ErrorText(ret));
	}

	ADDLOG_INFO(LOG_FEATURE_OTA, "OTA stored, restart to install");
	http_setup(request, httpMimeTypeJson);
	hprintf255(request, "{\"size\":%d}", request->contentLength);
	poststr(request, NULL);
	CFG_IncrementOTACount();
	return 0;
}
