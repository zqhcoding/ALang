/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// textDocument/completion (features/completion.cc): context detection at
// the cursor picks the candidate family -- member access (module members
// through the imported name, builtin methods on typed receivers, class
// members on `this.`), type-annotation positions (primitives + known
// classes), import positions (manifest module names), and the default
// scope (in-scope locals first, then document declarations, imports,
// intrinsics, keywords and block snippets). The heuristic order rides
// the LSP sortText so the client stays in charge of filtering.

#include <algorithm>
#include <cctype>
#include <climits>
#include <set>
#include <string>
#include <vector>

#include "lsp/features.h"
#include "lsp/features/decl_walk.h"
#include "lsp/features/expr_text.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

namespace {

using features::DeclInfo;
using frontend::CharEncoding;
using frontend::LineTable;
using jsonrpc::AddToArray;
using jsonrpc::AddToObject;
using jsonrpc::NewBool;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

// LSP CompletionItemKind values used below.
constexpr int kItemKindMethod = 2;
constexpr int kItemKindFunction = 3;
constexpr int kItemKindVariable = 6;
constexpr int kItemKindClass = 7;
constexpr int kItemKindModule = 9;
constexpr int kItemKindKeyword = 14;
constexpr int kItemKindConstant = 21;

// Default-context cap: the scope table plus keywords stays well under
// the response-size budget of the app-kernel pipe (issue 262).
constexpr size_t kCompletionCap = 120;

// One completion candidate before JSON assembly.
struct Item {
  std::string label;
  int kind = kItemKindVariable;
  std::string detail;
  std::string insert;  // "" -> insert the label
  bool snippet = false;
  int rank = 5;  // heuristic rank packed into sortText (0 = first)
};

bool IsWordChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// The partial identifier left of the cursor ("" when the cursor is not
// at the tail of a word).
std::string WordPrefixAt(const LineTable &lines, int line, int byteCol) {
  if (line < 1 || line > lines.LineCount()) {
    return "";
  }
  std::string_view text = lines.LineText(line - 1);
  if (byteCol <= 0 || byteCol > static_cast<int>(text.size()) || !IsWordChar(text[byteCol - 1])) {
    return "";
  }
  int s = byteCol - 1;
  while (s > 0 && IsWordChar(text[s - 1])) {
    s -= 1;
  }
  return std::string(text.substr(s, byteCol - s));
}

// Case-insensitive prefix check for the rank boost.
bool PrefixMatch(const std::string &prefix, const std::string &label) {
  if (prefix.empty() || label.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(prefix[i])) != std::tolower(static_cast<unsigned char>(label[i]))) {
      return false;
    }
  }
  return true;
}

// The line text up to the cursor (for the small context grammars).
std::string LinePrefixAt(const LineTable &lines, int line, int byteCol) {
  if (line < 1 || line > lines.LineCount()) {
    return "";
  }
  std::string_view text = lines.LineText(line - 1);
  if (byteCol < 0) {
    return "";
  }
  const size_t n = byteCol > static_cast<int>(text.size()) ? text.size() : static_cast<size_t>(byteCol);
  return std::string(text.substr(0, n));
}

// The member-access receiver for a completion cursor, derived from the
// line text (the cursor sits where the user types, usually with no
// token under it): `<recv>.` and `<recv>.<partial>` both count, and a
// string literal receiver (`"abc".`) types as str.
struct RecvContext {
  bool isMember = false;
  std::string name;
  std::string literalType;
};

RecvContext ReceiverAt(const LineTable &lines, int line, int byteCol, const std::string &wordPrefix) {
  RecvContext ctx;
  std::string p = LinePrefixAt(lines, line, byteCol);
  if (!wordPrefix.empty() && p.size() >= wordPrefix.size() &&
      p.compare(p.size() - wordPrefix.size(), wordPrefix.size(), wordPrefix) == 0) {
    p.erase(p.size() - wordPrefix.size());
  }
  while (!p.empty() && (p.back() == ' ' || p.back() == '\t')) {
    p.pop_back();
  }
  if (p.empty() || p.back() != '.') {
    return ctx;
  }
  ctx.isMember = true;
  p.pop_back();
  while (!p.empty() && (p.back() == ' ' || p.back() == '\t')) {
    p.pop_back();
  }
  if (!p.empty() && p.back() == '"') {
    ctx.literalType = "str";
    return ctx;
  }
  std::string name;
  while (!p.empty() && IsWordChar(p.back())) {
    name.insert(name.begin(), p.back());
    p.pop_back();
  }
  ctx.name = name;
  return ctx;
}

