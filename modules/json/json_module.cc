#include "json_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "parse", JsonParse, 1);
  api->RegisterFunction(api, "stringify", JsonStringify, 1);
  api->RegisterFunction(api, "dumps", JsonDumps, 1);
  api->RegisterFunction(api, "loads", JsonLoads, 1);

  return 0;
}