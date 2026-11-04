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

// Workspace + stub/manifest index (docs/design/als.md sec.2, the
// index.{h,cc} module). Two sources of symbols:
//   - open documents (rebuilt on demand from their parses)
//   - the stub manifests written by `als --gen-stubs` (native modules,
//     stdlib sources, intrinsics, builtin methods)
// The server only ever READS the manifest files here; native modules are
// dlopened exclusively by the --gen-stubs subprocess (design sec.2).

#ifndef __LSP_INDEX_H__
#define __LSP_INDEX_H__

#include <string>
#include <vector>

#include "cJSON.h"
#include "lsp/document.h"

namespace lang {
namespace lsp {

struct IndexEntry {
  std::string name;
  int kind = 0;  // LSP SymbolKind
  std::string containerName;
  std::string detail;  // e.g. "module json" / "intrinsic" / "string method"
};

class WorkspaceIndex {
 public:
  // Load stub manifests from `dir` (the four JSON files written by
  // --gen-stubs). Missing files are tolerated (empty sections).
  void LoadStubs(const std::string &dir);

  // Rebuild the open-document portion from the document store (parses of
  // analyzed docs must be live; the caller serializes).
  void RebuildOpenDocuments(const DocumentStore &store);

  // Case-insensitive substring search over all entries; empty query
  // returns everything (capped).
  std::vector<IndexEntry> Search(const std::string &query, size_t cap = 200) const;

  size_t stubEntryCount() const { return stubEntries_.size(); }

 private:
  std::vector<IndexEntry> stubEntries_;
  std::vector<IndexEntry> documentEntries_;
};

// Probe the stub-manifest directory: $ALS_STUBS_DIR, then
// <exeDir>/../lib/.stubs, then <exeDir>/../../stdlib/.stubs. Returns ""
// when none exists.
std::string ProbeStubDir();

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_INDEX_H__
