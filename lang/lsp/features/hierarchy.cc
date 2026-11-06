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

// Call/type hierarchy (textDocument/prepareCallHierarchy with
// callHierarchy/{incoming,outgoing}Calls, prepareTypeHierarchy with
// typeHierarchy/{super,sub}types). One flat walk per document collects
// the function/graph/class definitions with their own row ranges, name
// spans and class bases. Open documents walk their live parse; indexed
// (never-opened) files resolve through the workspace index's recorded
// definition rows -- NEVER through an ad-hoc re-parse, because the
// frontend's AST pools are single-alive (a second parse while document
// parses are held corrupts them; see frontend.h's lifetime note).
// Incoming calls come from the same identifier-occurrence machinery as
// references, mapped to the innermost enclosing function (definition
// names never count as call sites); outgoing calls come from the
// analysis pass's callee records (the same positions semanticTokens
// classifies as "function"), resolved against top-level function/graph
// declarations only -- method and constructor calls stay unresolved
// (their names are ambiguous across classes), a documented v1 boundary.

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "lsp/features.h"
#include "lsp/index.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

// One collected definition: rows are the statement's own (inclusive).
// The POD form (HierarchyRecord) crosses into the workspace index, so
// both shapes must stay field-compatible by design.
struct HierarchyNode {
  int kind = protocol::kSymbolKindFunction;  // LSP SymbolKind
  std::string name;
  features::Span nameSpan{1, 0, 0};
  int stmtCol = 0;  // 0-based byte col of the statement start
  int firstLine = 1;
  int lastLine = 1;
  std::vector<std::string> bases;  // classes only
};

