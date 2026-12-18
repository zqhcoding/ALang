#include "json_edit.h"

#include "cJSON.h"
#include "json_adapter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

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

// ============================================================
// Text-level JSONC edit API: scan / locate / edit / modify.
//
// The document text is the source of truth. A scanner builds a structural
// tree carrying byte spans; every offset exposed to ALang is a codepoint
// index (ALang convention). Editing collects byte-range replacements and
// applies them back-to-front, so comments and formatting outside of the
// edited spans survive byte-for-byte.
//
// All failures surface as JsonEditError (catchable like JSONDecodeError).
// ============================================================

namespace {

// Internal parse/apply error; converted to JsonEditError at module exits.
struct ScanError {
  std::string msg;
};

const size_t kMaxDepth = 64;

// ---------- path segments ----------
struct PathSeg {
  bool isIndex = false;
  std::string key;
  long long index = 0;
};

std::string PathToString(const std::vector<PathSeg> &path) {
  std::string out = "$";
  for (const PathSeg &seg : path) {
    if (seg.isIndex) {
      out += "[" + std::to_string(seg.index) + "]";
    } else {
      out += "." + seg.key;
    }
  }
  return out;
}

// ---------- tree nodes (byte offsets) ----------
struct EditNode;

struct EditMember {
  std::string key;         // decoded key
  size_t keyStart = 0;     // byte offset of the opening quote of the key
  size_t triviaStart = 0;  // byte offset where the member's leading trivia begins
  std::unique_ptr<EditNode> val;
  long comma = -1;  // byte offset of the comma after this member, -1 if none
};

struct EditItem {
  size_t triviaStart = 0;
  std::unique_ptr<EditNode> val;
  long comma = -1;
};

struct EditNode {
  std::string kind;        // "object" | "array" | "value"
  size_t triviaStart = 0;  // leading trivia start (byte)
  size_t start = 0;        // value start (byte)
  size_t end = 0;          // value end, exclusive (byte)
  size_t open = 0;         // '{' or '[' byte offset (containers)
  size_t close = 0;        // '}' or ']' byte offset (containers)
  size_t depth = 0;        // nesting depth, root = 0
  bool unsafe = false;     // object with duplicate keys
  std::vector<EditMember> entries;
  std::vector<EditItem> items;
};

struct JsoncTree {
  std::string text;
  std::vector<size_t> cpToByte;  // codepoint index -> byte offset (size = cpCount + 1)
  std::unique_ptr<EditNode> root;
  std::string indentUnit;
  bool crlf = false;  // document uses CRLF line endings

  size_t CpCount() const { return cpToByte.empty() ? 0 : cpToByte.size() - 1; }

  size_t ByteOfCp(size_t cp) const { return cp < cpToByte.size() ? cpToByte[cp] : cpToByte.back(); }

  // Largest codepoint index whose byte offset is <= byte.
  size_t CpOfByte(size_t byte) const {
    size_t lo = 0;
    size_t hi = cpToByte.size() - 1;
    while (lo < hi) {
      size_t mid = lo + (hi - lo + 1) / 2;
      if (cpToByte[mid] <= byte) {
        lo = mid;
      } else {
        hi = mid - 1;
      }
    }
    return lo;
  }
};

void BuildCpMap(const std::string &s, std::vector<size_t> *out) {
  out->clear();
  out->reserve(s.size() / 2 + 1);
  size_t i = 0;
  while (i < s.size()) {
    out->push_back(i);
    unsigned char c = static_cast<unsigned char>(s[i]);
    // Sequence lengths mirror the VM's UTF-8 decoder exactly: F5-FF lead
    // bytes, overlong C0/C1 heads and stray continuations are single units,
    // so the offsets stay aligned with ALang string indexing on documents
    // carrying invalid bytes.
    size_t len = 1;
    if (c >= 0xF0 && c <= 0xF4) {
      len = 4;
    } else if (c >= 0xE0 && c <= 0xEF) {
      len = 3;
    } else if (c >= 0xC2 && c <= 0xDF) {
      len = 2;
    }
    if (i + len > s.size()) {
      len = s.size() - i;
    }
    i += len;
  }
  out->push_back(s.size());
}

// Detect the dominant indentation unit of the document: the most common
// line-leading whitespace style. Tab-indented lines beat space-indented ones;
// for spaces the minimal indent width decides (2 -> "  ", multiple of 4 -> "    ").
// A document with no indented lines at all is treated as compact ("").
std::string DetectIndentUnit(const std::string &s) {
  size_t tabLines = 0;
  size_t spaceLines = 0;
  size_t minSpace = static_cast<size_t>(-1);
  size_t i = 0;
  while (i < s.size()) {
    size_t j = i;
    while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) {
      ++j;
    }
    bool hasContent = j < s.size() && s[j] != '\n' && s[j] != '\r';
    if (hasContent && j > i) {
      if (s[i] == '\t') {
        ++tabLines;
      } else {
        ++spaceLines;
        if (j - i < minSpace) {
          minSpace = j - i;
        }
      }
    }
    while (i < s.size() && s[i] != '\n') {
      ++i;
    }
    if (i < s.size()) {
      ++i;
    }
  }
  if (tabLines > spaceLines) {
    return "\t";
  }
  if (tabLines == 0 && spaceLines == 0) {
    return "";  // no indented lines: compact document
  }
  if (minSpace != static_cast<size_t>(-1) && minSpace >= 4 && minSpace % 4 == 0) {
    return "    ";
  }
  return "  ";
}

// ============================================================
// Scanner
// ============================================================
class Scanner {
 public:
  explicit Scanner(const std::string &text) : text_(text) {}

  std::unique_ptr<EditNode> Scan() {
    std::unique_ptr<EditNode> root = ParseValue(0, 0);
    size_t ts = 0;
    size_t p = SkipTrivia(root->end, &ts);
    if (p < text_.size()) {
      throw ScanError{"trailing content after the root value"};
    }
    return root;
  }

 private:
  const std::string &text_;

  static bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

