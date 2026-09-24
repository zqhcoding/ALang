#include "json_adapter.h"
#include "cJSON.h"

#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>

// ============================================================
// Error helper: JSONDecodeError with .position/.line/.col/.doc
// ============================================================
static LangSlot ThrowJsonDecodeError(LangModuleApi *api, const std::string &text, size_t byteOffset, const char *msg) {
  if (byteOffset > text.size()) {
    byteOffset = text.size();
  }
  // Compute 1-based line and column from the byte offset (UTF-8 aware: count
  // codepoints within the line, matching ALang string indexing)
  size_t line = 1;
  size_t col = 1;
  for (size_t i = 0; i < byteOffset && i < text.size(); ++i) {
    if (text[i] == '\n') {
      ++line;
      col = 1;
    } else {
      ++col;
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
  LangSlot posSlot = api->MakeInt(static_cast<long>(cpIndex));
  LangSlot lineSlot = api->MakeInt(static_cast<long>(line));
  LangSlot colSlot = api->MakeInt(static_cast<long>(col));
  LangSlot docSlot = api->MakeString(text.c_str());
  const char *names[] = {"position", "line", "col", "doc"};
  LangSlot vals[] = {posSlot, lineSlot, colSlot, docSlot};
  api->ThrowTypedErrorEx(api, "JSONDecodeError", located.c_str(), names, vals, 4);
  return api->MakeVoid();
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

static bool StripJsoncNoise(const std::string &in, std::string &out, std::vector<size_t> *mapOut = nullptr) {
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
    // NaN / Infinity always rejected (SPEC)
    if (JsonScanToken(in, i, "NaN") || JsonScanToken(in, i, "Infinity") || JsonScanToken(in, i, "-Infinity") ||
        JsonScanToken(in, i, "+Infinity")) {
      return false;
    }
    // Trailing comma: comma followed only by whitespace then } or ]
    if (c == ',') {
      size_t j = i + 1;
      while (j < in.size() && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) {
        ++j;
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
static LangSlot CjsonItemToSlot(LangModuleApi *api, cJSON *item) {
  if (!item) {
    return api->MakeVoid();
  }
  if (cJSON_IsTrue(item)) {
    return api->MakeBool(1);
  }
  if (cJSON_IsFalse(item)) {
    return api->MakeBool(0);
  }
  if (cJSON_IsNull(item)) {
    return api->MakeVoid();
  }
  if (cJSON_IsString(item)) {
    return api->MakeString(item->valuestring);
  }
  if (cJSON_IsNumber(item)) {
    double d = item->valuedouble;
    if (d == (double)(int64_t)d && d >= -9223372036854775808.0 && d <= 9223372036854775807.0 &&
        fabs(floor(d) - d) < 1e-10 && fabs(d) < 1e15) {
      return api->MakeInt(static_cast<int64_t>(d));
    }
    return api->MakeFloat(d);
  }
  if (cJSON_IsArray(item)) {
    LangSlot list = api->MakeList(api);
    cJSON *child = item->child;
    while (child) {
      api->ListAppend(api, &list, CjsonItemToSlot(api, child));
      child = child->next;
    }
    return list;
  }
  if (cJSON_IsObject(item)) {
    LangSlot dict = api->MakeDict(api);
    cJSON *child = item->child;
    while (child) {
      api->DictPut(api, &dict, api->MakeString(child->string), CjsonItemToSlot(api, child));
      child = child->next;
    }
    return dict;
  }
  return api->MakeVoid();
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

static void EncodeValue(LangModuleApi *api, LangSlot *slot, const std::string &unit, int depth, bool sortKeys,
                        std::vector<const void *> &seen, std::string &out);

// Throw ValueError when a container re-entered itself during encoding.
static void ThrowCircularRef(LangModuleApi *api) {
  api->ThrowTypedError(api, "ValueError", "stringify: circular reference detected");
}

void JsonEscapeJsonString(const std::string &in, std::string &out) {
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

static std::string FormatNumber(double d) {
  if (std::isfinite(d) && d == floor(d) && fabs(d) < 1e15) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
    return buf;
  }
  char buf[40];
  snprintf(buf, sizeof(buf), "%.17g", d);
  return buf;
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
struct SortCtx {
  LangModuleApi *api;
  std::string unit;
  int depth;
  bool sortKeys;
  std::vector<const void *> &seen;
  std::vector<KVPair> pairs;
};

static void DictEntryToString(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) {
  auto *c = static_cast<SortCtx *>(userCtx);
  std::string keyStr;
  if (key->type == LANG_SLOT_STRING) {
    keyStr = key->value.strVal;
  } else if (key->type == LANG_SLOT_INT) {
    keyStr = std::to_string(key->value.intVal);
  } else if (key->type == LANG_SLOT_FLOAT) {
    keyStr = FormatNumber(key->value.floatVal);
  } else {
    return;
  }
  KVPair p;
  p.key = keyStr;
  EncodeValue(c->api, val, c->unit, c->depth + 1, c->sortKeys, c->seen, p.value);
  c->pairs.push_back(std::move(p));
}

struct ListEncCtx {
  LangModuleApi *api;
  std::string unit;
  int depth;
  bool sortKeys;
  std::vector<const void *> &seen;
  std::vector<std::string> items;
};

static void ListElemToString(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *c = static_cast<ListEncCtx *>(userCtx);
  std::string item;
  EncodeValue(c->api, elem, c->unit, c->depth + 1, c->sortKeys, c->seen, item);
  c->items.push_back(std::move(item));
}

static void EncodeValue(LangModuleApi *api, LangSlot *slot, const std::string &unit, int depth, bool sortKeys,
                        std::vector<const void *> &seen, std::string &out) {
  // Cycle guard: a container that contains itself would recurse forever.
  if (slot->type == LANG_SLOT_OBJECT && slot->value.objVal != nullptr) {
    for (const void *p : seen) {
      if (p == slot->value.objVal) {
        ThrowCircularRef(api);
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
      double d = slot->value.floatVal;
      if (std::isnan(d) || std::isinf(d)) {
        out += "null";  // non-finite values have no JSON representation
      } else {
        out += FormatNumber(d);
      }
      return;
    }
    case LANG_SLOT_STRING: {
      JsonEscapeJsonString(slot->value.strVal ? slot->value.strVal : "", out);
      return;
    }
    case LANG_SLOT_VOID:
      out += "null";
      return;
    case LANG_SLOT_OBJECT: {
      int kind = api->GetContainerKind ? api->GetContainerKind(api, slot->value.objVal) : 0;
      if (kind == 2) {
        // dict
        seen.push_back(slot->value.objVal);
        SortCtx ctx{api, unit, depth, sortKeys, seen, {}};
        api->DictIter(
          api, slot,
          [](LangModuleApi *a, LangSlot *k, LangSlot *v, void *u) -> int {
            DictEntryToString(a, k, v, u);
            return 0;
          },
          &ctx);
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
        if (kind == 1) {
          api->ListIter(
            api, slot,
            [](LangModuleApi *a, LangSlot *e, void *u) -> int {
              ListElemToString(a, e, u);
              return 0;
            },
            &ctx);
        } else {
          api->SetIter(
            api, slot,
            [](LangModuleApi *a, LangSlot *e, void *u) -> int {
              ListElemToString(a, e, u);
              return 0;
            },
            &ctx);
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

LangSlot JsonParse(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "parse requires a string argument");
    return api->MakeVoid();
  }
  std::string text = args[0].value.strVal;

  bool jsonc = true;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_BOOL) {
      api->ThrowTypedError(api, "TypeError", "parse: jsonc must be a bool");
      return api->MakeVoid();
    }
    jsonc = args[1].value.boolVal != 0;
  }

  std::string effective = text;
  std::vector<size_t> effToText;
  if (jsonc) {
    if (!StripJsoncNoise(text, effective, &effToText)) {
      return ThrowJsonDecodeError(api, text, 0, "parse: NaN/Infinity are not valid JSON");
    }
  }

  const char *parseEnd = nullptr;
  cJSON *root =
    cJSON_ParseWithLengthOpts(effective.c_str(), effective.size(), &parseEnd, /*require_null_terminated=*/0);

  // Strict mode (jsonc=false) rejects trailing non-whitespace data after a
  // valid value. Detected manually so cJSON's offset semantics (and the
  // trailing-comma adjustment below) stay identical across both modes.
  size_t trailingOffset = 0;
  if (root && !jsonc) {
    const char *end = effective.c_str() + effective.size();
    const char *p = parseEnd != nullptr ? parseEnd : end;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
      ++p;
    }
    if (p < end) {
      trailingOffset = static_cast<size_t>(p - effective.c_str());
      cJSON_Delete(root);
      root = nullptr;
    }
  }

  if (!root) {
    size_t offset;
    if (!jsonc && trailingOffset != 0) {
      offset = trailingOffset;
    } else {
      const char *errPtr = cJSON_GetErrorPtr();
      offset = errPtr != nullptr ? static_cast<size_t>(errPtr - effective.c_str()) : 0;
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
    return ThrowJsonDecodeError(api, text, offset, "parse: invalid JSON");
  }
  LangSlot result = CjsonItemToSlot(api, root);
  cJSON_Delete(root);
  return result;
}

LangSlot JsonStringify(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    api->ThrowTypedError(api, "TypeError", "stringify requires a value argument");
    return api->MakeString("");
  }
  // Signature per SPEC: stringify(value, indent=void, sortKeys=false)
  int indent = 0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT) {
      api->ThrowTypedError(api, "TypeError", "stringify: indent must be an int or void");
      return api->MakeString("");
    }
    indent = args[1].value.intVal > 0 ? static_cast<int>(args[1].value.intVal) : 0;
  }
  bool sortKeys = false;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      api->ThrowTypedError(api, "TypeError", "stringify: sortKeys must be a bool");
      return api->MakeString("");
    }
    sortKeys = args[2].value.boolVal != 0;
  }
  // Top-level strictness: module namespaces / class instances and callables
  // have no JSON representation; serializing them as {} / null would mask
  // data loss behind a valid document (SPEC sec.12.3 stringify table).
  // Nested occurrences keep the documented degradation (null / skipped).
  const LangSlot &top = args[0];
  if (top.type == LANG_SLOT_FUNCTION || top.type == LANG_SLOT_ITERATOR ||
      (top.type == LANG_SLOT_OBJECT && top.value.objVal != nullptr &&
       (api->GetContainerKind ? api->GetContainerKind(api, top.value.objVal) : 0) == 0)) {
    api->ThrowTypedError(api, "TypeError", "stringify: value is not JSON serializable");
    return api->MakeString("");
  }

  std::vector<const void *> seen;
  std::string out;
  std::string unit;
  if (indent > 0) {
    unit.assign(static_cast<size_t>(indent), ' ');
  }
  EncodeValue(api, &args[0], unit, 0, sortKeys, seen, out);
  return api->MakeString(out.c_str());
}

LangSlot JsonDumps(LangModuleApi *api, LangSlot *args, int argc) { return JsonStringify(api, args, argc); }

LangSlot JsonLoads(LangModuleApi *api, LangSlot *args, int argc) { return JsonParse(api, args, argc); }

void JsonEncodeValueWithUnit(LangModuleApi *api, LangSlot *slot, const std::string &unit, int depth, std::string &out) {
  std::vector<const void *> seen;
  EncodeValue(api, slot, unit, depth, false, seen, out);
}
