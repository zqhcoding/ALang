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

// textDocument/signatureHelp (features/signature.cc): the enclosing
// call's argument list is found by walking the token stream backwards
// from the cursor with a paren-depth stack (multi-line calls included,
// strings and comments already excluded by the lexer). The callee
// resolves name-based through the document declarations first, then the
// stub manifests (module functions, intrinsics, builtin methods).

#include <algorithm>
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
using IndexEntry = lang::lsp::IndexEntry;
using frontend::CharEncoding;
using frontend::LineTable;
using jsonrpc::AddToArray;
using jsonrpc::AddToObject;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

// One resolved signature candidate.
struct SignatureInfo {
  std::string label;                // "fn add(a, b)"
  std::vector<std::string> params;  // parameter names (label slices)
  bool hasParams = false;           // the label carries a (…) list
};

// The fn/graph declaration of `callee` from the document walk.
bool DeclSignature(const std::vector<DeclInfo> &decls, const std::string &callee, SignatureInfo *out) {
  for (const auto &d : decls) {
    if (d.name != callee || (d.kind != DeclInfo::Fn && d.kind != DeclInfo::Graph)) {
      continue;
    }
    out->label = (d.kind == DeclInfo::Graph ? "graph " : "fn ") + d.name + "(" + d.signature + ")";
    out->params.clear();
    // The parameter names split on the ", " separators of the signature.
    size_t start = 0;
    while (start <= d.signature.size()) {
      size_t comma = d.signature.find(", ", start);
      const size_t end = comma == std::string::npos ? d.signature.size() : comma;
      if (end > start) {
        out->params.push_back(d.signature.substr(start, end - start));
      }
      if (comma == std::string::npos) {
        break;
      }
      start = comma + 2;
    }
    out->hasParams = true;
    return true;
  }
  return false;
}

// The fn label with parameter names from one manifest entry.
void FillStubSignature(const IndexEntry &e, SignatureInfo *out) {
  out->label = "fn " + e.name + "(";
  out->params = e.argNames;
  for (size_t i = 0; i < e.argNames.size(); ++i) {
    if (i > 0) {
      out->label += ", ";
    }
    out->label += e.argNames[i];
  }
  if (e.argCount >= 0 && static_cast<size_t>(e.argCount) != e.argNames.size()) {
    if (!e.argNames.empty()) {
      out->label += ", ";
    }
    out->label += "...";
  }
  out->label += ")";
  out->hasParams = true;
}

// The stub manifests: module functions carry argNames; intrinsics and
// builtin methods are name-only. `preferredContainer` narrows the match to
// the module the call site qualified with (the receiver resolved through
// the document's import bindings); several modules expose functions under
// one name (path.parse, uuid.parse, json.parse), and a bare-name first hit
// makes the signature depend on the manifest's module order.
bool StubSignature(const WorkspaceIndex &index, const std::string &callee, const std::string &preferredContainer,
                   SignatureInfo *out) {
  if (!preferredContainer.empty()) {
    for (const auto &e : index.ExactStubs(callee)) {
      if (e.kind == protocol::kSymbolKindClass || e.kind == protocol::kSymbolKindMethod) {
        continue;
      }
      if (e.containerName == preferredContainer) {
        FillStubSignature(e, out);
        return true;
      }
    }
  }
  // The bare-name fallback: prefer an entry that carries parameter names.
  // Several modules expose functions under one name (path.parse,
  // uuid.parse, json.parse) and some manifests list only the arity; the
  // first informed entry answers with a usable signature where the first
  // entry in manifest order may carry none.
  const std::vector<IndexEntry> candidates = index.ExactStubs(callee);
  const IndexEntry *informed = nullptr;
  const IndexEntry *first = nullptr;
  for (const auto &e : candidates) {
    if (e.kind == protocol::kSymbolKindClass) {
      continue;
    }
    if (first == nullptr) {
      first = &e;
    }
    if (informed == nullptr && e.kind != protocol::kSymbolKindMethod && !e.argNames.empty()) {
      informed = &e;
    }
  }
  if (informed != nullptr) {
    FillStubSignature(*informed, out);
    return true;
  }
  if (first != nullptr) {
    if (first->kind == protocol::kSymbolKindMethod) {
      out->label = "method " + first->name + "()";
      out->params.clear();
      out->hasParams = true;
      return true;
    }
    FillStubSignature(*first, out);
    return true;
  }
  return false;
}

// The enclosing call at the cursor: the callee name plus the number of
// top-level commas between the open paren and the cursor. `container`
// carries the receiver identifier of a `mod.fn(...)` call site (empty for
// plain calls).
struct CallContext {
  bool inCall = false;
  std::string callee;
  std::string container;
  int commaCount = 0;
};

