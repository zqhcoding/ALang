#include "re_adapter.h"
#include <mutex>
#include <unordered_map>
#define PCRE2_CODE_UNIT_WIDTH 8
#include "pcre2.h"
#include "utf8_util.h"
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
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
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }
// ========== Internal helpers ==========
// User-level flag definitions (matching Python re module)
#define RE_FLAG_I 1   // IGNORECASE
#define RE_FLAG_M 2   // MULTILINE
#define RE_FLAG_S 4   // DOTALL
#define RE_FLAG_A 8   // ASCII
#define RE_FLAG_X 16  // VERBOSE
static uint32_t MapToPcre2Flags(uint32_t userFlags) {
  uint32_t pcre2Flags = 0;
  if (userFlags & RE_FLAG_I) {
    pcre2Flags |= PCRE2_CASELESS;
  }
  if (userFlags & RE_FLAG_M) {
    pcre2Flags |= PCRE2_MULTILINE;
  }
  if (userFlags & RE_FLAG_S) {
    pcre2Flags |= PCRE2_DOTALL;
  }
  if (userFlags & RE_FLAG_X) {
    pcre2Flags |= PCRE2_EXTENDED;
  }
  (void)RE_FLAG_A;  // ASCII is the default (no PCRE2_UCP)
  return pcre2Flags;
}
static const char *GetStringArg(const LangSlot *args, int argc, int idx) {
  if (argc <= idx) {
    return nullptr;
  }
  if (args[idx].type != LANG_SLOT_STRING) {
    return nullptr;
  }
  return args[idx].value.strVal;
}
// A (pointer, byte-length) view of a string argument. VM-staged strings are
// length-carried and may contain embedded NUL bytes, so every PCRE2 hand-off
// works from the pair instead of a NUL-terminated guess.
struct StrView {
  const char *ptr = nullptr;
  size_t len = 0;
};
static bool GetStrArg(const LangSlot *args, int argc, int idx, StrView *out) {
  if (argc <= idx || args[idx].type != LANG_SLOT_STRING || args[idx].value.strVal == nullptr) {
    return false;
  }
  out->ptr = args[idx].value.strVal;
  out->len = LangSlotStrLen(&args[idx]);
  return true;
}
// Convert a PCRE2 byte offset into a codepoint (character) index by counting
// UTF-8 codepoints from the start of text up to byteOffset. Returns -1 if
// byteOffset is PCRE2_UNSET or beyond the text length.
static int64_t ByteOffsetToCodepoint(const char *text, size_t textLen, PCRE2_SIZE byteOffset) {
  if (byteOffset == PCRE2_UNSET || text == nullptr) {
    return -1;
  }
  if (byteOffset > textLen) {
    byteOffset = textLen;
  }
  size_t i = 0;
  int64_t cp = 0;
  while (i < byteOffset) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    size_t seqLen = 1;
    if (c < 0x80) {
      seqLen = 1;
    } else if (c >= 0xC2 && c <= 0xDF) {
      seqLen = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
      seqLen = 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
      seqLen = 4;
    } else {
      // invalid byte - count as one and advance
      seqLen = 1;
    }
    if (i + seqLen > byteOffset) {
      // sequence straddles the boundary - count this codepoint and stop
      break;
    }
    i += seqLen;
    ++cp;
  }
  return cp;
}
static constexpr uint32_t kKnownFlagBits = RE_FLAG_I | RE_FLAG_M | RE_FLAG_S | RE_FLAG_A | RE_FLAG_X;
// Flag arguments are validated, not defaulted: a non-int flags argument and
// unknown bits used to be silently dropped (a caller believing it requested
// IGNORECASE then matched case-sensitively).
static uint32_t GetFlagsChecked(LangModuleApi *api, const LangSlot *args, int argc, int index, const char *fn) {
  if (argc <= index || args[index].type == LANG_SLOT_VOID) {
    return 0;
  }
  if (args[index].type != LANG_SLOT_INT || args[index].value.intVal < 0) {
    RaiseErr(api, "TypeError", (std::string(fn) + ": flags must be a non-negative int").c_str());
    return 0;
  }
  uint32_t f = static_cast<uint32_t>(args[index].value.intVal);
  if ((f & ~kKnownFlagBits) != 0) {
    RaiseErr(api, "TypeError", (std::string(fn) + ": flags contain unknown bits").c_str());
    return 0;
  }
  return f;
}
static uint32_t GetFlags(LangModuleApi *api, const LangSlot *args, int argc) {
  return GetFlagsChecked(api, args, argc, 2, "re");
}
// sub/subn signature is (pattern, replacement, text[, flags]) — flags at index 3
static uint32_t GetSubFlags(LangModuleApi *api, const LangSlot *args, int argc) {
  return GetFlagsChecked(api, args, argc, 3, "re.sub");
}
// compile signature is (pattern[, flags]) — flags at index 1
static uint32_t GetCompileFlags(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return GetFlagsChecked(api, args, argc, 1, "re.compile");
}
// One UTF-8 sequence length at pos, invalid bytes counting as one unit (the
// same walk the VM uses), so zero-width match stepping never splits a
// multi-byte character into replacement fragments.
static size_t SeqLenAt(const char *s, size_t len, size_t pos) {
  unsigned char c = static_cast<unsigned char>(s[pos]);
  if (c < 0x80 || (c >= 0x80 && c < 0xC2) || c > 0xF4) {
    return 1;
  }
  if (c >= 0xF0) {
    return (pos + 4 <= len) ? 4 : 1;
  }
  if (c >= 0xE0) {
    return (pos + 3 <= len) ? 3 : 1;
  }
  return (pos + 2 <= len) ? 2 : 1;
}
static LangSlot MakeVoidResult() {
  LangSlot result;
  result.type = LANG_SLOT_VOID;
  return result;
}
static LangSlot MakeIntResult(int64_t val) {
  LangSlot result;
  result.type = LANG_SLOT_INT;
  result.value.intVal = val;
  return result;
}
// Throw RegexError carrying .pattern/.position/.errorCode
// .position is a codepoint index (B8) — erroffset from PCRE2 is a byte offset
// into the pattern, so convert it. Pass -1 when no offset applies.
static void RaiseRegexError(LangModuleApi *api, const char *pattern, int errcode, PCRE2_SIZE erroffset) {
  PCRE2_UCHAR buffer[256];
  pcre2_get_error_message(errcode, buffer, sizeof(buffer));
  int64_t cp = (erroffset == PCRE2_UNSET) ? -1 : ByteOffsetToCodepoint(pattern, strlen(pattern), erroffset);
  LangSlot patternSlot = MkStr(api, pattern);
  LangSlot posSlot = api->MakeInt(api, static_cast<long>(cp));
  LangSlot codeSlot = api->MakeInt(api, errcode);
  std::string msg = std::string("re: pattern error at position ") + std::to_string(cp) + ": " + (const char *)buffer;
  const char *names[] = {"pattern", "position", "errorCode"};
  LangSlot vals[] = {patternSlot, posSlot, codeSlot};
  RaiseErrEx(api, "RegexError", msg.c_str(), names, vals, 3);
}
// Report RegexError for match/substitute-time failures (no meaningful
// offset).
static void RaiseRegexRuntimeError(LangModuleApi *api, const char *pattern, int errcode, const char *fn) {
  PCRE2_UCHAR buffer[256];
  pcre2_get_error_message(errcode, buffer, sizeof(buffer));
  LangSlot patternSlot = MkStr(api, pattern);
  LangSlot posSlot = api->MakeInt(api, -1);
  LangSlot codeSlot = api->MakeInt(api, errcode);
  std::string msg = std::string("re.") + fn + ": " + (const char *)buffer;
  const char *names[] = {"pattern", "position", "errorCode"};
  LangSlot vals[] = {patternSlot, posSlot, codeSlot};
  RaiseErrEx(api, "RegexError", msg.c_str(), names, vals, 3);
}
// Compiled-pattern cache: match/search/fullMatch/split/sub compile through
// it so repeated calls with the same (flags, pattern) reuse one code. The
// cache mutex is held for the whole match operation (not just the lookup)
// so a purge can never free a code mid-match; regex work is coarse-grained
// so the serialization costs little. findIter compiles privately: its
// iterator outlives the call and must own its code.
static std::mutex g_compileCacheMutex;
static std::unordered_map<std::string, pcre2_code *> g_compileCache;
static pcre2_code *CompilePattern(LangModuleApi *api, StrView pattern, uint32_t userFlags) {
  int errcode;
  PCRE2_SIZE erroffset;
  uint32_t pcre2Flags = MapToPcre2Flags(userFlags) | PCRE2_UTF;
  pcre2_code *re = pcre2_compile((PCRE2_SPTR)pattern.ptr, pattern.len, pcre2Flags, &errcode, &erroffset, NULL);
  if (re == nullptr) {
    RaiseRegexError(api, pattern.ptr, errcode, erroffset);
    return nullptr;
  }
  return re;
}
// Exception-safe owner for a compiled pattern. DoSubstitute throws
// RegexRuntimeError on match errors, which would skip a bare pcre2_code_free
// at the call site and leak the compiled code; the guard frees it on scope
// exit, thrown or not.
struct Pcre2CodeGuard {
  pcre2_code *code;
  explicit Pcre2CodeGuard(pcre2_code *c) : code(c) {}
  ~Pcre2CodeGuard() {
    if (code != nullptr) {
      pcre2_code_free(code);
    }
  }
};
LangSlot ReMatchGroupDict(LangModuleApi *api, void *data, const LangSlot *args, int argc);
// Build a match object from pcre2 match data.
// Stores text, group count, and start/end offsets for all groups.
static LangSlot BuildMatchObject(LangModuleApi *api, StrView text, pcre2_match_data *md, LangSlot srcRegex) {
  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  uint32_t ovectorCount = pcre2_get_ovector_count(md);
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    return MakeVoidResult();
  }
  // Store original text; expose it publicly as .string (m.string). Length-
  // carried so a subject with embedded NULs round-trips intact.
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__text", strlen("__text")),
           api->MakeString(api, text.ptr, text.len), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "string", strlen("string")),
           api->MakeString(api, text.ptr, text.len), LANG_SET_PUT);
  // Source compiled RegexObject (.re); void when built by module-level functions.
  // The slot is a raw borrow of the receiver (api->Receiver(api)) - the module
  // holds no pin for it - so the back-reference must go through the
  // non-consuming sink; a consuming Set store would release a handout pin nobody took and
  // drift the regex refcount toward a premature free.
  if (srcRegex.type == LANG_SLOT_OBJECT) {
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "re", strlen("re")), srcRegex, LANG_SET_PUT);
  }
  // Store group count
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__gcount", strlen("__gcount")),
           MakeIntResult((long)ovectorCount), LANG_SET_PUT);
  // Store start/end for each group
  for (uint32_t i = 0; i < ovectorCount; ++i) {
    char keyBuf[32];
    snprintf(keyBuf, sizeof(keyBuf), "__g%u_start", i);
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, keyBuf, strlen(keyBuf)),
             MakeIntResult((long)ovector[2 * i]), LANG_SET_PUT);
    snprintf(keyBuf, sizeof(keyBuf), "__g%u_end", i);
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, keyBuf, strlen(keyBuf)),
             MakeIntResult((long)ovector[2 * i + 1]), LANG_SET_PUT);
  }
  // Register match object methods
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "group", strlen("group")),
           NewFn(api, ReMatchGroup, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "groups", strlen("groups")),
           NewFn(api, ReMatchGroups, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "start", strlen("start")),
           NewFn(api, ReMatchStart, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "end", strlen("end")),
           NewFn(api, ReMatchEnd, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "span", strlen("span")),
           NewFn(api, ReMatchSpan, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "groupDict", strlen("groupDict")),
           NewFn(api, ReMatchGroupDict, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
}
// Group lookup result: matched (possibly empty string) or unmatched.
struct GroupResult {
  bool matched;
  std::string str;
};
// Extract a group substring from a match object. An empty MATCH (start==end)
// is valid and returns matched=true with ""; only PCRE2_UNSET offsets mean
// the optional group did not participate in the match.
static GroupResult GetGroupEx(LangModuleApi *api, void *matchObj, int groupIdx) {
  LangSlot textSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__text", strlen("__text")), LANG_READ_HAND_OUT);
  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  if (startSlot.type != LANG_SLOT_INT || endSlot.type != LANG_SLOT_INT || textSlot.type != LANG_SLOT_STRING) {
    return {false, ""};
  }
  int64_t start = startSlot.value.intVal;
  int64_t end = endSlot.value.intVal;
  if (start < 0 || end < 0) {
    return {false, ""};  // PCRE2_UNSET: optional group did not match
  }
  const char *text = textSlot.value.strVal;
  return {true, std::string(text + start, (size_t)(end - start))};
}
// Execute a single match (for match/search/finditer)
static LangSlot ExecMatch(LangModuleApi *api, pcre2_code *re, StrView text, uint32_t options, PCRE2_SIZE startOffset,
                          LangSlot srcRegex) {
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    return MakeVoidResult();
  }
  int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, text.len, startOffset, options, md, NULL);
  if (rc < 0) {
    pcre2_match_data_free(md);
    // Only "no match" is a normal result: match/recursion limits and UTF
    // validity errors are failures, not empty answers (sub already throws).
    if (rc != PCRE2_ERROR_NOMATCH) {
      RaiseRegexRuntimeError(api, "", rc, "match");
    }
    return MakeVoidResult();
  }
  LangSlot result = BuildMatchObject(api, text, md, srcRegex);
  pcre2_match_data_free(md);
  return result;
}
// Cache-or-compile for the synchronous entry points: the returned code is
// owned by the cache and must NOT be freed by the caller. The mutex is held
// across the whole operation through CacheGuard (compile + match), which
// also makes purge safe against in-flight matches.
struct CacheGuard {
  std::lock_guard<std::mutex> lock;
  explicit CacheGuard() : lock(g_compileCacheMutex) {}
};
static pcre2_code *CachedCompile(LangModuleApi *api, StrView pattern, uint32_t flags) {
  std::string key = std::to_string(flags) + ":" + std::string(pattern.ptr, pattern.len);
  auto it = g_compileCache.find(key);
  if (it != g_compileCache.end()) {
    return it->second;
  }
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re != nullptr) {
    g_compileCache[key] = re;
  }
  return re;
}
// Shared core for module-level and compiled-regex search/match
static LangSlot DoMatch(LangModuleApi *api, StrView pattern, StrView text, uint32_t flags, LangSlot srcRegex) {
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  return ExecMatch(api, re, text, PCRE2_ANCHORED, 0, srcRegex);
}
static LangSlot DoSearch(LangModuleApi *api, StrView pattern, StrView text, uint32_t flags, LangSlot srcRegex) {
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  return ExecMatch(api, re, text, 0, 0, srcRegex);
}
static LangSlot DoFullMatch(LangModuleApi *api, StrView pattern, StrView text, uint32_t flags, LangSlot srcRegex) {
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    return MakeVoidResult();
  }
  // ANCHORED+ENDANCHORED force the whole-subject semantics while PCRE2 still
  // retries shorter alternations inside the anchored span (a|ab on "ab" must
  // succeed via "ab"); the unanchored first-match-then-check form returned
  // void whenever the leftmost match was not the full subject.
  int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, text.len, 0, PCRE2_ANCHORED | PCRE2_ENDANCHORED, md, NULL);
  if (rc < 0) {
    pcre2_match_data_free(md);
    if (rc != PCRE2_ERROR_NOMATCH) {
      RaiseRegexRuntimeError(api, pattern.ptr, rc, "fullMatch");
    }
    return MakeVoidResult();
  }
  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  if (ovector[0] != 0 || ovector[1] != text.len) {
    pcre2_match_data_free(md);
    return MakeVoidResult();
  }
  LangSlot result = BuildMatchObject(api, text, md, srcRegex);
  pcre2_match_data_free(md);
  return result;
}
// ========== Module-level function implementations ==========
LangSlot ReMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "match requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoMatch(api, pattern, text, flags, voidRegex);
}
LangSlot ReFullMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "fullMatch requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoFullMatch(api, pattern, text, flags, voidRegex);
}
LangSlot ReSearch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "search requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoSearch(api, pattern, text, flags, voidRegex);
}
LangSlot ReFindAll(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "findAll requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  size_t textLen = text.len;
  PCRE2_SIZE startOffset = 0;
  // The first match call UTF-validates the subject (patterns compile with
  // PCRE2_UTF); later iterations skip re-validation, which otherwise costs
  // O(subject) per match and makes the scan loop quadratic.
  uint32_t matchOpts = 0;
  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }
    // Pass the pre-computed subject length: a NUL-terminated hand-off makes
    // pcre2_match strlen() the whole subject on every iteration, turning
    // the match loop quadratic on large inputs (and truncating at the first
    // embedded NUL).
    int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, (PCRE2_SIZE)textLen, startOffset, matchOpts, md, NULL);
    if (rc < 0) {
      pcre2_match_data_free(md);
      if (rc != PCRE2_ERROR_NOMATCH) {
        RaiseRegexRuntimeError(api, pattern.ptr, rc, "findAll");
      }
      break;
    }
    matchOpts = PCRE2_NO_UTF_CHECK;
    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    if (rc == 1) {
      // No capturing groups: add full match string
      size_t len = (size_t)(ovector[1] - ovector[0]);
      std::string matchStr(text.ptr + ovector[0], len);
      api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, matchStr.data(), matchStr.size()),
               LANG_SET_APPEND);
    } else {
      // Has groups: add list of group strings
      LangSlot groupList = api->NewContainer(api, LANG_CONTAINER_LIST);
      for (int i = 1; i < rc; ++i) {
        if (ovector[2 * i] != PCRE2_UNSET) {
          size_t len = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
          std::string groupStr(text.ptr + ovector[2 * i], len);
          api->Set(api, groupList, api->MakeVoid(api), api->MakeString(api, groupStr.data(), groupStr.size()),
                   LANG_SET_APPEND);
        } else {
          api->Set(api, groupList, api->MakeVoid(api), api->MakeString(api, "", 0), LANG_SET_APPEND);
        }
      }
      api->Set(api, resultList, api->MakeVoid(api), groupList, LANG_SET_APPEND);
    }
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      // Zero-width match: advance one full UTF-8 sequence so the empty
      // fragment between characters never splits a multi-byte character
      // into replacement-byte pieces.
      startOffset += SeqLenAt(text.ptr, textLen, startOffset);
    }
    pcre2_match_data_free(md);
  }
  return resultList;
}
// Lazy findIter: state for the callback-driven iterator. The pattern is
// compiled once up front and the text is strdup'd — the iterator may outlive
// the calling frame, and nativeCtx must not hold GC references.
struct ReFindIterCtx {
  LangModuleApi *api;
  pcre2_code *re;
  char *text;
  size_t textLen;
  PCRE2_SIZE nextOffset;
  bool done;
};
static bool ReFindIterNext(LangModuleApi *api, void *userCtx, LangSlot *out) {
  auto *c = static_cast<ReFindIterCtx *>(userCtx);
  if (c->done || c->nextOffset > c->textLen) {
    return false;
  }
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(c->re, NULL);
  if (md == nullptr) {
    c->done = true;
    return false;
  }
  int rc = pcre2_match(c->re, (PCRE2_SPTR)c->text, c->textLen, c->nextOffset, 0, md, NULL);
  if (rc < 0) {
    pcre2_match_data_free(md);
    c->done = true;
    // Match/recursion limits and UTF errors are failures, not end-of-stream.
    if (rc != PCRE2_ERROR_NOMATCH) {
      RaiseRegexRuntimeError(api, "", rc, "findIter");
    }
    return false;
  }
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  *out = BuildMatchObject(api, StrView{c->text, c->textLen}, md, voidRegex);
  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  c->nextOffset = ovector[1];
  if (ovector[1] == ovector[0]) {
    c->nextOffset += SeqLenAt(c->text, c->textLen, c->nextOffset);
  }
  pcre2_match_data_free(md);
  return true;
}
static void ReFindIterDestroy(LangModuleApi *, void *userCtx) {
  auto *c = static_cast<ReFindIterCtx *>(userCtx);
  if (c->re != nullptr) {
    pcre2_code_free(c->re);
  }
  free(c->text);
  delete c;
}
// re.findIter(pattern, text[, flags]) -> lazy iterator of match objects
LangSlot ReFindIter(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "findIter requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  auto *ctx = new ReFindIterCtx();
  ctx->api = api;
  ctx->re = re;
  // The iterator outlives the call, so it owns a length-preserving copy of
  // the subject (strdup would truncate an embedded NUL).
  ctx->text = static_cast<char *>(malloc(text.len + 1));
  if (ctx->text == nullptr) {
    delete ctx;
    return MakeVoidResult();
  }
  memcpy(ctx->text, text.ptr, text.len);
  ctx->text[text.len] = '\0';
  ctx->textLen = text.len;
  ctx->nextOffset = 0;
  ctx->done = false;
  if (ctx->text == nullptr) {
    ReFindIterDestroy(api, ctx);
    return MakeVoidResult();
  }
  return api->NewIterator(api, ctx, ReFindIterNext, ReFindIterDestroy);
}
// Shared pcre2_substitute driver with PCRE2_SUBSTITUTE_OVERFLOW_LENGTH
// retry: the first call computes the required output size, so substitutions
// that expand beyond any fixed multiple of the input are no longer silently
// truncated. Runtime failures throw RegexError (.position = -1) instead of
// returning the original text / void.
struct SubResult {
  std::string out;
  int count;
};
static bool DoSubstitute(LangModuleApi *api, pcre2_code *re, StrView pattern, StrView text, StrView replacement,
                         const char *fn, SubResult *result) {
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    RaiseRegexRuntimeError(api, pattern.ptr, PCRE2_ERROR_NOMEMORY, fn);
    return false;
  }
  uint32_t subFlags = PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_EXTENDED | PCRE2_SUBSTITUTE_OVERFLOW_LENGTH;
  // Pass 1: size the output buffer (returns PCRE2_ERROR_NOMEMORY with the
  // required length in outLen).
  PCRE2_SIZE outLen = 0;
  int rc = pcre2_substitute(re, (PCRE2_SPTR)text.ptr, text.len, 0, subFlags, md, NULL, (PCRE2_SPTR)replacement.ptr,
                            replacement.len, NULL, &outLen);
  if (rc < 0 && rc != PCRE2_ERROR_NOMEMORY) {
    pcre2_match_data_free(md);
    RaiseRegexRuntimeError(api, pattern.ptr, rc, fn);
    return false;
  }
  std::vector<char> output(outLen + 1, '\0');
  PCRE2_SIZE finalLen = outLen;
  rc = pcre2_substitute(re, (PCRE2_SPTR)text.ptr, text.len, 0, subFlags, md, NULL, (PCRE2_SPTR)replacement.ptr,
                        replacement.len, reinterpret_cast<PCRE2_UCHAR *>(output.data()), &finalLen);
  int subCount = rc;
  pcre2_match_data_free(md);
  if (rc < 0) {
    RaiseRegexRuntimeError(api, pattern.ptr, rc, fn);
    return false;
  }
  result->out.assign(output.data(), finalLen);
  result->count = subCount;
  return true;
}
LangSlot ReSub(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 3) {
    RaiseErr(api, "TypeError", "sub requires (pattern: str, replacement: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  StrView pattern;
  StrView replacement;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &replacement) ||
      !GetStrArg(args, argc, 2, &text)) {
    RaiseErr(api, "TypeError", "sub requires (pattern: str, replacement: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetSubFlags(api, args, argc);
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  SubResult result;
  bool ok = DoSubstitute(api, re, pattern, text, replacement, "sub", &result);
  if (!ok) {
    return MakeVoidResult();
  }
  return api->MakeString(api, result.out.data(), result.out.size());
}
LangSlot ReSubN(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 3) {
    RaiseErr(api, "TypeError", "subn requires (pattern: str, replacement: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  StrView pattern;
  StrView replacement;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &replacement) ||
      !GetStrArg(args, argc, 2, &text)) {
    RaiseErr(api, "TypeError", "subn requires (pattern: str, replacement: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetSubFlags(api, args, argc);
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  SubResult result;
  bool ok = DoSubstitute(api, re, pattern, text, replacement, "subn", &result);
  if (!ok) {
    return MakeVoidResult();
  }
  // Return [result_string, count]
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, result.out.data(), result.out.size()),
           LANG_SET_APPEND);
  api->Set(api, resultList, api->MakeVoid(api), MakeIntResult((long)result.count), LANG_SET_APPEND);
  return resultList;
}
LangSlot ReSplit(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  StrView text;
  if (!GetStrArg(args, argc, 0, &pattern) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "split requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(api, args, argc);
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  size_t textLen = text.len;
  PCRE2_SIZE startOffset = 0;
  PCRE2_SIZE lastEnd = 0;
  // The first match call UTF-validates the subject (patterns compile with
  // PCRE2_UTF); later iterations skip re-validation, which otherwise costs
  // O(subject) per match and makes the scan loop quadratic.
  uint32_t matchOpts = 0;
  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }
    int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, textLen, startOffset, matchOpts, md, NULL);
    if (rc < 0) {
      // No-match ends the split; every other negative rc is an error the
      // other scan functions raise - the UTF-validation failure above all
      // (the first match validates the subject, later iterations skip it).
      // A silent break here returned the whole invalid subject as one
      // element while findAll/search/fullMatch/sub raised RegexError.
      if (rc != PCRE2_ERROR_NOMATCH) {
        pcre2_match_data_free(md);
        RaiseRegexRuntimeError(api, std::string(pattern.ptr, pattern.len).c_str(), rc, "split");
        return MakeVoidResult();
      }
      pcre2_match_data_free(md);
      break;
    }
    matchOpts = PCRE2_NO_UTF_CHECK;
    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    // Add text segment before this match
    size_t segLen = (size_t)(ovector[0] - lastEnd);
    std::string segment(text.ptr + lastEnd, segLen);
    api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, segment.data(), segment.size()),
             LANG_SET_APPEND);
    // Add group captures as separate elements (like Python's re.split)
    for (int i = 1; i < rc; ++i) {
      if (ovector[2 * i] != PCRE2_UNSET) {
        size_t groupLen = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
        std::string groupStr(text.ptr + ovector[2 * i], groupLen);
        api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, groupStr.data(), groupStr.size()),
                 LANG_SET_APPEND);
      }
    }
    lastEnd = ovector[1];
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      startOffset += SeqLenAt(text.ptr, textLen, startOffset);
    }
    pcre2_match_data_free(md);
  }
  // Add remaining text after last match
  if (lastEnd <= (PCRE2_SIZE)textLen) {
    size_t remainingLen = (size_t)((PCRE2_SIZE)textLen - lastEnd);
    std::string remaining(text.ptr + lastEnd, remainingLen);
    api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, remaining.data(), remaining.size()),
             LANG_SET_APPEND);
  }
  return resultList;
}
LangSlot ReCompile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  StrView pattern;
  if (!GetStrArg(args, argc, 0, &pattern)) {
    RaiseErr(api, "TypeError", "compile requires (pattern: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetCompileFlags(api, nullptr, args, argc);
  // Verify the pattern compiles; failure throws RegexError (SPEC fix)
  pcre2_code *test = CompilePattern(api, pattern, flags);
  if (test == nullptr) {
    return MakeVoidResult();
  }
  pcre2_code_free(test);
  // Create compiled regex object
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    return MakeVoidResult();
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__pattern", strlen("__pattern")),
           api->MakeString(api, pattern.ptr, pattern.len), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__flags", strlen("__flags")),
           MakeIntResult((long)flags), LANG_SET_PUT);
  // Public attributes (r.pattern / r.flags)
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pattern", strlen("pattern")),
           api->MakeString(api, pattern.ptr, pattern.len), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "flags", strlen("flags")),
           MakeIntResult((long)flags), LANG_SET_PUT);
  // No self-reference here: matches carry their own "re" back-reference
  // (BuildMatchObject stores the producing regex per match), so a strong
  // self-attr would make every compiled regex a one-member reference cycle -
  // unreachable but rc>0 once the user's binding dies (the exit census
  // reports it as a leak island).
  // Register methods on the compiled regex object
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "search", strlen("search")),
           NewFn(api, ReRegexSearch, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "match", strlen("match")),
           NewFn(api, ReRegexMatch, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "fullMatch", strlen("fullMatch")),
           NewFn(api, ReRegexFullMatch, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "findAll", strlen("findAll")),
           NewFn(api, ReRegexFindAll, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "findIter", strlen("findIter")),
           NewFn(api, ReRegexFindIter, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "sub", strlen("sub")),
           NewFn(api, ReRegexSub, nullptr, 2, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "subn", strlen("subn")),
           NewFn(api, ReRegexSubN, nullptr, 2, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "split", strlen("split")),
           NewFn(api, ReRegexSplit, nullptr, 1, nullptr), LANG_SET_PUT);
  return obj;
}
// ========== Match object method implementations ==========
// These are called from match_object.method() context.
// api->Receiver(api) is the match object.
LangSlot ReMatchGroup(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  int groupIdx = 0;
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID) {
    if (args[0].type != LANG_SLOT_INT || args[0].value.intVal < 0) {
      RaiseErr(api, "TypeError", "match.group() requires a non-negative int group index");
      return MakeVoidResult();
    }
    // Range-check in int64 BEFORE the narrowing cast: a group index of 2^32
    // silently truncated to 0 and returned the whole match.
    if (args[0].value.intVal > static_cast<int64_t>(INT32_MAX)) {
      RaiseErr(api, "IndexError",
               ("match.group() index out of range: " + std::to_string(args[0].value.intVal)).c_str());
      return MakeVoidResult();
    }
    groupIdx = (int)args[0].value.intVal;
  }
  // Out-of-range group index returns void
  LangSlot countSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__gcount", strlen("__gcount")), LANG_READ_HAND_OUT);
  int64_t gcount = (countSlot.type == LANG_SLOT_INT) ? countSlot.value.intVal : 0;
  if (groupIdx < 0 || groupIdx >= gcount) {
    return MakeVoidResult();
  }
  GroupResult gr = GetGroupEx(api, matchObj, groupIdx);
  // SPEC fix: an empty MATCH returns ""; only an unmatched OPTIONAL group
  // returns void.
  if (!gr.matched) {
    return MakeVoidResult();
  }
  return api->MakeString(api, gr.str.data(), gr.str.size());
}
LangSlot ReMatchGroups(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  LangSlot countSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__gcount", strlen("__gcount")), LANG_READ_HAND_OUT);
  int64_t gcount = (countSlot.type == LANG_SLOT_INT) ? countSlot.value.intVal : 0;
  // Optional default for unmatched groups (groups(default=void))
  bool hasDefault = false;
  LangSlot defaultSlot;
  if (argc >= 1) {
    defaultSlot = args[0];
    hasDefault = defaultSlot.type != LANG_SLOT_VOID;
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (long i = 1; i < gcount; ++i) {
    GroupResult gr = GetGroupEx(api, matchObj, (int)i);
    if (gr.matched) {
      api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, gr.str.data(), gr.str.size()),
               LANG_SET_APPEND);
    } else if (hasDefault) {
      api->Set(api, resultList, api->MakeVoid(api), defaultSlot, LANG_SET_APPEND);
    } else {
      api->Set(api, resultList, api->MakeVoid(api), MakeVoidResult(), LANG_SET_APPEND);
    }
  }
  return resultList;
}
// groupDict() — dict of capture groups keyed by index (1-based ints).
// Named-group support is pending; keys are numeric.
LangSlot ReMatchGroupDict(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  LangSlot countSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__gcount", strlen("__gcount")), LANG_READ_HAND_OUT);
  int64_t gcount = (countSlot.type == LANG_SLOT_INT) ? countSlot.value.intVal : 0;
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  for (long i = 1; i < gcount; ++i) {
    GroupResult gr = GetGroupEx(api, matchObj, (int)i);
    LangSlot key = api->MakeInt(api, i);
    LangSlot val = gr.matched ? api->MakeString(api, gr.str.data(), gr.str.size()) : MakeVoidResult();
    api->Set(api, dict, key, val, LANG_SET_PUT);
  }
  return dict;
}
LangSlot ReMatchStart(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    // Range-check in int64 BEFORE the narrowing cast: a group index of 2^32
    // silently truncated to 0 and returned the whole match.
    if (args[0].value.intVal > static_cast<int64_t>(INT32_MAX)) {
      RaiseErr(api, "IndexError",
               ("match.group() index out of range: " + std::to_string(args[0].value.intVal)).c_str());
      return MakeVoidResult();
    }
    groupIdx = (int)args[0].value.intVal;
  }
  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  if (startSlot.type == LANG_SLOT_INT) {
    if (startSlot.value.intVal < 0) {
      return startSlot;  // PCRE2_UNSET - return as-is
    }
    LangSlot textSlot =
      api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__text", strlen("__text")), LANG_READ_HAND_OUT);
    if (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr) {
      int64_t cp =
        ByteOffsetToCodepoint(textSlot.value.strVal, LangSlotStrLen(&textSlot), (PCRE2_SIZE)startSlot.value.intVal);
      return MakeIntResult(cp);
    }
    return startSlot;
  }
  return MakeVoidResult();
}
LangSlot ReMatchEnd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    // Range-check in int64 BEFORE the narrowing cast: a group index of 2^32
    // silently truncated to 0 and returned the whole match.
    if (args[0].value.intVal > static_cast<int64_t>(INT32_MAX)) {
      RaiseErr(api, "IndexError",
               ("match.group() index out of range: " + std::to_string(args[0].value.intVal)).c_str());
      return MakeVoidResult();
    }
    groupIdx = (int)args[0].value.intVal;
  }
  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  if (endSlot.type == LANG_SLOT_INT) {
    if (endSlot.value.intVal < 0) {
      return endSlot;  // PCRE2_UNSET - return as-is
    }
    LangSlot textSlot =
      api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__text", strlen("__text")), LANG_READ_HAND_OUT);
    if (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr) {
      int64_t cp =
        ByteOffsetToCodepoint(textSlot.value.strVal, LangSlotStrLen(&textSlot), (PCRE2_SIZE)endSlot.value.intVal);
      return MakeIntResult(cp);
    }
    return endSlot;
  }
  return MakeVoidResult();
}
LangSlot ReMatchSpan(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot matchObjSlot = api->Receiver(api);
  void *matchObj = LangSlotPtr(&matchObjSlot);
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    // Range-check in int64 BEFORE the narrowing cast: a group index of 2^32
    // silently truncated to 0 and returned the whole match.
    if (args[0].value.intVal > static_cast<int64_t>(INT32_MAX)) {
      RaiseErr(api, "IndexError",
               ("match.group() index out of range: " + std::to_string(args[0].value.intVal)).c_str());
      return MakeVoidResult();
    }
    groupIdx = (int)args[0].value.intVal;
  }
  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, keyBuf, strlen(keyBuf)), LANG_READ_HAND_OUT);
  LangSlot textSlot =
    api->Get(api, LangSlotObject(matchObj), api->MakeString(api, "__text", strlen("__text")), LANG_READ_HAND_OUT);
  size_t textLen =
    (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr) ? LangSlotStrLen(&textSlot) : 0;
  // Out-of-range group index or unset offsets yield (-1, -1) like Python.
  // Read .intVal only after the type check - reading the union on a non-int
  // slot was undefined behavior.
  int64_t startCp = -1;
  int64_t endCp = -1;
  if (startSlot.type == LANG_SLOT_INT && startSlot.value.intVal >= 0) {
    startCp = ByteOffsetToCodepoint(textSlot.value.strVal, textLen, (PCRE2_SIZE)startSlot.value.intVal);
  }
  if (endSlot.type == LANG_SLOT_INT && endSlot.value.intVal >= 0) {
    endCp = ByteOffsetToCodepoint(textSlot.value.strVal, textLen, (PCRE2_SIZE)endSlot.value.intVal);
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, resultList, api->MakeVoid(api), MakeIntResult(startCp), LANG_SET_APPEND);
  api->Set(api, resultList, api->MakeVoid(api), MakeIntResult(endCp), LANG_SET_APPEND);
  return resultList;
}
// ========== Compiled regex helper: extract pattern/flags from regex object ==========
static bool GetRegexPatternAndFlags(LangModuleApi *api, void *regexObj, StrView *pattern, uint32_t *flags) {
  LangSlot patternSlot =
    api->Get(api, LangSlotObject(regexObj), api->MakeString(api, "__pattern", strlen("__pattern")), LANG_READ_HAND_OUT);
  if (patternSlot.type != LANG_SLOT_STRING) {
    return false;
  }
  pattern->ptr = patternSlot.value.strVal;
  pattern->len = LangSlotStrLen(&patternSlot);
  LangSlot flagsSlot =
    api->Get(api, LangSlotObject(regexObj), api->MakeString(api, "__flags", strlen("__flags")), LANG_READ_HAND_OUT);
  *flags = (flagsSlot.type == LANG_SLOT_INT) ? (uint32_t)flagsSlot.value.intVal : 0;
  return true;
}
// ========== Compiled regex object method implementations ==========
// These are called from regex_object.method() context.
// api->Receiver(api) is the compiled regex object.
// args[0] is the string argument.
static bool GetRegexTextArg(const LangSlot *args, int argc, StrView *text) { return GetStrArg(args, argc, 0, text); }
LangSlot ReRegexSearch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  StrView text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    RaiseErr(api, "TypeError", "search requires a string argument");
    return MakeVoidResult();
  }
  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.ptrVal = regexObj;
  return DoSearch(api, pattern, text, flags, selfSlot);
}
LangSlot ReRegexMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  StrView text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    RaiseErr(api, "TypeError", "match requires a string argument");
    return MakeVoidResult();
  }
  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.ptrVal = regexObj;
  return DoMatch(api, pattern, text, flags, selfSlot);
}
LangSlot ReRegexFullMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  StrView text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    RaiseErr(api, "TypeError", "fullMatch requires a string argument");
    return MakeVoidResult();
  }
  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.ptrVal = regexObj;
  return DoFullMatch(api, pattern, text, flags, selfSlot);
}
LangSlot ReRegexFindAll(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  StrView text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    RaiseErr(api, "TypeError", "findAll requires a string argument");
    return MakeVoidResult();
  }
  // Re-implement findall with the extracted pattern/flags
  CacheGuard guard;
  pcre2_code *re = CachedCompile(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  size_t textLen = text.len;
  PCRE2_SIZE startOffset = 0;
  // The first match call UTF-validates the subject (patterns compile with
  // PCRE2_UTF); later iterations skip re-validation, which otherwise costs
  // O(subject) per match and makes the scan loop quadratic.
  uint32_t matchOpts = 0;
  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }
    int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, textLen, startOffset, matchOpts, md, NULL);
    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }
    matchOpts = PCRE2_NO_UTF_CHECK;
    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    if (rc == 1) {
      size_t len = (size_t)(ovector[1] - ovector[0]);
      std::string matchStr(text.ptr + ovector[0], len);
      api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, matchStr.data(), matchStr.size()),
               LANG_SET_APPEND);
    } else {
      LangSlot groupList = api->NewContainer(api, LANG_CONTAINER_LIST);
      for (int i = 1; i < rc; ++i) {
        if (ovector[2 * i] != PCRE2_UNSET) {
          size_t len = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
          std::string groupStr(text.ptr + ovector[2 * i], len);
          api->Set(api, groupList, api->MakeVoid(api), api->MakeString(api, groupStr.data(), groupStr.size()),
                   LANG_SET_APPEND);
        } else {
          api->Set(api, groupList, api->MakeVoid(api), api->MakeString(api, "", 0), LANG_SET_APPEND);
        }
      }
      api->Set(api, resultList, api->MakeVoid(api), groupList, LANG_SET_APPEND);
    }
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      startOffset += SeqLenAt(text.ptr, textLen, startOffset);
    }
    pcre2_match_data_free(md);
  }
  return resultList;
}
// Compiled-regex lazy findIter. Same state as the module-level version, plus
// the source regex object for m.re back-references. The regex is pinned via
// Retain for the iterator's lifetime: nativeCtx must not rely on GC
// reachability (the NewIterator contract), and between next() calls the
// only owners may be user locals that can go out of scope.
struct ReRegexFindIterCtx {
  LangModuleApi *api;
  pcre2_code *re;
  char *text;
  size_t textLen;
  PCRE2_SIZE nextOffset;
  bool done;
  void *regexObj;  // owning RegexObject (retained for the iterator lifetime)
};
static bool ReRegexFindIterNext(LangModuleApi *api, void *userCtx, LangSlot *out) {
  auto *c = static_cast<ReRegexFindIterCtx *>(userCtx);
  if (c->done || c->nextOffset > c->textLen) {
    return false;
  }
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(c->re, NULL);
  if (md == nullptr) {
    c->done = true;
    return false;
  }
  int rc = pcre2_match(c->re, (PCRE2_SPTR)c->text, c->textLen, c->nextOffset, 0, md, NULL);
  if (rc < 0) {
    pcre2_match_data_free(md);
    c->done = true;
    return false;
  }
  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.ptrVal = c->regexObj;
  *out = BuildMatchObject(api, StrView{c->text, c->textLen}, md, selfSlot);
  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  c->nextOffset = ovector[1];
  if (ovector[1] == ovector[0]) {
    c->nextOffset += SeqLenAt(c->text, c->textLen, c->nextOffset);
  }
  pcre2_match_data_free(md);
  return true;
}
static void ReRegexFindIterDestroy(LangModuleApi *api, void *userCtx) {
  auto *c = static_cast<ReRegexFindIterCtx *>(userCtx);
  if (c->re != nullptr) {
    pcre2_code_free(c->re);
  }
  if (c->regexObj != nullptr) {
    LangSlot selfSlot;
    selfSlot.type = LANG_SLOT_OBJECT;
    selfSlot.value.ptrVal = c->regexObj;
    api->Release(api, selfSlot);
  }
  free(c->text);
  delete c;
}
LangSlot ReRegexFindIter(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  StrView text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    RaiseErr(api, "TypeError", "findIter requires a string argument");
    return MakeVoidResult();
  }
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  // Pin the source regex for the iterator's lifetime (released in
  // ReRegexFindIterDestroy): the iterator ctx stores a raw pointer, and
  // nothing else guarantees the regex outlives the lazy iteration. Retain
  // adds its own reference to the raw receiver borrow.
  LangSlot retainSlot;
  retainSlot.type = LANG_SLOT_OBJECT;
  retainSlot.value.ptrVal = regexObj;
  api->Retain(api, retainSlot, nullptr);
  auto *ctx = new ReRegexFindIterCtx();
  ctx->api = api;
  ctx->re = re;
  // Length-preserving subject copy: the iterator outlives the call and the
  // subject may carry embedded NULs.
  ctx->text = static_cast<char *>(malloc(text.len + 1));
  ctx->textLen = text.len;
  ctx->nextOffset = 0;
  ctx->done = false;
  ctx->regexObj = regexObj;
  if (ctx->text == nullptr) {
    ReRegexFindIterDestroy(api, ctx);
    return MakeVoidResult();
  }
  memcpy(ctx->text, text.ptr, text.len);
  ctx->text[text.len] = '\0';
  return api->NewIterator(api, ctx, ReRegexFindIterNext, ReRegexFindIterDestroy);
}
LangSlot ReRegexSub(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (argc < 2) {
    RaiseErr(api, "TypeError", "sub requires (replacement: str, text: str)");
    return MakeVoidResult();
  }
  StrView replacement;
  StrView text;
  if (!GetStrArg(args, argc, 0, &replacement) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "sub requires (replacement: str, text: str)");
    return MakeVoidResult();
  }
  Pcre2CodeGuard guard{CompilePattern(api, pattern, flags)};
  if (guard.code == nullptr) {
    return MakeVoidResult();
  }
  SubResult result;
  bool ok = DoSubstitute(api, guard.code, pattern, text, replacement, "sub", &result);
  if (!ok) {
    return MakeVoidResult();
  }
  return api->MakeString(api, result.out.data(), result.out.size());
}
// RegexObject.subn(replacement, text) -> [resultString, count]: the object
// form of re.subn. Same substitution engine; SPEC lists it beside .sub.
LangSlot ReRegexSubN(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (argc < 2) {
    RaiseErr(api, "TypeError", "subn requires (replacement: str, text: str)");
    return MakeVoidResult();
  }
  StrView replacement;
  StrView text;
  if (!GetStrArg(args, argc, 0, &replacement) || !GetStrArg(args, argc, 1, &text)) {
    RaiseErr(api, "TypeError", "subn requires (replacement: str, text: str)");
    return MakeVoidResult();
  }
  Pcre2CodeGuard guard{CompilePattern(api, pattern, flags)};
  if (guard.code == nullptr) {
    return MakeVoidResult();
  }
  SubResult result;
  bool ok = DoSubstitute(api, guard.code, pattern, text, replacement, "subn", &result);
  if (!ok) {
    return MakeVoidResult();
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, result.out.data(), result.out.size()),
           LANG_SET_APPEND);
  api->Set(api, resultList, api->MakeVoid(api), MakeIntResult((long)result.count), LANG_SET_APPEND);
  return resultList;
}
LangSlot ReRegexSplit(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot regexObjSlot = api->Receiver(api);
  void *regexObj = LangSlotPtr(&regexObjSlot);
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }
  StrView pattern;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  StrView text;
  if (!GetStrArg(args, argc, 0, &text)) {
    RaiseErr(api, "TypeError", "split requires a string argument");
    return MakeVoidResult();
  }
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot resultList = api->NewContainer(api, LANG_CONTAINER_LIST);
  size_t textLen = text.len;
  PCRE2_SIZE startOffset = 0;
  PCRE2_SIZE lastEnd = 0;
  // The first match call UTF-validates the subject (patterns compile with
  // PCRE2_UTF); later iterations skip re-validation, which otherwise costs
  // O(subject) per match and makes the scan loop quadratic.
  uint32_t matchOpts = 0;
  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }
    int rc = pcre2_match(re, (PCRE2_SPTR)text.ptr, textLen, startOffset, matchOpts, md, NULL);
    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }
    matchOpts = PCRE2_NO_UTF_CHECK;
    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    size_t segLen = (size_t)(ovector[0] - lastEnd);
    std::string segment(text.ptr + lastEnd, segLen);
    api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, segment.data(), segment.size()),
             LANG_SET_APPEND);
    for (int i = 1; i < rc; ++i) {
      if (ovector[2 * i] != PCRE2_UNSET) {
        size_t groupLen = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
        std::string groupStr(text.ptr + ovector[2 * i], groupLen);
        api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, groupStr.data(), groupStr.size()),
                 LANG_SET_APPEND);
      }
    }
    lastEnd = ovector[1];
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      startOffset += SeqLenAt(text.ptr, textLen, startOffset);
    }
    pcre2_match_data_free(md);
  }
  if (lastEnd <= (PCRE2_SIZE)textLen) {
    size_t remainingLen = (size_t)((PCRE2_SIZE)textLen - lastEnd);
    std::string remaining(text.ptr + lastEnd, remainingLen);
    api->Set(api, resultList, api->MakeVoid(api), api->MakeString(api, remaining.data(), remaining.size()),
             LANG_SET_APPEND);
  }
  return resultList;
}
// ========== New functions ==========
// re.escape(string) — backslash-escape every non-alphanumeric ASCII char so
// the result matches the literal input (old-Python semantics).
LangSlot ReEscape(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  const char *str = GetStringArg(args, argc, 0);
  if (str == nullptr) {
    RaiseErr(api, "TypeError", "escape requires a string argument");
    return MakeVoidResult();
  }
  std::string out;
  for (const char *p = str; *p != '\0';) {
    unsigned char c = static_cast<unsigned char>(*p);
    if (c >= 0x80) {
      // Multi-byte UTF-8 codepoint: output the full sequence without
      // escaping. PCRE2 is compiled with PCRE2_UTF, which treats these as
      // literal codepoints — backslash-escaping each byte (e.g. \xE4\xB8
      // for a 3-byte codepoint) produces an invalid pattern that pcre2_compile rejects.
      int seqLen = 0;
      if ((c & 0xE0) == 0xC0) {
        seqLen = 2;
      } else if ((c & 0xF0) == 0xE0) {
        seqLen = 3;
      } else if ((c & 0xF8) == 0xF0) {
        seqLen = 4;
      } else {
        seqLen = 1;  // invalid lead byte; output as-is
      }
      for (int i = 0; i < seqLen && *p != '\0'; ++i) {
        out += *p++;
      }
    } else {
      bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
      if (!safe) {
        out += '\\';
      }
      out += static_cast<char>(c);
      ++p;
    }
  }
  return api->MakeString(api, out.data(), out.size());
}
// re.purge() clears the compiled-pattern cache.
LangSlot RePurge(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::lock_guard<std::mutex> lock(g_compileCacheMutex);
  for (auto &entry : g_compileCache) {
    pcre2_code_free(entry.second);
  }
  g_compileCache.clear();
  return api->MakeVoid(api);
}
