/**
 * Test native module for A-Lang.
 * Exports functions for basic testing and GC/native-API memory validation.
 */

#include "lang_module.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static LangSlot NativeAdd(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 2) {
    return api->MakeVoid();
  }
  long a = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  long b = (argc > 1 && args[1].type == LANG_SLOT_INT) ? args[1].value.intVal : 0;
  return api->MakeInt(a + b);
}

static LangSlot NativeGreet(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc != 1) {
    return api->MakeString("Hello, stranger!");
  }
  const char *name = (args[0].type == LANG_SLOT_STRING) ? args[0].value.strVal : "stranger";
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

// make_object() — creates a plain object and returns it
static LangSlot NativeMakeObject(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "value", api->MakeInt(42));
  return obj;
}

// make_big_list(n) — creates a list with n elements (GC/memory test)
static LangSlot NativeMakeBigList(LangModuleApi *api, LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  LangSlot list = api->MakeList(api);
  for (long i = 0; i < n; ++i) {
    api->ListAppend(api, &list, api->MakeInt(i));
  }
  return list;
}

// make_big_string(n) — creates a string of length n (string RC test)
static LangSlot NativeMakeBigString(LangModuleApi *api, LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  char *buf = (char *)malloc((size_t)(n + 1));
  if (buf == nullptr) {
    return api->MakeString("");
  }
  memset(buf, 'x', (size_t)n);
  buf[n] = '\0';
  LangSlot result = api->MakeString(buf);
  free(buf);
  return result;
}

// make_dict_n(n) — creates a dict with n entries (dict RC test)
static LangSlot NativeMakeDict(LangModuleApi *api, LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot dict = api->MakeDict(api);
  for (long i = 0; i < n; ++i) {
    char key[32];
    snprintf(key, sizeof(key), "k%ld", i);
    api->DictPut(api, &dict, api->MakeString(key), api->MakeInt(i * 10));
  }
  return dict;
}

// make_set_n(n) — creates a set with n members (set RC test)
static LangSlot NativeMakeSet(LangModuleApi *api, LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 5;
  LangSlot set = api->MakeSet(api);
  for (long i = 0; i < n; ++i) {
    api->SetAdd(api, &set, api->MakeInt(i));
  }
  return set;
}

// return_arg(idx) — returns the argument at position idx as-is (arg ref-count test)
static LangSlot NativeReturnArg(LangModuleApi *api, LangSlot *args, int argc) {
  long idx = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 0;
  if (idx >= 0 && idx < (long)argc) {
    // Return a copy of the argument. For strings, need to make a proper copy.
    LangSlot src = args[(size_t)idx];
    if (src.type == LANG_SLOT_STRING) {
      return api->MakeString(src.value.strVal);
    }
    if (src.type == LANG_SLOT_INT) {
      return api->MakeInt(src.value.intVal);
    }
    if (src.type == LANG_SLOT_FLOAT) {
      return api->MakeFloat(src.value.floatVal);
    }
    if (src.type == LANG_SLOT_BOOL) {
      return api->MakeBool(src.value.boolVal);
    }
    if (src.type == LANG_SLOT_OBJECT) {
      return api->MakeVoid();
    }
  }
  return api->MakeVoid();
}

AL_API int LangModuleInit(LangModuleApi *api) {
  api->RegisterFunction(api, "add", (LangNativeFunc)NativeAdd, 2);
  api->RegisterFunction(api, "greet", (LangNativeFunc)NativeGreet, 1);
  api->RegisterFunction(api, "MakeList", (LangNativeFunc)NativeMakeList, 0);
  // Extended GC test functions
  api->RegisterFunction(api, "make_object", (LangNativeFunc)NativeMakeObject, 0);
  api->RegisterFunction(api, "make_big_list", (LangNativeFunc)NativeMakeBigList, 1);
  api->RegisterFunction(api, "make_big_string", (LangNativeFunc)NativeMakeBigString, 1);
  api->RegisterFunction(api, "make_dict", (LangNativeFunc)NativeMakeDict, 1);
  api->RegisterFunction(api, "make_set", (LangNativeFunc)NativeMakeSet, 1);
  api->RegisterFunction(api, "return_arg", (LangNativeFunc)NativeReturnArg, -1);
  return 0;
}