  // True when everything between the previous newline and commentStart is
  // whitespace, i.e. the comment occupies its own line ("own-line" comment,
  // belonging to the upcoming token) rather than trailing previous content.
  bool IsOwnLineComment(size_t commentStart) const {
    size_t i = commentStart;
    while (i > 0) {
      --i;
      char c = text_[i];
      if (c == '\n') {
        return true;
      }
      if (!IsWs(c)) {
        return false;
      }
    }
    return true;
  }

  // Skips whitespace and comments starting at pos. Outputs the byte offset
  // where the upcoming token's leading trivia begins: own-line comments (and
  // the whitespace before them) belong to the token, while a comment sharing
  // a line with previous content is that token's trailing comment and is
  // excluded from the upcoming token's trivia.
  size_t SkipTrivia(size_t pos, size_t *triviaStart) const {
    size_t candidate = pos;
    while (pos < text_.size()) {
      char c = text_[pos];
      if (IsWs(c)) {
        ++pos;
        continue;
      }
      if (c == '/' && pos + 1 < text_.size() && text_[pos + 1] == '/') {
        bool own = IsOwnLineComment(pos);
        while (pos < text_.size() && text_[pos] != '\n') {
          ++pos;
        }
        if (!own) {
          candidate = pos;
        }
        continue;
      }
      if (c == '/' && pos + 1 < text_.size() && text_[pos + 1] == '*') {
        bool own = IsOwnLineComment(pos);
        size_t j = pos + 2;
        while (j + 1 < text_.size() && !(text_[j] == '*' && text_[j + 1] == '/')) {
          ++j;
        }
        if (j + 1 >= text_.size()) {
          throw ScanError{"unterminated block comment"};
        }
        pos = j + 2;
        if (!own) {
          candidate = pos;
        }
        continue;
      }
      break;
    }
    *triviaStart = candidate;
    return pos;
  }

  // Parses a JSON string starting at its opening quote; returns the byte
  // offset just past the closing quote.
  size_t ScanString(size_t start) const {
    size_t pos = start + 1;
    while (pos < text_.size()) {
      char c = text_[pos];
      if (c == '\\') {
        if (pos + 1 >= text_.size()) {
          throw ScanError{"unterminated string escape"};
        }
        pos += 2;
        continue;
      }
      if (c == '"') {
        return pos + 1;
      }
      ++pos;
    }
    throw ScanError{"unterminated string"};
  }

  // Decodes a quoted JSON string slice (both quotes included) via cJSON.
  std::string DecodeJsonString(size_t start, size_t end) const {
    cJSON *item = JsonParseDocument(text_.c_str() + start, end - start, nullptr);
    if (item == nullptr || !cJSON_IsString(item)) {
      if (item != nullptr) {
        cJSON_Delete(item);
      }
      throw ScanError{"invalid escape sequence in string"};
    }
    std::string out = item->valuestring != nullptr ? item->valuestring : "";
    cJSON_Delete(item);
    return out;
  }

  static bool IsIdentChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$';
  }

  size_t ScanWord(size_t start) const {
    size_t pos = start;
    while (pos < text_.size() && IsIdentChar(text_[pos])) {
      ++pos;
    }
    std::string word = text_.substr(start, pos - start);
    if (word != "true" && word != "false" && word != "null") {
      throw ScanError{"unexpected token '" + word + "'"};
    }
    return pos;
  }

  size_t ScanNumber(size_t start) const {
    size_t pos = start;
    while (pos < text_.size()) {
      char c = text_[pos];
      if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
        ++pos;
        continue;
      }
      break;
    }
    if (pos == start) {
      throw ScanError{"unexpected character"};
    }
    return pos;
  }

  std::unique_ptr<EditNode> ParseValue(size_t pos, size_t depth) {
    if (depth > kMaxDepth) {
      throw ScanError{"nesting depth limit exceeded"};
    }
    size_t triviaStart = 0;
    pos = SkipTrivia(pos, &triviaStart);
    if (pos >= text_.size()) {
      throw ScanError{"unexpected end of input"};
    }
    char c = text_[pos];
    std::unique_ptr<EditNode> node(new EditNode());
    node->triviaStart = triviaStart;
    node->start = pos;
    node->depth = depth;
    if (c == '{') {
      ParseObject(node.get(), pos, depth);
    } else if (c == '[') {
      ParseArray(node.get(), pos, depth);
    } else if (c == '"') {
      node->kind = "value";
      node->end = ScanString(pos);
    } else if (c == 't' || c == 'f' || c == 'n') {
      node->kind = "value";
      node->end = ScanWord(pos);
    } else if ((c >= '0' && c <= '9') || c == '-') {
      node->kind = "value";
      node->end = ScanNumber(pos);
    } else {
      throw ScanError{"unexpected character"};
    }
    return node;
  }

  void ParseObject(EditNode *node, size_t openPos, size_t depth) {
    node->kind = "object";
    node->open = openPos;
    size_t pos = openPos + 1;
    std::set<std::string> seenKeys;
    while (true) {
      size_t ts = 0;
      pos = SkipTrivia(pos, &ts);
      if (pos >= text_.size()) {
        throw ScanError{"unterminated object"};
      }
      if (text_[pos] == '}') {
        node->close = pos;
        node->end = pos + 1;
        return;
      }
      if (text_[pos] != '"') {
        throw ScanError{"expected an object key"};
      }
      size_t keyStart = pos;
      size_t keyEnd = ScanString(keyStart);
      std::string key = DecodeJsonString(keyStart, keyEnd);
      if (!seenKeys.insert(key).second) {
        node->unsafe = true;
      }
      size_t tsColon = 0;
      pos = SkipTrivia(keyEnd, &tsColon);
      if (pos >= text_.size() || text_[pos] != ':') {
        throw ScanError{"expected ':' after object key"};
      }
      ++pos;
      std::unique_ptr<EditNode> val = ParseValue(pos, depth + 1);
      size_t tsComma = 0;
      pos = SkipTrivia(val->end, &tsComma);
      long comma = -1;
      if (pos < text_.size() && text_[pos] == ',') {
        comma = static_cast<long>(pos);
        ++pos;
      }
      EditMember m;
      m.key = std::move(key);
      m.keyStart = keyStart;
      m.triviaStart = ts;  // member trivia starts before the key (incl. own-line comments)
      m.val = std::move(val);
      m.comma = comma;
      node->entries.push_back(std::move(m));
    }
  }

  void ParseArray(EditNode *node, size_t openPos, size_t depth) {
    node->kind = "array";
    node->open = openPos;
    size_t pos = openPos + 1;
    while (true) {
      size_t ts = 0;
      pos = SkipTrivia(pos, &ts);
      if (pos >= text_.size()) {
        throw ScanError{"unterminated array"};
      }
      if (text_[pos] == ']') {
        node->close = pos;
        node->end = pos + 1;
        return;
      }
      std::unique_ptr<EditNode> val = ParseValue(pos, depth + 1);
      size_t tsComma = 0;
      pos = SkipTrivia(val->end, &tsComma);
      long comma = -1;
      if (pos < text_.size() && text_[pos] == ',') {
        comma = static_cast<long>(pos);
        ++pos;
      }
      EditItem it;
      it.triviaStart = ts;  // item trivia starts before the value (incl. own-line comments)
      it.val = std::move(val);
      it.comma = comma;
      node->items.push_back(std::move(it));
    }
  }
};

