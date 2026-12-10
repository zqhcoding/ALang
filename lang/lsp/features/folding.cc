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

// textDocument/foldingRange (features/folding.cc): one fold per
// multi-line block statement, lines 0-based inclusive.

#include <vector>

#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"
#include "parser/ast_node.h"

namespace lang {
namespace lsp {

namespace {

using jsonrpc::AddToObject;
using jsonrpc::NewArray;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using parser::StmtConstPtr;

struct Fold {
  int startLine;  // 1-based inclusive
  int endLine;    // 1-based inclusive
};

void CollectFoldsFromBody(const parser::StmtConstPtr *body, size_t len, std::vector<Fold> *out) {
  for (size_t i = 0; i < len; ++i) {
    StmtConstPtr stmt = body[i];
    if (stmt == nullptr) {
      continue;
    }
    switch (stmt->type) {
      case parser::StmtType_Function:
      case parser::StmtType_Graph:
      case parser::StmtType_Class:
      case parser::StmtType_Property:
      case parser::StmtType_If:
      case parser::StmtType_For:
      case parser::StmtType_While:
      case parser::StmtType_Try:
      case parser::StmtType_Block: {
        // The parser's lineEnd is the closing brace's row (block
        // statements own their whole span), so the fold range covers the
        // header through the closing line and a collapsed block reads as
        // `header { ... }` in the editor.
        if (stmt->lineEnd >= stmt->lineStart) {
          out->push_back(Fold{stmt->lineStart, stmt->lineEnd});
        }
        // Recurse into whatever bodies this statement owns.
        switch (stmt->type) {
          case parser::StmtType_Function:
          case parser::StmtType_Graph:
            CollectFoldsFromBody(stmt->stmt.Function.body, stmt->stmt.Function.len, out);
            break;
          case parser::StmtType_Class:
            CollectFoldsFromBody(stmt->stmt.Class.body, stmt->stmt.Class.len, out);
            break;
          case parser::StmtType_Property:
            CollectFoldsFromBody(stmt->stmt.Property.getBody, stmt->stmt.Property.getLen, out);
            CollectFoldsFromBody(stmt->stmt.Property.setBody, stmt->stmt.Property.setLen, out);
            break;
          case parser::StmtType_Block:
            CollectFoldsFromBody(stmt->stmt.Block.body, stmt->stmt.Block.len, out);
            break;
          case parser::StmtType_If:
            CollectFoldsFromBody(stmt->stmt.If.ifBody, stmt->stmt.If.ifLen, out);
            CollectFoldsFromBody(stmt->stmt.If.elseBody, stmt->stmt.If.elseLen, out);
            break;
          case parser::StmtType_For:
            CollectFoldsFromBody(stmt->stmt.For.body, stmt->stmt.For.len, out);
            break;
          case parser::StmtType_While:
            CollectFoldsFromBody(stmt->stmt.While.body, stmt->stmt.While.len, out);
            break;
          case parser::StmtType_Try:
            CollectFoldsFromBody(stmt->stmt.Try.tryBody, stmt->stmt.Try.tryLen, out);
            for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
              CollectFoldsFromBody(stmt->stmt.Try.catchBodies[c], stmt->stmt.Try.catchBodyLens[c], out);
            }
            CollectFoldsFromBody(stmt->stmt.Try.finallyBody, stmt->stmt.Try.finallyLen, out);
            break;
          default:
            break;
        }
        break;
      }
      default:
        break;
    }
  }
}

}  // namespace

cJSON *BuildFoldingRanges(const DocumentStore::Doc &doc) {
  std::vector<Fold> folds;
  if (doc.parse.module != nullptr) {
    CollectFoldsFromBody(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, &folds);
  }
  cJSON *arr = NewArray();
  for (const auto &f : folds) {
    cJSON *item = NewObject();
    AddToObject(item, "startLine", NewInt(f.startLine - 1));
    AddToObject(item, "endLine", NewInt(f.endLine - 1));
    jsonrpc::AddToArray(arr, item);
  }
  return arr;
}

}  // namespace lsp
}  // namespace lang