// A type-annotation position: the line up to the cursor is a plain
// declaration head (`name : <partial>` / `const name : <partial>`),
// which a dict literal or expression never is. `outPrefix` carries the
// partial type text after the colon.
bool AnnotationContextAt(const LineTable &lines, int line, int byteCol, std::string *outPrefix) {
  const std::string p = LinePrefixAt(lines, line, byteCol);
  size_t i = 0;
  while (i < p.size() && (p[i] == ' ' || p[i] == '\t')) {
    ++i;
  }
  const size_t w0 = i;
  while (i < p.size() && IsWordChar(p[i])) {
    ++i;
  }
  if (i == w0) {
    return false;
  }
  while (i < p.size() && (p[i] == ' ' || p[i] == '\t')) {
    ++i;
  }
  if (i < p.size() && p[i] == ':') {
    *outPrefix = p.substr(i + 1);
    return true;
  }
  // A `const` head carries a second word before the colon.
  if (p.compare(w0, i - w0, "const") == 0) {
    while (i < p.size() && (p[i] == ' ' || p[i] == '\t')) {
      ++i;
    }
    const size_t n0 = i;
    while (i < p.size() && IsWordChar(p[i])) {
      ++i;
    }
    if (i == n0) {
      return false;
    }
    while (i < p.size() && (p[i] == ' ' || p[i] == '\t')) {
      ++i;
    }
    if (i < p.size() && p[i] == ':') {
      *outPrefix = p.substr(i + 1);
      return true;
    }
  }
  return false;
}

// An import position: the line up to the cursor is `import <partial>`.
bool ImportContextAt(const LineTable &lines, int line, int byteCol, std::string *outPrefix) {
  const std::string p = LinePrefixAt(lines, line, byteCol);
  size_t i = 0;
  while (i < p.size() && (p[i] == ' ' || p[i] == '\t')) {
    ++i;
  }
  const std::string kw = "import";
  if (p.size() < i + kw.size() || p.compare(i, kw.size(), kw) != 0) {
    return false;
  }
  size_t j = i + kw.size();
  if (j >= p.size() || p[j] != ' ') {
    return false;
  }
  while (j < p.size() && p[j] == ' ') {
    ++j;
  }
  // The module path stays word-shaped (dots for member imports).
  for (size_t k = j; k < p.size(); ++k) {
    if (!IsWordChar(p[k]) && p[k] != '.') {
      return false;
    }
  }
  *outPrefix = p.substr(j);
  return true;
}

std::string FnDetail(const DeclInfo &d) {
  std::string s = "fn " + d.name + "(" + d.signature + ")";
  if (!d.returnType.empty()) {
    s += " -> " + d.returnType;
  }
  return s;
}

// The signature text of a manifest entry's argument names ("(a, b)").
std::string StubArgsText(const IndexEntry &e) {
  std::string s = "(";
  for (size_t i = 0; i < e.argNames.size(); ++i) {
    if (i > 0) {
      s += ", ";
    }
    s += e.argNames[i];
  }
  s += ")";
  return s;
}

void PushItem(std::vector<Item> *out, Item it) { out->push_back(std::move(it)); }

