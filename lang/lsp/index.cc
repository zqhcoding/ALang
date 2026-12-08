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

#include "lsp/index.h"

#include "lsp/gen_stubs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"
#include "lsp/frontend.h"
#include "lsp/features.h"
#include "parser/ast_node.h"

namespace fs = std::filesystem;

namespace lang {
namespace lsp {

namespace {

using jsonrpc::GetObjectField;
using jsonrpc::GetStringField;

std::string ReadFileText(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return "";
  }
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string ToLower(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return out;
}

}  // namespace

void WorkspaceIndex::LoadStubs(const std::string &dir) {
  stubEntries_.clear();
  if (dir.empty()) {
    return;
  }
  const std::string dirPath = dir;

  // modules.json: native module functions (name/arity level, design risk
  // table: "stub first version name/arity level").
  {
    jsonrpc::JsonPtr root = jsonrpc::ParseJson(ReadFileText(dirPath + "/modules.json"), nullptr);
    if (root != nullptr && cJSON_IsArray(root.get())) {
      for (const cJSON *mod = root->child; mod != nullptr; mod = mod->next) {
        const char *modName = GetStringField(mod, "name");
        if (modName == nullptr) {
          continue;
        }
        const cJSON *funcs = GetObjectField(mod, "functions");
        if (funcs == nullptr || !cJSON_IsArray(funcs)) {
          continue;
        }
        for (const cJSON *fn = funcs->child; fn != nullptr; fn = fn->next) {
          const char *name = GetStringField(fn, "name");
          if (name == nullptr) {
            continue;
          }
          IndexEntry e;
          e.name = name;
          e.kind = protocol::kSymbolKindFunction;
          e.containerName = modName;
          e.detail = "module " + std::string(modName);
          e.argCount = static_cast<int>(jsonrpc::GetIntField(fn, "argCount", 0));
          const cJSON *argNames = GetObjectField(fn, "argNames");
          if (argNames != nullptr && cJSON_IsArray(argNames)) {
            for (const cJSON *n = argNames->child; n != nullptr; n = n->next) {
              if (cJSON_IsString(n)) {
                e.argNames.emplace_back(n->valuestring);
              }
            }
          }
          stubEntries_.push_back(std::move(e));
        }
      }
    }
  }

  // stdlib.json: source module functions/classes.
  {
    jsonrpc::JsonPtr root = jsonrpc::ParseJson(ReadFileText(dirPath + "/stdlib.json"), nullptr);
    if (root != nullptr && cJSON_IsArray(root.get())) {
      for (const cJSON *mod = root->child; mod != nullptr; mod = mod->next) {
        const char *modName = GetStringField(mod, "name");
        if (modName == nullptr) {
          continue;
        }
        const cJSON *funcs = GetObjectField(mod, "functions");
        if (funcs != nullptr && cJSON_IsArray(funcs)) {
          for (const cJSON *fn = funcs->child; fn != nullptr; fn = fn->next) {
            const char *name = GetStringField(fn, "name");
            if (name == nullptr) {
              continue;
            }
            IndexEntry e;
            e.name = name;
            e.kind = protocol::kSymbolKindFunction;
            e.containerName = modName;
            e.detail = "stdlib " + std::string(modName);
            const cJSON *argNames = GetObjectField(fn, "argNames");
            if (argNames != nullptr && cJSON_IsArray(argNames)) {
              for (const cJSON *n = argNames->child; n != nullptr; n = n->next) {
                if (cJSON_IsString(n)) {
                  e.argNames.emplace_back(n->valuestring);
                }
              }
            }
            stubEntries_.push_back(std::move(e));
          }
        }
        const cJSON *classes = GetObjectField(mod, "classes");
        if (classes != nullptr && cJSON_IsArray(classes)) {
          for (const cJSON *cls = classes->child; cls != nullptr; cls = cls->next) {
            const char *name = GetStringField(cls, "name");
            if (name == nullptr) {
              continue;
            }
            IndexEntry e;
            e.name = name;
            e.kind = protocol::kSymbolKindClass;
            e.containerName = modName;
            e.detail = "stdlib " + std::string(modName);
            stubEntries_.push_back(std::move(e));
          }
        }
      }
    }
  }

  // intrinsics.json: global intrinsic functions.
  {
    jsonrpc::JsonPtr root = jsonrpc::ParseJson(ReadFileText(dirPath + "/intrinsics.json"), nullptr);
    const cJSON *names = GetObjectField(root.get(), "names");
    if (names != nullptr && cJSON_IsArray(names)) {
      for (const cJSON *n = names->child; n != nullptr; n = n->next) {
        if (!cJSON_IsString(n)) {
          continue;
        }
        IndexEntry e;
        e.name = n->valuestring;
        e.kind = protocol::kSymbolKindFunction;
        e.detail = "intrinsic";
        stubEntries_.push_back(std::move(e));
      }
    }
  }

  // builtins.json: VM builtin methods per value type.
  {
    jsonrpc::JsonPtr root = jsonrpc::ParseJson(ReadFileText(dirPath + "/builtins.json"), nullptr);
    if (root != nullptr && cJSON_IsObject(root.get())) {
      for (const cJSON *typeSet = root->child; typeSet != nullptr; typeSet = typeSet->next) {
        if (!cJSON_IsArray(typeSet)) {
          continue;
        }
        for (const cJSON *m = typeSet->child; m != nullptr; m = m->next) {
          if (!cJSON_IsString(m)) {
            continue;
          }
          IndexEntry e;
          e.name = m->valuestring;
          e.kind = protocol::kSymbolKindMethod;
          e.containerName = typeSet->string != nullptr ? typeSet->string : "";
          e.detail = std::string(typeSet->string != nullptr ? typeSet->string : "") + " method";
          stubEntries_.push_back(std::move(e));
        }
      }
    }
  }
}

void WorkspaceIndex::RebuildOpenDocuments(const DocumentStore &store) {
  documentEntries_.clear();
  openPaths_.clear();
  for (const auto &kv : store.AllDocs()) {
    const DocumentStore::Doc &doc = kv.second;
    if (!doc.path.empty()) {
      openPaths_.insert(doc.path);
    }
    if (!doc.analyzed || doc.parse.module == nullptr) {
      continue;
    }
    // The shared record collection keeps open-document symbols and
    // workspace-file symbols on one shape (name, kind, container, and
    // the identifier span that anchors the location).
    std::vector<features::SymbolRecord> records;
    CollectModuleSymbolRecords(doc.parse.module, &records);
    for (const auto &rec : records) {
      IndexEntry e;
      e.name = rec.name;
      e.kind = rec.kind;
      e.containerName = rec.containerName;
      e.detail = doc.path.empty() ? doc.uri : doc.path;
      if (!doc.path.empty()) {
        e.path = doc.path;
        e.line = rec.nameSpan.line;
        e.col = rec.nameSpan.col;
        e.nameLen = rec.nameSpan.len > 0 ? rec.nameSpan.len : 1;
      }
      documentEntries_.push_back(std::move(e));
    }
  }
}

std::vector<IndexEntry> WorkspaceIndex::Search(const std::string &query, size_t cap) const {
  const std::string needle = ToLower(query);
  std::vector<IndexEntry> out;
  // Open-document symbols rank before stub knowledge.
  for (const auto &e : documentEntries_) {
    if (out.size() >= cap) {
      return out;
    }
    if (needle.empty() || ToLower(e.name).find(needle) != std::string::npos) {
      out.push_back(e);
    }
  }
  for (const auto &e : stubEntries_) {
    if (out.size() >= cap) {
      return out;
    }
    if (needle.empty() || ToLower(e.name).find(needle) != std::string::npos) {
      out.push_back(e);
    }
  }
  // Workspace file symbols: files not currently open rank last, with
  // their real location; open documents are already listed above.
  for (const auto &f : workspaceFiles_) {
    if (out.size() >= cap) {
      break;
    }
    if (openPaths_.find(f.path) != openPaths_.end()) {
      continue;
    }
    for (const auto &rec : f.decls) {
      if (out.size() >= cap) {
        break;
      }
      if (needle.empty() || ToLower(rec.name).find(needle) != std::string::npos) {
        IndexEntry e;
        e.name = rec.name;
        e.kind = rec.kind;
        e.containerName = rec.containerName;
        e.path = f.path;
        e.line = rec.nameSpan.line;
        e.col = rec.nameSpan.col;
        e.nameLen = rec.nameSpan.len > 0 ? rec.nameSpan.len : 1;
        out.push_back(std::move(e));
      }
    }
  }
  return out;
}

std::vector<IndexEntry> WorkspaceIndex::ExactStubs(const std::string &name) const {
  std::vector<IndexEntry> out;
  if (name.empty()) {
    return out;
  }
  for (const auto &e : stubEntries_) {
    if (e.name == name) {
      out.push_back(e);
    }
  }
  return out;
}

std::vector<std::string> WorkspaceIndex::ModuleNames() const {
  std::vector<std::string> out;
  std::set<std::string> seen;
  for (const auto &e : stubEntries_) {
    if (e.kind == protocol::kSymbolKindMethod || e.containerName.empty() || seen.count(e.containerName) > 0) {
      continue;
    }
    seen.insert(e.containerName);
    out.push_back(e.containerName);
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string ProbeStubDir() {
  std::error_code ec;
  if (const char *env = std::getenv("ALS_STUBS_DIR")) {
    if (env[0] != '\0' && fs::exists(env, ec)) {
      return std::string(env);
    }
  }
  const fs::path exeDir = fs::path(SelfExecutablePath()).parent_path();
  for (const fs::path &cand : {exeDir / ".." / "lib" / ".stubs", exeDir / ".." / ".." / "stdlib" / ".stubs"}) {
    if (fs::exists(cand / "modules.json", ec) || fs::exists(cand / "intrinsics.json", ec)) {
      return cand.lexically_normal().string();
    }
  }
  return "";
}

// ---- workspace file symbols ---------------------------------------------

void WorkspaceIndex::RebuildWorkspace(const std::string &root) {
  workspaceRoot_ = root;
  workspaceFiles_.clear();
  if (root.empty()) {
    return;
  }
  // bounded walk: 500 .al files, depth 10, hidden dirs skipped
  std::vector<std::string> files;
  std::vector<std::string> stack = {root};
  size_t scanned = 0;
  while (!stack.empty() && files.size() < 500 && scanned < 2000) {
    std::string d = stack.back();
    stack.pop_back();
    scanned += 1;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(d, ec)) {
      if (ec) {
        break;
      }
      std::string name = entry.path().filename().string();
      if (!name.empty() && name[0] == '.') {
        continue;
      }
      // Forward-slash form: the open-document dedup compares against
      // UriToPath output (always forward slashes); Windows directory
      // entries carry backslashes and would never match, duplicating
      // every open file's symbols in workspace queries.
      std::string entryPath = entry.path().string();
      for (auto &pc : entryPath) {
        if (pc == '\\') {
          pc = '/';
        }
      }
      if (entry.is_directory()) {
        if (files.size() + stack.size() < 500) {
          stack.push_back(entryPath);
        }
        continue;
      }
      if (name.size() > 3 && name.substr(name.size() - 3) == ".al") {
        files.push_back(entryPath);
      }
    }
  }
  std::sort(files.begin(), files.end());
  for (const auto &path : files) {
    frontend::ParseOutcome parsed = frontend::ParseFile(path);
    if (parsed.module == nullptr) {
      continue;
    }
    FileSymbols fsym;
    fsym.path = path;
    std::vector<features::SymbolRecord> records;
    CollectModuleSymbolRecords(parsed.module, &records);
    fsym.decls = std::move(records);
    // identifier occurrence map over the token stream
    if (parsed.tokens != nullptr) {
      for (const auto &tok : *parsed.tokens) {
        if (tok.type != lexer::TokenType_Identifier || tok.name.empty()) {
          continue;
        }
        features::Span sp = features::NodeSpan(tok.lineStart, tok.columnStart, tok.columnEnd);
        fsym.occurrences[tok.name].push_back(sp);
      }
    }
    CollectHierarchyRecords(parsed.module, &fsym.hierarchy);
    workspaceFiles_.push_back(std::move(fsym));
  }
}

std::vector<IndexedNode> WorkspaceIndex::HierarchyNodes() const {
  std::vector<IndexedNode> out;
  for (const auto &f : workspaceFiles_) {
    for (const auto &r : f.hierarchy) {
      IndexedNode n;
      n.path = f.path;
      n.kind = r.kind;
      n.name = r.name;
      n.nameLine = r.nameLine;
      n.nameCol = r.nameCol;
      n.nameLen = r.nameLen;
      n.firstLine = r.firstLine;
      n.lastLine = r.lastLine;
      n.bases = r.bases;
      out.push_back(std::move(n));
    }
  }
  return out;
}

std::vector<DeclLocation> WorkspaceIndex::FindDecls(const std::string &name) const {
  std::vector<DeclLocation> out;
  for (const auto &f : workspaceFiles_) {
    for (const auto &rec : f.decls) {
      if (rec.name == name) {
        out.push_back(DeclLocation{f.path, rec.name, rec.kind, rec.nameSpan.line, rec.nameSpan.col, rec.nameSpan.len});
      }
    }
  }
  return out;
}

std::vector<DeclLocation> WorkspaceIndex::FindOccurrences(const std::string &name) const {
  std::vector<DeclLocation> out;
  for (const auto &f : workspaceFiles_) {
    auto it = f.occurrences.find(name);
    if (it == f.occurrences.end()) {
      continue;
    }
    for (const auto &sp : it->second) {
      out.push_back(DeclLocation{f.path, name, 0, sp.line, sp.col, sp.len});
    }
  }
  return out;
}

}  // namespace lsp
}  // namespace lang
