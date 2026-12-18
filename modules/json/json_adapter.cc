#include "json_adapter.h"
#include "cJSON.h"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <mutex>
#include <string>
#include <vector>
#include <algorithm>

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

static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static thread_local std::string g_nulMarkerUtf8;

cJSON *JsonParseDocument(const char *text, size_t length, const char **parseEnd) {
  static std::mutex parseMutex;
  std::lock_guard<std::mutex> lock(parseMutex);
  return cJSON_ParseWithLengthOpts(text, length, parseEnd, /*require_null_terminated=*/0);
}

// cJSON exposes decoded strings as NUL-terminated buffers. Replace the JSON
// escape for an embedded NUL with a private-use code point before parsing, then
// restore that code point while copying the result into a length-carried slot.
// The replacement keeps cJSON's string boundary intact without changing the
// vendor parser.
static bool RewriteNulEscapes(const std::string &in, std::string &out) {
  out = in;
  unsigned int marker = 0xE000;
  while (marker <= 0xE0FF) {
    char escape[8];
    std::snprintf(escape, sizeof(escape), "\\u%04X", marker);
    if (in.find(escape) == std::string::npos) {
      break;
    }
    ++marker;
  }
  if (marker > 0xE0FF) {
    return false;
  }
  char replacement[8];
  std::snprintf(replacement, sizeof(replacement), "\\u%04X", marker);
  bool inString = false;
  bool changed = false;
  for (size_t i = 0; i + 5 < out.size(); ++i) {
    if (out[i] == '"' && (i == 0 || out[i - 1] != '\\')) {
      inString = !inString;
      continue;
    }
    if (inString && out.compare(i, 6, "\\u0000") == 0) {
      out.replace(i, 6, replacement, 6);
      changed = true;
      i += 5;
    }
  }
  if (changed) {
    const unsigned char bytes[] = {static_cast<unsigned char>(0xEE),
                                   static_cast<unsigned char>(0x80 + ((marker - 0xE000) >> 6)),
                                   static_cast<unsigned char>(0x80 + (marker & 0x3F))};
    g_nulMarkerUtf8.assign(reinterpret_cast<const char *>(bytes), sizeof(bytes));
  } else {
    g_nulMarkerUtf8.clear();
  }
  return true;
}

static LangSlot MkDecodedStr(LangModuleApi *api, const char *s) {
  if (s == nullptr || g_nulMarkerUtf8.empty()) {
    return MkStr(api, s != nullptr ? s : "");
  }
  std::string decoded;
  const size_t markerLen = g_nulMarkerUtf8.size();
  for (const char *p = s; *p != '\0';) {
    if (std::strncmp(p, g_nulMarkerUtf8.data(), markerLen) == 0) {
      decoded.push_back('\0');
      p += markerLen;
    } else {
      decoded.push_back(*p++);
    }
  }
  return api->MakeString(api, decoded.data(), decoded.size());
}

// Byte length of a string slot's payload: strLen when set, strlen fallback.
// VM-staged strings are length-carried and may embed NUL bytes, so every
// hand-off works from the pair instead of a NUL-terminated guess.
static inline size_t SlotStrLen(const LangSlot *s) {
  if (s->strLen != 0) {
    return s->strLen;
  }
  return s->value.strVal != nullptr ? strlen(s->value.strVal) : 0;
}