// In-scope locals and document declarations (rank 1 locals, rank 2
// callables), one item per name.
void AddScopeItems(const std::vector<DeclInfo> &decls, int line, const std::string &prefix, std::vector<Item> *out) {
  std::set<std::string> seen;
  for (const auto &d : decls) {
    if (d.name.empty() || seen.count(d.name) > 0 || !d.scope.Contains(line)) {
      continue;
    }
    Item it;
    it.label = d.name;
    if (d.kind == DeclInfo::Fn || d.kind == DeclInfo::Graph) {
      it.kind = kItemKindFunction;
      it.detail = FnDetail(d);
      it.rank = 2;
    } else if (d.kind == DeclInfo::Class) {
      it.kind = kItemKindClass;
      it.detail = "class";
      it.rank = 2;
    } else if (d.kind == DeclInfo::Param) {
      it.kind = kItemKindVariable;
      it.detail = "param";
      it.rank = 1;
    } else if (d.kind == DeclInfo::Const) {
      it.kind = kItemKindConstant;
      it.detail = !d.annotation.empty() ? d.annotation : (!d.inferHint.empty() ? d.inferHint : "const");
      it.rank = 1;
    } else if (d.kind == DeclInfo::Var) {
      it.kind = kItemKindVariable;
      it.detail = !d.annotation.empty() ? d.annotation : (!d.inferHint.empty() ? d.inferHint : "var");
      it.rank = 1;
    } else {
      continue;  // imports have their own rank below
    }
    if (PrefixMatch(prefix, d.name)) {
      it.rank = it.rank > 0 ? it.rank - 1 : 0;
    }
    seen.insert(d.name);
    PushItem(out, std::move(it));
  }
}

// Imported module names (rank 3) so `json.` chains can start.
void AddImportItems(const std::vector<DeclInfo> &decls, const std::string &prefix, std::vector<Item> *out) {
  std::set<std::string> seen;
  for (const auto &d : decls) {
    if (d.kind != DeclInfo::Import || d.name.empty() || seen.count(d.name) > 0) {
      continue;
    }
    seen.insert(d.name);
    Item it;
    it.label = d.name;
    it.kind = kItemKindModule;
    it.detail = "module";
    it.rank = PrefixMatch(prefix, d.name) ? 2 : 3;
    PushItem(out, std::move(it));
  }
}

// Intrinsics from the manifest (rank 4).
void AddIntrinsicItems(const WorkspaceIndex &index, const std::string &prefix, std::vector<Item> *out) {
  for (const auto &e : index.Stubs()) {
    if (e.detail != "intrinsic") {
      continue;
    }
    Item it;
    it.label = e.name;
    it.kind = kItemKindFunction;
    it.detail = "intrinsic";
    it.rank = PrefixMatch(prefix, e.name) ? 3 : 4;
    PushItem(out, std::move(it));
  }
}

// The block-construct snippets and the plain keywords (rank 5/6).
const struct {
  const char *label;
  const char *snippet;  // nullptr -> plain keyword
} kKeywords[] = {
  {"if", "if ${1:cond} {\n    ${2:body}\n}"},
  {"elif", nullptr},
  {"else", nullptr},
  {"for", "for ${1:x} : ${2:items} {\n    ${3:body}\n}"},
  {"while", "while ${1:cond} {\n    ${2:body}\n}"},
  {"function", "function ${1:name}(${2:args}) {\n    ${3:body}\n}"},
  {"class", "class ${1:Name} {\n    ${2:body}\n}"},
  {"graph", "graph ${1:name}(${2:args}) {\n    ${3:body}\n}"},
  {"try", "try {\n    ${1:body}\n} catch ${2:e} {\n    ${3:handle}\n}"},
  {"return", nullptr},
  {"const", nullptr},
  {"import", nullptr},
  {"as", nullptr},
  {"break", nullptr},
  {"continue", nullptr},
  {"pass", nullptr},
  {"throw", nullptr},
  {"catch", nullptr},
  {"finally", nullptr},
  {"this", nullptr},
  {"void", nullptr},
  {"yield", nullptr},
  {"co", nullptr},
};

void AddKeywordItems(const std::string &prefix, std::vector<Item> *out) {
  for (const auto &kw : kKeywords) {
    Item it;
    it.label = kw.label;
    it.kind = kItemKindKeyword;
    if (kw.snippet != nullptr) {
      it.snippet = true;
      it.insert = kw.snippet;
      it.detail = "snippet";
      it.rank = 6;
    } else {
      it.detail = "keyword";
      it.rank = 5;
    }
    if (PrefixMatch(prefix, it.label)) {
      it.rank = it.rank > 0 ? it.rank - 1 : 0;
    }
    PushItem(out, std::move(it));
  }
}

