#include "re_adapter.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include "pcre2.h"

#include "utf8_util.h"
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>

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

static const char *GetStringArg(LangSlot *args, int argc, int idx) {
  if (argc <= idx) {
    return nullptr;
  }
  if (args[idx].type != LANG_SLOT_STRING) {
    return nullptr;
  }
  return args[idx].value.strVal;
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

static uint32_t GetFlags(LangSlot *args, int argc) {
  if (argc >= 3 && args[2].type == LANG_SLOT_INT) {
    return (uint32_t)args[2].value.intVal;
  }
  return 0;
}

// sub/subn signature is (pattern, replacement, text[, flags]) — flags at index 3
static uint32_t GetSubFlags(LangSlot *args, int argc) {
  if (argc >= 4 && args[3].type == LANG_SLOT_INT) {
    return (uint32_t)args[3].value.intVal;
  }
  return 0;
}

// compile signature is (pattern[, flags]) — flags at index 1
static uint32_t GetCompileFlags(LangSlot *args, int argc) {
  if (argc >= 2 && args[1].type == LANG_SLOT_INT) {
    return (uint32_t)args[1].value.intVal;
  }
  return 0;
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

// Throw RegexError carrying .pattern/.position/.errorCode per SPEC 12.3.1.
static void ThrowRegexError(LangModuleApi *api, const char *pattern, int errcode, PCRE2_SIZE erroffset) {
  PCRE2_UCHAR buffer[256];
  pcre2_get_error_message(errcode, buffer, sizeof(buffer));
  LangSlot patternSlot = api->MakeString(pattern);
  LangSlot posSlot = api->MakeInt(static_cast<long>(erroffset));
  LangSlot codeSlot = api->MakeInt(errcode);
  std::string msg = std::string("re: pattern error at position ") + std::to_string((size_t)erroffset) + ": " +
                    (const char *)buffer;
  const char *names[] = {"pattern", "position", "errorCode"};
  LangSlot vals[] = {patternSlot, posSlot, codeSlot};
  api->ThrowTypedErrorEx(api, "RegexError", msg.c_str(), names, vals, 3);
}

static pcre2_code *CompilePattern(LangModuleApi *api, const char *pattern, uint32_t userFlags) {
  int errcode;
  PCRE2_SIZE erroffset;
  uint32_t pcre2Flags = MapToPcre2Flags(userFlags) | PCRE2_UTF;
  pcre2_code *re =
      pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED, pcre2Flags, &errcode, &erroffset, NULL);
  if (re == nullptr) {
    ThrowRegexError(api, pattern, errcode, erroffset);
    return nullptr;
  }
  return re;
}

LangSlot ReMatchGroupDict(LangModuleApi *api, LangSlot *args, int argc);

// Build a match object from pcre2 match data.
// Stores text, group count, and start/end offsets for all groups.
static LangSlot BuildMatchObject(LangModuleApi *api, const char *text, pcre2_match_data *md,
                                 LangSlot srcRegex) {
  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  uint32_t ovectorCount = pcre2_get_ovector_count(md);

  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    return MakeVoidResult();
  }

  // Store original text; expose it publicly as .string per SPEC (m.string)
  api->SetAttr(api, obj.value.objVal, "__text", api->MakeString(text));
  api->SetAttr(api, obj.value.objVal, "string", api->MakeString(text));
  // Source compiled RegexObject (.re); void when built by module-level functions
  if (srcRegex.type == LANG_SLOT_OBJECT) {
    api->SetAttr(api, obj.value.objVal, "re", srcRegex);
  }

  // Store group count
  api->SetAttr(api, obj.value.objVal, "__gcount", MakeIntResult((long)ovectorCount));

  // Store start/end for each group
  for (uint32_t i = 0; i < ovectorCount; ++i) {
    char keyBuf[32];
    snprintf(keyBuf, sizeof(keyBuf), "__g%u_start", i);
    api->SetAttr(api, obj.value.objVal, keyBuf, MakeIntResult((long)ovector[2 * i]));

    snprintf(keyBuf, sizeof(keyBuf), "__g%u_end", i);
    api->SetAttr(api, obj.value.objVal, keyBuf, MakeIntResult((long)ovector[2 * i + 1]));
  }

  // Register match object methods
  api->RegisterObjectMethod(api, obj.value.objVal, "group", ReMatchGroup, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "groups", ReMatchGroups, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "start", ReMatchStart, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "end", ReMatchEnd, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "span", ReMatchSpan, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "groupDict", ReMatchGroupDict, 0);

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
  LangSlot textSlot = api->GetAttr(api, matchObj, "__text");
  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot = api->GetAttr(api, matchObj, keyBuf);
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot = api->GetAttr(api, matchObj, keyBuf);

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
static LangSlot ExecMatch(LangModuleApi *api, pcre2_code *re, const char *text, uint32_t options,
                          PCRE2_SIZE startOffset, LangSlot srcRegex) {
  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    return MakeVoidResult();
  }

  int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, options, md, NULL);

  if (rc < 0) {
    pcre2_match_data_free(md);
    return MakeVoidResult();
  }

  LangSlot result = BuildMatchObject(api, text, md, srcRegex);
  pcre2_match_data_free(md);
  return result;
}