namespace {

void CollectBaseNames(const parser::ExprNode *bases, std::vector<std::string> *out) {
  if (bases == nullptr) {
    return;
  }
  if (bases->type == parser::ExprType_List) {
    for (size_t i = 0; i < bases->expr.List.len; ++i) {
      CollectBaseNames(bases->expr.List.values[i], out);
    }
    return;
  }
  const std::string *name = features::NameOf(bases);
  if (name != nullptr) {
    out->push_back(*name);
    return;
  }
  if (bases->type == parser::ExprType_Attribute && bases->expr.Attribute.attribute->type == parser::ExprType_Name) {
    out->push_back(*bases->expr.Attribute.attribute->expr.Name.identifier);
  }
}

void CollectHierarchyFromBody(const parser::StmtConstPtr *body, size_t len, const std::string &container,
                              std::vector<HierarchyNode> *out) {
  for (size_t i = 0; i < len; ++i) {
    const parser::StmtNode *stmt = body[i];
    if (stmt == nullptr) {
      continue;
    }
    switch (stmt->type) {
      case parser::StmtType_Function:
      case parser::StmtType_Graph: {
        const bool isGraph = stmt->type == parser::StmtType_Graph;
        parser::ExprConstPtr nameExpr = isGraph ? stmt->stmt.Graph.name : stmt->stmt.Function.name;
        const std::string *name = features::NameOf(nameExpr);
        if (name == nullptr || name->empty()) {
          break;
        }
        HierarchyNode n;
        n.kind = protocol::kSymbolKindFunction;
        if (!container.empty()) {
          n.kind = protocol::kSymbolKindMethod;
        }
        n.name = *name;
        n.nameSpan = features::ExprSpan(nameExpr);
        n.stmtCol = stmt->columnStart;
        n.firstLine = stmt->lineStart;
        n.lastLine = stmt->lineEnd >= stmt->lineStart ? stmt->lineEnd : stmt->lineStart;
        out->push_back(std::move(n));
        const parser::StmtConstPtr *fnBody = isGraph ? stmt->stmt.Graph.body : stmt->stmt.Function.body;
        const size_t fnLen = isGraph ? stmt->stmt.Graph.len : stmt->stmt.Function.len;
        CollectHierarchyFromBody(fnBody, fnLen, *name, out);
        break;
      }
      case parser::StmtType_Class: {
        const std::string *name = features::NameOf(stmt->stmt.Class.name);
        if (name == nullptr || name->empty()) {
          break;
        }
        HierarchyNode n;
        n.kind = protocol::kSymbolKindClass;
        n.name = *name;
        n.nameSpan = features::ExprSpan(stmt->stmt.Class.name);
        n.stmtCol = stmt->columnStart;
        n.firstLine = stmt->lineStart;
        n.lastLine = stmt->lineEnd >= stmt->lineStart ? stmt->lineEnd : stmt->lineStart;
        CollectBaseNames(stmt->stmt.Class.bases, &n.bases);
        out->push_back(std::move(n));
        CollectHierarchyFromBody(stmt->stmt.Class.body, stmt->stmt.Class.len, *name, out);
        break;
      }
      case parser::StmtType_If:
        CollectHierarchyFromBody(stmt->stmt.If.ifBody, stmt->stmt.If.ifLen, container, out);
        CollectHierarchyFromBody(stmt->stmt.If.elseBody, stmt->stmt.If.elseLen, container, out);
        break;
      case parser::StmtType_For:
        CollectHierarchyFromBody(stmt->stmt.For.body, stmt->stmt.For.len, container, out);
        break;
      case parser::StmtType_While:
        CollectHierarchyFromBody(stmt->stmt.While.body, stmt->stmt.While.len, container, out);
        break;
      case parser::StmtType_Try:
        CollectHierarchyFromBody(stmt->stmt.Try.tryBody, stmt->stmt.Try.tryLen, container, out);
        for (size_t ci = 0; ci < stmt->stmt.Try.catchCount; ++ci) {
          CollectHierarchyFromBody(stmt->stmt.Try.catchBodies[ci], stmt->stmt.Try.catchBodyLens[ci], container, out);
        }
        CollectHierarchyFromBody(stmt->stmt.Try.finallyBody, stmt->stmt.Try.finallyLen, container, out);
        break;
      case parser::StmtType_Block:
        CollectHierarchyFromBody(stmt->stmt.Block.body, stmt->stmt.Block.len, container, out);
        break;
      default:
        break;
    }
  }
}

// The innermost node whose rows contain `line`; when the position sits on
// a definition name span, that node always wins.
const HierarchyNode *PickNode(const std::vector<HierarchyNode> &nodes, int line, int byteCol, bool wantClass) {
  const HierarchyNode *best = nullptr;
  for (const auto &n : nodes) {
    if (wantClass != (n.kind == protocol::kSymbolKindClass)) {
      continue;
    }
    if (line < n.firstLine || line > n.lastLine) {
      continue;
    }
    if (n.nameSpan.line == line && byteCol >= n.nameSpan.col && byteCol < n.nameSpan.col + n.nameSpan.len) {
      return &n;
    }
    if (best == nullptr || (n.lastLine - n.firstLine) < (best->lastLine - best->firstLine)) {
      best = &n;
    }
  }
  return best;
}

cJSON *MakePos(const frontend::LineTable &lines, int line, int byteCol, frontend::CharEncoding enc) {
  cJSON *pos = jsonrpc::NewObject();
  jsonrpc::AddToObject(pos, "line", jsonrpc::NewInt(line - 1));
  jsonrpc::AddToObject(
    pos, "character",
    jsonrpc::NewInt(static_cast<int64_t>(frontend::ByteColToCharCol(lines.LineText(line - 1), byteCol, enc))));
  return pos;
}

cJSON *BuildItem(int kind, const std::string &name, const std::string &uri, int nameLine, int nameCol, int nameLen,
                 int stmtCol, int firstLine, int lastLine, const frontend::LineTable &lines,
                 frontend::CharEncoding enc) {
  int tailLine = lastLine;
  if (tailLine < 1 || tailLine > lines.LineCount()) {
    tailLine = firstLine;
  }
  const std::string_view tail = lines.LineText(tailLine - 1);
  cJSON *range = jsonrpc::NewObject();
  jsonrpc::AddToObject(range, "start", MakePos(lines, firstLine, stmtCol, enc));
  jsonrpc::AddToObject(range, "end", MakePos(lines, tailLine, static_cast<int>(tail.size()), enc));
  cJSON *sel = jsonrpc::NewObject();
  jsonrpc::AddToObject(sel, "start", MakePos(lines, nameLine, nameCol, enc));
  jsonrpc::AddToObject(sel, "end", MakePos(lines, nameLine, nameCol + nameLen, enc));
  cJSON *item = jsonrpc::NewObject();
  jsonrpc::AddToObject(item, "name", jsonrpc::NewString(name.c_str()));
  jsonrpc::AddToObject(item, "kind", jsonrpc::NewInt(kind));
  jsonrpc::AddToObject(item, "uri", jsonrpc::NewString(uri.c_str()));
  jsonrpc::AddToObject(item, "range", range);
  jsonrpc::AddToObject(item, "selectionRange", sel);
  return item;
}

cJSON *BuildItem(const HierarchyNode &n, const std::string &uri, const frontend::LineTable &lines,
                 frontend::CharEncoding enc) {
  return BuildItem(n.kind, n.name, uri, n.nameSpan.line, n.nameSpan.col, n.nameSpan.len, n.stmtCol, n.firstLine,
                   n.lastLine, lines, enc);
}

// The source text of a uri: the open document when held, else the file on
// disk ("" when neither). File reads are safe at any time; parses are not.
std::string SourceOfUri(DocumentStore &docs, const std::string &uri) {
  DocumentStore::Doc *doc = docs.Find(uri);
  if (doc != nullptr) {
    return doc->text;
  }
  std::string path = uri;
  if (path.rfind("file://", 0) == 0) {
    path.erase(0, 7);
    size_t pct = path.find("%20");
    while (pct != std::string::npos) {
      path.replace(pct, 3, " ");
      pct = path.find("%20");
    }
  }
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return "";
  }
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return text;
}