// ============================================================
// Error helper: JSONDecodeError with .position/.line/.col/.doc
// ============================================================
static LangSlot RaiseJsonDecodeError(LangModuleApi *api, const std::string &text, size_t byteOffset, const char *msg) {
  if (byteOffset > text.size()) {
    byteOffset = text.size();
  }
  // Compute 1-based line and column from the byte offset. The column counts
  // codepoints within the line (one UTF-8 sequence is one column step; a
  // byte walk inflated the column past the codepoint position on non-ASCII
  // lines); invalid bytes count as single units like the VM decoder.
  size_t line = 1;
  size_t col = 1;
  {
    size_t i = 0;
    while (i < byteOffset && i < text.size()) {
      if (text[i] == '\n') {
        ++line;
        col = 1;
        ++i;
        continue;
      }
      unsigned char c = static_cast<unsigned char>(text[i]);
      size_t seqLen = 1;
      if (c >= 0xF0 && c <= 0xF4) {
        seqLen = 4;
      } else if (c >= 0xE0 && c <= 0xEF) {
        seqLen = 3;
      } else if (c >= 0xC2 && c <= 0xDF) {
        seqLen = 2;
      }
      if (i + seqLen > byteOffset) {
        break;  // sequence straddles the error offset
      }
      ++col;
      i += seqLen;
    }
  }
  // B8: .position is a codepoint index (like all ALang offsets), not a byte
  // offset. The loop above already counted every codepoint in the text up to
  // the error offset, so col-1 within the line plus the line's start is not
  // needed - just count codepoints from the start of the document.
  size_t cpIndex = 0;
  {
    size_t i = 0;
    while (i < byteOffset && i < text.size()) {
      unsigned char c = static_cast<unsigned char>(text[i]);
      size_t seqLen = 1;
      if (c >= 0xC2 && c <= 0xDF) {
        seqLen = 2;
      } else if (c >= 0xE0 && c <= 0xEF) {
        seqLen = 3;
      } else if (c >= 0xF0 && c <= 0xF4) {
        seqLen = 4;
      }
      if (i + seqLen > byteOffset) {
        break;  // sequence straddles the error offset
      }
      i += seqLen;
      ++cpIndex;
    }
  }
  std::string located = std::string(msg) + " at position " + std::to_string(cpIndex) + " (line " +
                        std::to_string(line) + ", column " + std::to_string(col) + ")";
  LangSlot posSlot = api->MakeInt(api, static_cast<long>(cpIndex));
  LangSlot lineSlot = api->MakeInt(api, static_cast<long>(line));
  LangSlot colSlot = api->MakeInt(api, static_cast<long>(col));
  LangSlot docSlot = api->MakeString(api, text.data(), text.size());
  const char *names[] = {"position", "line", "col", "doc"};
  LangSlot vals[] = {posSlot, lineSlot, colSlot, docSlot};
  RaiseErrEx(api, "JSONDecodeError", located.c_str(), names, vals, 4);
  return api->MakeVoid(api);
}

// cJSON reports the position of the character it was reading after a trailing
// comma (the closing '}' or ']') rather than the comma itself. Step back over
// intervening whitespace so .position/.line/.col point at the offending comma.
static size_t AdjustTrailingCommaOffset(const std::string &s, size_t offset) {
  if (offset == 0 || offset >= s.size()) {
    return offset;
  }
  const char c = s[offset];
  if (c != '}' && c != ']') {
    return offset;
  }
  size_t j = offset;
  while (j > 0) {
    --j;
    if (s[j] == ',') {
      return j;
    }
    if (s[j] != ' ' && s[j] != '\t' && s[j] != '\r' && s[j] != '\n') {
      break;
    }
  }
  return offset;
}

// ============================================================
// JSONC preprocessor (jsonc=true): strip comments outside strings and
// remove trailing commas before '}' or ']'. NaN/Infinity are rejected.
// Returns false if a NaN/Infinity token is found.
// ============================================================
static bool JsonScanToken(const std::string &s, size_t &i, const char *word) {
  size_t len = strlen(word);
  if (s.compare(i, len, word) == 0) {
    // Must not be an identifier prefix match (e.g. "NaNx")
    char next = (i + len < s.size()) ? s[i + len] : '\0';
    if (!isalnum(static_cast<unsigned char>(next)) && next != '_') {
      i += len;
      return true;
    }
  }
  return false;
}

static bool StripJsoncNoise(const std::string &in, std::string &out, std::vector<size_t> *mapOut = nullptr,
                            size_t *failOffset = nullptr) {
  out.clear();
  out.reserve(in.size());
  if (mapOut != nullptr) {
    mapOut->clear();
    mapOut->reserve(in.size());
  }
  bool inString = false;
  for (size_t i = 0; i < in.size(); ++i) {
    char c = in[i];
    if (inString) {
      out += c;
      if (mapOut != nullptr) mapOut->push_back(i);
      if (c == '\\' && i + 1 < in.size()) {
        out += in[++i];
        if (mapOut != nullptr) mapOut->push_back(i);
      } else if (c == '"') {
        inString = false;
      }
      continue;
    }
    if (c == '"') {
      inString = true;
      out += c;
      if (mapOut != nullptr) mapOut->push_back(i);
      continue;
    }
    // Line comment
    if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
      while (i < in.size() && in[i] != '\n') {
        ++i;
      }
      if (i < in.size()) {
        out += '\n';
        if (mapOut != nullptr) mapOut->push_back(i);
      }
      continue;
    }
    // Block comment
    if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
      i += 2;
      while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) {
        ++i;
      }
      i++;  // point at '/'
      continue;
    }
    // NaN / Infinity always rejected
    if (JsonScanToken(in, i, "NaN") || JsonScanToken(in, i, "Infinity") || JsonScanToken(in, i, "-Infinity") ||
        JsonScanToken(in, i, "+Infinity")) {
      if (failOffset != nullptr) {
        *failOffset = i;
      }
      return false;
    }
    // Trailing comma: comma followed only by whitespace and comments then }
    // or ]. A comment between the comma and the brace used to keep the comma
    // alive (the stripped text then failed cJSON on the leftover comma).
    if (c == ',') {
      size_t j = i + 1;
      bool scanning = true;
      while (j < in.size() && scanning) {
        if (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n') {
          ++j;
        } else if (in[j] == '/' && j + 1 < in.size() && in[j + 1] == '/') {
          j += 2;
          while (j < in.size() && in[j] != '\n') {
            ++j;
          }
        } else if (in[j] == '/' && j + 1 < in.size() && in[j + 1] == '*') {
          j += 2;
          while (j + 1 < in.size() && !(in[j] == '*' && in[j + 1] == '/')) {
            ++j;
          }
          j = (j + 2 <= in.size()) ? j + 2 : in.size();
        } else {
          scanning = false;
        }
      }
      if (j < in.size() && (in[j] == '}' || in[j] == ']')) {
        continue;  // drop the trailing comma
      }
    }
    out += c;
    if (mapOut != nullptr) mapOut->push_back(i);
  }
  return true;
}

