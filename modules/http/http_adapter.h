#ifndef __HTTP_ADAPTER_H__
#define __HTTP_ADAPTER_H__

#include "http_context.h"
#include "lang_module.h"

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpPost(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpClose(LangModuleApi *api, LangSlot *args, int argc);

#endif