// The hierarchy nodes of one uri: the live parse of an open document, or
// the workspace index's recorded definitions (never a fresh parse).
std::vector<HierarchyNode> NodesOfUri(DocumentStore &docs, WorkspaceIndex &index, const std::string &uri) {
  std::vector<HierarchyNode> nodes;
  DocumentStore::Doc *doc = docs.Find(uri);
  if (doc != nullptr && doc->parse.module != nullptr) {
    std::vector<features::HierarchyRecord> recs;
    features::CollectHierarchyRecords(doc->parse.module, &recs);
    for (const auto &r : recs) {
      HierarchyNode n;
      n.kind = r.kind;
      n.name = r.name;
      n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
      n.stmtCol = r.stmtCol;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      nodes.push_back(std::move(n));
    }
    return nodes;
  }
  for (const auto &r : index.HierarchyNodes()) {
    if (r.path + "" == uri) {
      HierarchyNode n;
      n.kind = r.kind;
      n.name = r.name;
      n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
      n.stmtCol = r.nameCol;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      nodes.push_back(std::move(n));
    }
  }
  return nodes;
}

// The node a hierarchy item refers to: match the echoed selection-range
// start against the target document's walked nodes.
const HierarchyNode *MatchItem(const std::vector<HierarchyNode> &nodes, const cJSON *item, bool wantClass) {
  const cJSON *sel = jsonrpc::GetObjectField(item, "selectionRange");
  const cJSON *start = jsonrpc::GetObjectField(sel, "start");
  const int line = jsonrpc::GetIntField(start, "line", -1) + 1;
  const int character = jsonrpc::GetIntField(start, "character", -1);
  if (line < 1 || character < 0) {
    return nullptr;
  }
  for (const auto &n : nodes) {
    if (wantClass != (n.kind == protocol::kSymbolKindClass)) {
      continue;
    }
    if (n.nameSpan.line != line) {
      continue;
    }
    if (n.nameSpan.col == character || (character > n.nameSpan.col && character <= n.nameSpan.col + n.nameSpan.len)) {
      return &n;
    }
  }
  return nullptr;
}

}  // namespace