// Module members and builtin methods for a member-access context.
void AddMemberItems(const std::vector<DeclInfo> &decls, const WorkspaceIndex &index, int line,
                    const features::MemberContext &member, const std::string &prefix, std::vector<Item> *out) {
  if (member.entityName == "this") {
    // Members carry their class body as the scope row range: the
    // innermost class body containing the line owns `this.`.
    std::set<std::string> classNames;
    for (const auto &d : decls) {
      if (d.kind == DeclInfo::Class) {
        classNames.insert(d.name);
      }
    }
    int bestWidth = INT_MAX;
    for (const auto &d : decls) {
      if (d.name.empty() || d.container.empty() || classNames.count(d.container) == 0 || !d.scope.Contains(line)) {
        continue;
      }
      bestWidth = std::min(bestWidth, d.scope.Width());
    }
    if (bestWidth == INT_MAX) {
      return;
    }
    for (const auto &d : decls) {
      if (d.name.empty() || d.container.empty() || classNames.count(d.container) == 0 || !d.scope.Contains(line) ||
          d.scope.Width() != bestWidth) {
        continue;
      }
      Item it;
      it.label = d.name;
      if (d.kind == DeclInfo::Fn || d.kind == DeclInfo::Graph) {
        it.kind = kItemKindFunction;
        it.detail = FnDetail(d);
      } else if (d.kind == DeclInfo::Var || d.kind == DeclInfo::Const) {
        it.kind = d.kind == DeclInfo::Const ? kItemKindConstant : kItemKindVariable;
        it.detail = !d.annotation.empty() ? d.annotation : (!d.inferHint.empty() ? d.inferHint : "attr");
      } else {
        continue;
      }
      it.rank = PrefixMatch(prefix, d.name) ? 0 : 1;
      PushItem(out, std::move(it));
    }
    return;
  }
  bool entityIsModule = false;
  std::string entityType;
  if (!member.literalType.empty()) {
    entityType = features::TypeKeyForTypeText(member.literalType);
  } else {
    for (const auto &d : decls) {
      if (d.name != member.entityName) {
        continue;
      }
      if (d.kind == DeclInfo::Import) {
        entityIsModule = true;
        break;
      }
      if ((d.kind == DeclInfo::Var || d.kind == DeclInfo::Const || d.kind == DeclInfo::Param) &&
          d.scope.Contains(line) && entityType.empty()) {
        entityType = features::TypeKeyForTypeText(!d.annotation.empty() ? d.annotation : d.inferHint);
      }
    }
  }
  if (entityIsModule) {
    for (const auto &e : index.Stubs()) {
      if (e.kind == protocol::kSymbolKindMethod || e.containerName != member.entityName) {
        continue;
      }
      Item it;
      it.label = e.name;
      it.rank = PrefixMatch(prefix, e.name) ? 0 : 1;
      if (e.kind == protocol::kSymbolKindClass) {
        it.kind = kItemKindClass;
        it.detail = "class";
      } else {
        it.kind = kItemKindFunction;
        it.detail = "fn " + e.name + StubArgsText(e);
      }
      PushItem(out, std::move(it));
    }
    return;
  }
  if (!entityType.empty()) {
    for (const auto &e : index.Stubs()) {
      if (e.kind != protocol::kSymbolKindMethod || e.containerName != entityType) {
        continue;
      }
      Item it;
      it.label = e.name;
      it.kind = kItemKindMethod;
      it.detail = entityType + " method";
      it.rank = PrefixMatch(prefix, e.name) ? 0 : 1;
      PushItem(out, std::move(it));
    }
  }
}

}  // namespace