JsoncTree ScanText(const std::string &text) {
  JsoncTree tree;
  tree.text = text;
  BuildCpMap(text, &tree.cpToByte);
  Scanner scanner(text);
  tree.root = scanner.Scan();
  tree.indentUnit = DetectIndentUnit(text);
  tree.crlf = text.find("\r\n") != std::string::npos;
  return tree;
}

// ============================================================
// Tree -> ALang dict conversion
// ============================================================
void PutInt(LangModuleApi *api, LangSlot *d, const char *k, size_t v) {
  LangSlot key = MkStr(api, k);
  api->Set(api, *d, key, api->MakeInt(api, static_cast<int64_t>(v)), LANG_SET_PUT);
}

LangSlot NodeToSlot(LangModuleApi *api, const JsoncTree &tree, const EditNode *n) {
  LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
  LangSlot kindKey = MkStr(api, "kind");
  api->Set(api, d, kindKey, api->MakeString(api, n->kind.data(), n->kind.size()), LANG_SET_PUT);
  PutInt(api, &d, "triviaStart", tree.CpOfByte(n->triviaStart));
  if (n->kind == "value") {
    PutInt(api, &d, "start", tree.CpOfByte(n->start));
    PutInt(api, &d, "end", tree.CpOfByte(n->end));
    return d;
  }
  PutInt(api, &d, "open", tree.CpOfByte(n->open));
  PutInt(api, &d, "close", tree.CpOfByte(n->close));
  if (n->unsafe) {
    LangSlot unsafeKey = MkStr(api, "unsafe");
    api->Set(api, d, unsafeKey, api->MakeBool(api, 1), LANG_SET_PUT);
  }
  LangSlot arr = api->NewContainer(api, LANG_CONTAINER_LIST);
  if (n->kind == "object") {
    for (const EditMember &m : n->entries) {
      LangSlot e = api->NewContainer(api, LANG_CONTAINER_DICT);
      LangSlot k1 = MkStr(api, "key");
      api->Set(api, e, k1, api->MakeString(api, m.key.data(), m.key.size()), LANG_SET_PUT);
      PutInt(api, &e, "keyStart", tree.CpOfByte(m.keyStart));
      PutInt(api, &e, "triviaStart", tree.CpOfByte(m.triviaStart));
      LangSlot k4 = MkStr(api, "val");
      api->Set(api, e, k4, NodeToSlot(api, tree, m.val.get()), LANG_SET_PUT);
      long long comma = m.comma < 0 ? -1 : static_cast<long long>(tree.CpOfByte(static_cast<size_t>(m.comma)));
      LangSlot k5 = MkStr(api, "comma");
      api->Set(api, e, k5, api->MakeInt(api, comma), LANG_SET_PUT);
      api->Set(api, arr, api->MakeVoid(api), e, LANG_SET_APPEND);
    }
    LangSlot ek = MkStr(api, "entries");
    api->Set(api, d, ek, arr, LANG_SET_PUT);
  } else {
    for (const EditItem &it : n->items) {
      LangSlot e = api->NewContainer(api, LANG_CONTAINER_DICT);
      PutInt(api, &e, "triviaStart", tree.CpOfByte(it.triviaStart));
      LangSlot k2 = MkStr(api, "val");
      api->Set(api, e, k2, NodeToSlot(api, tree, it.val.get()), LANG_SET_PUT);
      long long comma = it.comma < 0 ? -1 : static_cast<long long>(tree.CpOfByte(static_cast<size_t>(it.comma)));
      LangSlot k3 = MkStr(api, "comma");
      api->Set(api, e, k3, api->MakeInt(api, comma), LANG_SET_PUT);
      api->Set(api, arr, api->MakeVoid(api), e, LANG_SET_APPEND);
    }
    LangSlot ek = MkStr(api, "items");
    api->Set(api, d, ek, arr, LANG_SET_PUT);
  }
  return d;
}

// ============================================================
// Path walking
// ============================================================
struct WalkResult {
  const EditNode *node = nullptr;
  const EditNode *parent = nullptr;  // nullptr for the root
  size_t index = 0;                  // index within the parent's entries/items
  // Every node from the root to the target: an edit through an object that
  // carries duplicate keys would rewrite the first occurrence while the
  // parsed value is the last one written, so such a chain is refused.
  std::vector<const EditNode *> chain;
};

WalkResult Walk(const EditNode *root, const std::vector<PathSeg> &path) {
  WalkResult w;
  w.node = root;
  w.chain.push_back(root);
  for (const PathSeg &seg : path) {
    const EditNode *cur = w.node;
    if (cur->kind == "object") {
      if (seg.isIndex) {
        throw ScanError{"object at " + PathToString(path) + " requires a string key"};
      }
      size_t found = cur->entries.size();
      for (size_t i = 0; i < cur->entries.size(); ++i) {
        if (cur->entries[i].key == seg.key) {
          found = i;
          break;
        }
      }
      if (found == cur->entries.size()) {
        throw ScanError{"path not found: " + PathToString(path)};
      }
      w.parent = cur;
      w.index = found;
      w.node = cur->entries[found].val.get();
      w.chain.push_back(w.node);
    } else if (cur->kind == "array") {
      if (!seg.isIndex) {
        throw ScanError{"array at " + PathToString(path) + " requires an integer index"};
      }
      if (seg.index < 0 || static_cast<size_t>(seg.index) >= cur->items.size()) {
        throw ScanError{"path not found: " + PathToString(path)};
      }
      w.parent = cur;
      w.index = static_cast<size_t>(seg.index);
      w.node = cur->items[w.index].val.get();
      w.chain.push_back(w.node);
    } else {
      throw ScanError{"path " + PathToString(path) + " descends into a scalar value"};
    }
  }
  return w;
}