void features::CollectHierarchyRecords(const parser::StmtNode *module, std::vector<HierarchyRecord> *out) {
  if (module == nullptr || module->type != parser::StmtType_Module) {
    return;
  }
  std::vector<HierarchyNode> nodes;
  CollectHierarchyFromBody(module->stmt.Module.body, module->stmt.Module.len, "", &nodes);
  for (const auto &n : nodes) {
    HierarchyRecord r;
    r.kind = n.kind;
    r.name = n.name;
    r.nameLine = n.nameSpan.line;
    r.nameCol = n.nameSpan.col;
    r.nameLen = n.nameSpan.len;
    r.stmtCol = n.stmtCol;
    r.firstLine = n.firstLine;
    r.lastLine = n.lastLine;
    r.bases = n.bases;
    out->push_back(std::move(r));
  }
}

void CollectClassBases(const parser::StmtNode *module,
                       std::vector<std::pair<std::string, std::vector<std::string>>> *out) {
  if (module == nullptr || module->type != parser::StmtType_Module) {
    return;
  }
  std::vector<HierarchyNode> nodes;
  CollectHierarchyFromBody(module->stmt.Module.body, module->stmt.Module.len, "", &nodes);
  for (const auto &n : nodes) {
    if (n.kind == protocol::kSymbolKindClass) {
      out->push_back({n.name, n.bases});
    }
  }
}

cJSON *BuildPrepareCallHierarchy(DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                                 frontend::CharEncoding enc) {
  const frontend::LineTable lines(doc.text);
  std::vector<HierarchyNode> nodes;
  if (doc.parse.module != nullptr) {
    std::vector<features::HierarchyRecord> recs;
    features::CollectHierarchyRecords(doc.parse.module, &recs);
    for (const auto &r : recs) {
      HierarchyNode n;
      n.kind = r.kind;
      n.name = r.name;
      n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
      n.stmtCol = r.stmtCol;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      nodes.push_back(std::move(n));
    }
  }
  cJSON *arr = jsonrpc::NewArray();
  const HierarchyNode *n = PickNode(nodes, line, byteCol, false);
  if (n != nullptr) {
    jsonrpc::AddToArray(arr, BuildItem(*n, uri, lines, enc));
  }
  return arr;
}

cJSON *BuildPrepareTypeHierarchy(DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                                 frontend::CharEncoding enc) {
  const frontend::LineTable lines(doc.text);
  std::vector<HierarchyNode> nodes;
  if (doc.parse.module != nullptr) {
    std::vector<features::HierarchyRecord> recs;
    features::CollectHierarchyRecords(doc.parse.module, &recs);
    for (const auto &r : recs) {
      HierarchyNode n;
      n.kind = r.kind;
      n.name = r.name;
      n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
      n.stmtCol = r.stmtCol;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      nodes.push_back(std::move(n));
    }
  }
  cJSON *arr = jsonrpc::NewArray();
  const HierarchyNode *n = PickNode(nodes, line, byteCol, true);
  if (n != nullptr) {
    jsonrpc::AddToArray(arr, BuildItem(*n, uri, lines, enc));
  }
  return arr;
}

