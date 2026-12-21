#include "codec_adapter.h"
#include "gb18030_tables.h"

#include <cctype>
#include <cstdint>
#include <string>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

namespace {

constexpr uint32_t kReplacement = 0xFFFD;
constexpr uint32_t kEuro = 0x20AC;  // GB18030 single byte 0x80

// ---------- utf-8 ----------

// Byte length of the sequence starting at raw[i] by lead byte shape
// (mirrors the VM's Utf8CharByteLen: invalid/continuation bytes count 1).
size_t Utf8SeqLen(const std::string &raw, size_t i) {
  unsigned char c = static_cast<unsigned char>(raw[i]);
  // Mirror the VM decoder's sequence table exactly: C0/C1 (overlong heads),
  // F5-F7 (> U+10FFFF heads) and stray continuation bytes are single units,
  // so the shared decode/encode walks reject what the VM rejects.
  if (c >= 0xC2 && c <= 0xDF) {
    return 2;
  }
  if (c >= 0xE0 && c <= 0xEF) {
    return 3;
  }
  if (c >= 0xF0 && c <= 0xF4) {
    return 4;
  }
  return 1;
}

// Decode UTF-8 with replacement semantics identical to the builtin
// bytes.decode("utf-8") (replace mode): every invalid byte position
// becomes one U+FFFD and consumes a single byte.
void DecodeUtf8Replace(const std::string &raw, std::string &out) {
  size_t i = 0;
  const size_t len = raw.size();
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(raw[i]);
    if (c < 0x80) {
      out += static_cast<char>(c);
      ++i;
      continue;
    }
    size_t seqLen = Utf8SeqLen(raw, i);
    bool valid = seqLen >= 2 && i + seqLen <= len;
    if (valid) {
      for (size_t k = 1; k < seqLen; ++k) {
        unsigned char cc = static_cast<unsigned char>(raw[i + k]);
        if (cc < 0x80 || cc > 0xBF) {
          valid = false;
          break;
        }
      }
      if (valid) {
        unsigned char c1 = static_cast<unsigned char>(raw[i + 1]);
        if (seqLen == 2) {
          valid = c >= 0xC2;  // reject overlong 0xC0/0xC1
        } else if (seqLen == 3) {
          valid = !(c == 0xE0 && c1 < 0xA0) &&  // reject overlong
                  !(c == 0xED && c1 > 0x9F);    // reject surrogate range
        } else {
          valid = !(c == 0xF0 && c1 < 0x90) &&  // reject overlong
                  !(c == 0xF4 && c1 > 0x8F);    // reject > U+10FFFF
        }
      }
    }
    if (valid) {
      out.append(raw, i, seqLen);
      i += seqLen;
    } else {
      out += "\xEF\xBF\xBD";  // U+FFFD
      ++i;
    }
  }
}

void EncodeCp(std::string &out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

// ---------- utf-16 ----------

void DecodeUtf16(const std::string &raw, bool little, std::string &out) {
  size_t i = 0;
  const size_t len = raw.size();
  while (i + 1 < len) {
    uint32_t u = little ? (static_cast<unsigned char>(raw[i]) | (static_cast<unsigned char>(raw[i + 1]) << 8))
                        : (static_cast<unsigned char>(raw[i + 1]) | (static_cast<unsigned char>(raw[i]) << 8));
    if (u >= 0xD800 && u <= 0xDBFF && i + 3 < len) {
      uint32_t lo = little ? (static_cast<unsigned char>(raw[i + 2]) | (static_cast<unsigned char>(raw[i + 3]) << 8))
                           : (static_cast<unsigned char>(raw[i + 3]) | (static_cast<unsigned char>(raw[i + 2]) << 8));
      if (lo >= 0xDC00 && lo <= 0xDFFF) {
        EncodeCp(out, 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00));
        i += 4;
        continue;
      }
    }
    if (u >= 0xD800 && u <= 0xDFFF) {
      EncodeCp(out, kReplacement);  // unpaired surrogate
    } else {
      EncodeCp(out, u);
    }
    i += 2;
  }
  if (i < len) {
    EncodeCp(out, kReplacement);  // dangling trailing byte
  }
}