// ============================================================
// Byte-range edit application
// ============================================================
struct ByteEdit {
  size_t start;
  size_t end;
  std::string rep;
};

std::string ApplyByteEdits(const std::string &text, const std::vector<ByteEdit> &edits) {
  for (const ByteEdit &e : edits) {
    if (e.start > e.end || e.end > text.size()) {
      throw ScanError{"range out of bounds"};
    }
  }
  std::vector<ByteEdit> sorted = edits;
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const ByteEdit &a, const ByteEdit &b) { return a.start < b.start; });
  for (size_t i = 1; i < sorted.size(); ++i) {
    if (sorted[i].start < sorted[i - 1].end) {
      throw ScanError{"overlapping edit ranges"};
    }
  }
  std::string out = text;
  for (size_t i = sorted.size(); i-- > 0;) {
    out.replace(sorted[i].start, sorted[i].end - sorted[i].start, sorted[i].rep);
  }
  return out;
}

// ============================================================
// modify: semantic operations
// ============================================================
// The VM's iteration entries free converted strings and drop container
// references as soon as each callback returns, so a LangSlot held across
// callbacks dangles. Snapshot the op value into an owned C++ tree inside
// the callback, and render JSON from that tree when applying the op.
struct JVal {
  enum Kind { Bool, Int, Float, Str, Null, Arr, Obj };
  Kind kind = Null;
  bool b = false;
  long long i = 0;
  double f = 0.0;
  std::string s;
  std::vector<JVal> items;                            // Arr
  std::vector<std::pair<std::string, JVal>> entries;  // Obj (insertion order)
};

struct JBuildCtx {
  LangModuleApi *api;
  JVal *out;
  size_t depth;
};

void JBuildDictCb(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx);
void JBuildListCb(LangModuleApi *api, LangSlot *elem, void *userCtx);

// Must be called while the source slots are still valid (inside the
// iteration callback that produced them).
JVal BuildJVal(LangModuleApi *api, LangSlot *slot, size_t depth) {
  JVal v;
  if (depth > kMaxDepth) {
    throw ScanError{"value nesting too deep"};
  }
  switch (slot->type) {
    case LANG_SLOT_BOOL:
      v.kind = JVal::Bool;
      v.b = slot->value.boolVal != 0;
      return v;
    case LANG_SLOT_INT:
      v.kind = JVal::Int;
      v.i = slot->value.intVal;
      return v;
    case LANG_SLOT_FLOAT:
      v.kind = JVal::Float;
      v.f = slot->value.floatVal;
      return v;
    case LANG_SLOT_STRING:
      v.kind = JVal::Str;
      v.s = slot->value.strVal != nullptr ? slot->value.strVal : "";
      return v;
    case LANG_SLOT_OBJECT: {
      int kind = api->ContainerKind(api, slot->value.objVal);
      if (kind == 2) {
        v.kind = JVal::Obj;
        JBuildCtx ctx{api, &v, depth + 1};
        LangSlot iterSlot1 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
        LangSlot iterKey1{};
        iterKey1.type = LANG_SLOT_VOID;
        LangSlot iterVal1{};
        iterVal1.type = LANG_SLOT_VOID;
        while (api->Next(api, iterSlot1, &iterKey1, &iterVal1)) {
          JBuildDictCb(api, &iterKey1, &iterVal1, &ctx);
        }
      } else if (kind == 1 || kind == 3) {
        v.kind = JVal::Arr;
        JBuildCtx ctx{api, &v, depth + 1};
        if (kind == 1) {
          LangSlot iterSlot2 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
          LangSlot iterKey2{};
          iterKey2.type = LANG_SLOT_VOID;
          LangSlot iterVal2{};
          iterVal2.type = LANG_SLOT_VOID;
          while (api->Next(api, iterSlot2, &iterKey2, &iterVal2)) {
            JBuildListCb(api, &iterVal2, &ctx);
          }
        } else {
          LangSlot iterSlot3 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
          LangSlot iterKey3{};
          iterKey3.type = LANG_SLOT_VOID;
          LangSlot iterVal3{};
          iterVal3.type = LANG_SLOT_VOID;
          while (api->Next(api, iterSlot3, &iterKey3, &iterVal3)) {
            JBuildListCb(api, &iterVal3, &ctx);
          }
        }
      } else {
        v.kind = JVal::Obj;  // plain object serializes as "{}" (same as stringify)
      }
      return v;
    }
    default:
      v.kind = JVal::Null;
      return v;
  }
}

void JBuildDictCb(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) {
  auto *c = static_cast<JBuildCtx *>(userCtx);
  std::string k;
  if (key->type == LANG_SLOT_STRING) {
    k = key->value.strVal != nullptr ? key->value.strVal : "";
  } else if (key->type == LANG_SLOT_INT) {
    k = std::to_string(key->value.intVal);
  } else if (key->type == LANG_SLOT_FLOAT) {
    k = JsonFormatDouble(key->value.floatVal);
  } else {
    return;
  }
  JVal child = BuildJVal(api, val, c->depth);
  c->out->entries.emplace_back(std::move(k), std::move(child));
}

void JBuildListCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *c = static_cast<JBuildCtx *>(userCtx);
  c->out->items.push_back(BuildJVal(api, elem, c->depth));
}

std::string FormatDouble(double d) {
  // Canonical JSON rendering shared with stringify: integral doubles carry an
  // explicit ".0", non-integral values use the shortest round-trip form.
  return JsonFormatDouble(d);
}