cJSON *BuildIncomingCalls(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc) {
  const cJSON *uriV = jsonrpc::GetObjectField(item, "uri");
  if (uriV == nullptr || uriV->valuestring == nullptr) {
    return jsonrpc::NewArray();
  }
  const std::string itemUri = uriV->valuestring;
  const std::vector<HierarchyNode> itemNodes = NodesOfUri(docs, index, itemUri);
  const HierarchyNode *target = MatchItem(itemNodes, item, false);
  if (target == nullptr) {
    return jsonrpc::NewArray();
  }
  // occurrence scan (the references machinery): open documents first,
  // then the indexed workspace files
  std::map<std::string, std::vector<features::Span>> byUri;
  for (const auto &kv : docs.AllDocs()) {
    for (const auto &sp : IdentifierOccurrences(kv.second.parse, target->name)) {
      if (kv.first == itemUri && sp.line == target->nameSpan.line) {
        continue;  // the declaration itself
      }
      byUri[kv.first].push_back(sp);
    }
  }
  for (const auto &occ : index.FindOccurrences(target->name)) {
    const std::string uri = "file://" + occ.path;
    features::Span sp{occ.line, occ.col, occ.len};
    if (uri == itemUri && sp.line == target->nameSpan.line) {
      continue;
    }
    bool dup = false;
    for (const auto &prev : byUri[uri]) {
      if (prev.line == sp.line && prev.col == sp.col) {
        dup = true;
        break;
      }
    }
    if (!dup) {
      byUri[uri].push_back(sp);
    }
  }
  // map every occurrence to the innermost enclosing function of its
  // document; group callers and accumulate the call ranges
  struct Caller {
    HierarchyNode node;
    std::string uri;
    std::vector<cJSON *> ranges;
  };
  std::vector<Caller> callers;
  std::map<std::string, size_t> callerIdx;  // uri + nameSpan key -> caller
  for (const auto &kv : byUri) {
    const std::vector<HierarchyNode> nodes = NodesOfUri(docs, index, kv.first);
    if (nodes.empty()) {
      continue;
    }
    for (const auto &sp : kv.second) {
      // a definition name of this document is never a call site (a
      // same-named method's own def line would otherwise count as a call
      // of the target)
      bool isDefName = false;
      for (const auto &n : nodes) {
        if (n.nameSpan.line == sp.line && n.nameSpan.col == sp.col) {
          isDefName = true;
          break;
        }
      }
      if (isDefName) {
        continue;
      }
      const HierarchyNode *fn = PickNode(nodes, sp.line, sp.col, false);
      if (fn == nullptr) {
        continue;  // module-level occurrence: no caller
      }
      const std::string key =
        kv.first + ":" + std::to_string(fn->nameSpan.line) + ":" + std::to_string(fn->nameSpan.col);
      auto it = callerIdx.find(key);
      if (it == callerIdx.end()) {
        Caller c;
        c.node = *fn;
        c.uri = kv.first;
        callers.push_back(std::move(c));
        it = callerIdx.emplace(key, callers.size() - 1).first;
      }
      const std::string text = SourceOfUri(docs, kv.first);
      const frontend::LineTable lt(text);
      callers[callerIdx[key]].ranges.push_back(protocol::MakeRange(lt, sp.line, sp.col, sp.len, enc));
    }
  }
  cJSON *arr = jsonrpc::NewArray();
  for (auto &c : callers) {
    const std::string text = SourceOfUri(docs, c.uri);
    const frontend::LineTable lines(text);
    cJSON *call = jsonrpc::NewObject();
    jsonrpc::AddToObject(call, "from", BuildItem(c.node, c.uri, lines, enc));
    cJSON *rs = jsonrpc::NewArray();
    for (const auto &r : c.ranges) {
      jsonrpc::AddToArray(rs, r);
    }
    jsonrpc::AddToObject(call, "fromRanges", rs);
    jsonrpc::AddToArray(arr, call);
  }
  return arr;
}