// Shared core for module-level and compiled-regex search/match
static LangSlot DoMatch(LangModuleApi *api, const char *pattern, const char *text, uint32_t flags,
                        LangSlot srcRegex) {
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot result = ExecMatch(api, re, text, PCRE2_ANCHORED, 0, srcRegex);
  pcre2_code_free(re);
  return result;
}

static LangSlot DoSearch(LangModuleApi *api, const char *pattern, const char *text, uint32_t flags,
                         LangSlot srcRegex) {
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }
  LangSlot result = ExecMatch(api, re, text, 0, 0, srcRegex);
  pcre2_code_free(re);
  return result;
}

static LangSlot DoFullMatch(LangModuleApi *api, const char *pattern, const char *text, uint32_t flags,
                            LangSlot srcRegex) {
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, 0, 0, md, NULL);

  if (rc < 0) {
    pcre2_match_data_free(md);
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
  size_t textLen = strlen(text);

  if (ovector[0] != 0 || ovector[1] != textLen) {
    pcre2_match_data_free(md);
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  LangSlot result = BuildMatchObject(api, text, md, srcRegex);
  pcre2_match_data_free(md);
  pcre2_code_free(re);
  return result;
}

// ========== Module-level function implementations ==========

LangSlot ReMatch(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    api->ThrowTypedError(api, "TypeError", "match requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoMatch(api, pattern, text, flags, voidRegex);
}

LangSlot ReFullMatch(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    api->ThrowTypedError(api, "TypeError", "fullMatch requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoFullMatch(api, pattern, text, flags, voidRegex);
}

LangSlot ReSearch(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    api->ThrowTypedError(api, "TypeError", "search requires (pattern: str, text: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);
  LangSlot voidRegex;
  voidRegex.type = LANG_SLOT_VOID;
  return DoSearch(api, pattern, text, flags, voidRegex);
}

LangSlot ReFindAll(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);

    if (rc == 1) {
      // No capturing groups: add full match string
      size_t len = (size_t)(ovector[1] - ovector[0]);
      std::string matchStr(text + ovector[0], len);
      api->ListAppend(api, &resultList, api->MakeString(matchStr.c_str()));
    } else {
      // Has groups: add list of group strings
      LangSlot groupList = api->MakeList(api);
      for (int i = 1; i < rc; ++i) {
        if (ovector[2 * i] != PCRE2_UNSET) {
          size_t len = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
          std::string groupStr(text + ovector[2 * i], len);
          api->ListAppend(api, &groupList, api->MakeString(groupStr.c_str()));
        } else {
          api->ListAppend(api, &groupList, api->MakeString(""));
        }
      }
      api->ListAppend(api, &resultList, groupList);
    }

    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;  // Avoid infinite loop on zero-length match
    }

    pcre2_match_data_free(md);
  }

  pcre2_code_free(re);
  return resultList;
}

LangSlot ReFindIter(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    LangSlot voidRegex;
    voidRegex.type = LANG_SLOT_VOID;
    LangSlot matchObj = BuildMatchObject(api, text, md, voidRegex);
    if (matchObj.type == LANG_SLOT_OBJECT) {
      api->ListAppend(api, &resultList, matchObj);
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;
    }

    pcre2_match_data_free(md);
  }

  pcre2_code_free(re);
  return resultList;
}