cJSON *BuildCompletion(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index) {
  const LineTable lines(doc.text);

  std::vector<DeclInfo> decls;
  if (doc.parse.module != nullptr) {
    features::WalkStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "",
                             features::RowRange{}, lines, &decls);
  }
  const std::string prefix = WordPrefixAt(lines, line, byteCol);

  std::vector<Item> items;

  // Member access first; a member context with no candidates falls
  // through to the default scope.
  const RecvContext recv = ReceiverAt(lines, line, byteCol, prefix);
  if (recv.isMember) {
    features::MemberContext member;
    member.entityName = recv.name;
    member.literalType = recv.literalType;
    AddMemberItems(decls, index, line, member, prefix, &items);
  }

  if (items.empty()) {
    std::string ctxPrefix;
    if (AnnotationContextAt(lines, line, byteCol, &ctxPrefix)) {
      const char *kPrimitives[] = {"int", "float", "bool", "str", "bytes", "list", "set", "dict", "void"};
      for (const char *prim : kPrimitives) {
        Item it;
        it.label = prim;
        it.kind = kItemKindClass;
        it.detail = "type";
        it.rank = PrefixMatch(ctxPrefix, prim) ? 0 : 1;
        PushItem(&items, std::move(it));
      }
      std::set<std::string> seen;
      for (const auto &d : decls) {
        if (d.kind != DeclInfo::Class || d.name.empty() || seen.count(d.name) > 0) {
          continue;
        }
        seen.insert(d.name);
        Item it;
        it.label = d.name;
        it.kind = kItemKindClass;
        it.detail = "class";
        it.rank = PrefixMatch(ctxPrefix, d.name) ? 0 : 1;
        PushItem(&items, std::move(it));
      }
      for (const auto &e : index.Stubs()) {
        if (e.kind != protocol::kSymbolKindClass) {
          continue;
        }
        Item it;
        it.label = e.name;
        it.kind = kItemKindClass;
        it.detail = e.containerName + " class";
        it.rank = PrefixMatch(ctxPrefix, e.name) ? 0 : 1;
        PushItem(&items, std::move(it));
      }
    } else if (ImportContextAt(lines, line, byteCol, &ctxPrefix)) {
      for (const std::string &mod : index.ModuleNames()) {
        Item it;
        it.label = mod;
        it.kind = kItemKindModule;
        it.detail = "module";
        it.rank = PrefixMatch(ctxPrefix, mod) ? 0 : 1;
        PushItem(&items, std::move(it));
      }
    } else {
      AddScopeItems(decls, line, prefix, &items);
      AddImportItems(decls, prefix, &items);
      AddIntrinsicItems(index, prefix, &items);
      AddKeywordItems(prefix, &items);
    }
  }

  // Heuristic order: rank first, then the label; dedup by label (first
  // wins); cap the default-context noise.
  std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
    if (a.rank != b.rank) {
      return a.rank < b.rank;
    }
    return a.label < b.label;
  });
  cJSON *arr = jsonrpc::NewArray();
  std::set<std::string> seen;
  size_t emitted = 0;
  for (const auto &it : items) {
    if (seen.count(it.label) > 0) {
      continue;
    }
    if (emitted >= kCompletionCap) {
      break;
    }
    seen.insert(it.label);
    cJSON *obj = NewObject();
    AddToObject(obj, "label", NewString(it.label.c_str()));
    AddToObject(obj, "kind", NewInt(it.kind));
    if (!it.detail.empty()) {
      AddToObject(obj, "detail", NewString(it.detail.c_str()));
    }
    if (!it.insert.empty() && it.insert != it.label) {
      AddToObject(obj, "insertText", NewString(it.insert.c_str()));
    }
    if (it.snippet) {
      AddToObject(obj, "insertTextFormat", NewInt(2));
    }
    AddToObject(obj, "sortText", NewString((std::string(1, static_cast<char>('0' + it.rank)) + it.label).c_str()));
    AddToArray(arr, obj);
    emitted += 1;
  }
  cJSON *result = NewObject();
  AddToObject(result, "isIncomplete", NewBool(false));
  AddToObject(result, "items", arr);
  return result;
}

}  // namespace lsp
}  // namespace lang