void EncodeUtf16(const std::string &utf8, bool little, std::string &out) {
  // Walk code points of the UTF-8 input (valid by construction: the VM
  // string layer guarantees well-formed sequences from its own decoders;
  // stray bytes decode to U+FFFD here rather than crashing).
  size_t i = 0;
  const size_t len = utf8.size();
  auto putUnit = [&](uint32_t u) {
    if (little) {
      out += static_cast<char>(u & 0xFF);
      out += static_cast<char>((u >> 8) & 0xFF);
    } else {
      out += static_cast<char>((u >> 8) & 0xFF);
      out += static_cast<char>(u & 0xFF);
    }
  };
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(utf8[i]);
    if (c < 0x80) {
      putUnit(c);
      i += 1;
      continue;
    }
    size_t seqLen = Utf8SeqLen(utf8, i);
    uint32_t cp = c & (seqLen == 2 ? 0x1F : (seqLen == 3 ? 0x0F : 0x07));
    bool ok = seqLen >= 2 && i + seqLen <= len;
    for (size_t k = 1; ok && k < seqLen; ++k) {
      unsigned char cc = static_cast<unsigned char>(utf8[i + k]);
      if ((cc & 0xC0) != 0x80) {
        ok = false;
        break;
      }
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (!ok) {
      // The output is UTF-16: the replacement character must be encoded in
      // the target encoding, not as raw UTF-8 bytes (EF BF BD leaked into
      // UTF-16 streams when the input carried invalid bytes).
      putUnit(kReplacement);
      i += 1;
      continue;
    }
    i += seqLen;
    if (cp >= 0xD800 && cp <= 0xDFFF) {
      putUnit(kReplacement);  // lone surrogate -> one replacement unit
      continue;
    }
    if (cp < 0x10000) {
      putUnit(cp);
    } else {
      uint32_t v = cp - 0x10000;
      putUnit(0xD800 + (v >> 10));
      putUnit(0xDC00 + (v & 0x3FF));
    }
  }
}

// ---------- gb18030 ----------

// Trail byte -> slot inside one lead's 190-entry row: 0x40..0x7E (63 slots)
// then 0x80..0xFE (127 slots). The high class starts at slot 63 with trail
// 0x80 - an 0x81 bias made trail 0x80 collide with trail 0x7E's slot, so one
// of the two code points was unreachable in both decode and encode.
int TrailIdx(int tr) { return tr <= 0x7E ? tr - 0x40 : 63 + (tr - 0x80); }