CallContext CallContextAt(const frontend::ParseOutcome &parse, int line, int byteCol) {
  CallContext ctx;
  if (parse.tokens == nullptr) {
    return ctx;
  }
  const auto &tokens = *parse.tokens;
  // The tokens fully left of the cursor on any line (calls span rows).
  size_t end = tokens.size();
  while (end > 0) {
    const auto &tok = tokens[end - 1];
    if (tok.lineStart < line || (tok.lineStart == line && tok.columnEnd <= byteCol)) {
      break;
    }
    end -= 1;
  }
  int depth = 0;
  for (size_t i = end; i > 0; --i) {
    const auto &tok = tokens[i - 1];
    if (tok.type == lexer::TokenType_Separator) {
      if (tok.data.sp == lexer::SpId_Space || tok.data.sp == lexer::SpId_Tab) {
        continue;
      }
      if (tok.data.sp == lexer::SpId_RightParenthesis) {
        depth += 1;
        continue;
      }
      if (tok.data.sp == lexer::SpId_LeftParenthesis) {
        if (depth == 0) {
          // The callee is the nearest identifier left of the paren (the
          // attribute tail for `mod.fn(...)` calls); the identifier left of
          // the separating dot is the receiver.
          size_t j = i - 1;
          while (j > 0) {
            const auto &prev = tokens[j - 1];
            if (prev.type == lexer::TokenType_Separator &&
                (prev.data.sp == lexer::SpId_Space || prev.data.sp == lexer::SpId_Tab)) {
              j -= 1;
              continue;
            }
            if (prev.type == lexer::TokenType_Identifier) {
              ctx.callee = prev.name;
              size_t k = j - 1;
              while (k > 0) {
                const auto &recv = tokens[k - 1];
                if (recv.type == lexer::TokenType_Separator &&
                    (recv.data.sp == lexer::SpId_Space || recv.data.sp == lexer::SpId_Tab)) {
                  k -= 1;
                  continue;
                }
                if (recv.type == lexer::TokenType_Separator && recv.data.sp == lexer::SpId_Dot) {
                  k -= 1;
                  while (k > 0) {
                    const auto &owner = tokens[k - 1];
                    if (owner.type == lexer::TokenType_Separator &&
                        (owner.data.sp == lexer::SpId_Space || owner.data.sp == lexer::SpId_Tab)) {
                      k -= 1;
                      continue;
                    }
                    if (owner.type == lexer::TokenType_Identifier) {
                      ctx.container = owner.name;
                    }
                    break;
                  }
                }
                break;
              }
            }
            break;
          }
          ctx.inCall = !ctx.callee.empty();
          return ctx;
        }
        depth -= 1;
        continue;
      }
      if (tok.data.sp == lexer::SpId_Comma && depth == 0) {
        ctx.commaCount += 1;
        continue;
      }
      continue;
    }
    // Any other token (keyword, operator, literal, identifier): a `fn`
    // keyword or a statement boundary before reaching a paren means the
    // cursor is not inside a call argument list.
    if (tok.type == lexer::TokenType_Keyword) {
      return ctx;
    }
  }
  return ctx;
}

}  // namespace

cJSON *BuildSignatureHelp(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index) {
  const LineTable lines(doc.text);
  std::vector<DeclInfo> decls;
  if (doc.parse.module != nullptr) {
    features::WalkStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "",
                             features::RowRange{}, lines, &decls);
  }
  const CallContext call = CallContextAt(doc.parse, line, byteCol);
  if (!call.inCall) {
    return nullptr;
  }
  // The module the call site qualifies with: the receiver's import binding
  // (`import json` names the module json; `import json.parse as jp` binds
  // jp to the json module). Empty for plain calls.
  std::string preferredContainer;
  if (!call.container.empty()) {
    for (const auto &d : decls) {
      if (d.kind != DeclInfo::Import || d.name != call.container) {
        continue;
      }
      const size_t dot = d.name.find('.');
      preferredContainer = dot == std::string::npos ? d.name : d.name.substr(0, dot);
      break;
    }
  }
  SignatureInfo sig;
  if (!DeclSignature(decls, call.callee, &sig) && !StubSignature(index, call.callee, preferredContainer, &sig)) {
    return nullptr;
  }

  cJSON *jsonSig = NewObject();
  AddToObject(jsonSig, "label", NewString(sig.label.c_str()));
  cJSON *parameters = jsonrpc::NewArray();
  if (sig.hasParams) {
    // Parameter labels are [start, end) byte offsets into the label:
    // each name sits in order inside the "(...)" section.
    const size_t open = sig.label.find('(');
    size_t from = open == std::string::npos ? sig.label.size() : open + 1;
    for (const std::string &p : sig.params) {
      const size_t at = sig.label.find(p, from);
      if (at == std::string::npos) {
        continue;
      }
      cJSON *param = NewObject();
      cJSON *labelPair = jsonrpc::NewArray();
      jsonrpc::AddToArray(labelPair, NewInt(static_cast<int64_t>(at)));
      jsonrpc::AddToArray(labelPair, NewInt(static_cast<int64_t>(at + p.size())));
      AddToObject(param, "label", labelPair);
      AddToArray(parameters, param);
      from = at + p.size();
    }
  }
  AddToObject(jsonSig, "parameters", parameters);

  cJSON *signatures = jsonrpc::NewArray();
  AddToArray(signatures, jsonSig);
  cJSON *result = NewObject();
  AddToObject(result, "signatures", signatures);
  AddToObject(result, "activeSignature", NewInt(0));
  const int active =
    sig.params.empty() ? 0 : static_cast<int>(std::min(static_cast<size_t>(call.commaCount), sig.params.size() - 1));
  AddToObject(result, "activeParameter", NewInt(active));
  return result;
}

}  // namespace lsp
}  // namespace lang
