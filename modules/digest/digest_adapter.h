// digest module: message digests and HMAC over OpenSSL's EVP interface.
#pragma once

#include "lang_module.h"

LangSlot DigestMd5(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DigestSha1(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DigestSha256(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DigestSha512(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DigestHmacSha256(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DigestHmacSha512(LangModuleApi *api, void *data, const LangSlot *args, int argc);
