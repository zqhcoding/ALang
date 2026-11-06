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

// LSP feature computations over a parsed document (docs/design/als.md
// sec.2, the features/*.cc modules). One file per feature family; all
// position math goes through lsp/protocol.h (byte spans in, negotiated
// encoding out). Entry points take the parse outcome and document text;
// none of them retain AST references past the call.
//
// Families shipped so far: symbols.cc (documentSymbol), folding.cc
// (foldingRange), selection.cc (selectionRange), semantic_tokens.cc
// (lexical semanticTokens), formatting.cc (document/range formatting on
// top of formatter.{h,cc}), navigation.cc (definition/references/
// highlights/rename), hover.cc, completion.cc, signature.cc. The
// remaining families (code actions, inlay hints, hierarchies) join here
// as they land.

#ifndef __LSP_FEATURES_H__
#define __LSP_FEATURES_H__

#include <string>
#include <utility>
#include <vector>

#include "cJSON.h"
#include "lsp/document.h"
#include "lsp/index.h"
#include "lsp/position.h"
#include "lsp/features/feature_utils.h"

namespace lang {
namespace lsp {

// ---- documentSymbol (features/symbols.cc) ---------------------------------

// Hierarchical symbols of one document (module -> decls -> members).
cJSON *BuildDocumentSymbols(const DocumentStore::Doc &doc, frontend::CharEncoding enc);

// ---- foldingRange (features/folding.cc) -----------------------------------

cJSON *BuildFoldingRanges(const DocumentStore::Doc &doc);

// ---- selectionRange (features/selection.cc) -------------------------------

// Chain of enclosing AST nodes for each requested position (LSP wants one
// SelectionRange linked list per position, in request order). Positions
// arrive as (1-based line, 0-based byte col).
cJSON *BuildSelectionRanges(const DocumentStore::Doc &doc, const std::vector<std::pair<int, int>> &positions,
                            frontend::CharEncoding enc);

// ---- semanticTokens, lexical (features/semantic_tokens.cc) ----------------

cJSON *BuildSemanticTokensLexical(const DocumentStore::Doc &doc, frontend::CharEncoding enc);

// ---- codeAction (features/code_action.cc) ----------------------------------

// Refactor actions for the cursor position: one "annotate with the inferred
// type" action per unannotated name-target under the cursor (the analysis
// pass records the same spans as inlayHint). The edit is a WorkspaceEdit
// under changes[uri].
cJSON *BuildCodeActions(const DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                        frontend::CharEncoding enc);

// ---- call/type hierarchy (features/hierarchy.cc) ----------------------------

// prepareCallHierarchy / prepareTypeHierarchy: the innermost function
// (class) containing the position, preferring a node whose name span
// covers it. Empty array when the position is outside every definition.
cJSON *BuildPrepareCallHierarchy(DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                                 frontend::CharEncoding enc);
cJSON *BuildPrepareTypeHierarchy(DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                                 frontend::CharEncoding enc);

// Incoming/outgoing calls and super/subtypes for the echoed item. The
// item resolves by its selection range against a fresh walk of the
// target document (open parse or disk re-parse).
cJSON *BuildIncomingCalls(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc);
cJSON *BuildOutgoingCalls(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc);
cJSON *BuildSupertypes(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc);
cJSON *BuildSubtypes(DocumentStore &docs, WorkspaceIndex &index, const cJSON *item, frontend::CharEncoding enc);

// ---- formatting (features/formatting.cc) ----------------------------------

// Whole-document formatting: one full-range TextEdit carrying the
// formatted text. Returns a JSON array of edits; declines broken input
// through `err` (empty array + err set).
cJSON *BuildFormattingEdits(const DocumentStore::Doc &doc, frontend::CharEncoding enc, std::string *err);

// Range formatting: one TextEdit covering the requested LSP range with
// those lines reformatted.
cJSON *BuildRangeFormattingEdits(const DocumentStore::Doc &doc, const cJSON *range, frontend::CharEncoding enc,
                                 std::string *err);
// ---- navigation/rename (features/navigation.cc) ---------------------------

// Flatten every declaration of the document (module-level + class members)
// into symbol records. Used by the workspace index and the navigation
// features.
void CollectSymbolRecords(const DocumentStore::Doc &doc, std::vector<features::SymbolRecord> *out);
void CollectModuleSymbolRecords(const parser::StmtNode *module, std::vector<features::SymbolRecord> *out);

// The identifier word covering the position, or a zero-length span when
// the position is not on an identifier character.
features::Span WordSpanAt(const frontend::LineTable &lines, int line, int byteCol);

// The identifier token occurrences of `name` in the parse (skips strings,
// comments and non-identifier tokens).
std::vector<features::Span> IdentifierOccurrences(const frontend::ParseOutcome &parse, const std::string &name);

// True when the span covers (line, byteCol).
bool SpanContainsPos(const features::Span &span, int line, int byteCol);

// rename: the word range at the position when it names a known symbol.
features::Span PrepareRenameRange(const DocumentStore::Doc &doc, int line, int byteCol);

// ---- hover (features/hover.cc) ----------------------------------------------

// The plaintext hover for the identifier at the position (1-based line,
// 0-based byte col): the declaration form + attached `#` doc block, or
// the stub-manifest knowledge for undeclared names. Null when nothing
// resolves.
cJSON *BuildHover(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index,
                  frontend::CharEncoding enc);

// ---- completion (features/completion.cc) ------------------------------------

// The completion list for the cursor context (1-based line, 0-based
// byte col): member access, type annotations, imports, or the default
// scope (in-scope locals, document decls, imports, intrinsics,
// keywords, block snippets). Heuristic order rides sortText; the reply
// is a CompletionList (isIncomplete false).
cJSON *BuildCompletion(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index);

// ---- signatureHelp (features/signature.cc) ----------------------------------

// The signature help for the cursor inside a call argument list (1-based
// line, 0-based byte col): the callee resolves through the document
// declarations first, then the stub manifests; activeParameter follows the
// top-level commas left of the cursor. Null when not inside a call or the
// callee is unknown.
cJSON *BuildSignatureHelp(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index);

// ---- inlayHint (features/inlay.cc) ------------------------------------------

// The analysis-pass initializer types as InlayHint[]: one ": type" hint
// per unannotated name-target assignment, attached in the gap right
// after the target name; positions leave in the negotiated encoding.
// Empty array when the document was analyzed without analysis mode.
cJSON *BuildInlayHints(const DocumentStore::Doc &doc, frontend::CharEncoding enc);

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_FEATURES_H__