LangSlot ReSub(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 3) {
    return MakeVoidResult();
  }
  const char *pattern = GetStringArg(args, argc, 0);
  const char *replacement = GetStringArg(args, argc, 1);
  const char *text = GetStringArg(args, argc, 2);
  if (pattern == nullptr || replacement == nullptr || text == nullptr) {
    return MakeVoidResult();
  }
  uint32_t flags = GetSubFlags(args, argc);

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  // Allocate generous buffer (10x input) for substitution
  PCRE2_SIZE outLen = (strlen(text) * 10) + 32;
  std::vector<char> output(outLen + 1, '\0');
  int rc = pcre2_substitute(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, 0,
                            PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_EXTENDED, md, NULL, (PCRE2_SPTR)replacement,
                            PCRE2_ZERO_TERMINATED, reinterpret_cast<PCRE2_UCHAR *>(output.data()), &outLen);

  pcre2_match_data_free(md);
  pcre2_code_free(re);

  if (rc < 0) {
    return api->MakeString(text);  // Return original on error/no match
  }

  return api->MakeString(output.data());
}

LangSlot ReSubN(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 3) {
    return MakeVoidResult();
  }
  const char *pattern = GetStringArg(args, argc, 0);
  const char *replacement = GetStringArg(args, argc, 1);
  const char *text = GetStringArg(args, argc, 2);
  if (pattern == nullptr || replacement == nullptr || text == nullptr) {
    return MakeVoidResult();
  }
  uint32_t flags = GetSubFlags(args, argc);

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  // Allocate generous buffer for substitution
  PCRE2_SIZE outLen = (strlen(text) * 10) + 32;
  std::vector<char> output(outLen + 1, '\0');
  int rc = pcre2_substitute(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, 0,
                            PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_EXTENDED, md, NULL, (PCRE2_SPTR)replacement,
                            PCRE2_ZERO_TERMINATED, reinterpret_cast<PCRE2_UCHAR *>(output.data()), &outLen);

  int subCount = rc;

  pcre2_match_data_free(md);
  pcre2_code_free(re);

  if (rc < 0) {
    return MakeVoidResult();
  }

  // Return [result_string, count]
  LangSlot resultList = api->MakeList(api);
  api->ListAppend(api, &resultList, api->MakeString(output.data()));
  api->ListAppend(api, &resultList, MakeIntResult((long)subCount));
  return resultList;
}

LangSlot ReSplit(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (pattern == nullptr || text == nullptr) {
    return MakeVoidResult();
  }
  uint32_t flags = GetFlags(args, argc);

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;
  PCRE2_SIZE lastEnd = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);

    // Add text segment before this match
    size_t segLen = (size_t)(ovector[0] - lastEnd);
    std::string segment(text + lastEnd, segLen);
    api->ListAppend(api, &resultList, api->MakeString(segment.c_str()));

    // Add group captures as separate elements (like Python's re.split)
    for (int i = 1; i < rc; ++i) {
      if (ovector[2 * i] != PCRE2_UNSET) {
        size_t groupLen = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
        std::string groupStr(text + ovector[2 * i], groupLen);
        api->ListAppend(api, &resultList, api->MakeString(groupStr.c_str()));
      }
    }

    lastEnd = ovector[1];
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;
    }

    pcre2_match_data_free(md);
  }

  // Add remaining text after last match
  if (lastEnd <= (PCRE2_SIZE)textLen) {
    size_t remainingLen = (size_t)((PCRE2_SIZE)textLen - lastEnd);
    std::string remaining(text + lastEnd, remainingLen);
    api->ListAppend(api, &resultList, api->MakeString(remaining.c_str()));
  }

  pcre2_code_free(re);
  return resultList;
}