// Linear index -> code point via the four-byte ranges (0 = unmapped).
uint32_t RangeCpForLin(int32_t lin) {
  int lo = 0;
  int hi = GB18030_RANGE_COUNT - 1;
  int found = -1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (GB18030_RANGE_LIN[mid] <= lin) {
      found = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (found < 0 || lin >= GB18030_RANGE_LIN[found] + GB18030_RANGE_LEN[found]) {
    return 0;
  }
  return static_cast<uint32_t>(GB18030_RANGE_CP[found] + (lin - GB18030_RANGE_LIN[found]));
}

// Code point -> linear index via the four-byte ranges (-1 = unmapped).
// The ranges are monotonic in both index and code point.
int32_t LinForCp(uint32_t cp) {
  int lo = 0;
  int hi = GB18030_RANGE_COUNT - 1;
  int found = -1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (static_cast<uint32_t>(GB18030_RANGE_CP[mid]) <= cp) {
      found = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (found < 0 || cp >= static_cast<uint32_t>(GB18030_RANGE_CP[found] + GB18030_RANGE_LEN[found])) {
    return -1;
  }
  return GB18030_RANGE_LIN[found] + static_cast<int32_t>(cp) - GB18030_RANGE_CP[found];
}

// Unicode -> two-byte GBK form via the reverse table (0 = not in table).
uint16_t GbkReverse(uint32_t cp) {
  int lo = 0;
  int hi = GBK_REVERSE_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    uint16_t midCp = GBK_REVERSE_CP[mid];
    if (midCp == cp) {
      return GBK_REVERSE_CODE[mid];
    }
    if (midCp < cp) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return 0;
}

void DecodeGb18030(const std::string &raw, std::string &out) {
  size_t i = 0;
  const size_t len = raw.size();
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(raw[i]);
    if (c < 0x80) {
      out += static_cast<char>(c);
      ++i;
      continue;
    }
    if (c == 0x80) {
      EncodeCp(out, kEuro);
      ++i;
      continue;
    }
    if (c < 0x81 || c > 0xFE) {
      EncodeCp(out, kReplacement);  // 0x7F and 0xFF are unmapped
      ++i;
      continue;
    }
    if (i + 1 >= len) {
      EncodeCp(out, kReplacement);  // truncated lead
      ++i;
      continue;
    }
    unsigned char n = static_cast<unsigned char>(raw[i + 1]);
    if (n >= 0x30 && n <= 0x39) {
      // Four-byte form: b2/b4 are digits, b3 is a lead-range byte.
      bool quad = i + 3 < len && static_cast<unsigned char>(raw[i + 2]) >= 0x81 &&
                  static_cast<unsigned char>(raw[i + 2]) <= 0xFE && static_cast<unsigned char>(raw[i + 3]) >= 0x30 &&
                  static_cast<unsigned char>(raw[i + 3]) <= 0x39;
      if (!quad) {
        EncodeCp(out, kReplacement);
        ++i;
        continue;
      }
      int32_t lin = (static_cast<int32_t>(c - 0x81) * 10 + (n - 0x30)) * 1260 +
                    (static_cast<int32_t>(static_cast<unsigned char>(raw[i + 2])) - 0x81) * 10 +
                    (static_cast<unsigned char>(raw[i + 3]) - 0x30);
      uint32_t cp = RangeCpForLin(lin);
      EncodeCp(out, cp != 0 ? cp : kReplacement);
      i += 4;
      continue;
    }
    if ((n >= 0x40 && n <= 0x7E) || (n >= 0x80 && n <= 0xFE)) {
      uint16_t cp = GBK_TO_UNICODE[(c - 0x81) * 190 + TrailIdx(n)];
      if (cp != 0) {
        EncodeCp(out, cp);
      } else {
        EncodeCp(out, kReplacement);
      }
      i += 2;
      continue;
    }
    EncodeCp(out, kReplacement);  // invalid trail byte
    ++i;
  }
}

void EncodeGb18030(const std::string &utf8, std::string &out) {
  // Walk code points of the UTF-8 input (well-formed from the VM string
  // layer; stray bytes become U+FFFD rather than crashing).
  size_t i = 0;
  const size_t len = utf8.size();
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(utf8[i]);
    if (c < 0x80) {
      out += static_cast<char>(c);
      i += 1;
      continue;
    }
    size_t seqLen = Utf8SeqLen(utf8, i);
    uint32_t cp = c & (seqLen == 2 ? 0x1F : (seqLen == 3 ? 0x0F : 0x07));
    bool ok = seqLen >= 2 && i + seqLen <= len;
    for (size_t k = 1; ok && k < seqLen; ++k) {
      unsigned char cc = static_cast<unsigned char>(utf8[i + k]);
      if ((cc & 0xC0) != 0x80) {
        ok = false;
        break;
      }
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (!ok) {
      // The output is GB18030: emit the GB18030 encoding of U+FFFD
      // (84 31 A4 37), not its UTF-8 bytes.
      out += static_cast<char>(0x84);
      out += static_cast<char>(0x31);
      out += static_cast<char>(0xA4);
      out += static_cast<char>(0x37);
      i += 1;
      continue;
    }
    i += seqLen;
    if (cp >= 0xD800 && cp <= 0xDFFF) {
      EncodeCp(out, kReplacement);  // lone surrogate -> replacement char
      continue;
    }
    if (cp < 0x80) {
      out += static_cast<char>(cp);
      continue;
    }
    if (cp == kEuro) {
      out += static_cast<char>(0x80);
      continue;
    }
    if (cp < 0x10000) {
      uint16_t code = GbkReverse(cp);
      if (code != 0) {
        out += static_cast<char>((code >> 8) & 0xFF);
        out += static_cast<char>(code & 0xFF);
        continue;
      }
    }
    int32_t lin = LinForCp(cp);
    if (lin < 0) {
      lin = LinForCp(kReplacement);  // unmappable: encode the replacement char
    }
    if (lin >= 0) {
      int b1 = 0x81 + lin / 12600;
      int b2 = 0x30 + (lin / 1260) % 10;
      int b3 = 0x81 + (lin / 10) % 126;
      int b4 = 0x30 + lin % 10;
      out += static_cast<char>(b1);
      out += static_cast<char>(b2);
      out += static_cast<char>(b3);
      out += static_cast<char>(b4);
    }
  }
}

// ---------- name dispatch ----------

bool KnownName(const std::string &name) {
  return name == "utf-8" || name == "utf8" || name == "utf-16le" || name == "utf-16be" || name == "latin-1" ||
         name == "gb18030" || name == "base64" || name == "hex";
}

// base64 and hex are byte encodings rather than character sets: their
// argument order puts the name first, because encode takes bytes and decode
// takes text, the opposite of a character-set conversion.
bool IsByteEncoding(const std::string &name) { return name == "base64" || name == "hex"; }

std::string EncodeBase64(const std::string &raw) {
  static const char *kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((raw.size() + 2) / 3 * 4);
  size_t i = 0;
  while (i + 3 <= raw.size()) {
    const uint32_t triple = (static_cast<unsigned char>(raw[i]) << 16) | (static_cast<unsigned char>(raw[i + 1]) << 8) |
                            static_cast<unsigned char>(raw[i + 2]);
    out += kAlphabet[(triple >> 18) & 0x3F];
    out += kAlphabet[(triple >> 12) & 0x3F];
    out += kAlphabet[(triple >> 6) & 0x3F];
    out += kAlphabet[triple & 0x3F];
    i += 3;
  }
  const size_t rest = raw.size() - i;
  if (rest == 1) {
    const uint32_t triple = static_cast<unsigned char>(raw[i]) << 16;
    out += kAlphabet[(triple >> 18) & 0x3F];
    out += kAlphabet[(triple >> 12) & 0x3F];
    out += "==";
  } else if (rest == 2) {
    const uint32_t triple = (static_cast<unsigned char>(raw[i]) << 16) | (static_cast<unsigned char>(raw[i + 1]) << 8);
    out += kAlphabet[(triple >> 18) & 0x3F];
    out += kAlphabet[(triple >> 12) & 0x3F];
    out += kAlphabet[(triple >> 6) & 0x3F];
    out += '=';
  }
  return out;
}

int Base64Value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}

