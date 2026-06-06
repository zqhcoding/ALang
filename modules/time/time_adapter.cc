#include "time_adapter.h"

#include <chrono>
#include <ctime>
#include <cstring>
#include <thread>

LangSlot TimeTime(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(secs);
}

LangSlot TimeTimeNs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
  return api->MakeInt(static_cast<long>(ns));
}

LangSlot TimeSleep(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }
  double secs = 0.0;
  if (args[0].type == LANG_SLOT_FLOAT) {
    secs = args[0].value.floatVal;
  } else if (args[0].type == LANG_SLOT_INT) {
    secs = static_cast<double>(args[0].value.intVal);
  }
  std::this_thread::sleep_for(std::chrono::duration<double>(secs));
  return api->MakeVoid();
}

LangSlot TimeStrftime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_FLOAT) {
    return api->MakeString("");
  }
  time_t ts = static_cast<time_t>(args[1].value.floatVal);
  tm lt;
  localtime_r(&ts, &lt);
  char buf[256];
  strftime(buf, sizeof(buf), args[0].value.strVal, &lt);
  return api->MakeString(buf);
}

static LangSlot MakeTimeDict(LangModuleApi *api, tm *lt) {
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("year"), api->MakeInt(static_cast<long>(lt->tm_year + 1900)));
  api->DictPut(api, &dict, api->MakeString("month"), api->MakeInt(static_cast<long>(lt->tm_mon + 1)));
  api->DictPut(api, &dict, api->MakeString("day"), api->MakeInt(static_cast<long>(lt->tm_mday)));
  api->DictPut(api, &dict, api->MakeString("hour"), api->MakeInt(static_cast<long>(lt->tm_hour)));
  api->DictPut(api, &dict, api->MakeString("min"), api->MakeInt(static_cast<long>(lt->tm_min)));
  api->DictPut(api, &dict, api->MakeString("sec"), api->MakeInt(static_cast<long>(lt->tm_sec)));
  api->DictPut(api, &dict, api->MakeString("wday"), api->MakeInt(static_cast<long>(lt->tm_wday)));
  api->DictPut(api, &dict, api->MakeString("yday"), api->MakeInt(static_cast<long>(lt->tm_yday)));
  api->DictPut(api, &dict, api->MakeString("isdst"), api->MakeInt(static_cast<long>(lt->tm_isdst)));
  return dict;
}

LangSlot TimeLocaltime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FLOAT) {
    return api->MakeDict(api);
  }
  time_t ts = static_cast<time_t>(args[0].value.floatVal);
  tm lt;
  localtime_r(&ts, &lt);
  return MakeTimeDict(api, &lt);
}

LangSlot TimeGmtime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FLOAT) {
    return api->MakeDict(api);
  }
  time_t ts = static_cast<time_t>(args[0].value.floatVal);
  tm gt;
  gmtime_r(&ts, &gt);
  return MakeTimeDict(api, &gt);
}

LangSlot TimeClock(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::steady_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(secs);
}