LangSlot ReCompile(LangModuleApi *api, LangSlot *args, int argc) {
  const char *pattern = GetStringArg(args, argc, 0);
  if (pattern == nullptr) {
    api->ThrowTypedError(api, "TypeError", "compile requires (pattern: str[, flags: int])");
    return MakeVoidResult();
  }
  uint32_t flags = GetCompileFlags(args, argc);

  // Verify the pattern compiles; failure throws RegexError (SPEC fix)
  pcre2_code *test = CompilePattern(api, pattern, flags);
  if (test == nullptr) {
    return MakeVoidResult();
  }
  pcre2_code_free(test);

  // Create compiled regex object
  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    return MakeVoidResult();
  }

  api->SetAttr(api, obj.value.objVal, "__pattern", api->MakeString(pattern));
  api->SetAttr(api, obj.value.objVal, "__flags", MakeIntResult((long)flags));
  // Public attributes per SPEC (r.pattern / r.flags)
  api->SetAttr(api, obj.value.objVal, "pattern", api->MakeString(pattern));
  api->SetAttr(api, obj.value.objVal, "flags", MakeIntResult((long)flags));
  // Self-reference so matches built by this object can expose .re
  api->SetAttr(api, obj.value.objVal, "re", obj);

  // Register methods on the compiled regex object
  api->RegisterObjectMethod(api, obj.value.objVal, "search", ReRegexSearch, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "match", ReRegexMatch, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "fullMatch", ReRegexFullMatch, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "findAll", ReRegexFindAll, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "findIter", ReRegexFindIter, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "sub", ReRegexSub, 2);
  api->RegisterObjectMethod(api, obj.value.objVal, "split", ReRegexSplit, 1);

  return obj;
}

// ========== Match object method implementations ==========

// These are called from match_object.method() context.
// api->namespaceObj is the match object.

LangSlot ReMatchGroup(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }

  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    groupIdx = (int)args[0].value.intVal;
  }

  // Out-of-range group index returns void
  LangSlot countSlot = api->GetAttr(api, matchObj, "__gcount");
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
  return api->MakeString(gr.str.c_str());
}

LangSlot ReMatchGroups(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }

  LangSlot countSlot = api->GetAttr(api, matchObj, "__gcount");
  int64_t gcount = (countSlot.type == LANG_SLOT_INT) ? countSlot.value.intVal : 0;

  // Optional default for unmatched groups (SPEC: groups(default=void))
  bool hasDefault = false;
  LangSlot defaultSlot;
  if (argc >= 1) {
    defaultSlot = args[0];
    hasDefault = defaultSlot.type != LANG_SLOT_VOID;
  }

  LangSlot resultList = api->MakeList(api);

  for (long i = 1; i < gcount; ++i) {
    GroupResult gr = GetGroupEx(api, matchObj, (int)i);
    if (gr.matched) {
      api->ListAppend(api, &resultList, api->MakeString(gr.str.c_str()));
    } else if (hasDefault) {
      api->ListAppend(api, &resultList, defaultSlot);
    } else {
      api->ListAppend(api, &resultList, MakeVoidResult());
    }
  }

  return resultList;
}

