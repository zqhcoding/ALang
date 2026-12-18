#ifndef __CODEC_ADAPTER_H__
#define __CODEC_ADAPTER_H__

#include "lang_module.h"

// decode(b: bytes, name: str) -> str
LangSlot CodecDecode(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// encode(s: str, name: str) -> bytes
LangSlot CodecEncode(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// names() -> list[str]
LangSlot CodecNames(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __CODEC_ADAPTER_H__
