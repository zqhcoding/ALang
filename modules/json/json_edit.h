#ifndef __JSON_EDIT_H__
#define __JSON_EDIT_H__

#include "lang_module.h"

// Text-level JSONC edit API. The raw document text is the source of truth;
// comments and formatting outside of edited spans are preserved verbatim.
// All offsets exposed to ALang are codepoint indices.

// json.scan(text) -> structural tree with text spans (kind/start/end/...).
LangSlot JsonScan(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// json.locate(text, path) -> span dict for the value at path.
LangSlot JsonLocate(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// json.edit(text, edits) -> new text with non-overlapping spans replaced.
LangSlot JsonEdit(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// json.modify(text, ops) -> new text after applying set/add/remove operations.
LangSlot JsonModify(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __JSON_EDIT_H__