// groupDict() — dict of capture groups keyed by index (1-based ints).
// Named-group support is pending; keys are numeric per SPEC note.
LangSlot ReMatchGroupDict(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }
  LangSlot countSlot = api->GetAttr(api, matchObj, "__gcount");
  int64_t gcount = (countSlot.type == LANG_SLOT_INT) ? countSlot.value.intVal : 0;

  LangSlot dict = api->MakeDict(api);
  for (long i = 1; i < gcount; ++i) {
    GroupResult gr = GetGroupEx(api, matchObj, (int)i);
    LangSlot key = api->MakeInt(i);
    LangSlot val = gr.matched ? api->MakeString(gr.str.c_str()) : MakeVoidResult();
    api->DictPut(api, &dict, key, val);
  }
  return dict;
}

LangSlot ReMatchStart(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }

  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    groupIdx = (int)args[0].value.intVal;
  }

  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot = api->GetAttr(api, matchObj, keyBuf);

  if (startSlot.type == LANG_SLOT_INT) {
    if (startSlot.value.intVal < 0) {
      return startSlot;  // PCRE2_UNSET - return as-is
    }
    LangSlot textSlot = api->GetAttr(api, matchObj, "__text");
    if (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr) {
      int64_t cp = ByteOffsetToCodepoint(textSlot.value.strVal, strlen(textSlot.value.strVal),
                                         (PCRE2_SIZE)startSlot.value.intVal);
      return MakeIntResult(cp);
    }
    return startSlot;
  }
  return MakeVoidResult();
}

LangSlot ReMatchEnd(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }

  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    groupIdx = (int)args[0].value.intVal;
  }

  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot = api->GetAttr(api, matchObj, keyBuf);

  if (endSlot.type == LANG_SLOT_INT) {
    if (endSlot.value.intVal < 0) {
      return endSlot;  // PCRE2_UNSET - return as-is
    }
    LangSlot textSlot = api->GetAttr(api, matchObj, "__text");
    if (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr) {
      int64_t cp = ByteOffsetToCodepoint(textSlot.value.strVal, strlen(textSlot.value.strVal),
                                         (PCRE2_SIZE)endSlot.value.intVal);
      return MakeIntResult(cp);
    }
    return endSlot;
  }
  return MakeVoidResult();
}

LangSlot ReMatchSpan(LangModuleApi *api, LangSlot *args, int argc) {
  void *matchObj = api->namespaceObj;
  if (matchObj == nullptr) {
    return MakeVoidResult();
  }

  int groupIdx = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    groupIdx = (int)args[0].value.intVal;
  }

  char keyBuf[32];
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_start", groupIdx);
  LangSlot startSlot = api->GetAttr(api, matchObj, keyBuf);
  snprintf(keyBuf, sizeof(keyBuf), "__g%d_end", groupIdx);
  LangSlot endSlot = api->GetAttr(api, matchObj, keyBuf);

  LangSlot textSlot = api->GetAttr(api, matchObj, "__text");
  size_t textLen = (textSlot.type == LANG_SLOT_STRING && textSlot.value.strVal != nullptr)
                    ? strlen(textSlot.value.strVal)
                    : 0;

  int64_t startCp = startSlot.value.intVal;
  int64_t endCp = endSlot.value.intVal;
  if (startSlot.type == LANG_SLOT_INT && startCp >= 0) {
    startCp = ByteOffsetToCodepoint(textSlot.value.strVal, textLen, (PCRE2_SIZE)startCp);
  }
  if (endSlot.type == LANG_SLOT_INT && endCp >= 0) {
    endCp = ByteOffsetToCodepoint(textSlot.value.strVal, textLen, (PCRE2_SIZE)endCp);
  }

  LangSlot resultList = api->MakeList(api);
  api->ListAppend(api, &resultList, MakeIntResult(startCp));
  api->ListAppend(api, &resultList, MakeIntResult(endCp));
  return resultList;
}

// ========== Compiled regex helper: extract pattern/flags from regex object ==========

