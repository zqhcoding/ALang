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
// http.server(host, port, handler) - synchronous constructor returning the
// Server handle (serve()/stop() methods registered on it).
LangSlot HttpServerNew(LangModuleApi *api, LangSlot *args, int argc);
// http.staticFile(req, rootDir) - synchronous static-file response helper.
LangSlot HttpStaticFile(LangModuleApi *api, LangSlot *args, int argc);
// Module __finalize: chains the worker-marshal sweep and the server sweep.
LangSlot HttpModuleFinalize(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpStreamWrite(LangModuleApi *api, LangSlot *args, int argc);
LangSlot HttpStreamEnd(LangModuleApi *api, LangSlot *args, int argc);

#endif