// Rendering style for re-emitting a value into the document.
struct RenderStyle {
  std::string unit;     // indentation unit; "" = single-line rendering
  std::string nl;       // newline used together with unit
  bool spaced = false;  // single-line mode uses ", " / ": " separators
};

// Picks the style that matches how the value between startByte and endByte
// is laid out in the document: multi-line spans re-render with the document
// indent unit, single-line spans stay on one line (with spaced separators in
// a formatted document), and a compact document stays compact.
RenderStyle StyleForSpan(const JsoncTree &tree, size_t startByte, size_t endByte) {
  RenderStyle st;
  st.nl = tree.crlf ? std::string("\r\n") : std::string("\n");
  if (tree.indentUnit.empty()) {
    return st;  // compact document
  }
  const std::string &s = tree.text;
  bool singleLine = std::find(s.begin() + startByte, s.begin() + endByte, '\n') == s.begin() + endByte;
  if (singleLine) {
    st.spaced = true;
  } else {
    st.unit = tree.indentUnit;
  }
  return st;
}

// Appends a newline plus depth units of indentation when the style is
// multi-line; single-line styles emit nothing.
void AppendIndent(std::string &out, const RenderStyle &st, int depth) {
  if (!st.unit.empty()) {
    out += st.nl;
    for (int i = 0; i < depth; ++i) {
      out += st.unit;
    }
  }
}

void RenderJValInto(const JVal &v, const RenderStyle &st, int depth, std::string &out) {
  const char *itemSep = st.unit.empty() ? (st.spaced ? ", " : ",") : ",";
  switch (v.kind) {
    case JVal::Bool:
      out += v.b ? "true" : "false";
      return;
    case JVal::Int:
      out += std::to_string(v.i);
      return;
    case JVal::Float:
      out += std::isfinite(v.f) ? FormatDouble(v.f) : "null";
      return;
    case JVal::Null:
      out += "null";
      return;
    case JVal::Str:
      JsonEscapeJsonString(v.s, out);
      return;
    case JVal::Arr: {
      if (v.items.empty()) {
        out += "[]";
        return;
      }
      out += '[';
      for (size_t i = 0; i < v.items.size(); ++i) {
        if (i > 0) {
          out += itemSep;
        }
        AppendIndent(out, st, depth + 1);
        RenderJValInto(v.items[i], st, depth + 1, out);
      }
      AppendIndent(out, st, depth);
      out += ']';
      return;
    }
    case JVal::Obj: {
      if (v.entries.empty()) {
        out += "{}";
        return;
      }
      const char *keySep = st.unit.empty() ? (st.spaced ? ": " : ":") : ": ";
      out += '{';
      for (size_t i = 0; i < v.entries.size(); ++i) {
        if (i > 0) {
          out += itemSep;
        }
        AppendIndent(out, st, depth + 1);
        JsonEscapeJsonString(v.entries[i].first, out);
        out += keySep;
        RenderJValInto(v.entries[i].second, st, depth + 1, out);
      }
      AppendIndent(out, st, depth);
      out += '}';
      return;
    }
  }
}

std::string RenderJVal(const JVal &v, const RenderStyle &st, int depth) {
  std::string out;
  RenderJValInto(v, st, depth, out);
  return out;
}

struct ModifyOp {
  std::string op;
  std::vector<PathSeg> path;
  JVal value;
  std::string key;
  bool hasValue = false;
  bool hasKey = false;
};

struct PathCollectCtx {
  LangModuleApi *api;
  std::vector<PathSeg> segs;
  bool failed = false;
  std::string errMsg;
};

void PathElemCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *c = static_cast<PathCollectCtx *>(userCtx);
  if (c->failed) {
    return;
  }
  PathSeg s;
  if (elem->type == LANG_SLOT_STRING) {
    s.isIndex = false;
    s.key = elem->value.strVal != nullptr ? elem->value.strVal : "";
  } else if (elem->type == LANG_SLOT_INT) {
    s.isIndex = true;
    s.index = elem->value.intVal;
  } else {
    c->failed = true;
    c->errMsg = "path elements must be strings (object keys) or ints (array indices)";
    return;
  }
  c->segs.push_back(std::move(s));
}

std::vector<PathSeg> ParsePathSlot(LangModuleApi *api, const LangSlot *slot, bool *failed, std::string *errMsg) {
  std::vector<PathSeg> segs;
  if (slot->type == LANG_SLOT_VOID) {
    return segs;  // absent path -> root
  }
  if (slot->type != LANG_SLOT_OBJECT) {
    *failed = true;
    *errMsg = "path must be a list";
    return segs;
  }
  int kind = api->ContainerKind(api, slot->value.objVal);
  if (kind != 1) {
    *failed = true;
    *errMsg = "path must be a list";
    return segs;
  }
  PathCollectCtx pc{api, {}, false, ""};
  LangSlot iterSlot4 = api->Iter(api, *slot, LANG_READ_HAND_OUT);
  LangSlot iterKey4{};
  iterKey4.type = LANG_SLOT_VOID;
  LangSlot iterVal4{};
  iterVal4.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot4, &iterKey4, &iterVal4)) {
    PathElemCb(api, &iterVal4, &pc);
  }
  if (pc.failed) {
    *failed = true;
    *errMsg = pc.errMsg;
    return segs;
  }
  segs = std::move(pc.segs);
  return segs;
}

struct OpCollectCtx {
  LangModuleApi *api;
  ModifyOp op;
  bool failed = false;
  std::string errMsg;
};

void OpFieldCb(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) {
  auto *c = static_cast<OpCollectCtx *>(userCtx);
  if (c->failed || key->type != LANG_SLOT_STRING) {
    return;
  }
  std::string k = key->value.strVal != nullptr ? key->value.strVal : "";
  if (k == "op") {
    if (val->type != LANG_SLOT_STRING) {
      c->failed = true;
      c->errMsg = "op name must be a string";
      return;
    }
    c->op.op = val->value.strVal != nullptr ? val->value.strVal : "";
  } else if (k == "path") {
    c->op.path = ParsePathSlot(api, val, &c->failed, &c->errMsg);
  } else if (k == "value") {
    c->op.value = BuildJVal(api, val, 0);
    c->op.hasValue = true;
  } else if (k == "key") {
    if (val->type != LANG_SLOT_STRING) {
      c->failed = true;
      c->errMsg = "key must be a string";
      return;
    }
    c->op.key = val->value.strVal != nullptr ? val->value.strVal : "";
    c->op.hasKey = true;
  }
  // unknown fields are ignored
}

