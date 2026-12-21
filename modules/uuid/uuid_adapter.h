// uuid module: RFC 4122 version 4 identifiers as canonical strings.
#pragma once

#include "lang_module.h"

LangSlot UuidV4(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot UuidParse(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot UuidFormat(LangModuleApi *api, void *data, const LangSlot *args, int argc);
