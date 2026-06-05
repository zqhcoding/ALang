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

#include "api/alang_module.h"
#include "vm/vm.h"

#include <dlfcn.h>
#include <cstdlib>

namespace lang {
namespace vm {

// ========== Slot conversion ==========

alang_slot_t ConvertVmSlotToAlangSlot(const Slot &slot) {
  alang_slot_t result;
  result.type = ALANG_SLOT_INVALID;
  memset(&result.value, 0, sizeof(result.value));

  switch (slot.type) {
    case SlotBool: {
      result.type = ALANG_SLOT_BOOL;
      result.value.bool_val = slot.value.bool_ ? 1 : 0;
      break;
    }
    case SlotInt: {
      result.type = ALANG_SLOT_INT;
      result.value.int_val = slot.value.int_;
      break;
    }
    case SlotFloat: {
      result.type = ALANG_SLOT_FLOAT;
      result.value.float_val = slot.value.float_;
      break;
    }
    case SlotString: {
      result.type = ALANG_SLOT_STRING;
      result.value.str_val = slot.value.str_;
      break;
    }
    case SlotObject: {
      result.type = ALANG_SLOT_OBJECT;
      result.value.obj_val = slot.value.addr;
      break;
    }
    case SlotVoid: {
      result.type = ALANG_SLOT_VOID;
      break;
    }
    default: {
      // Unsupported types (SlotFunction, SlotModule, etc.) map to VOID
      result.type = ALANG_SLOT_VOID;
      break;
    }
  }
  return result;
}

Slot ConvertAlangSlotToVmSlot(VM *vm, const alang_slot_t &aslot) {
  switch (aslot.type) {
    case ALANG_SLOT_BOOL: {
      Slot s;
      s.type = SlotBool;
      s.value.bool_ = aslot.value.bool_val != 0;
      return s;
    }
    case ALANG_SLOT_INT: {
      Slot s;
      s.type = SlotInt;
      s.value.int_ = aslot.value.int_val;
      return s;
    }
    case ALANG_SLOT_FLOAT: {
      Slot s;
      s.type = SlotFloat;
      s.value.float_ = aslot.value.float_val;
      return s;
    }
    case ALANG_SLOT_STRING: {
      Slot result = Slot::WrapString(vm->InternString(aslot.value.str_val));
      free((void *)aslot.value.str_val);  // Free the strdup'd copy from ApiMakeString
      return result;
    }
    case ALANG_SLOT_OBJECT: {
      auto *obj = static_cast<Object *>(aslot.value.obj_val);
      return Slot::WrapObject(obj);
    }
    case ALANG_SLOT_VOID: {
      Slot s;
      s.type = SlotVoid;
      return s;
    }
    default: {
      Slot s;
      s.type = SlotVoid;
      return s;
    }
  }
}

// ========== Module API function implementations ==========

static void ApiRegisterFunction(alang_module_api_t *api, const char *name, alang_native_func_t func, int arg_count) {
  auto *namespaceObj = static_cast<Object *>(api->namespace_obj);

  Slot nativeSlot = Slot::WrapNativeFunc(reinterpret_cast<void *>(func), api, arg_count);
  namespaceObj->attrs[name] = std::move(nativeSlot);
}

static alang_slot_t ApiMakeInt(long val) {
  alang_slot_t result;
  result.type = ALANG_SLOT_INT;
  result.value.int_val = val;
  return result;
}

static alang_slot_t ApiMakeFloat(double val) {
  alang_slot_t result;
  result.type = ALANG_SLOT_FLOAT;
  result.value.float_val = val;
  return result;
}

static alang_slot_t ApiMakeBool(int val) {
  alang_slot_t result;
  result.type = ALANG_SLOT_BOOL;
  result.value.bool_val = val;
  return result;
}

static alang_slot_t ApiMakeString(const char *str) {
  alang_slot_t result;
  result.type = ALANG_SLOT_STRING;
  // strdup to avoid stack-use-after-return: InternString in ConvertAlangSlotToVmSlot
  // copies the string (so the strdup'd copy leaks harmlessly), but intermediate stack
  // reuse could corrupt the original pointer before InternString reads it.
  result.value.str_val = strdup(str);
  return result;
}

static alang_slot_t ApiMakeVoid(void) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

static alang_slot_t ApiMakeList(alang_module_api_t *api) {
  auto *obj = GcNew<Object>();
  obj->className = "list";
  obj->classCodeIndex = 0;
  obj->arrayData = GcNew<Array>();

  alang_slot_t result;
  result.type = ALANG_SLOT_OBJECT;
  result.value.obj_val = obj;
  return result;
}

static alang_slot_t ApiMakeDict(alang_module_api_t *api) {
  auto *obj = GcNew<Object>();
  obj->className = "dict";
  obj->classCodeIndex = 0;
  obj->dictData = GcNew<Dict>();

  alang_slot_t result;
  result.type = ALANG_SLOT_OBJECT;
  result.value.obj_val = obj;
  return result;
}

static alang_slot_t ApiMakeSet(alang_module_api_t *api) {
  auto *obj = GcNew<Object>();
  obj->className = "set";
  obj->classCodeIndex = 0;
  obj->setData = GcNew<Set>();

  alang_slot_t result;
  result.type = ALANG_SLOT_OBJECT;
  result.value.obj_val = obj;
  return result;
}

static void ApiListAppend(alang_module_api_t *api, alang_slot_t *list, alang_slot_t elem) {
  auto *vm = static_cast<VM *>(api->vm);
  auto *obj = static_cast<Object *>(list->value.obj_val);
  if (obj == nullptr || obj->arrayData == nullptr) {
    return;
  }
  Slot vmElem = ConvertAlangSlotToVmSlot(vm, elem);
  obj->arrayData->elements.emplace_back(std::move(vmElem));
}

static void ApiDictPut(alang_module_api_t *api, alang_slot_t *dict, alang_slot_t key, alang_slot_t val) {
  auto *vm = static_cast<VM *>(api->vm);
  auto *obj = static_cast<Object *>(dict->value.obj_val);
  if (obj == nullptr || obj->dictData == nullptr) {
    return;
  }
  Slot vmKey = ConvertAlangSlotToVmSlot(vm, key);
  Slot vmVal = ConvertAlangSlotToVmSlot(vm, val);
  obj->dictData->entries[vmKey] = std::move(vmVal);
}

static void ApiSetAdd(alang_module_api_t *api, alang_slot_t *set, alang_slot_t elem) {
  auto *vm = static_cast<VM *>(api->vm);
  auto *obj = static_cast<Object *>(set->value.obj_val);
  if (obj == nullptr || obj->setData == nullptr) {
    return;
  }
  Slot vmElem = ConvertAlangSlotToVmSlot(vm, elem);
  obj->setData->members.insert(std::move(vmElem));
}

static int ApiCoroPause(alang_module_api_t *api, void *io_context) {
  auto *hf = static_cast<HeapFrame *>(api->heap_frame);
  if (hf == nullptr) {
    // Not in coroutine context — synchronous fallback, just continue
    return 1;
  }

  // Check if this is a resume (api->resume_context was set by VM before re-calling native func)
  if (api->resume_context != nullptr) {
    // We are resuming — native func should check resume_context and continue
    return 1;
  }

  // First call: save io_context and yield the coroutine
  hf->coroNativeContext = io_context;
  hf->state = CORO_WAITING;
  return 0;
}

static void ApiRegisterBlockingPump(alang_module_api_t *api, void (*pump)(void *ctx), void *ctx) {
  auto *vm = static_cast<VM *>(api->vm);
  vm->RegisterBlockingPump(pump, ctx);
}

static void ApiCoroResume(alang_module_api_t *api, void *hf_ptr, void *io_context) {
  auto *vm = static_cast<VM *>(api->vm);
  auto *hf = static_cast<HeapFrame *>(hf_ptr);
  vm->CoroResumeFromNative(hf, io_context);
}

static alang_slot_t ApiGetAttr(alang_module_api_t *api, void *obj_ptr, const char *attr_name) {
  auto *obj = static_cast<Object *>(obj_ptr);
  auto it = obj->attrs.find(attr_name);
  if (it != obj->attrs.end()) {
    return ConvertVmSlotToAlangSlot(it->second);
  }
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

static void ApiSetAttr(alang_module_api_t *api, void *obj_ptr, const char *attr_name, alang_slot_t val) {
  auto *vm = static_cast<VM *>(api->vm);
  auto *obj = static_cast<Object *>(obj_ptr);
  obj->attrs[attr_name] = ConvertAlangSlotToVmSlot(vm, val);
}

static void ApiDictIter(alang_module_api_t *api, alang_slot_t *dict,
                          int (*callback)(alang_module_api_t *api, alang_slot_t *key, alang_slot_t *val, void *user_ctx),
                          void *user_ctx) {
  if (dict == nullptr || dict->type != ALANG_SLOT_OBJECT || callback == nullptr) {
    return;
  }
  auto *obj = static_cast<Object *>(dict->value.obj_val);
  if (obj == nullptr || obj->dictData == nullptr) {
    return;
  }
  for (auto &[key, val] : obj->dictData->entries) {
    alang_slot_t alangKey = ConvertVmSlotToAlangSlot(key);
    alang_slot_t alangVal = ConvertVmSlotToAlangSlot(val);
    if (callback(api, &alangKey, &alangVal, user_ctx) != 0) {
      break;
    }
  }
}

// ========== PopulateModuleApi ==========

void PopulateModuleApi(alang_module_api_t *api, VM *vm, Object *namespaceObj) {
  api->version = ALANG_MODULE_API_VERSION;
  api->RegisterFunction = ApiRegisterFunction;
  api->MakeInt = ApiMakeInt;
  api->MakeFloat = ApiMakeFloat;
  api->MakeBool = ApiMakeBool;
  api->MakeString = ApiMakeString;
  api->MakeVoid = ApiMakeVoid;
  api->MakeList = ApiMakeList;
  api->MakeDict = ApiMakeDict;
  api->MakeSet = ApiMakeSet;
  api->ListAppend = ApiListAppend;
  api->DictPut = ApiDictPut;
  api->SetAdd = ApiSetAdd;
  api->CoroPause = ApiCoroPause;
  api->RegisterBlockingPump = ApiRegisterBlockingPump;
  api->CoroResume = ApiCoroResume;
  api->GetAttr = ApiGetAttr;
  api->SetAttr = ApiSetAttr;
  api->DictIter = ApiDictIter;
  api->vm = vm;
  api->namespace_obj = namespaceObj;
  api->heap_frame = nullptr;
  api->resume_context = nullptr;
}

}  // namespace vm
}  // namespace lang