std::string IndentStr(const std::string &unit, size_t depth) {
  std::string out;
  for (size_t i = 0; i < depth; ++i) {
    out += unit;
  }
  return out;
}

// Applies one modify operation against text; returns the patched text.
// Throws ScanError (converted by the caller with op context added).
std::string ApplyModifyOpInner(LangModuleApi *api, const std::string &text, const ModifyOp &op) {
  JsoncTree tree = ScanText(text);
  const EditNode *root = tree.root.get();
  if (root->unsafe) {
    throw ScanError{"document contains duplicate keys"};
  }
  const std::string nl = tree.crlf ? std::string("\r\n") : std::string("\n");

  auto rejectUnsafe = [](const WalkResult &w) {
    for (const EditNode *n : w.chain) {
      if (n->unsafe) {
        throw ScanError{"document contains duplicate keys on the edit path"};
      }
    }
  };

  if (op.op == "set") {
    if (!op.hasValue) {
      throw ScanError{"missing 'value'"};
    }
    WalkResult w = Walk(root, op.path);
    rejectUnsafe(w);
    const EditNode *n = w.node;
    ByteEdit e;
    if (n->kind == "object" || n->kind == "array") {
      // Replace the whole container, mirroring its original layout (see
      // StyleForSpan) at the node's depth so untouched lines keep their style.
      RenderStyle st = StyleForSpan(tree, n->open, n->close + 1);
      e.rep = RenderJVal(op.value, st, static_cast<int>(n->depth));
      e.start = n->open;
      e.end = n->close + 1;
    } else if (op.value.kind == JVal::Arr || op.value.kind == JVal::Obj) {
      RenderStyle st = StyleForSpan(tree, n->start, n->end);
      e.rep = RenderJVal(op.value, st, static_cast<int>(n->depth));
      e.start = n->start;
      e.end = n->end;
    } else {
      // Scalar replacement is a single-token swap: surrounding whitespace
      // and any trailing comment stay untouched.
      e.rep = RenderJVal(op.value, RenderStyle{}, 0);
      e.start = n->start;
      e.end = n->end;
    }
    return ApplyByteEdits(text, {e});
  }

  if (op.op == "add") {
    if (!op.hasValue) {
      throw ScanError{"missing 'value' for add"};
    }
    WalkResult w = Walk(root, op.path);
    rejectUnsafe(w);
    const EditNode *p = w.node;
    if (p->kind != "object" && p->kind != "array") {
      throw ScanError{"add target must be an object or array"};
    }
    // Match the target container's own layout when appending (see StyleForSpan).
    RenderStyle st = StyleForSpan(tree, p->open, p->close + 1);
    std::string memberText;
    if (p->kind == "object") {
      if (!op.hasKey) {
        throw ScanError{"missing 'key' for object add"};
      }
      for (const EditMember &m : p->entries) {
        if (m.key == op.key) {
          throw ScanError{"key '" + op.key + "' already exists"};
        }
      }
      std::string keyEnc;
      JsonEscapeJsonString(op.key, keyEnc);
      const char *keySep = st.spaced ? ": " : (st.unit.empty() ? ":" : ": ");
      memberText = keyEnc + keySep + RenderJVal(op.value, st, st.unit.empty() ? 0 : static_cast<int>(p->depth) + 1);
    } else {
      memberText = RenderJVal(op.value, st, st.unit.empty() ? 0 : static_cast<int>(p->depth) + 1);
    }
    ByteEdit e;
    size_t count = p->kind == "object" ? p->entries.size() : p->items.size();
    if (count == 0) {
      // Single-line containers take the member inline. Multi-line containers
      // put the first member on its own lines; when the interior is
      // whitespace-only it is replaced wholesale so no stray indent-only
      // line survives before the closing brace.
      bool wsOnly = true;
      for (size_t i = p->open + 1; i < p->close; ++i) {
        char c = tree.text[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
          wsOnly = false;
          break;
        }
      }
      if (st.unit.empty()) {
        e.start = p->open + 1;
        e.end = p->open + 1;
        e.rep = memberText;
      } else {
        e.rep = nl + IndentStr(st.unit, p->depth + 1) + memberText + nl + IndentStr(st.unit, p->depth);
        if (wsOnly) {
          e.start = p->open + 1;
          e.end = p->close;
        } else {
          e.start = p->open + 1;
          e.end = p->open + 1;
        }
      }
    } else {
      long lastComma = p->kind == "object" ? p->entries.back().comma : p->items.back().comma;
      size_t lastEnd = p->kind == "object" ? p->entries.back().val->end : p->items.back().val->end;
      std::string sep;
      if (!st.unit.empty()) {
        sep = "," + nl + IndentStr(st.unit, p->depth + 1);
      } else {
        sep = st.spaced ? ", " : ",";
      }
      // With or without a trailing comma the replacement re-emits the
      // separator itself: an existing trailing comma is simply reused.
      if (lastComma >= 0) {
        e.start = static_cast<size_t>(lastComma);
        e.end = static_cast<size_t>(lastComma) + 1;
      } else {
        e.start = lastEnd;
        e.end = lastEnd;
      }
      e.rep = sep + memberText;
    }
    return ApplyByteEdits(text, {e});
  }

  if (op.op == "remove") {
    if (op.path.empty()) {
      throw ScanError{"cannot remove the root document"};
    }
    WalkResult w = Walk(root, op.path);
    rejectUnsafe(w);
    const EditNode *parent = w.parent;
    size_t idx = w.index;
    bool isObj = parent->kind == "object";
    long ownComma = isObj ? parent->entries[idx].comma : parent->items[idx].comma;
    // Delete from the member's trivia start (its own-line comments go with
    // it), not from the value node's trivia (which starts after the colon).
    size_t delStart = isObj ? parent->entries[idx].triviaStart : parent->items[idx].triviaStart;
    size_t delEnd = (isObj ? parent->entries[idx].val->end : parent->items[idx].val->end);
    std::vector<ByteEdit> edits;
    ByteEdit e;
    e.start = delStart;
    if (ownComma >= 0) {
      // Remove the member together with its own following comma.
      e.end = static_cast<size_t>(ownComma) + 1;
    } else {
      e.end = delEnd;
      // Last member without a comma: fix the dangling comma left on the
      // previous member.
      if (idx > 0) {
        long prevComma = isObj ? parent->entries[idx - 1].comma : parent->items[idx - 1].comma;
        if (prevComma >= 0) {
          ByteEdit pe;
          pe.start = static_cast<size_t>(prevComma);
          pe.end = static_cast<size_t>(prevComma) + 1;
          pe.rep = "";
          edits.push_back(pe);
        }
      }
    }
    e.rep = "";
    edits.push_back(e);
    return ApplyByteEdits(text, edits);
  }

  throw ScanError{"unknown op '" + op.op + "'"};
}

