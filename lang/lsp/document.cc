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

#include "lsp/document.h"

#include <cctype>
#include <chrono>

namespace lang {
namespace lsp {

namespace {

int HexVal(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

std::string PercentDecode(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      const int hi = HexVal(s[i + 1]);
      const int lo = HexVal(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

std::string PercentEncode(const std::string &s) {
  static const char *hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    // The drive colon stays raw: file:///C:/... is the canonical Windows
    // file-URI form (the client and the LSP spec both emit the raw colon,
    // and an encoded %3A form compares unequal to everything else).
    if (std::isalnum(c) || c == '/' || c == '.' || c == '-' || c == '_' || c == ':') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0xF]);
    }
  }
  return out;
}

}  // namespace

std::string UriToPath(const std::string &uri) {
  const std::string prefix = "file://";
  std::string rest = uri.rfind(prefix, 0) == 0 ? uri.substr(prefix.size()) : uri;
  // file:///path -> /path (POSIX); file:///C:/path -> C:/path (Windows).
#ifdef _WIN32
  if (!rest.empty() && rest[0] == '/') {
    // /C:/... or /C%3A/...
    if (rest.size() >= 3 && rest[2] == ':' || rest.size() >= 4 && rest[3] == ':') {
      rest.erase(0, 1);
    }
  }
  std::string path = PercentDecode(rest);
  for (auto &c : path) {
    if (c == '\\') {
      c = '/';
    }
  }
  return path;
#else
  return PercentDecode(rest);
#endif
}

std::string PathToUri(const std::string &path) {
  std::string norm = path;
#ifdef _WIN32
  for (auto &c : norm) {
    if (c == '\\') {
      c = '/';
    }
  }
  return "file:///" + PercentEncode(norm);
#else
  return "file://" + PercentEncode(norm);
#endif
}

DocumentStore::Doc *DocumentStore::Open(const std::string &uri, int64_t version, std::string text) {
  Doc &doc = docs_[uri];
  doc.uri = uri;
  doc.path = UriToPath(uri);
  doc.version = version;
  doc.text = std::move(text);
  doc.analyzed = false;
  doc.parse = frontend::ParseOutcome();
  return &doc;
}

DocumentStore::Doc *DocumentStore::Change(const std::string &uri, int64_t version, std::string text) {
  auto it = docs_.find(uri);
  if (it == docs_.end()) {
    return nullptr;  // didChange before didOpen: protocol violation, ignore
  }
  it->second.version = version;
  it->second.text = std::move(text);
  // Drop the stale parse NOW: Analyze() only closes parses of docs marked
  // analyzed, so an un-analyzed doc carrying a live ParseOutcome would
  // survive ReleaseParse() and its Parser dtor (ClearStmtPool) would then
  // fire during the move-assign in Analyze -- after the fresh parse has
  // already allocated from the shared AST pools, freeing it too.
  it->second.parse.Close();
  it->second.analyzed = false;
  it->second.diagPending = true;
  it->second.lastChangeMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  return &it->second;
}

void DocumentStore::Close(const std::string &uri) {
  auto it = docs_.find(uri);
  if (it == docs_.end()) {
    return;
  }
  it->second.parse.Close();
  docs_.erase(it);
}

DocumentStore::Doc *DocumentStore::Find(const std::string &uri) {
  auto it = docs_.find(uri);
  return it == docs_.end() ? nullptr : &it->second;
}

void DocumentStore::ReleaseParse() {
  for (auto &kv : docs_) {
    if (kv.second.analyzed) {
      kv.second.parse.Close();
      kv.second.analyzed = false;
    }
  }
}

std::vector<DocumentStore::Doc *> DocumentStore::DueForDiagPublish(int64_t nowMs) {
  std::vector<Doc *> due;
  for (auto &kv : docs_) {
    Doc &doc = kv.second;
    if (doc.diagPending && nowMs - doc.lastChangeMs >= kDiagDebounceMs) {
      due.push_back(&doc);
    }
  }
  return due;
}

DocumentStore::Doc *DocumentStore::Analyze(Doc *doc) {
  if (doc == nullptr) {
    return nullptr;
  }
  // Invariant: an un-analyzed doc must never carry a live parse (see
  // Change()); close defensively before the new parse so the move-assign
  // below can never run a pool-clearing ~Parser over fresh AST nodes.
  doc->parse.Close();
  ReleaseParse();
  doc->parse = frontend::ParseText(doc->text, doc->path.empty() ? doc->uri : doc->path,
                                   frontend::ParseOptions{/*recovery=*/true, /*semantic=*/analysis_,
                                                          /*analysis=*/analysis_});
  doc->analyzed = true;
  return doc;
}

}  // namespace lsp
}  // namespace lang
