#ifndef __HTTP_ADAPTER_H__
#define __HTTP_ADAPTER_H__

#include "http_context.h"
#include "lang_module.h"

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpPost(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpPut(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpDelete(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpPatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpHead(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpOptions(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpClose(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpStreamWrite(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpStreamEnd(LangModuleApi *api, LangSlot *args, int argc);

// Handler callback serve (accepts A-Lang function as 3rd arg)
LangSlot HttpServeHandler(LangModuleApi *api, LangSlot *args, int argc);

#endif