cJSON *BuildOutgoingCalls(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc) {
  const cJSON *uriV = jsonrpc::GetObjectField(item, "uri");
  if (uriV == nullptr || uriV->valuestring == nullptr) {
    return jsonrpc::NewArray();
  }
  const std::string itemUri = uriV->valuestring;
  const std::vector<HierarchyNode> itemNodes = NodesOfUri(docs, index, itemUri);
  const HierarchyNode *target = MatchItem(itemNodes, item, false);
  if (target == nullptr) {
    return jsonrpc::NewArray();
  }
  DocumentStore::Doc *doc = docs.Find(itemUri);
  if (doc == nullptr || doc->parse.module == nullptr || doc->parse.tokenRecords.empty()) {
    // outgoing calls read the analysis pass's callee records, which only
    // open (analyzed) documents carry -- a documented v1 boundary
    return jsonrpc::NewArray();
  }
  const frontend::LineTable lines(doc->text);
  // callee resolution pool: top-level function declarations of every open
  // document plus the indexed workspace files
  struct FnTarget {
    std::string uri;
    HierarchyNode node;
  };
  std::map<std::string, FnTarget> fnIndex;  // name -> first hit
  for (const auto &kv : docs.AllDocs()) {
    const std::vector<HierarchyNode> nodes = NodesOfUri(docs, index, kv.first);
    for (const auto &n : nodes) {
      if (n.kind == protocol::kSymbolKindFunction && !fnIndex.count(n.name)) {
        fnIndex[n.name] = FnTarget{kv.first, n};
      }
    }
  }
  if (index.workspaceRoot().size() > 0) {
    for (const auto &r : index.HierarchyNodes()) {
      if (r.kind == protocol::kSymbolKindFunction && !fnIndex.count(r.name)) {
        HierarchyNode n;
        n.kind = r.kind;
        n.name = r.name;
        n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
        n.stmtCol = r.nameCol;
        n.firstLine = r.firstLine;
        n.lastLine = r.lastLine;
        fnIndex[r.name] = FnTarget{"file://" + r.path, std::move(n)};
      }
    }
  }
  struct Out {
    std::string uri;
    HierarchyNode node;
    std::vector<cJSON *> ranges;
  };
  std::vector<Out> outs;
  std::map<std::string, size_t> outIdx;
  for (const auto &rec : doc->parse.tokenRecords) {
    if (rec.kind != 1 || rec.line < target->firstLine || rec.line > target->lastLine) {
      continue;  // only callee records inside the target's own rows
    }
    bool isDefName = false;
    for (const auto &n : itemNodes) {
      if (n.nameSpan.line == rec.line && n.nameSpan.col == rec.colStart) {
        isDefName = true;
        break;
      }
    }
    if (isDefName) {
      continue;
    }
    const std::string_view lineText = lines.LineText(rec.line - 1);
    int end = rec.colEnd;
    if (end > static_cast<int>(lineText.size())) {
      end = static_cast<int>(lineText.size());
    }
    if (end <= rec.colStart) {
      continue;
    }
    const std::string callee(lineText.substr(rec.colStart, end - rec.colStart));
    auto it = fnIndex.find(callee);
    if (it == fnIndex.end()) {
      continue;  // method/constructor calls stay unresolved (v1 boundary)
    }
    const std::string key = it->second.uri + ":" + std::to_string(it->second.node.nameSpan.line) + ":" +
                            std::to_string(it->second.node.nameSpan.col);
    auto oit = outIdx.find(key);
    if (oit == outIdx.end()) {
      Out o;
      o.uri = it->second.uri;
      o.node = it->second.node;
      outs.push_back(std::move(o));
      oit = outIdx.emplace(key, outs.size() - 1).first;
    }
    outs[outIdx[key]].ranges.push_back(
      protocol::MakeRange(lines, rec.line, rec.colStart, rec.colEnd - rec.colStart, enc));
  }
  cJSON *arr = jsonrpc::NewArray();
  for (auto &o : outs) {
    const std::string text = SourceOfUri(docs, o.uri);
    const frontend::LineTable olines(text);
    cJSON *call = jsonrpc::NewObject();
    jsonrpc::AddToObject(call, "to", BuildItem(o.node, o.uri, olines, enc));
    cJSON *rs = jsonrpc::NewArray();
    for (const auto &r : o.ranges) {
      jsonrpc::AddToArray(rs, r);
    }
    jsonrpc::AddToObject(call, "fromRanges", rs);
    jsonrpc::AddToArray(arr, call);
  }
  return arr;
}