static bool GetRegexPatternAndFlags(LangModuleApi *api, void *regexObj, const char **pattern, uint32_t *flags) {
  LangSlot patternSlot = api->GetAttr(api, regexObj, "__pattern");
  if (patternSlot.type != LANG_SLOT_STRING) {
    return false;
  }
  *pattern = patternSlot.value.strVal;

  LangSlot flagsSlot = api->GetAttr(api, regexObj, "__flags");
  *flags = (flagsSlot.type == LANG_SLOT_INT) ? (uint32_t)flagsSlot.value.intVal : 0;

  return true;
}

// ========== Compiled regex object method implementations ==========
// These are called from regex_object.method() context.
// api->namespaceObj is the compiled regex object.
// args[0] is the string argument.

static bool GetRegexTextArg(LangSlot *args, int argc, const char **text) {
  if (argc < 1) {
    return false;
  }
  if (args[0].type != LANG_SLOT_STRING) {
    return false;
  }
  *text = args[0].value.strVal;
  return true;
}

LangSlot ReRegexSearch(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern, *text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    return MakeVoidResult();
  }

  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.objVal = regexObj;
  return DoSearch(api, pattern, text, flags, selfSlot);
}

LangSlot ReRegexMatch(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern, *text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    return MakeVoidResult();
  }

  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.objVal = regexObj;
  return DoMatch(api, pattern, text, flags, selfSlot);
}

LangSlot ReRegexFullMatch(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern, *text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    return MakeVoidResult();
  }

  LangSlot selfSlot;
  selfSlot.type = LANG_SLOT_OBJECT;
  selfSlot.value.objVal = regexObj;
  return DoFullMatch(api, pattern, text, flags, selfSlot);
}

LangSlot ReRegexFindAll(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern, *text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    return MakeVoidResult();
  }

  // Re-implement findall with the extracted pattern/flags
  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);

    if (rc == 1) {
      size_t len = (size_t)(ovector[1] - ovector[0]);
      std::string matchStr(text + ovector[0], len);
      api->ListAppend(api, &resultList, api->MakeString(matchStr.c_str()));
    } else {
      LangSlot groupList = api->MakeList(api);
      for (int i = 1; i < rc; ++i) {
        if (ovector[2 * i] != PCRE2_UNSET) {
          size_t len = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
          std::string groupStr(text + ovector[2 * i], len);
          api->ListAppend(api, &groupList, api->MakeString(groupStr.c_str()));
        } else {
          api->ListAppend(api, &groupList, api->MakeString(""));
        }
      }
      api->ListAppend(api, &resultList, groupList);
    }

    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;
    }
    pcre2_match_data_free(md);
  }

  pcre2_code_free(re);
  return resultList;
}

LangSlot ReRegexFindIter(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern, *text;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (!GetRegexTextArg(args, argc, &text)) {
    return MakeVoidResult();
  }

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    LangSlot selfSlot;
    selfSlot.type = LANG_SLOT_OBJECT;
    selfSlot.value.objVal = regexObj;
    LangSlot matchObj = BuildMatchObject(api, text, md, selfSlot);
    if (matchObj.type == LANG_SLOT_OBJECT) {
      api->ListAppend(api, &resultList, matchObj);
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;
    }
    pcre2_match_data_free(md);
  }

  pcre2_code_free(re);
  return resultList;
}

LangSlot ReRegexSub(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  if (argc < 2) {
    return MakeVoidResult();
  }
  const char *replacement = GetStringArg(args, argc, 0);
  const char *text = GetStringArg(args, argc, 1);
  if (replacement == nullptr || text == nullptr) {
    return MakeVoidResult();
  }

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
  if (md == nullptr) {
    pcre2_code_free(re);
    return MakeVoidResult();
  }

  // Allocate generous buffer for substitution
  PCRE2_SIZE outLen = (strlen(text) * 10) + 32;
  std::vector<char> output(outLen + 1, '\0');
  int rc = pcre2_substitute(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, 0,
                            PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_EXTENDED, md, NULL, (PCRE2_SPTR)replacement,
                            PCRE2_ZERO_TERMINATED, reinterpret_cast<PCRE2_UCHAR *>(output.data()), &outLen);

  pcre2_match_data_free(md);
  pcre2_code_free(re);

  if (rc < 0) {
    return api->MakeString(text);
  }
  return api->MakeString(output.data());
}