// Strict decoding: whitespace is skipped, every other character outside the
// alphabet is an error, and the padding must complete the last group.
bool DecodeBase64(const std::string &text, std::string &out, size_t &errorPos) {
  out.clear();
  uint32_t group = 0;
  int digits = 0;
  int padding = 0;
  for (size_t i = 0; i < text.size(); i++) {
    const char c = text[i];
    if (isspace(static_cast<unsigned char>(c))) {
      continue;
    }
    if (c == '=') {
      padding++;
      if (padding > 2 || digits < 2) {
        errorPos = i;
        return false;
      }
      continue;
    }
    if (padding > 0) {
      errorPos = i;
      return false;
    }
    const int value = Base64Value(c);
    if (value < 0) {
      errorPos = i;
      return false;
    }
    group = (group << 6) | static_cast<uint32_t>(value);
    digits++;
    if (digits == 4) {
      out += static_cast<char>((group >> 16) & 0xFF);
      out += static_cast<char>((group >> 8) & 0xFF);
      out += static_cast<char>(group & 0xFF);
      group = 0;
      digits = 0;
    }
  }
  if (digits == 1) {
    errorPos = text.size();
    return false;
  }
  if (digits == 2) {
    if (padding != 2) {
      errorPos = text.size();
      return false;
    }
    out += static_cast<char>((group >> 4) & 0xFF);
  } else if (digits == 3) {
    if (padding != 1) {
      errorPos = text.size();
      return false;
    }
    out += static_cast<char>((group >> 10) & 0xFF);
    out += static_cast<char>((group >> 2) & 0xFF);
  }
  return true;
}

