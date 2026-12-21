#include "digest_adapter.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <cstdint>
#include <string>

namespace {

constexpr size_t kMaxDigestSize = 64;

void RaiseErr(LangModuleApi *api, const char *typeName, const std::string &msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg.c_str();
  api->RaiseError(api, &info);
}

// The bytes of a str or bytes argument; false for any other type.
bool ByteArg(const LangSlot &slot, std::string &out) {
  if (slot.type == LANG_SLOT_BYTES) {
    const auto *buf = static_cast<const LangBytesBuffer *>(slot.value.ptrVal);
    out.assign(buf->data, buf->len);
    return true;
  }
  if (slot.type == LANG_SLOT_STRING) {
    out.assign(slot.value.strVal, LangSlotStrLen(&slot));
    return true;
  }
  return false;
}

std::string ToHex(const unsigned char *data, size_t len) {
  static const char *kHex = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    out += kHex[data[i] >> 4];
    out += kHex[data[i] & 0x0F];
  }
  return out;
}

// One-shot digest; every EVP call here reports failure only on an internal
// error, which then surfaces as an OSError.
LangSlot Hash(LangModuleApi *api, const LangSlot *args, int argc, const char *name, const EVP_MD *md) {
  std::string input;
  if (argc != 1 || !ByteArg(args[0], input)) {
    RaiseErr(api, "TypeError", std::string("digest.") + name + " requires one str or bytes argument");
    return api->MakeVoid(api);
  }
  unsigned char out[kMaxDigestSize];
  unsigned int outLen = 0;
  if (EVP_Digest(input.data(), input.size(), out, &outLen, md, nullptr) != 1) {
    RaiseErr(api, "OSError", std::string("digest.") + name + " failed in the crypto library");
    return api->MakeVoid(api);
  }
  const std::string hex = ToHex(out, outLen);
  return api->MakeString(api, hex.data(), hex.size());
}

LangSlot Hmac(LangModuleApi *api, const LangSlot *args, int argc, const char *name, const EVP_MD *md) {
  std::string key;
  std::string input;
  if (argc != 2 || !ByteArg(args[0], key) || !ByteArg(args[1], input)) {
    RaiseErr(api, "TypeError", std::string("digest.") + name + " requires two str or bytes arguments");
    return api->MakeVoid(api);
  }
  unsigned char out[kMaxDigestSize];
  unsigned int outLen = 0;
  if (HMAC(md, key.data(), static_cast<int>(key.size()), reinterpret_cast<const unsigned char *>(input.data()),
           input.size(), out, &outLen) == nullptr) {
    RaiseErr(api, "OSError", std::string("digest.") + name + " failed in the crypto library");
    return api->MakeVoid(api);
  }
  const std::string hex = ToHex(out, outLen);
  return api->MakeString(api, hex.data(), hex.size());
}

}  // namespace

LangSlot DigestMd5(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hash(api, args, argc, "md5", EVP_md5());
}

LangSlot DigestSha1(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hash(api, args, argc, "sha1", EVP_sha1());
}

LangSlot DigestSha256(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hash(api, args, argc, "sha256", EVP_sha256());
}

LangSlot DigestSha512(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hash(api, args, argc, "sha512", EVP_sha512());
}

LangSlot DigestHmacSha256(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hmac(api, args, argc, "hmacSha256", EVP_sha256());
}

LangSlot DigestHmacSha512(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return Hmac(api, args, argc, "hmacSha512", EVP_sha512());
}