// ============================================================
// Decode: cJSON tree -> LangSlot
// ============================================================
// ===== Number fidelity (numbers survive a parse/stringify
// round-trip with both value and type intact) =====
// cJSON parses every number through strtod and keeps no literal text, so two
// literal shapes lose information: integers beyond 2^53 lose low bits before
// any int/float threshold can inspect them, and integral values written with
// an explicit fraction/exponent (1.0, 3e2) would collapse to int under the
// by-value decode. Candidates are swapped for marker string literals before
// the cJSON parse and restored to int/float slots afterwards. Number tokens
// only occur in value positions (JSON object keys are always quoted), so keys
// are never substituted.
// thread_local: the pointers name the CALLING thread's stack locals (the
// marker strings live in JsonParse's frame), and the decode callbacks run
// synchronously on the same thread. A process-level static let worker B's
// parse clear worker A's in-flight markers (ints decoding as strings) and
// dangle the stack pointer between workers.
static thread_local std::string *g_intMarker = nullptr;
static thread_local std::string *g_floatMarker = nullptr;

// True when the token is a pure integer literal whose magnitude exceeds 2^53
// (double precision boundary) and fits in int64. digits excludes any sign.
static bool IsInt64BeyondDouble(const char *s, size_t len, bool negative) {
  if (len == 0 || len > 19) {
    return false;  // empty or definitely out of int64 range (<= -2^63 / >= 2^63)
  }
  unsigned long long v = 0;
  for (size_t i = 0; i < len; ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < '0' || c > '9') {
      return false;
    }
    v = v * 10 + static_cast<unsigned long long>(c - '0');
  }
  if (negative) {
    v = (~v + 1);  // magnitude as unsigned; |v| > 2^53 is what matters
  }
  return v > 9007199254740992ULL;  // 2^53
}

// Walk `in` copying everything except number literals that need their
// original text for a faithful decode: pure-integer literals beyond the
// double boundary become "<intMarker><digits>" strings, and integral-valued
// literals with an explicit fraction/exponent become "<floatMarker><token>"
// strings. Returns true when at least one substitution happened. String
// literals (with escapes) are copied verbatim; in lenient (JSONC) mode
// comments are already stripped before this runs. `subToSrc` (when non-null)
// records, for every output byte, the source byte it represents so parse
// positions can be mapped back despite the length changes.
// Strict number/string token validation shared by both parse modes: cJSON's
// strtod accepts shapes JSON rejects (01, 1., 1e) and raw control bytes
// inside strings, so the document is checked before the tree build.
static bool ValidateJsonNumberAt(const std::string &s, size_t start, size_t &endOut) {
  const size_t n = s.size();
  size_t i = start;
  if (i < n && s[i] == '-') {
    ++i;
  }
  if (i >= n || s[i] < '0' || s[i] > '9') {
    return false;
  }
  if (s[i] == '0') {
    ++i;
    if (i < n && s[i] >= '0' && s[i] <= '9') {
      return false;  // leading zero (01)
    }
  } else {
    while (i < n && s[i] >= '0' && s[i] <= '9') {
      ++i;
    }
  }
  if (i < n && s[i] == '.') {
    ++i;
    if (i >= n || s[i] < '0' || s[i] > '9') {
      return false;  // trailing dot (1.)
    }
    while (i < n && s[i] >= '0' && s[i] <= '9') {
      ++i;
    }
  }
  if (i < n && (s[i] == 'e' || s[i] == 'E')) {
    ++i;
    if (i < n && (s[i] == '+' || s[i] == '-')) {
      ++i;
    }
    if (i >= n || s[i] < '0' || s[i] > '9') {
      return false;  // bare exponent (1e)
    }
    while (i < n && s[i] >= '0' && s[i] <= '9') {
      ++i;
    }
  }
  endOut = i;
  return true;
}

