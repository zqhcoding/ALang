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

// Open-document store for the language server (docs/design/als.md sec.2,
// the document.{h,cc} module): full-text sync (TextDocumentSyncKind.Full),
// versions, the 200ms diagnostics debounce, and the per-document parse
// cache. Parses are serialized through the store: the AST node pools are
// process-global, so at most one parsed outcome is live at a time (see
// lsp/frontend.h) -- each new parse closes the previous one first.

#ifndef __LSP_DOCUMENT_H__
#define __LSP_DOCUMENT_H__

#include <cstdint>
#include <string>
#include <unordered_map>

#include "lsp/frontend.h"
#include "lsp/position.h"

namespace lang {
namespace lsp {

// Debounce window for didChange-triggered diagnostics (design sec.2).
constexpr int64_t kDiagDebounceMs = 200;

// file:/// URI <-> filesystem path. Percent-decoding for the usual
// suspects; on Windows the leading /C:/ is stripped.
std::string UriToPath(const std::string &uri);
std::string PathToUri(const std::string &path);

class DocumentStore {
 public:
  struct Doc {
    std::string uri;
    std::string path;  // UriToPath(uri)
    int64_t version = 0;
    std::string text;
    // Last analysis (transient: see the pool-lifetime note above).
    frontend::ParseOutcome parse;
    bool analyzed = false;
    // Debounce bookkeeping: a didChange marks the doc pending with the
    // change timestamp; the server publishes once the window elapses.
    bool diagPending = false;
    int64_t lastChangeMs = 0;
  };

  Doc *Open(const std::string &uri, int64_t version, std::string text);
  Doc *Change(const std::string &uri, int64_t version, std::string text);  // full sync
  void Close(const std::string &uri);
  Doc *Find(const std::string &uri);

  // Parse a document (recovery on). Closes the previously live parse
  // first -- only one outcome may hold the shared AST pools. Returns the
  // document (parse populated, analyzed=true).
  Doc *Analyze(Doc *doc);

  // Release the live parse (keeps text). Called before parsing ANY other
  // document, including out-of-store helper parses.
  void ReleaseParse();

  // Docs whose debounced diagnostics are due at `nowMs` (changed more
  // than kDiagDebounceMs ago and not yet published). Marked non-pending
  // by the caller after publishing.
  std::vector<Doc *> DueForDiagPublish(int64_t nowMs);

  size_t Size() const { return docs_.size(); }

  // Read-only view of all open documents (iteration for the index).
  const std::unordered_map<std::string, Doc> &AllDocs() const { return docs_; }

  // Analysis mode: Analyze() runs the semantic pass with type recording
  // (tooling inlay hints). Its diagnostics land in a scratch sink -- the
  // published diagnostics stay parse-level.
  void SetAnalysis(bool on) { analysis_ = on; }

 private:
  std::unordered_map<std::string, Doc> docs_;
  bool analysis_ = false;
};

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_DOCUMENT_H__
