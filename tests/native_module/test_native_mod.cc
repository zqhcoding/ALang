/**
 * Simple test native module for A-Lang.
 * Exports: add(a, b), greet(name), make_list()
 */

#include "alang_module.h"

#include <cstdio>

static alang_slot_t native_add(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc != 2) {
    return api->MakeVoid();
  }
  long a = args[0].type == ALANG_SLOT_INT ? args[0].value.int_val : 0;
  long b = args[1].type == ALANG_SLOT_INT ? args[1].value.int_val : 0;
  return api->MakeInt(a + b);
}

static alang_slot_t native_greet(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc != 1) {
    return api->MakeString("Hello, stranger!");
  }
  const char *name = args[0].type == ALANG_SLOT_STRING ? args[0].value.str_val : "stranger";
  // Build "Hello, <name>!" string
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return api->MakeString(buf);
}

static alang_slot_t native_make_list(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t list = api->MakeList(api);
  api->ListAppend(api, &list, api->MakeInt(1));
  api->ListAppend(api, &list, api->MakeInt(2));
  api->ListAppend(api, &list, api->MakeInt(3));
  return list;
}

DA_API int alang_module_init(alang_module_api_t *api) {
  api->RegisterFunction(api, "add", native_add, 2);
  api->RegisterFunction(api, "greet", native_greet, 1);
  api->RegisterFunction(api, "make_list", native_make_list, 0);
  return 0;
}