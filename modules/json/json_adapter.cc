#include "json_adapter.h"
#include "cJSON.h"

#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>

static LangSlot CjsonItemToSlot(LangModuleApi *api, cJSON *item) {
  if (!item) {
    return api->MakeVoid();
  }
  if (cJSON_IsTrue(item)) {
    return api->MakeBool(1);
  }
  if (cJSON_IsFalse(item)) {
    return api->MakeBool(0);
  }
  if (cJSON_IsNull(item)) {
    return api->MakeVoid();
  }
  if (cJSON_IsString(item)) {
    return api->MakeString(item->valuestring);
  }
  if (cJSON_IsNumber(item)) {
    double d = item->valuedouble;
    if (d == (double)(long)d && d >= -9223372036854775808.0 && d <= 9223372036854775807.0 &&
        fabs(floor(d) - d) < 1e-10 && fabs(d) < 1e15) {
      return api->MakeInt(static_cast<long>(d));
    }
    return api->MakeFloat(d);
  }
  if (cJSON_IsArray(item)) {
    LangSlot list = api->MakeList(api);
    cJSON *child = item->child;
    while (child) {
      api->ListAppend(api, &list, CjsonItemToSlot(api, child));
      child = child->next;
    }
    return list;
  }
  if (cJSON_IsObject(item)) {
    LangSlot dict = api->MakeDict(api);
    cJSON *child = item->child;
    while (child) {
      api->DictPut(api, &dict, api->MakeString(child->string), CjsonItemToSlot(api, child));
      child = child->next;
    }
    return dict;
  }
  return api->MakeVoid();
}

static cJSON *SlotToCjsonItem(LangModuleApi *api, LangSlot *slot) {
  if (!slot) return cJSON_CreateNull();
  switch (slot->type) {
    case LANG_SLOT_BOOL:
      return slot->value.boolVal ? cJSON_CreateTrue() : cJSON_CreateFalse();
    case LANG_SLOT_INT:
      return cJSON_CreateNumber(static_cast<double>(slot->value.intVal));
    case LANG_SLOT_FLOAT:
      return cJSON_CreateNumber(slot->value.floatVal);
    case LANG_SLOT_STRING:
      return cJSON_CreateString(slot->value.strVal);
    case LANG_SLOT_VOID:
      return cJSON_CreateNull();
    case LANG_SLOT_OBJECT: {
      // Try dict iteration first
      struct DictIterCtx { cJSON *result; int count; };
      DictIterCtx dictCtx = {cJSON_CreateObject(), 0};
      api->DictIter(api, slot,
                    [](LangModuleApi *a, LangSlot *key, LangSlot *val, void *userCtx) -> int {
                      auto *c = static_cast<DictIterCtx *>(userCtx);
                      char *keyStr = nullptr;
                      if (key->type == LANG_SLOT_STRING) {
                        keyStr = strdup(key->value.strVal);
                      } else if (key->type == LANG_SLOT_INT) {
                        keyStr = (char *)malloc(32);
                        snprintf(keyStr, 32, "%ld", key->value.intVal);
                      } else if (key->type == LANG_SLOT_FLOAT) {
                        keyStr = (char *)malloc(64);
                        snprintf(keyStr, 64, "%.17g", key->value.floatVal);
                      } else {
                        return 0;
                      }
                      cJSON_AddItemToObject(c->result, keyStr, SlotToCjsonItem(a, val));
                      free(keyStr);
                      c->count++;
                      return 0;
                    },
                    &dictCtx);
      if (dictCtx.count > 0) {
        return dictCtx.result;
      }
      cJSON_Delete(dictCtx.result);

      // No dict entries — try list/array iteration
      struct ListIterCtx { cJSON *result; int count; };
      ListIterCtx listCtx = {cJSON_CreateArray(), 0};
      api->ListIter(api, slot,
                    [](LangModuleApi *a, LangSlot *elem, void *userCtx) -> int {
                      auto *c = static_cast<ListIterCtx *>(userCtx);
                      cJSON_AddItemToArray(c->result, SlotToCjsonItem(a, elem));
                      c->count++;
                      return 0;
                    },
                    &listCtx);
      if (listCtx.count > 0) {
        return listCtx.result;
      }
      cJSON_Delete(listCtx.result);

      // No dict/list entries — try set iteration
      struct SetIterCtx { cJSON *result; int count; };
      SetIterCtx setCtx = {cJSON_CreateArray(), 0};
      api->SetIter(api, slot,
                   [](LangModuleApi *a, LangSlot *elem, void *userCtx) -> int {
                     auto *c = static_cast<SetIterCtx *>(userCtx);
                     cJSON_AddItemToArray(c->result, SlotToCjsonItem(a, elem));
                     c->count++;
                     return 0;
                   },
                   &setCtx);
      if (setCtx.count > 0) {
        return setCtx.result;
      }
      cJSON_Delete(setCtx.result);

      // Empty/unrecognized object
      return cJSON_CreateArray();
    }
    default:
      return cJSON_CreateNull();
  }
}

LangSlot JsonParse(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }
  cJSON *root = cJSON_Parse(args[0].value.strVal);
  if (!root) {
    return api->MakeVoid();
  }
  LangSlot result = CjsonItemToSlot(api, root);
  cJSON_Delete(root);
  return result;
}

LangSlot JsonStringify(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeString("");
  }
  cJSON *root = SlotToCjsonItem(api, &args[0]);
  if (!root) {
    return api->MakeString("");
  }

  // If second argument is truthy (bool true or non-zero int), use compact format
  bool compact = false;
  if (argc >= 2) {
    if (args[1].type == LANG_SLOT_BOOL && args[1].value.boolVal) {
      compact = true;
    } else if (args[1].type == LANG_SLOT_INT && args[1].value.intVal != 0) {
      compact = true;
    }
  }

  char *jsonStr = compact ? cJSON_PrintUnformatted(root) : cJSON_Print(root);
  cJSON_Delete(root);
  if (!jsonStr) {
    return api->MakeString("");
  }
  LangSlot result = api->MakeString(jsonStr);
  free(jsonStr);
  return result;
}

LangSlot JsonDumps(LangModuleApi *api, LangSlot *args, int argc) {
  return JsonStringify(api, args, argc);
}

LangSlot JsonLoads(LangModuleApi *api, LangSlot *args, int argc) {
  return JsonParse(api, args, argc);
}