cJSON *BuildSupertypes(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc) {
  const cJSON *uriV = jsonrpc::GetObjectField(item, "uri");
  if (uriV == nullptr || uriV->valuestring == nullptr) {
    return jsonrpc::NewArray();
  }
  const std::string itemUri = uriV->valuestring;
  const std::vector<HierarchyNode> itemNodes = NodesOfUri(docs, index, itemUri);
  const HierarchyNode *target = MatchItem(itemNodes, item, true);
  if (target == nullptr) {
    return jsonrpc::NewArray();
  }
  cJSON *arr = jsonrpc::NewArray();
  std::set<std::string> seen;
  for (const auto &base : target->bases) {
    // resolve through the open documents first, then the indexed files
    bool resolved = false;
    for (const auto &kv : docs.AllDocs()) {
      const std::vector<HierarchyNode> nodes = NodesOfUri(docs, index, kv.first);
      for (const auto &n : nodes) {
        if (n.kind == protocol::kSymbolKindClass && n.name == base) {
          const std::string key = kv.first + ":" + std::to_string(n.nameSpan.line);
          if (!seen.count(key)) {
            seen.insert(key);
            const frontend::LineTable lines(kv.second.text);
            jsonrpc::AddToArray(arr, BuildItem(n, kv.first, lines, enc));
          }
          resolved = true;
          break;
        }
      }
      if (resolved) {
        break;
      }
    }
    if (resolved) {
      continue;
    }
    for (const auto &r : index.HierarchyNodes()) {
      if (r.kind != protocol::kSymbolKindClass || r.name != base) {
        continue;
      }
      const std::string uri = "file://" + r.path;
      const std::string key = uri + ":" + std::to_string(r.nameLine);
      if (seen.count(key)) {
        continue;
      }
      const std::string text = SourceOfUri(docs, uri);
      if (text.empty()) {
        continue;
      }
      seen.insert(key);
      const frontend::LineTable lines(text);
      HierarchyNode n;
      n.kind = r.kind;
      n.name = r.name;
      n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
      n.stmtCol = r.nameCol;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      jsonrpc::AddToArray(arr, BuildItem(n, uri, lines, enc));
      break;
    }
  }
  return arr;
}

cJSON *BuildSubtypes(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc) {
  const cJSON *uriV = jsonrpc::GetObjectField(item, "uri");
  if (uriV == nullptr || uriV->valuestring == nullptr) {
    return jsonrpc::NewArray();
  }
  const std::string itemUri = uriV->valuestring;
  const std::vector<HierarchyNode> itemNodes = NodesOfUri(docs, index, itemUri);
  const HierarchyNode *target = MatchItem(itemNodes, item, true);
  if (target == nullptr) {
    return jsonrpc::NewArray();
  }
  cJSON *arr = jsonrpc::NewArray();
  std::set<std::string> seen;
  auto addClass = [&arr, &seen, enc](const HierarchyNode &n, const std::string &uri, const std::string &text) {
    const std::string key = uri + ":" + std::to_string(n.nameSpan.line);
    if (seen.count(key)) {
      return;
    }
    seen.insert(key);
    const frontend::LineTable lines(text);
    jsonrpc::AddToArray(arr, BuildItem(n, uri, lines, enc));
  };
  // open documents: classes whose bases name the target
  for (const auto &kv : docs.AllDocs()) {
    const std::vector<HierarchyNode> nodes = NodesOfUri(docs, index, kv.first);
    for (const auto &n : nodes) {
      if (n.kind != protocol::kSymbolKindClass) {
        continue;
      }
      bool derived = false;
      for (const auto &b : n.bases) {
        if (b == target->name) {
          derived = true;
          break;
        }
      }
      if (derived) {
        addClass(n, kv.first, kv.second.text);
      }
    }
  }
  // indexed workspace files (never-opened documents)
  for (const auto &r : index.HierarchyNodes()) {
    if (r.kind != protocol::kSymbolKindClass) {
      continue;
    }
    bool derived = false;
    for (const auto &b : r.bases) {
      if (b == target->name) {
        derived = true;
        break;
      }
    }
    if (!derived) {
      continue;
    }
    const std::string uri = "file://" + r.path;
    const std::string key = uri + ":" + std::to_string(r.nameLine);
    if (seen.count(key)) {
      continue;
    }
    const std::string text = SourceOfUri(docs, uri);
    if (text.empty()) {
      continue;
    }
    HierarchyNode n;
    n.kind = r.kind;
    n.name = r.name;
    n.nameSpan = features::Span{r.nameLine, r.nameCol, r.nameLen};
    n.stmtCol = r.nameCol;
    n.firstLine = r.firstLine;
    n.lastLine = r.lastLine;
    n.bases = r.bases;
    addClass(n, uri, text);
  }
  return arr;
}

}  // namespace lsp
}  // namespace lang