std::string EncodeHex(const std::string &raw) {
  static const char *kHex = "0123456789abcdef";
  std::string out;
  out.reserve(raw.size() * 2);
  for (unsigned char c : raw) {
    out += kHex[c >> 4];
    out += kHex[c & 0x0F];
  }
  return out;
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

bool DecodeHex(const std::string &text, std::string &out, size_t &errorPos) {
  out.clear();
  if (text.size() % 2 != 0) {
    errorPos = text.size();
    return false;
  }
  for (size_t i = 0; i < text.size(); i += 2) {
    const int hi = HexValue(text[i]);
    if (hi < 0) {
      errorPos = i;
      return false;
    }
    const int lo = HexValue(text[i + 1]);
    if (lo < 0) {
      errorPos = i + 1;
      return false;
    }
    out += static_cast<char>((hi << 4) | lo);
  }
  return true;
}

}  // namespace

LangSlot CodecDecode(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Byte encodings: codec.decode(name, text) -> bytes.
  if (argc >= 2 && args[0].type == LANG_SLOT_STRING && args[1].type == LANG_SLOT_STRING) {
    const std::string name(args[0].value.strVal, LangSlotStrLen(&args[0]));
    if (IsByteEncoding(name)) {
      const std::string text(args[1].value.strVal, LangSlotStrLen(&args[1]));
      std::string out;
      size_t errorPos = 0;
      const bool ok = name == "base64" ? DecodeBase64(text, out, errorPos) : DecodeHex(text, out, errorPos);
      if (!ok) {
        RaiseErr(api, "ValueError",
                 ("codec: invalid " + name + " input at position " + std::to_string(errorPos)).c_str());
        return api->MakeVoid(api);
      }
      return api->MakeBytes(api, out.data(), out.size());
    }
  }
  if (argc < 2 || args[0].type != LANG_SLOT_BYTES || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "codec.decode requires (bytes, str), or a byte encoding name and text");
    return api->MakeVoid(api);
  }
  const auto *buf = static_cast<const LangBytesBuffer *>(args[0].value.ptrVal);
  std::string name(args[1].value.strVal, LangSlotStrLen(&args[1]));
  if (!KnownName(name)) {
    RaiseErr(api, "ValueError", ("codec: unknown encoding '" + name + "'").c_str());
    return api->MakeVoid(api);
  }
  std::string raw(buf->data, buf->len);
  std::string out;
  if (name == "utf-8" || name == "utf8") {
    DecodeUtf8Replace(raw, out);
  } else if (name == "utf-16le") {
    DecodeUtf16(raw, true, out);
  } else if (name == "utf-16be") {
    DecodeUtf16(raw, false, out);
  } else if (name == "latin-1") {
    for (unsigned char c : raw) {
      EncodeCp(out, c);
    }
  } else {
    DecodeGb18030(raw, out);
  }
  // Length-carried return: decoded text keeps embedded U+0000 bytes and the
  // slot records the true byte length (the encode side is bytes-safe as
  // well, so text with NULs round-trips through the pair).
  return api->MakeString(api, out.data(), out.size());
}

