#ifndef __JSON_ADAPTER_H__
#define __JSON_ADAPTER_H__

#include <string>

#include "lang_module.h"

LangSlot JsonParse(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot JsonStringify(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot JsonDumps(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot JsonLoads(LangModuleApi *api, void *data, const LangSlot *args, int argc);

struct cJSON;
// cJSON writes a shared error record even when the caller supplies parseEnd.
cJSON *JsonParseDocument(const char *text, size_t length, const char **parseEnd);

// Escape a raw UTF-8 string into a quoted JSON string literal (quotes included).
// The view may embed NUL bytes: control bytes escape as \u00xx instead of
// truncating the payload at the first one.
void JsonEscapeJsonString(std::string_view in, std::string &out);

// Render a double as a JSON number literal: integral values carry an explicit
// ".0" (sign preserved, -0.0 stays "-0.0") so the float/int type survives a
// round-trip; non-integral values use the shortest round-trip form; non-finite
// values render as "null" (they have no JSON number representation).
std::string JsonFormatDouble(double d);

// Render any LangSlot value as JSON text using an explicit indent unit string
// ("" = compact, "  " = two spaces, "\t" = tab, ...). depth is the starting
// nesting depth (0 for a top-level value); each nested container level adds
// one unit. Throws ValueError on circular references.
void JsonEncodeValueWithUnit(LangModuleApi *api, LangSlot *slot, const std::string &unit, int depth, std::string &out);

#endif  // __JSON_ADAPTER_H__