static bool ValidateJsonTokens(const std::string &s, const char **errMsg, size_t *errOffset) {
  const size_t n = s.size();
  size_t i = 0;
  bool inString = false;
  while (i < n) {
    const char c = s[i];
    if (inString) {
      if (static_cast<unsigned char>(c) < 0x20) {
        *errMsg = "parse: raw control byte inside a string";
        *errOffset = i;
        return false;
      }
      if (c == '\\') {
        i += (i + 1 < n) ? 2 : 1;
        continue;
      }
      if (c == '"') {
        inString = false;
      }
      ++i;
      continue;
    }
    if (c == '"') {
      inString = true;
      ++i;
      continue;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      size_t end = 0;
      if (!ValidateJsonNumberAt(s, i, end)) {
        *errMsg = "parse: invalid number literal";
        *errOffset = i;
        return false;
      }
      // A number token followed directly by another numeric continuation
      // (1.2.3, 1e2e3) is two tokens glued together - JSON has no such form.
      if (end < n && (s[end] == '.' || s[end] == 'e' || s[end] == 'E' || (s[end] >= '0' && s[end] <= '9'))) {
        *errMsg = "parse: invalid number literal";
        *errOffset = i;
        return false;
      }
      i = end;
      continue;
    }
    ++i;
  }
  return true;
}

static bool SubstituteNumberLiterals(const std::string &in, const std::string &intMarker,
                                     const std::string &floatMarker, std::string &out, std::vector<size_t> *subToSrc) {
  bool substituted = false;
  size_t i = 0;
  size_t n = in.size();
  auto emit = [&](char c, size_t srcIdx) {
    out += c;
    if (subToSrc != nullptr) {
      subToSrc->push_back(srcIdx);
    }
  };
  while (i < n) {
    char c = in[i];
    if (c == '"') {
      // Copy the string literal verbatim (never substitute inside strings).
      emit(c, i);
      ++i;
      while (i < n) {
        char sc = in[i];
        emit(sc, i);
        if (sc == '\\' && i + 1 < n) {
          emit(in[i + 1], i + 1);
          i += 2;
          continue;
        }
        ++i;
        if (sc == '"') {
          break;
        }
      }
      continue;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      // Number token: [-]digits[.digits][e[+-]digits]
      size_t start = i;
      size_t j = i;
      bool negative = false;
      if (in[j] == '-') {
        negative = true;
        ++j;
      }
      size_t digitsStart = j;
      while (j < n && in[j] >= '0' && in[j] <= '9') {
        ++j;
      }
      size_t digitsLen = j - digitsStart;
      bool pureInt = true;
      if (j < n && (in[j] == '.' || in[j] == 'e' || in[j] == 'E')) {
        pureInt = false;
      }
      // End of the number-ish run (both non-substituting paths copy it whole).
      size_t tokEnd = j;
      while (tokEnd < n && (strchr("0123456789+-.eE", in[tokEnd]) != nullptr)) {
        ++tokEnd;
      }
      if (pureInt && digitsLen > 0 && IsInt64BeyondDouble(in.c_str() + digitsStart, digitsLen, negative)) {
        std::string quoted = '"' + intMarker + in.substr(start, j - start) + '"';
        for (char qc : quoted) {
          emit(qc, start);
        }
        substituted = true;
        i = j;
        continue;
      }
      if (!pureInt && digitsLen > 0) {
        // Fraction/exponent literal: an integral int64-bounded value would be
        // collapsed to int by the by-value decode, so swap it for the float
        // marker. Non-integral values (1.5) already decode to float and
        // invalid runs (1.2.3, 1e) copy verbatim (validation fails later).
        std::string tok = in.substr(start, tokEnd - start);
        char *endp = nullptr;
        double v = strtod(tok.c_str(), &endp);
        if (endp == tok.c_str() + tok.size() && std::isfinite(v) && v == std::floor(v) && v >= -9223372036854775808.0 &&
            v < 9223372036854775808.0) {
          std::string quoted = '"' + floatMarker + tok + '"';
          for (char qc : quoted) {
            emit(qc, start);
          }
          substituted = true;
          i = tokEnd;
          continue;
        }
      }
      // Not substitutable: copy the whole token verbatim.
      for (size_t k = start; k < tokEnd; ++k) {
        emit(in[k], k);
      }
      i = tokEnd;
      continue;
    }
    emit(c, i);
    ++i;
  }
  return substituted;
}

// Restore an int-marker string to its int64 value; nullptr when the string is
// not an int-marker payload.
static const char *IntPayload(const char *valuestring) {
  if (g_intMarker == nullptr || valuestring == nullptr) {
    return nullptr;
  }
  const std::string &m = *g_intMarker;
  if (strncmp(valuestring, m.c_str(), m.size()) != 0) {
    return nullptr;
  }
  return valuestring + m.size();
}