LangSlot ApplyModifyOp(LangModuleApi *api, const std::string &text, const ModifyOp &op, size_t opNo) {
  std::string prefix = "modify: op " + std::to_string(opNo) + " (" + op.op + " " + PathToString(op.path) + "): ";
  try {
    std::string out = ApplyModifyOpInner(api, text, op);
    return api->MakeString(api, out.data(), out.size());
  } catch (const ScanError &err) {
    RaiseErr(api, "JsonEditError", (prefix + err.msg).c_str());
    return api->MakeVoid(api);
  }
}

// ============================================================
// Module function bodies
// ============================================================

// Validates args[0] as the text argument; reports TypeError on mismatch and
// returns false so the caller can bail out.
bool CheckTextArg(LangModuleApi *api, const LangSlot *args, int argc, const char *fn) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", (std::string(fn) + " requires a string text argument").c_str());
    return false;
  }
  return true;
}

// Validates args[index] as a list argument; reports TypeError on mismatch.
bool CheckListArg(LangModuleApi *api, const LangSlot *args, int argc, int index, const char *fn, const char *name) {
  if (argc <= index || args[index].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", (std::string(fn) + ": " + name + " must be a list").c_str());
    return false;
  }
  int kind = api->ContainerKind(api, args[index].value.objVal);
  if (kind != 1) {
    RaiseErr(api, "TypeError", (std::string(fn) + ": " + name + " must be a list").c_str());
    return false;
  }
  return true;
}

}  // namespace

LangSlot JsonScan(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckTextArg(api, args, argc, "scan")) {
    return api->MakeVoid(api);
  }
  std::string text = args[0].value.strVal;
  try {
    JsoncTree tree = ScanText(text);
    LangSlot d = NodeToSlot(api, tree, tree.root.get());
    LangSlot k = MkStr(api, "indentUnit");
    api->Set(api, d, k, api->MakeString(api, tree.indentUnit.data(), tree.indentUnit.size()), LANG_SET_PUT);
    return d;
  } catch (const ScanError &err) {
    RaiseErr(api, "JsonEditError", ("scan: " + err.msg).c_str());
    return api->MakeVoid(api);
  }
}

LangSlot JsonLocate(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckTextArg(api, args, argc, "locate") || !CheckListArg(api, args, argc, 1, "locate", "path")) {
    return api->MakeVoid(api);
  }
  std::string text = args[0].value.strVal;
  bool failed = false;
  std::string errMsg;
  std::vector<PathSeg> path = ParsePathSlot(api, &args[1], &failed, &errMsg);
  if (failed) {
    RaiseErr(api, "TypeError", ("locate: " + errMsg).c_str());
    return api->MakeVoid(api);
  }
  try {
    JsoncTree tree = ScanText(text);
    WalkResult w = Walk(tree.root.get(), path);
    const EditNode *n = w.node;
    // For a member/item the useful trivia is the enclosing entry's leading
    // trivia (own-line comments included), matching scan's entries/items.
    size_t triviaStart = n->triviaStart;
    if (w.parent != nullptr) {
      triviaStart =
        w.parent->kind == "object" ? w.parent->entries[w.index].triviaStart : w.parent->items[w.index].triviaStart;
    }
    LangSlot d = api->NewContainer(api, LANG_CONTAINER_DICT);
    LangSlot kindKey = MkStr(api, "kind");
    api->Set(api, d, kindKey, api->MakeString(api, n->kind.data(), n->kind.size()), LANG_SET_PUT);
    PutInt(api, &d, "triviaStart", tree.CpOfByte(triviaStart));
    if (n->kind == "value") {
      PutInt(api, &d, "start", tree.CpOfByte(n->start));
      PutInt(api, &d, "end", tree.CpOfByte(n->end));
    } else {
      PutInt(api, &d, "open", tree.CpOfByte(n->open));
      PutInt(api, &d, "close", tree.CpOfByte(n->close));
      PutInt(api, &d, "start", tree.CpOfByte(n->open));
      PutInt(api, &d, "end", tree.CpOfByte(n->close + 1));
    }
    return d;
  } catch (const ScanError &err) {
    RaiseErr(api, "JsonEditError", ("locate: " + err.msg).c_str());
    return api->MakeVoid(api);
  }
}

