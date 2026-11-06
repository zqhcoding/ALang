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

#include <map>
#include <set>
#include <string>
#include <vector>

#include "cJSON.h"
#include "lsp/document.h"
#include "lsp/features/feature_utils.h"

namespace lang {
namespace lsp {

struct IndexEntry {
  std::string name;
  int kind = 0;  // LSP SymbolKind
  std::string containerName;
  std::string detail;  // e.g. "module json" / "intrinsic" / "string method"
  // Signature knowledge for stub functions: native manifests carry the
  // registered arity (-1 when unknown) and the argument names; stdlib
  // source stubs carry argument names only.
  int argCount = -1;
  std::vector<std::string> argNames;
  // Workspace anchor for indexed hits: the file path with the 1-based
  // line, 0-based byte col, and byte length of the identifier (the
  // frontend span convention). An empty path means the entry carries no
  // file anchor (stub knowledge) and stays name-only.
  std::string path;
  int line = 0;
  int col = 0;
  int nameLen = 1;
};

// A declaration located by the workspace file index (definition/rename
// consumers): the file path plus the identifier span (frontend
// convention: 1-based line, 0-based byte col).
struct DeclLocation {
  std::string path;
  std::string name;
  int kind = 0;
  int line = 1;
  int col = 0;
  int len = 1;
};

// One definition recorded by the workspace index with its own row range
// and class bases (call/type hierarchy for never-opened files resolve
// through these; no parsing happens at request time).
struct IndexedNode {
  std::string path;
  int kind = 12;
  std::string name;
  int nameLine = 1;
  int nameCol = 0;
  int nameLen = 1;
  int firstLine = 1;
  int lastLine = 1;
  std::vector<std::string> bases;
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

  // The stub entries whose name matches exactly (hover/member lookups;
  // document entries are excluded -- they answer through the parse).
  std::vector<IndexEntry> ExactStubs(const std::string &name) const;

  // The distinct module names known to the stub manifests (native
  // modules and stdlib sources), sorted. Builtin-method groups (whose
  // containerName is a value type) are excluded.
  std::vector<std::string> ModuleNames() const;

  // The stub entries (read-only view) for context enumeration
  // (completion members, intrinsics, classes).
  const std::vector<IndexEntry> &Stubs() const { return stubEntries_; }

  size_t stubEntryCount() const { return stubEntries_.size(); }

  // Workspace file symbols: parse every .al file under root (bounded:
  // 500 files, hidden dirs skipped), collect decl records and per-file
  // identifier occurrences. Re-runs replace the previous snapshot.
  void RebuildWorkspace(const std::string &root);

  // The workspace root handed to RebuildWorkspace ("" = never built).
  const std::string &workspaceRoot() const { return workspaceRoot_; }

  // The declarations of `name` across the indexed workspace files.
  std::vector<DeclLocation> FindDecls(const std::string &name) const;

  // The identifier occurrences of `name` across the indexed files. The
  // occurrence spans are (1-based line, 0-based byte col, byte len).
  std::vector<DeclLocation> FindOccurrences(const std::string &name) const;

  // The definitions recorded across the indexed files, for the call/type
  // hierarchy.
  std::vector<IndexedNode> HierarchyNodes() const;

 private:
  std::vector<IndexEntry> stubEntries_;
  std::vector<IndexEntry> documentEntries_;

  // Per indexed file: declarations, identifier occurrences and the
  // hierarchy definition rows.
  struct FileSymbols {
    std::string path;
    std::vector<features::SymbolRecord> decls;
    std::map<std::string, std::vector<features::Span>> occurrences;
    std::vector<features::HierarchyRecord> hierarchy;
  };
  std::string workspaceRoot_;
  std::vector<FileSymbols> workspaceFiles_;
  // Paths of the currently open documents: their symbols rank through
  // documentEntries_, so the workspace walk must not repeat them.
  std::set<std::string> openPaths_;
};

// Probe the stub-manifest directory: $ALS_STUBS_DIR, then
// <exeDir>/../lib/.stubs, then <exeDir>/../../stdlib/.stubs. Returns ""
// when none exists.
std::string ProbeStubDir();

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_INDEX_H__