// Restore a float-marker string to its double value; nullptr when the string
// is not a float-marker payload.
static const char *FloatPayload(const char *valuestring) {
  if (g_floatMarker == nullptr || valuestring == nullptr) {
    return nullptr;
  }
  const std::string &m = *g_floatMarker;
  if (strncmp(valuestring, m.c_str(), m.size()) != 0) {
    return nullptr;
  }
  return valuestring + m.size();
}

static LangSlot CjsonItemToSlot(LangModuleApi *api, cJSON *item) {
  if (!item) {
    return api->MakeVoid(api);
  }
  if (cJSON_IsTrue(item)) {
    return api->MakeBool(api, 1);
  }
  if (cJSON_IsFalse(item)) {
    return api->MakeBool(api, 0);
  }
  if (cJSON_IsNull(item)) {
    return api->MakeVoid(api);
  }
  if (cJSON_IsString(item)) {
    const char *floatLit = FloatPayload(item->valuestring);
    if (floatLit != nullptr) {
      return api->MakeFloat(api, strtod(floatLit, nullptr));
    }
    const char *intLit = IntPayload(item->valuestring);
    if (intLit != nullptr) {
      errno = 0;
      long long parsed = strtoll(intLit, nullptr, 10);
      if (errno != ERANGE) {
        return api->MakeInt(api, static_cast<int64_t>(parsed));
      }
      // Magnitude beyond int64: strtoll would silently clamp at the
      // boundary, so degrade to float exactly like the >= 2^64 token path
      return api->MakeFloat(api, strtod(intLit, nullptr));
    }
    return MkDecodedStr(api, item->valuestring);
  }
  if (cJSON_IsNumber(item)) {
    double d = item->valuedouble;
    // Int64-range integral values become int (no 1e15 cap: doubles >= 2^53
    // that pass the integral test are exactly representable); beyond the
    // int64 boundary they stay float.
    if (d >= -9223372036854775808.0 && d < 9223372036854775808.0 && d == floor(d)) {
      return api->MakeInt(api, static_cast<int64_t>(d));
    }
    return api->MakeFloat(api, d);
  }
  if (cJSON_IsArray(item)) {
    LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
    cJSON *child = item->child;
    while (child) {
      api->Set(api, list, api->MakeVoid(api), CjsonItemToSlot(api, child), LANG_SET_APPEND);
      child = child->next;
    }
    return list;
  }
  if (cJSON_IsObject(item)) {
    LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
    cJSON *child = item->child;
    while (child) {
      api->Set(api, dict, MkDecodedStr(api, child->string), CjsonItemToSlot(api, child), LANG_SET_PUT);
      child = child->next;
    }
    return dict;
  }
  return api->MakeVoid(api);
}

// ============================================================
// Encode: LangSlot -> JSON text (custom serializer for exact control of
// compact/indent/sortKeys; fixes the empty-dict -> "[]" bug because the
// container kind is introspected instead of inferred from entry counts).
// ============================================================
struct KVPair {
  std::string key;
  std::string value;
};

static void EncodeValue(LangModuleApi *api, const LangSlot *slot, const std::string &unit, int depth, bool sortKeys,
                        std::vector<const void *> &seen, std::string &out);

// Throw ValueError when a container re-entered itself during encoding.
static void RaiseCircularRef(LangModuleApi *api) {
  RaiseErr(api, "ValueError", "stringify: circular reference detected");
}

void JsonEscapeJsonString(std::string_view in, std::string &out) {
  out += '"';
  for (unsigned char c : in) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
}

std::string JsonFormatDouble(double d) {
  if (std::isnan(d) || std::isinf(d)) {
    return "null";  // non-finite values have no JSON representation
  }
  if (d == std::floor(d) && d >= -9223372036854775808.0 && d < 9223372036854775808.0) {
    // Integral values carry an explicit fraction so the float/int type
    // survives a round-trip; the zero sign is preserved (-0.0 -> "-0.0").
    if (d == 0.0) {
      return std::signbit(d) ? "-0.0" : "0.0";
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
    return std::string(buf) + ".0";
  }
  // Shortest round-trip form for non-integral values (0.1 -> "0.1" instead of
  // the %.17g digit noise). A non-integral double's shortest form always
  // carries '.' or an exponent, so the JSON number stays float-typed.
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), d);
  if (res.ec == std::errc()) {
    return std::string(buf, res.ptr);
  }
  char buf2[40];
  snprintf(buf2, sizeof(buf2), "%.17g", d);
  return buf2;
}

static void IndentTo(std::string &out, const std::string &unit, int depth) {
  if (!unit.empty()) {
    out += '\n';
    for (int i = 0; i < depth; ++i) {
      out += unit;
    }
  }
}