namespace {

struct EditSpec {
  size_t start = 0;
  size_t end = 0;
  std::string text;
  bool hasStart = false;
  bool hasEnd = false;
  bool hasText = false;
};

struct EditCollectCtx {
  LangModuleApi *api;
  std::vector<EditSpec> edits;
  bool failed = false;
  std::string errMsg;
};

void EditFieldCb(LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) {
  auto *c = static_cast<EditCollectCtx *>(userCtx);
  if (c->failed || key->type != LANG_SLOT_STRING) {
    return;
  }
  std::string k = key->value.strVal != nullptr ? key->value.strVal : "";
  EditSpec &e = c->edits.back();
  if (k == "start") {
    if (val->type != LANG_SLOT_INT || val->value.intVal < 0) {
      c->failed = true;
      c->errMsg = "edit start must be a non-negative int";
      return;
    }
    e.start = static_cast<size_t>(val->value.intVal);
    e.hasStart = true;
  } else if (k == "end") {
    if (val->type != LANG_SLOT_INT || val->value.intVal < 0) {
      c->failed = true;
      c->errMsg = "edit end must be a non-negative int";
      return;
    }
    e.end = static_cast<size_t>(val->value.intVal);
    e.hasEnd = true;
  } else if (k == "text") {
    if (val->type != LANG_SLOT_STRING) {
      c->failed = true;
      c->errMsg = "edit text must be a string";
      return;
    }
    e.text = val->value.strVal != nullptr ? val->value.strVal : "";
    e.hasText = true;
  }
}

void EditElemCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *c = static_cast<EditCollectCtx *>(userCtx);
  if (c->failed) {
    return;
  }
  if (elem->type != LANG_SLOT_OBJECT || c->api->ContainerKind(c->api, elem->value.objVal) != LANG_CONTAINER_DICT) {
    c->failed = true;
    c->errMsg = "each edit must be a dict with start/end/text";
    return;
  }
  c->edits.push_back(EditSpec{});
  LangSlot iterSlot5 = c->api->Iter(c->api, *elem, LANG_READ_HAND_OUT);
  LangSlot iterKey5{};
  iterKey5.type = LANG_SLOT_VOID;
  LangSlot iterVal5{};
  iterVal5.type = LANG_SLOT_VOID;
  while (c->api->Next(c->api, iterSlot5, &iterKey5, &iterVal5)) {
    EditFieldCb(c->api, &iterKey5, &iterVal5, c);
  }
  if (!c->failed && (!c->edits.back().hasStart || !c->edits.back().hasEnd || !c->edits.back().hasText)) {
    c->failed = true;
    c->errMsg = "each edit requires start, end and text fields";
  }
}

}  // namespace

LangSlot JsonEdit(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckTextArg(api, args, argc, "edit") || !CheckListArg(api, args, argc, 1, "edit", "edits")) {
    return api->MakeVoid(api);
  }
  std::string text = args[0].value.strVal;
  EditCollectCtx ec{api, {}, false, ""};
  LangSlot iterSlot6 = api->Iter(api, args[1], LANG_READ_HAND_OUT);
  LangSlot iterKey6{};
  iterKey6.type = LANG_SLOT_VOID;
  LangSlot iterVal6{};
  iterVal6.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot6, &iterKey6, &iterVal6)) {
    EditElemCb(api, &iterVal6, &ec);
  }
  if (ec.failed) {
    RaiseErr(api, "TypeError", ("edit: " + ec.errMsg).c_str());
    return api->MakeVoid(api);
  }
  try {
    JsoncTree tree;
    BuildCpMap(text, &tree.cpToByte);
    std::vector<ByteEdit> bedits;
    bedits.reserve(ec.edits.size());
    for (const EditSpec &e : ec.edits) {
      if (e.end < e.start) {
        throw ScanError{"edit end must not be less than start"};
      }
      if (e.end > tree.CpCount()) {
        throw ScanError{"edit range out of bounds"};
      }
      ByteEdit be;
      be.start = tree.ByteOfCp(e.start);
      be.end = tree.ByteOfCp(e.end);
      be.rep = e.text;
      bedits.push_back(std::move(be));
    }
    std::string out = ApplyByteEdits(text, bedits);
    return api->MakeString(api, out.data(), out.size());
  } catch (const ScanError &err) {
    RaiseErr(api, "JsonEditError", ("edit: " + err.msg).c_str());
    return api->MakeVoid(api);
  }
}

LangSlot JsonModify(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckTextArg(api, args, argc, "modify") || !CheckListArg(api, args, argc, 1, "modify", "ops")) {
    return api->MakeVoid(api);
  }
  std::string text = args[0].value.strVal;

  // Collect ops.
  std::vector<ModifyOp> ops;
  struct OpsCtx {
    LangModuleApi *api;
    std::vector<ModifyOp> *ops;
    bool failed = false;
    std::string errMsg;
  } oc{api, &ops, false, ""};
  LangSlot iterSlot7 = api->Iter(api, args[1], LANG_READ_HAND_OUT);
  LangSlot iterKey7{};
  iterKey7.type = LANG_SLOT_VOID;
  LangSlot iterVal7{};
  iterVal7.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot7, &iterKey7, &iterVal7)) {
    LangSlot *elem = &iterVal7;
    auto *c = static_cast<OpsCtx *>(&oc);
    if (c->failed) {
      break;
    }
    if (elem->type != LANG_SLOT_OBJECT || (c->api->ContainerKind(c->api, elem->value.objVal) != LANG_CONTAINER_DICT)) {
      c->failed = true;
      c->errMsg = "each op must be a dict";
      break;
    }
    c->ops->push_back(ModifyOp{});
    OpCollectCtx fieldCtx{api, {}, false, ""};
    LangSlot iterSlot8 = api->Iter(api, *elem, LANG_READ_HAND_OUT);
    LangSlot iterKey8{};
    iterKey8.type = LANG_SLOT_VOID;
    LangSlot iterVal8{};
    iterVal8.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot8, &iterKey8, &iterVal8)) {
      OpFieldCb(api, &iterKey8, &iterVal8, &fieldCtx);
    }
    if (fieldCtx.failed) {
      c->failed = true;
      c->errMsg = fieldCtx.errMsg;
      break;
    }
    if (fieldCtx.op.op.empty()) {
      c->failed = true;
      c->errMsg = "each op requires an 'op' field (set/add/remove)";
      break;
    }
    c->ops->back() = std::move(fieldCtx.op);
  }
  if (oc.failed) {
    RaiseErr(api, "TypeError", ("modify: " + oc.errMsg).c_str());
    return api->MakeVoid(api);
  }

  std::string cur = text;
  for (size_t i = 0; i < ops.size(); ++i) {
    LangSlot r = ApplyModifyOp(api, cur, ops[i], i + 1);
    // ApplyModifyOp reports and returns a void slot, or returns a string slot.
    if (r.type != LANG_SLOT_STRING) {
      return api->MakeVoid(api);
    }
    cur = r.value.strVal;
  }
  return api->MakeString(api, cur.data(), cur.size());
}
