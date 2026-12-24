/*
 * C11 probe module: the module API header is usable from plain C. A C module
 * registers its functions with the same row table and entry macro as a C++
 * module, builds containers through the generic protocol, and reports
 * failures through RaiseError.
 */
#include "lang_module.h"

static LangSlot CAdd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    LangErrorInfo info;
    LANG_STRUCT_INIT(info);
    info.typeName = "TypeError";
    info.msg = "cAdd requires two integers";
    api->RaiseError(api, &info);
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, args[0].value.intVal + args[1].value.intVal);
}

static LangSlot CVersion(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  return api->MakeInt(api, api->version);
}

/* cPair(a, b) -- a list holding both arguments. */
static LangSlot CPair(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  int i;
  for (i = 0; i < argc; ++i) {
    api->Set(api, list, api->MakeVoid(api), args[i], LANG_SET_APPEND);
  }
  return list;
}

static const LangFunctionReg kCFunctions[] = {
  LANG_FUNC("cAdd", CAdd, NULL, 2, NULL),
  LANG_FUNC("cVersion", CVersion, NULL, 0, NULL),
  LANG_FUNC("cPair", CPair, NULL, -1, NULL),
  LANG_FUNC_END,
};

static int Init(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kCFunctions)) {
    return 1;
  }
  return 0;
}

LANG_MODULE_ENTRY(Init)
