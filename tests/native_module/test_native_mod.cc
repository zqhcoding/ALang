/**
 * Simple test native module for A-Lang.
 * Exports: add(a, b), greet(name), make_list()
 */

#include "lang_module.h"

#include <cstdio>

static LangSlot NativeAdd(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 2) {
    return api->MakeVoid();
  }
  long a = args[0].type == LANG_SLOT_INT ? args[0].value.intVal : 0;
  long b = args[1].type == LANG_SLOT_INT ? args[1].value.intVal : 0;
  return api->MakeInt(a + b);
}

static LangSlot NativeGreet(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 1) {
    return api->MakeString("Hello, stranger!");
  }
  const char *name = args[0].type == LANG_SLOT_STRING ? args[0].value.strVal : "stranger";
  // Build "Hello, <name>!" string
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return api->MakeString(buf);
}

static LangSlot NativeMakeList(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot list = api->MakeList(api);
  api->ListAppend(api, &list, api->MakeInt(1));
  api->ListAppend(api, &list, api->MakeInt(2));
  api->ListAppend(api, &list, api->MakeInt(3));
  return list;
}

AL_API int LangModuleInit(LangModuleApi *api) {
  api->RegisterFunction(api, "add", (LangNativeFunc)NativeAdd, 2);
  api->RegisterFunction(api, "greet", (LangNativeFunc)NativeGreet, 1);
  api->RegisterFunction(api, "make_list", (LangNativeFunc)NativeMakeList, 0);
  return 0;
}