// Collect dict entries as sorted key/value text pairs when sortKeys is set
// EncodeValue recurses container-deep; the cap matches the parse side so
// stringify cannot overflow the native stack on deeply nested input.
static constexpr int kMaxEncodeDepth = 1000;

struct SortCtx {
  LangModuleApi *api;
  std::string unit;
  int depth;
  bool sortKeys;
  std::vector<const void *> &seen;
  std::vector<KVPair> pairs;
  // The iteration API forbids throwing across the callback boundary (the
  // element pin would leak); failures are recorded and rethrown after the
  // iteration returns.
  std::exception_ptr error;
};

static void DictEntryToString(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) {
  auto *c = static_cast<SortCtx *>(userCtx);
  try {
    std::string keyStr;
    if (key->type == LANG_SLOT_STRING) {
      keyStr.assign(key->value.strVal != nullptr ? key->value.strVal : "", SlotStrLen(key));
    } else if (key->type == LANG_SLOT_INT) {
      keyStr = std::to_string(key->value.intVal);
    } else if (key->type == LANG_SLOT_FLOAT) {
      keyStr = JsonFormatDouble(key->value.floatVal);
    } else {
      return;
    }
    KVPair p;
    p.key = keyStr;
    EncodeValue(c->api, val, c->unit, c->depth + 1, c->sortKeys, c->seen, p.value);
    c->pairs.push_back(std::move(p));
  } catch (...) {
    c->error = std::current_exception();
  }
}

struct ListEncCtx {
  LangModuleApi *api;
  std::string unit;
  int depth;
  bool sortKeys;
  std::vector<const void *> &seen;
  std::vector<std::string> items;
  std::exception_ptr error;
};

static void ListElemToString(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *c = static_cast<ListEncCtx *>(userCtx);
  try {
    std::string item;
    EncodeValue(c->api, elem, c->unit, c->depth + 1, c->sortKeys, c->seen, item);
    c->items.push_back(std::move(item));
  } catch (...) {
    c->error = std::current_exception();
  }
}

static void EncodeValue(LangModuleApi *api, const LangSlot *slot, const std::string &unit, int depth, bool sortKeys,
                        std::vector<const void *> &seen, std::string &out) {
  if (depth >= kMaxEncodeDepth) {
    RaiseErr(api, "ValueError", "stringify: nesting deeper than 1000 levels");
    return;
  }
  // Cycle guard: a container that contains itself would recurse forever.
  if (slot->type == LANG_SLOT_OBJECT && slot->value.objVal != nullptr) {
    for (const void *p : seen) {
      if (p == slot->value.objVal) {
        RaiseCircularRef(api);
        return;
      }
    }
  }
  switch (slot->type) {
    case LANG_SLOT_BOOL:
      out += slot->value.boolVal ? "true" : "false";
      return;
    case LANG_SLOT_INT:
      out += std::to_string(slot->value.intVal);
      return;
    case LANG_SLOT_FLOAT: {
      out += JsonFormatDouble(slot->value.floatVal);
      return;
    }
    case LANG_SLOT_STRING: {
      JsonEscapeJsonString(std::string_view(slot->value.strVal != nullptr ? slot->value.strVal : "", SlotStrLen(slot)),
                           out);
      return;
    }
    case LANG_SLOT_VOID:
      out += "null";
      return;
    case LANG_SLOT_OBJECT: {
      int kind = api->ContainerKind(api, slot->value.objVal);
      if (kind == 2) {
        // dict
        seen.push_back(slot->value.objVal);
        SortCtx ctx{api, unit, depth, sortKeys, seen, {}};
        LangSlot iterSlot13 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
        LangSlot iterKey13{};
        iterKey13.type = LANG_SLOT_VOID;
        LangSlot iterVal13{};
        iterVal13.type = LANG_SLOT_VOID;
        while (api->Next(api, iterSlot13, &iterKey13, &iterVal13)) {
          if ([](LangModuleApi *a, LangSlot *k, LangSlot *v, void *u) -> int {
                auto *c = static_cast<SortCtx *>(u);
                DictEntryToString(a, k, v, u);
                return c->error != nullptr ? 1 : 0;
              }(api, &iterKey13, &iterVal13, &ctx) != 0) {
            break;
          }
        };
        if (ctx.error != nullptr) {
          seen.pop_back();
          std::rethrow_exception(ctx.error);
        }
        if (sortKeys) {
          std::sort(ctx.pairs.begin(), ctx.pairs.end(), [](const KVPair &a, const KVPair &b) { return a.key < b.key; });
        }
        if (ctx.pairs.empty()) {
          out += "{}";
          seen.pop_back();
          return;
        }
        out += '{';
        for (size_t i = 0; i < ctx.pairs.size(); ++i) {
          if (i > 0) {
            out += ',';
          }
          IndentTo(out, unit, depth + 1);
          JsonEscapeJsonString(ctx.pairs[i].key, out);
          out += unit.empty() ? ":" : ": ";
          out += ctx.pairs[i].value;
        }
        IndentTo(out, unit, depth);
        out += '}';
        seen.pop_back();
        return;
      }
      if (kind == 1 || kind == 3) {
        // list or set (set serializes as array)
        seen.push_back(slot->value.objVal);
        ListEncCtx ctx{api, unit, depth, sortKeys, seen, {}};
        void *iterFn = kind == 1 ? (void *)1 : (void *)2;
        (void)iterFn;
        auto elemCallback = [](LangModuleApi *a, LangSlot *e, void *u) -> int {
          auto *c = static_cast<ListEncCtx *>(u);
          ListElemToString(a, e, u);
          return c->error != nullptr ? 1 : 0;
        };
        if (kind == 1) {
          LangSlot iterSlot14 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
          LangSlot iterKey14{};
          iterKey14.type = LANG_SLOT_VOID;
          LangSlot iterVal14{};
          iterVal14.type = LANG_SLOT_VOID;
          while (api->Next(api, iterSlot14, &iterKey14, &iterVal14)) {
            if (elemCallback(api, &iterVal14, &ctx) != 0) {
              break;
            }
          };
        } else {
          LangSlot iterSlot15 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
          LangSlot iterKey15{};
          iterKey15.type = LANG_SLOT_VOID;
          LangSlot iterVal15{};
          iterVal15.type = LANG_SLOT_VOID;
          while (api->Next(api, iterSlot15, &iterKey15, &iterVal15)) {
            if (elemCallback(api, &iterVal15, &ctx) != 0) {
              break;
            }
          };
        }
        if (ctx.error != nullptr) {
          seen.pop_back();
          std::rethrow_exception(ctx.error);
        }
        if (ctx.items.empty()) {
          out += "[]";
          seen.pop_back();
          return;
        }
        out += '[';
        for (size_t i = 0; i < ctx.items.size(); ++i) {
          if (i > 0) {
            out += ',';
          }
          IndentTo(out, unit, depth + 1);
          out += ctx.items[i];
        }
        IndentTo(out, unit, depth);
        out += ']';
        seen.pop_back();
        return;
      }
      // Plain object: serialize attributes? SPEC has no mapping — emit {}
      out += "{}";
      return;
    }
    default:
      out += "null";
      return;
  }
}

