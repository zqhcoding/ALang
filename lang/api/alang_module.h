/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __ALANG_MODULE_H__
#define __ALANG_MODULE_H__

#include <stddef.h>

// DA_API visibility macro: export symbol from .so with default visibility
#if (defined(_WIN32) || defined(__WIN32__) || defined(WIN32) || defined(__CYGWIN__))
  #define DA_API __declspec(dllexport)
#else
  #define DA_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---------- Slot value types ----------
typedef enum {
  ALANG_SLOT_INVALID = 0,
  ALANG_SLOT_BOOL    = 1,
  ALANG_SLOT_INT     = 2,
  ALANG_SLOT_FLOAT   = 3,
  ALANG_SLOT_STRING  = 4,
  ALANG_SLOT_OBJECT  = 5,
  ALANG_SLOT_VOID    = 6,
} alang_slot_type_t;

// ---------- Slot value struct ----------
typedef struct {
  alang_slot_type_t type;
  union {
    int    bool_val;
    long   int_val;
    double float_val;
    const char *str_val;
    void  *obj_val;
  } value;
} alang_slot_t;

// ---------- Native function signature ----------
// Receives: api pointer, argument array, argument count.
// Returns an alang_slot_t value.
typedef alang_slot_t (*alang_native_func_t)(struct alang_module_api *api,
                                             alang_slot_t *args,
                                             int argc);

// ---------- Module API struct ----------
// Passed to alang_module_init. Contains function pointers for
// registering functions, creating values, and coroutine yield.
typedef struct alang_module_api alang_module_api_t;

struct alang_module_api {
  // API version for compatibility check
  int version;

  // Register a native function into the current module namespace.
  void (*RegisterFunction)(alang_module_api_t *api,
                           const char *name,
                           alang_native_func_t func,
                           int arg_count);

  // Create alang_slot_t values from primitive types
  alang_slot_t (*MakeInt)(long val);
  alang_slot_t (*MakeFloat)(double val);
  alang_slot_t (*MakeBool)(int val);
  alang_slot_t (*MakeString)(const char *str);
  alang_slot_t (*MakeVoid)(void);

  // Create container objects (list/dict/set)
  alang_slot_t (*MakeList)(alang_module_api_t *api);
  alang_slot_t (*MakeDict)(alang_module_api_t *api);
  alang_slot_t (*MakeSet)(alang_module_api_t *api);

  // Container manipulation
  void (*ListAppend)(alang_module_api_t *api, alang_slot_t *list, alang_slot_t elem);
  void (*DictPut)(alang_module_api_t *api, alang_slot_t *dict, alang_slot_t key, alang_slot_t val);
  void (*SetAdd)(alang_module_api_t *api, alang_slot_t *set, alang_slot_t elem);

  // Coroutine yield for I/O blocking (Go-style automatic yield).
  // Call from a native function when it needs to wait for I/O.
  // io_context: opaque pointer saved for resume — native func can store state here.
  // Returns: 0 on first call (yield happened), 1 on resume (I/O ready).
  // On first call: native func should save state in io_context and return MakeVoid().
  // On resume: the native func is re-called, and api->resume_context contains
  //   the previously saved io_context. The func should check this to continue.
  int (*CoroPause)(alang_module_api_t *api, void *io_context);

  // === Event loop integration (OPTIONAL — only registered by native modules like net.so) ===
  // All default to nullptr in PopulateModuleApi. Only set during alang_module_init.
  // If never set, VM has zero net-related behavior.

  // Register a blocking pump function. When all coroutines are I/O-waiting,
  // RunCoroUntilDone calls this function instead of throwing a stall error.
  // The pump should block until at least one coroutine resumes (e.g., run hloop
  // until an I/O callback fires and calls CoroResume).
  void (*RegisterBlockingPump)(alang_module_api_t *api, void (*pump)(void *ctx), void *ctx);

  // Resume a coroutine from I/O-waiting state.
  // Called inside the blocking pump when an I/O event completes.
  // Sets hf->state = CORO_READY, adds hf back to readyQueue_.
  void (*CoroResume)(alang_module_api_t *api, void *hf, void *io_context);

  // Object attribute access (for creating connection objects with methods)
  alang_slot_t (*GetAttr)(alang_module_api_t *api, void *obj, const char *attr_name);
  void (*SetAttr)(alang_module_api_t *api, void *obj, const char *attr_name, alang_slot_t val);

  // Dict iteration — calls callback for each key-value pair in a dict object.
  // Callback receives (api, key, value, user_ctx) for each entry. Return 0 to continue, non-zero to stop.
  void (*DictIter)(alang_module_api_t *api, alang_slot_t *dict,
                    int (*callback)(alang_module_api_t *api, alang_slot_t *key, alang_slot_t *val, void *user_ctx),
                    void *user_ctx);

  // Opaque VM pointer (for future extensions)
  void *vm;

  // Module namespace Object being populated
  void *namespace_obj;

  // Current coroutine HeapFrame (nullptr if not in coroutine context)
  void *heap_frame;

  // Resume context: set by VM on coroutine resume (nullptr on first call)
  void *resume_context;
};

// ---------- Module entry point ----------
// Each .so must export this symbol. Called once on dlopen.
// The module should call api->RegisterFunction() for each function it provides.
// Return 0 on success, non-zero on failure.
DA_API int alang_module_init(alang_module_api_t *api);

// ---------- API version ----------
#define ALANG_MODULE_API_VERSION 1

#ifdef __cplusplus
}
#endif

#endif  // __ALANG_MODULE_H__