LangSlot ReRegexSplit(LangModuleApi *api, LangSlot *args, int argc) {
  void *regexObj = api->namespaceObj;
  if (regexObj == nullptr) {
    return MakeVoidResult();
  }

  const char *pattern;
  uint32_t flags;
  if (!GetRegexPatternAndFlags(api, regexObj, &pattern, &flags)) {
    return MakeVoidResult();
  }
  const char *text = GetStringArg(args, argc, 0);
  if (text == nullptr) {
    return MakeVoidResult();
  }

  pcre2_code *re = CompilePattern(api, pattern, flags);
  if (re == nullptr) {
    return MakeVoidResult();
  }

  LangSlot resultList = api->MakeList(api);
  size_t textLen = strlen(text);
  PCRE2_SIZE startOffset = 0;
  PCRE2_SIZE lastEnd = 0;

  while (startOffset <= (PCRE2_SIZE)textLen) {
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    if (md == nullptr) {
      break;
    }

    int rc = pcre2_match(re, (PCRE2_SPTR)text, PCRE2_ZERO_TERMINATED, startOffset, 0, md, NULL);

    if (rc < 0) {
      pcre2_match_data_free(md);
      break;
    }

    PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(md);

    size_t segLen = (size_t)(ovector[0] - lastEnd);
    std::string segment(text + lastEnd, segLen);
    api->ListAppend(api, &resultList, api->MakeString(segment.c_str()));

    for (int i = 1; i < rc; ++i) {
      if (ovector[2 * i] != PCRE2_UNSET) {
        size_t groupLen = (size_t)(ovector[2 * i + 1] - ovector[2 * i]);
        std::string groupStr(text + ovector[2 * i], groupLen);
        api->ListAppend(api, &resultList, api->MakeString(groupStr.c_str()));
      }
    }

    lastEnd = ovector[1];
    startOffset = ovector[1];
    if (ovector[1] == ovector[0]) {
      ++startOffset;
    }
    pcre2_match_data_free(md);
  }

  if (lastEnd <= (PCRE2_SIZE)textLen) {
    size_t remainingLen = (size_t)((PCRE2_SIZE)textLen - lastEnd);
    std::string remaining(text + lastEnd, remainingLen);
    api->ListAppend(api, &resultList, api->MakeString(remaining.c_str()));
  }

  pcre2_code_free(re);
  return resultList;
}

// ========== New SPEC 12.3.1 functions ==========

// re.escape(string) — backslash-escape every non-alphanumeric ASCII char so
// the result matches the literal input (old-Python semantics).
LangSlot ReEscape(LangModuleApi *api, LangSlot *args, int argc) {
  const char *str = GetStringArg(args, argc, 0);
  if (str == nullptr) {
    api->ThrowTypedError(api, "TypeError", "escape requires a string argument");
    return MakeVoidResult();
  }
  std::string out;
  for (const char *p = str; *p != '\0';) {
    unsigned char c = static_cast<unsigned char>(*p);
    if (c >= 0x80) {
      // Multi-byte UTF-8 codepoint: output the full sequence without
      // escaping. PCRE2 is compiled with PCRE2_UTF, which treats these as
      // literal codepoints — backslash-escaping each byte (e.g. \xE4\xB8
      // for 中) produces an invalid pattern that pcre2_compile rejects.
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
  return api->MakeString(out.c_str());
}

// re.purge() — clears the compiled-pattern cache. Patterns are compiled
// per-call (no cache yet), so this is a no-op kept for API compatibility.
LangSlot RePurge(LangModuleApi *api, LangSlot *args, int argc) { return api->MakeVoid(); }
