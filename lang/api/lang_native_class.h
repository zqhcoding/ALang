#ifndef LANG_NATIVE_CLASS_API_H
#define LANG_NATIVE_CLASS_API_H

#include <stdint.h>
#include <stddef.h>

#define LANG_NC_API_VERSION 1

#if (defined(_WIN32) || defined(__WIN32__) || defined(WIN32) || defined(__CYGWIN__))
#define AL_API __declspec(dllexport)
#else
#define AL_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Value types (matching internal SlotType enum values for direct cast)
#define LANG_NC_INT    2
#define LANG_NC_FLOAT  3
#define LANG_NC_BOOL   1
#define LANG_NC_STRING 4
#define LANG_NC_OBJECT 5
#define LANG_NC_VOID   6

typedef struct {
    int type;
    union {
        int64_t intVal;
        double floatVal;
        int boolVal;
        const char* strVal;
        void* objVal;
    } value;
} LangNcValue;

// C factory: processes args and fills outAttrs array (one entry per declared attr).
typedef void (*LangNcFactory)(LangNcValue* args, int argCount,
                               LangNcValue* outAttrs, int attrCount);

// Opaque API struct passed to LangNativeClassInit.
typedef struct LangNcApi LangNcApi;
struct LangNcApi {
    int version;

    // Register the factory for this class.
    // Should be called exactly once from LangNativeClassInit.
    // attrNames/attrCount describe the constructor parameter names.
    int (*RegisterFactory)(const char* name, LangNcFactory factory,
                           const char** attrNames, int attrCount);

    // Create a new GC-managed Object. Returns opaque handle for SetAttr.
    void* (*NewObject)();

    // Set an attribute on an object.
    void (*SetAttr)(void* obj, const char* name, LangNcValue value);

    // Wrap an Object handle as LangNcValue (type = LANG_NC_OBJECT).
    LangNcValue (*MakeObjectResult)(void* obj);

    // Create primitive LangNcValue values.
    LangNcValue (*MakeInt)(int64_t val);
    LangNcValue (*MakeFloat)(double val);
    LangNcValue (*MakeBool)(int val);
    LangNcValue (*MakeString)(const char* str);
    LangNcValue (*MakeVoid)();
};

// Every native class .so must export this symbol.
// Called once when the class is first instantiated (lazy load).
AL_API int LangNativeClassInit(LangNcApi* api);

#ifdef __cplusplus
}
#endif

#endif  // LANG_NATIVE_CLASS_API_H