// ============================================================
// Module functions
// ============================================================

LangSlot JsonParse(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "parse requires a string argument");
    return api->MakeVoid(api);
  }
  std::string text(args[0].value.strVal, SlotStrLen(&args[0]));

  bool jsonc = true;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "parse: jsonc must be a bool");
      return api->MakeVoid(api);
    }
    jsonc = args[1].value.boolVal != 0;
  }

  std::string effective = text;
  std::vector<size_t> effToText;
  size_t noiseFailOffset = 0;
  if (jsonc) {
    if (!StripJsoncNoise(text, effective, &effToText, &noiseFailOffset)) {
      return RaiseJsonDecodeError(api, text, noiseFailOffset, "parse: NaN/Infinity are not valid JSON");
    }
  }

  std::string nulRewritten;
  RewriteNulEscapes(effective, nulRewritten);
  effective.swap(nulRewritten);

  const char *tokenErr = nullptr;
  size_t tokenErrOffset = 0;
  if (!ValidateJsonTokens(effective, &tokenErr, &tokenErrOffset)) {
    size_t mapped = tokenErrOffset;
    if (jsonc && !effToText.empty()) {
      if (mapped < effToText.size()) {
        mapped = effToText[mapped];
      }
    }
    return RaiseJsonDecodeError(api, text, mapped, tokenErr);
  }

  // Number-fidelity pass: swap literals whose faithful decode needs the
  // original text for marker strings: int64 integers beyond the double
  // boundary (cJSON's strtod would lose low bits) and integral-valued
  // fraction/exponent literals (the by-value decode would collapse them to
  // int). Both markers extend with '@' until absent from the document, so a
  // user string can never collide with a marker.
  std::string substituted;
  std::string intMarker = "@@AL:I64:";
  while (effective.find(intMarker) != std::string::npos) {
    intMarker += "@";
  }
  std::string floatMarker = "@@AL:F64:";
  while (effective.find(floatMarker) != std::string::npos) {
    floatMarker += "@";
  }
  std::vector<size_t> subToSrc;
  const bool hasSubs = SubstituteNumberLiterals(effective, intMarker, floatMarker, substituted, &subToSrc);
  const std::string &parseSrc = hasSubs ? substituted : effective;
  g_intMarker = hasSubs ? &intMarker : nullptr;
  g_floatMarker = hasSubs ? &floatMarker : nullptr;

  const char *parseEnd = nullptr;
  cJSON *root = JsonParseDocument(parseSrc.c_str(), parseSrc.size(), &parseEnd);
  bool usedSubstituted = hasSubs;
  if (!root && hasSubs) {
    // Report errors against the unsubstituted document so offsets/positions
    // match the text the caller handed over.
    usedSubstituted = false;
    g_intMarker = nullptr;
    g_floatMarker = nullptr;
    root = JsonParseDocument(effective.c_str(), effective.size(), &parseEnd);
  }

  // Strict mode (jsonc=false) rejects trailing non-whitespace data after a
  // valid value. Detected manually so cJSON's offset semantics (and the
  // trailing-comma adjustment below) stay identical across both modes.
  size_t trailingOffset = 0;
  if (root && !jsonc) {
    const char *end = usedSubstituted ? (parseSrc.c_str() + parseSrc.size()) : (effective.c_str() + effective.size());
    const char *p = parseEnd != nullptr ? parseEnd : end;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
      ++p;
    }
    if (p < end) {
      trailingOffset = usedSubstituted ? subToSrc[static_cast<size_t>(p - parseSrc.c_str())]
                                       : static_cast<size_t>(p - effective.c_str());
      cJSON_Delete(root);
      root = nullptr;
    }
  }

  if (!root) {
    size_t offset;
    if (!jsonc && trailingOffset != 0) {
      offset = trailingOffset;
    } else {
      offset = parseEnd != nullptr ? static_cast<size_t>(parseEnd - effective.c_str()) : 0;
      if (!jsonc) {
        // Strict mode: effective == text, so the offset maps directly to the
        // original text. Point it at the offending comma rather than cJSON's
        // post-comma detection position.
        offset = AdjustTrailingCommaOffset(text, offset);
      } else if (!effToText.empty()) {
        // Lenient mode: effective has comments/commas stripped, so cJSON's
        // offset is relative to effective, not text. Map it back to the
        // original text offset so position report is consistent with .doc.
        if (offset < effToText.size()) {
          offset = effToText[offset];
        }
      }
    }
    g_intMarker = nullptr;
    g_floatMarker = nullptr;
    g_nulMarkerUtf8.clear();
    return RaiseJsonDecodeError(api, text, offset, "parse: invalid JSON");
  }
  (void)usedSubstituted;
  LangSlot result = CjsonItemToSlot(api, root);
  g_intMarker = nullptr;
  g_floatMarker = nullptr;
  g_nulMarkerUtf8.clear();
  cJSON_Delete(root);
  return result;
}

