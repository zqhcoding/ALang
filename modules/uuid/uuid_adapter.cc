#include "uuid_adapter.h"

#include <cstdint>
#include <random>
#include <string>

namespace {

constexpr size_t kUuidBytes = 16;

void RaiseErr(LangModuleApi *api, const char *typeName, const std::string &msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg.c_str();
  api->RaiseError(api, &info);
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// Canonical text of the 16 bytes: lowercase hex in five groups.
std::string FormatBytes(const unsigned char *raw) {
  static const char *kHex = "0123456789abcdef";
  std::string out;
  out.reserve(36);
  for (size_t i = 0; i < kUuidBytes; i++) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      out += '-';
    }
    out += kHex[raw[i] >> 4];
    out += kHex[raw[i] & 0x0F];
  }
  return out;
}

}  // namespace

// uuid.v4() -> str. The random source is the operating system's; the
// version and variant fields are then set as RFC 4122 requires.
LangSlot UuidV4(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc != 0) {
    RaiseErr(api, "TypeError", "uuid.v4 takes no arguments");
    return api->MakeVoid(api);
  }
  unsigned char raw[kUuidBytes];
  std::random_device device;
  for (size_t i = 0; i < kUuidBytes; i += sizeof(unsigned)) {
    const unsigned word = device();
    for (size_t k = 0; k < sizeof(unsigned) && i + k < kUuidBytes; k++) {
      raw[i + k] = static_cast<unsigned char>((word >> (8 * k)) & 0xFF);
    }
  }
  raw[6] = static_cast<unsigned char>((raw[6] & 0x0F) | 0x40);
  raw[8] = static_cast<unsigned char>((raw[8] & 0x3F) | 0x80);
  const std::string text = FormatBytes(raw);
  return api->MakeString(api, text.data(), text.size());
}

// uuid.parse(str) -> bytes. Accepts the canonical form with hyphens and the
// 32-digit form without them, in either letter case.
LangSlot UuidParse(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "uuid.parse requires one str argument");
    return api->MakeVoid(api);
  }
  const std::string text(args[0].value.strVal, LangSlotStrLen(&args[0]));
  if (text.size() != 36 && text.size() != 32) {
    RaiseErr(api, "ValueError",
             "uuid.parse: expected 32 hex digits or the canonical 36-character form, got " +
               std::to_string(text.size()) + " characters");
    return api->MakeVoid(api);
  }
  unsigned char raw[kUuidBytes];
  size_t digits = 0;
  for (size_t i = 0; i < text.size(); i++) {
    const char c = text[i];
    if (c == '-') {
      if (text.size() != 36 || (i != 8 && i != 13 && i != 18 && i != 23)) {
        RaiseErr(api, "ValueError", "uuid.parse: unexpected '-' at position " + std::to_string(i));
        return api->MakeVoid(api);
      }
      continue;
    }
    const int value = HexValue(c);
    if (value < 0) {
      RaiseErr(api, "ValueError",
               "uuid.parse: not a hex digit at position " + std::to_string(i) + ": '" + std::string(1, c) + "'");
      return api->MakeVoid(api);
    }
    if (digits >= kUuidBytes * 2) {
      RaiseErr(api, "ValueError", "uuid.parse: too many hex digits");
      return api->MakeVoid(api);
    }
    if (digits % 2 == 0) {
      raw[digits / 2] = static_cast<unsigned char>(value << 4);
    } else {
      raw[digits / 2] = static_cast<unsigned char>(raw[digits / 2] | value);
    }
    digits++;
  }
  return api->MakeBytes(api, reinterpret_cast<const char *>(raw), kUuidBytes);
}

// uuid.format(bytes) -> str
LangSlot UuidFormat(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc != 1 || args[0].type != LANG_SLOT_BYTES) {
    RaiseErr(api, "TypeError", "uuid.format requires one bytes argument");
    return api->MakeVoid(api);
  }
  const auto *buf = static_cast<const LangBytesBuffer *>(args[0].value.ptrVal);
  if (buf->len != kUuidBytes) {
    RaiseErr(api, "ValueError", "uuid.format requires 16 bytes, got " + std::to_string(buf->len));
    return api->MakeVoid(api);
  }
  const std::string text = FormatBytes(reinterpret_cast<const unsigned char *>(buf->data));
  return api->MakeString(api, text.data(), text.size());
}
