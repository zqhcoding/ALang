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

// The als language server session (docs/design/als.md sec.2): a
// single-threaded request loop over stdio. Analysis runs inline on the
// request thread; diagnostics debounce at 200ms (document.{h,cc}); stub
// manifests are READ from disk (index.{h,cc}) and native modules are
// never dlopened here.

#ifndef __LSP_SERVER_H__
#define __LSP_SERVER_H__

#include <string>

#include "lsp/document.h"
#include "lsp/index.h"
#include "lsp/watcher.h"
#include "lsp/position.h"

struct cJSON;

namespace lang {
namespace lsp {

class LspServer {
 public:
  LspServer(const std::string &serverName, const std::string &serverVersion);
  ~LspServer() = default;

  // Serve until `exit`, EOF, or an unrecoverable framing error. Returns the
  // process exit code (0 after a clean shutdown/exit, 1 otherwise).
  int Run();

 private:
  // One incoming message. Returns the exit code when the server should
  // stop, or -1 to continue.
  int HandleMessage(const char *method, bool hasId, int64_t id, const cJSON *params);

  void HandleInitialize(int64_t id, const cJSON *params);
  void HandleDidOpen(const cJSON *params);
  void HandleDidChange(const cJSON *params);
  void HandleDidClose(const cJSON *params);
  void HandleHover(int64_t id, const cJSON *params);
  void HandleCompletion(int64_t id, const cJSON *params);
  void HandleSignatureHelp(int64_t id, const cJSON *params);
  void HandleInlayHint(int64_t id, const cJSON *params);
  void HandleCodeAction(int64_t id, const cJSON *params);
  void HandleDidChangeWatchedFiles(const cJSON *params);
  void HandlePrepareCallHierarchy(int64_t id, const cJSON *params);
  void HandleCallHierarchyIncoming(int64_t id, const cJSON *params);
  void HandleCallHierarchyOutgoing(int64_t id, const cJSON *params);
  void HandlePrepareTypeHierarchy(int64_t id, const cJSON *params);
  void HandleTypeHierarchySupertypes(int64_t id, const cJSON *params);
  void HandleTypeHierarchySubtypes(int64_t id, const cJSON *params);
  void HandleDocumentSymbol(int64_t id, const cJSON *params);
  void HandleFoldingRange(int64_t id, const cJSON *params);
  void HandleSelectionRange(int64_t id, const cJSON *params);
  void HandleSemanticTokensFull(int64_t id, const cJSON *params);
  void HandleFormatting(int64_t id, const cJSON *params);
  void HandleRangeFormatting(int64_t id, const cJSON *params);
  void HandleWorkspaceSymbol(int64_t id, const cJSON *params);
  // The request position -> (doc, 1-based line, 0-based byte col), or
  // null when the doc/position is out of range.
  bool TextDocumentPosition(const cJSON *params, DocumentStore::Doc **doc, int *line, int *byteCol);
  // The location JSON for one occurrence span (negotiated encoding out).
  cJSON *LocationJson(const std::string &uri, const std::string &text, const features::Span &sp);
  void HandleDefinition(int64_t id, const cJSON *params);
  void HandleReferences(int64_t id, const cJSON *params);
  void HandleDocumentHighlight(int64_t id, const cJSON *params);
  void HandlePrepareRename(int64_t id, const cJSON *params);
  void HandleRename(int64_t id, const cJSON *params);

  // Publish (or clear) the diagnostics of one document.
  void PublishDiagnostics(const DocumentStore::Doc &doc);
  // Flush every due debounced document (called from the poll timeout).
  void FlushDueDiagnostics();

  void Respond(int64_t id, const char *method, const cJSON *result);
  void RespondError(int64_t id, int code, const std::string &message);
  void Notify(const std::string &method, const cJSON *params);

  DocumentStore::Doc *AnalyzeUri(const char *uri);

  std::string serverName_;
  std::string serverVersion_;
  DocumentStore docs_;
  WorkspaceWatcher watcher_;
  bool watcherRebuildPending_ = false;
  int64_t lastWatcherRebuildMs = 0;
  WorkspaceIndex index_;
  frontend::CharEncoding encoding_ = frontend::CharEncoding::Utf8;
  bool initialized_ = false;
  bool shutdownRequested_ = false;
};

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_SERVER_H__