LangSlot JsonStringify(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    RaiseErr(api, "TypeError", "stringify requires a value argument");
    return api->MakeString(api, "", 0);
  }
  // Signature: stringify(value, indent=void, sortKeys=false)
  int indent = 0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "stringify: indent must be an int or void");
      return api->MakeString(api, "", 0);
    }
    indent = args[1].value.intVal > 0 ? static_cast<int>(args[1].value.intVal) : 0;
  }
  bool sortKeys = false;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "stringify: sortKeys must be a bool");
      return api->MakeString(api, "", 0);
    }
    sortKeys = args[2].value.boolVal != 0;
  }
  // Top-level strictness: module namespaces / class instances and callables
  // have no JSON representation; serializing them as {} / null would mask
  // data loss behind a valid document (stringify table).
  // Nested occurrences keep the documented degradation (null / skipped).
  const LangSlot &top = args[0];
  if (top.type == LANG_SLOT_FUNCTION || top.type == LANG_SLOT_ITERATOR ||
      (top.type == LANG_SLOT_OBJECT && top.value.objVal != nullptr &&
       api->ContainerKind(api, top.value.objVal) == LANG_CONTAINER_NONE)) {
    RaiseErr(api, "TypeError", "stringify: value is not JSON serializable");
    return api->MakeString(api, "", 0);
  }

  std::vector<const void *> seen;
  std::string out;
  std::string unit;
  if (indent > 0) {
    unit.assign(static_cast<size_t>(indent), ' ');
  }
  EncodeValue(api, &args[0], unit, 0, sortKeys, seen, out);
  return api->MakeString(api, out.data(), out.size());
}

LangSlot JsonDumps(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return JsonStringify(api, data, args, argc);
}

LangSlot JsonLoads(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return JsonParse(api, data, args, argc);
}

void JsonEncodeValueWithUnit(LangModuleApi *api, LangSlot *slot, const std::string &unit, int depth, std::string &out) {
  std::vector<const void *> seen;
  EncodeValue(api, slot, unit, depth, false, seen, out);
}