LangSlot CodecEncode(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Byte encodings: codec.encode(name, bytes) -> text.
  if (argc >= 2 && args[0].type == LANG_SLOT_STRING && args[1].type == LANG_SLOT_BYTES) {
    const std::string name(args[0].value.strVal, LangSlotStrLen(&args[0]));
    if (!IsByteEncoding(name)) {
      RaiseErr(api, "TypeError", "codec.encode: a character-set name takes (str, str)");
      return api->MakeVoid(api);
    }
    const auto *buf = static_cast<const LangBytesBuffer *>(args[1].value.ptrVal);
    const std::string raw(buf->data, buf->len);
    const std::string out = name == "base64" ? EncodeBase64(raw) : EncodeHex(raw);
    return api->MakeString(api, out.data(), out.size());
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "codec.encode requires (str, str), or a byte encoding name and bytes");
    return api->MakeVoid(api);
  }
  std::string name(args[1].value.strVal, LangSlotStrLen(&args[1]));
  if (!KnownName(name)) {
    RaiseErr(api, "ValueError", ("codec: unknown encoding '" + name + "'").c_str());
    return api->MakeVoid(api);
  }
  // Stage the payload through the VM-recorded byte length (LangSlotStrLen):
  // ALang strings carry embedded NULs and a C-string staging
  // would silently truncate every encode path at the first NUL byte.
  std::string utf8(args[0].value.strVal, LangSlotStrLen(&args[0]));
  std::string out;
  if (name == "utf-8" || name == "utf8") {
    out = utf8;
  } else if (name == "utf-16le") {
    EncodeUtf16(utf8, true, out);
  } else if (name == "utf-16be") {
    EncodeUtf16(utf8, false, out);
  } else if (name == "latin-1") {
    // U+FFFD has no latin-1 form; unmappable code points become '?'.
    size_t i = 0;
    const size_t len = utf8.size();
    while (i < len) {
      unsigned char c = static_cast<unsigned char>(utf8[i]);
      if (c < 0x80) {
        out += static_cast<char>(c);
        i += 1;
        continue;
      }
      size_t seqLen = Utf8SeqLen(utf8, i);
      bool ok = seqLen >= 2 && i + seqLen <= len;
      uint32_t cp = c & (seqLen == 2 ? 0x1F : (seqLen == 3 ? 0x0F : 0x07));
      for (size_t k = 1; ok && k < seqLen; ++k) {
        unsigned char cc = static_cast<unsigned char>(utf8[i + k]);
        if ((cc & 0xC0) != 0x80) {
          ok = false;
          break;
        }
        cp = (cp << 6) | (cc & 0x3F);
      }
      if (!ok) {
        // Invalid byte: one '?' per byte, and the walk advances one byte so
        // a malformed sequence's continuation bytes each get their own mark
        // instead of being swallowed by the nominal sequence length.
        out += '?';
        i += 1;
        continue;
      }
      i += seqLen;
      if (cp <= 0xFF) {
        out += static_cast<char>(cp);
      } else {
        out += '?';
      }
    }
  } else {
    EncodeGb18030(utf8, out);
  }
  return api->MakeBytes(api, out.data(), out.size());
}

LangSlot CodecNames(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 0) {
    RaiseErr(api, "TypeError", "codec.names requires no arguments");
    return api->MakeVoid(api);
  }
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  const char *names[] = {"utf-8", "utf-16le", "utf-16be", "latin-1", "gb18030", "base64", "hex"};
  for (const char *n : names) {
    api->Set(api, list, api->MakeVoid(api), MkStr(api, n), LANG_SET_APPEND);
  }
  return list;
}
