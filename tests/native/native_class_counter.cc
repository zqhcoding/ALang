#include "lang/api/lang_native_class.h"

static LangNcApi* gApi;

// Factory: creates Counter object from args[0] (or default 0).
static void CounterFactory(LangNcValue* args, int argCount,
                            LangNcValue* outAttrs, int attrCount) {
    if (attrCount >= 1) {
        if (argCount >= 1 && args[0].type != LANG_NC_VOID) {
            outAttrs[0] = args[0];
        } else {
            outAttrs[0] = gApi->MakeInt(0);
        }
    }
}

int LangNativeClassInit(LangNcApi* api) {
    gApi = api;
    static const char* attrNames[] = {"value"};
    return api->RegisterFactory("Counter", &CounterFactory, attrNames, 1);
}
