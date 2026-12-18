#ifndef __HTTP_ADAPTER_H__
#define __HTTP_ADAPTER_H__

#include "http_context.h"
#include "lang_module.h"

LangSlot HttpGet(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpPost(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpPut(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpDelete(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpPatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpHead(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot HttpOptions(LangModuleApi *api, void *data, const LangSlot *args, int argc);
// http.request(method, url, body, headers, ...) - any HTTP method.
LangSlot HttpRequest(LangModuleApi *api, void *data, const LangSlot *args, int argc);
// http.server(host, port, handler) - synchronous constructor returning the
// Server handle (serve()/stop() methods registered on it).
LangSlot HttpServerNew(LangModuleApi *api, void *data, const LangSlot *args, int argc);
// http.staticFile(req, rootDir) - synchronous static-file response helper.
LangSlot HttpStaticFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
// Module __finalize: chains the worker-marshal sweep and the server sweep.
LangSlot HttpModuleFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif
