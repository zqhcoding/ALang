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

#include "lsp/server.h"

#include <set>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <io.h>  // _get_osfhandle
#endif

#include "common/common.h"
#include "cJSON.h"
#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace lang {
namespace lsp {

namespace {

using jsonrpc::GetIntField;
using jsonrpc::GetObjectField;
using jsonrpc::GetStringField;
using jsonrpc::NewArray;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

// JSON-RPC error codes (LSP-relevant subset).
constexpr int kErrMethodNotFound = -32601;
constexpr int kErrInternal = -32603;

const char *TextDocumentUri(const cJSON *params) {
  const cJSON *textDocument = GetObjectField(params, "textDocument");
  return GetStringField(textDocument, "uri");
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

// Wait for readable data on `fd` for up to `timeoutMs`. Returns true when
// data is ready, false on timeout. POSIX uses poll; Windows polls the pipe
// with short sleeps (PeekNamedPipe) and reports non-pipe handles readable
// outright: PeekNamedPipe fails on them (file, console, NUL are not pipe
// objects) and looping on that failure would never read a byte, while reads
// on those handles complete immediately (data, EOF or error) - the EOF maps
// to the server's normal shutdown path.
bool WaitReadable(int fd, int timeoutMs) {
#ifdef _WIN32
  HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }
  if (GetFileType(h) != FILE_TYPE_PIPE) {
    return true;
  }
  const int64_t deadline = NowMs() + timeoutMs;
  while (NowMs() < deadline) {
    DWORD avail = 0;
    if (PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
      return true;
    }
    Sleep(5);
  }
  return false;
#else
  struct pollfd pfd;
  pfd.fd = fd;
  pfd.events = POLLIN;
  const int rc = poll(&pfd, 1, timeoutMs);
  return rc > 0 && (pfd.revents & (POLLIN | POLLHUP)) != 0;
#endif
}

}  // namespace

LspServer::LspServer(const std::string &serverName, const std::string &serverVersion)
    : serverName_(serverName), serverVersion_(serverVersion) {
  // Tooling analysis: open documents run the semantic pass with type
  // recording (inlay hints); its diagnostics stay out of the published
  // diagnostics (parse-level contract).
  docs_.SetAnalysis(true);
}

void LspServer::Respond(int64_t id, const char *method, const cJSON *result) {
  (void)method;
  jsonrpc::WriteText(1, jsonrpc::MakeResponseText(id, result));
}

void LspServer::RespondError(int64_t id, int code, const std::string &message) {
  jsonrpc::WriteText(1, jsonrpc::MakeErrorResponseText(id, code, message));
}

void LspServer::Notify(const std::string &method, const cJSON *params) {
  jsonrpc::WriteText(1, jsonrpc::MakeNotificationText(method, params));
}

DocumentStore::Doc *LspServer::AnalyzeUri(const char *uri) {
  if (uri == nullptr) {
    return nullptr;
  }
  DocumentStore::Doc *doc = docs_.Find(uri);
  if (doc == nullptr) {
    return nullptr;
  }
  if (!doc->analyzed) {
    docs_.Analyze(doc);
    index_.RebuildOpenDocuments(docs_);
  }
  return doc;
}

void LspServer::PublishDiagnostics(const DocumentStore::Doc &doc) {
  frontend::LineTable lines(doc.text);
  cJSON *diags = NewArray();
  for (const auto &d : doc.parse.sink.diags()) {
    cJSON *item = NewObject();
    jsonrpc::AddToObject(item, "range", protocol::MakeRange(lines, d.line, d.col, d.colLen, encoding_));
    jsonrpc::AddToObject(
      item, "severity",
      NewInt(d.severity == frontend::DiagSeverity::Warning ? protocol::kSeverityWarning : protocol::kSeverityError));
    jsonrpc::AddToObject(item, "source", NewString("als"));
    jsonrpc::AddToObject(item, "message", NewString(d.message.c_str()));
    jsonrpc::AddToArray(diags, item);
  }
  cJSON *params = NewObject();
  jsonrpc::AddToObject(params, "uri", NewString(doc.uri.c_str()));
  jsonrpc::AddToObject(params, "version", NewInt(doc.version));
  jsonrpc::AddToObject(params, "diagnostics", diags);
  Notify("textDocument/publishDiagnostics", params);
  cJSON_Delete(params);
}

void LspServer::FlushDueDiagnostics() {
  const std::vector<DocumentStore::Doc *> due = docs_.DueForDiagPublish(NowMs());
  for (DocumentStore::Doc *doc : due) {
    if (!doc->analyzed) {
      docs_.Analyze(doc);
      index_.RebuildOpenDocuments(docs_);
    }
    PublishDiagnostics(*doc);
    doc->diagPending = false;
  }
}

// The text-document position from the request params (0-based line and
// character in the negotiated encoding -> 1-based line, 0-based byte col
// over the live doc text).
bool LspServer::TextDocumentPosition(const cJSON *params, DocumentStore::Doc **doc, int *line, int *byteCol) {
  const cJSON *td = GetObjectField(params, "textDocument");
  const char *uri = td != nullptr ? GetStringField(td, "uri") : nullptr;
  if (uri == nullptr) {
    return false;
  }
  DocumentStore::Doc *d = AnalyzeUri(uri);
  if (d == nullptr) {
    return false;
  }
  const cJSON *position = GetObjectField(params, "position");
  if (position == nullptr) {
    return false;
  }
  int64_t ln = GetIntField(position, "line", 0);
  int64_t ch = GetIntField(position, "character", 0);
  frontend::LineTable lines(d->text);
  if (ln < 0 || ln >= lines.LineCount()) {
    return false;
  }
  *doc = d;
  *line = static_cast<int>(ln) + 1;
  *byteCol = static_cast<int>(ch);
  return true;
}

// The location JSON for one occurrence span (negotiated encoding out).
cJSON *LspServer::LocationJson(const std::string &uri, const std::string &text, const features::Span &sp) {
  frontend::LineTable lines(text);
  cJSON *loc = NewObject();
  jsonrpc::AddToObject(loc, "uri", NewString(uri.c_str()));
  jsonrpc::AddToObject(loc, "range", protocol::MakeRange(lines, sp.line, sp.col, sp.len, encoding_));
  return loc;
}

void LspServer::HandleDefinition(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/definition", cJSON_CreateNull());
    return;
  }
  features::Span word = WordSpanAt(frontend::LineTable(doc->text), line, byteCol);
  std::string name;
  if (word.len > 0) {
    frontend::LineTable lines(doc->text);
    name = std::string(lines.LineText(word.line - 1).substr(word.col, word.len));
  }
  // the declaration in the open document itself
  std::vector<features::SymbolRecord> records;
  CollectSymbolRecords(*doc, &records);
  std::vector<std::string> locUris;
  std::vector<features::Span> locSpans;
  for (const auto &rec : records) {
    if (rec.name == name) {
      locUris.push_back(doc->uri);
      locSpans.push_back(rec.nameSpan);
      break;
    }
  }
  // cross-file declarations from the workspace index (skip the same spot)
  for (const auto &decl : index_.FindDecls(name)) {
    bool dup = decl.path == doc->path;
    for (size_t i = 0; i < locUris.size() && !dup; ++i) {
      if (locUris[i] == PathToUri(decl.path) && locSpans[i].line == decl.line && locSpans[i].col == decl.col) {
        dup = true;
      }
    }
    if (dup || locUris.size() >= 20) {
      continue;
    }
    std::string text;
    std::ifstream in(decl.path, std::ios::binary);
    text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    locUris.push_back(PathToUri(decl.path));
    locSpans.push_back(features::Span{decl.line, decl.col, decl.len});
  }
  cJSON *arr = NewArray();
  for (size_t i = 0; i < locUris.size(); ++i) {
    std::string text;
    DocumentStore::Doc *d = docs_.Find(locUris[i]);
    if (d != nullptr) {
      text = d->text;
    } else {
      std::ifstream in(locUris[i].substr(7), std::ios::binary);
      text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    jsonrpc::AddToArray(arr, LocationJson(locUris[i], text, locSpans[i]));
  }
  Respond(id, "textDocument/definition", arr);
  cJSON_Delete(arr);
}

void LspServer::HandleReferences(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/references", NewArray());
    return;
  }
  frontend::LineTable lines(doc->text);
  features::Span word = WordSpanAt(lines, line, byteCol);
  cJSON *arr = NewArray();
  if (word.len <= 0) {
    Respond(id, "textDocument/references", arr);
    cJSON_Delete(arr);
    return;
  }
  std::string name(lines.LineText(word.line - 1).substr(word.col, word.len));
  const cJSON *ctx = GetObjectField(params, "context");
  bool includeDecl = true;
  if (ctx != nullptr) {
    includeDecl = GetIntField(ctx, "includeDeclaration", 1) != 0;
  }
  // occurrences across the open documents and the indexed workspace files
  std::vector<std::string> uris;
  std::vector<features::Span> spans;
  for (const auto &kv : docs_.AllDocs()) {
    auto occ = IdentifierOccurrences(kv.second.parse, name);
    for (const auto &sp : occ) {
      uris.push_back(kv.first);
      spans.push_back(sp);
    }
  }
  for (const auto &occ : index_.FindOccurrences(name)) {
    bool dup = false;
    for (size_t i = 0; i < uris.size(); ++i) {
      if (uris[i] == PathToUri(occ.path) && spans[i].line == occ.line && spans[i].col == occ.col) {
        dup = true;
        break;
      }
    }
    if (!dup) {
      uris.push_back(PathToUri(occ.path));
      spans.push_back(features::Span{occ.line, occ.col, occ.len});
    }
  }
  for (size_t i = 0; i < uris.size(); ++i) {
    bool isDecl = spans[i].line == word.line;
    if (isDecl && !includeDecl) {
      continue;
    }
    frontend::LineTable lt2("");
    (void)lt2;
    // the occurrence text for the encoding step: read from the file map
    // (open docs) or lazily from disk
    std::string text;
    DocumentStore::Doc *d = docs_.Find(uris[i]);
    if (d != nullptr) {
      text = d->text;
    } else {
      std::ifstream in(uris[i].substr(7), std::ios::binary);
      text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    cJSON *loc = LocationJson(uris[i], text, spans[i]);
    jsonrpc::AddToArray(arr, loc);
  }
  Respond(id, "textDocument/references", arr);
  cJSON_Delete(arr);
}

void LspServer::HandleDocumentHighlight(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/documentHighlight", cJSON_CreateNull());
    return;
  }
  frontend::LineTable lines(doc->text);
  features::Span word = WordSpanAt(lines, line, byteCol);
  cJSON *arr = NewArray();
  if (word.len > 0) {
    std::string name(lines.LineText(word.line - 1).substr(word.col, word.len));
    for (const auto &sp : IdentifierOccurrences(doc->parse, name)) {
      jsonrpc::AddToArray(arr, protocol::MakeRange(lines, sp.line, sp.col, sp.len, encoding_));
    }
  }
  Respond(id, "textDocument/documentHighlight", arr);
  cJSON_Delete(arr);
}

void LspServer::HandlePrepareRename(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/prepareRename", cJSON_CreateNull());
    return;
  }
  features::Span range = PrepareRenameRange(*doc, line, byteCol);
  if (range.len <= 0) {
    Respond(id, "textDocument/prepareRename", cJSON_CreateNull());
    return;
  }
  frontend::LineTable lines(doc->text);
  cJSON *result = NewObject();
  jsonrpc::AddToObject(result, "range", protocol::MakeRange(lines, range.line, range.col, range.len, encoding_));
  std::string placeholder(lines.LineText(range.line - 1).substr(range.col, range.len));
  jsonrpc::AddToObject(result, "placeholder", NewString(placeholder.c_str()));
  Respond(id, "textDocument/prepareRename", result);
  cJSON_Delete(result);
}

void LspServer::HandleRename(int64_t id, const cJSON *params) {
  const cJSON *td = GetObjectField(params, "textDocument");
  const char *uri = td != nullptr ? GetStringField(td, "uri") : nullptr;
  const char *newName = GetStringField(params, "newName");
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (uri == nullptr || newName == nullptr || newName[0] == '\0' ||
      !TextDocumentPosition(params, &doc, &line, &byteCol)) {
    RespondError(id, kErrInternal, "rename: missing position or name");
    return;
  }
  frontend::LineTable lines(doc->text);
  features::Span word = WordSpanAt(lines, line, byteCol);
  if (word.len <= 0) {
    RespondError(id, kErrInternal, "rename: no symbol at position");
    return;
  }
  std::string oldName(lines.LineText(word.line - 1).substr(word.col, word.len));
  // collect the occurrences across the open docs + the workspace index
  std::vector<std::string> uris;
  std::vector<features::Span> spans;
  for (const auto &kv : docs_.AllDocs()) {
    for (const auto &sp : IdentifierOccurrences(kv.second.parse, oldName)) {
      uris.push_back(kv.first);
      spans.push_back(sp);
    }
  }
  for (const auto &occ : index_.FindOccurrences(oldName)) {
    bool dup = false;
    for (size_t i = 0; i < uris.size(); ++i) {
      if (uris[i] == PathToUri(occ.path) && spans[i].line == occ.line && spans[i].col == occ.col) {
        dup = true;
        break;
      }
    }
    if (!dup) {
      uris.push_back(PathToUri(occ.path));
      spans.push_back(features::Span{occ.line, occ.col, occ.len});
    }
  }
  cJSON *changes = NewObject();
  for (size_t i = 0; i < uris.size(); ++i) {
    std::string text;
    DocumentStore::Doc *d = docs_.Find(uris[i]);
    if (d != nullptr) {
      text = d->text;
    } else {
      std::ifstream in(uris[i].substr(7), std::ios::binary);
      text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    frontend::LineTable lt(text);
    cJSON *edits = cJSON_GetObjectItem(changes, uris[i].c_str());
    if (edits == nullptr || !cJSON_IsArray(edits)) {
      edits = NewArray();
      jsonrpc::AddToObject(changes, uris[i].c_str(), edits);
    }
    cJSON *edit = NewObject();
    jsonrpc::AddToObject(edit, "range", protocol::MakeRange(lt, spans[i].line, spans[i].col, spans[i].len, encoding_));
    jsonrpc::AddToObject(edit, "newText", NewString(newName));
    jsonrpc::AddToArray(edits, edit);
  }
  cJSON *result = NewObject();
  jsonrpc::AddToObject(result, "changes", changes);
  Respond(id, "textDocument/rename", result);
  cJSON_Delete(result);
}

void LspServer::HandleInitialize(int64_t id, const cJSON *params) {
  const cJSON *capabilities = GetObjectField(params, "capabilities");
  std::string encodingName;
  encoding_ = protocol::NegotiateEncoding(capabilities, &encodingName);

  // Stub/manifest index: read-only load from the probed directory
  // (design sec.2: the server never dlopens native modules).
  index_.LoadStubs(ProbeStubDir());

  // Workspace file index: the rootUri's path (a directory or the
  // parent of a single-file root). UriToPath, not a manual prefix
  // strip: the Windows drive form (file:///C:/...) needs the slash
  // handling, and a bare erase left "/C:/..." which no filesystem
  // API accepts - the workspace index and the watcher both came up
  // empty on Windows.
  const char *rootUri = GetStringField(params, "rootUri");
  if (rootUri != nullptr && std::string(rootUri).rfind("file://", 0) == 0) {
    std::string rootPath = UriToPath(rootUri);
    index_.RebuildWorkspace(rootPath);
    watcher_.Start(rootPath);
    watcherRebuildPending_ = false;
    lastWatcherRebuildMs = NowMs();
  }

  cJSON *result = protocol::MakeInitializeResult(serverName_, serverVersion_, encoding_, encodingName);
  Respond(id, "initialize", result);
  cJSON_Delete(result);
  initialized_ = true;
}

void LspServer::HandleDidOpen(const cJSON *params) {
  const cJSON *textDocument = GetObjectField(params, "textDocument");
  const char *uri = GetStringField(textDocument, "uri");
  if (uri == nullptr) {
    return;
  }
  const char *text = GetStringField(textDocument, "text", "");
  const int64_t version = GetIntField(textDocument, "version", 0);
  DocumentStore::Doc *doc = docs_.Open(uri, version, text);
  docs_.Analyze(doc);
  index_.RebuildOpenDocuments(docs_);
  // Initial diagnostics publish immediately; only changes debounce.
  PublishDiagnostics(*doc);
  doc->diagPending = false;
}

void LspServer::HandleDidChangeWatchedFiles(const cJSON *params) {
  // the client's own change reports join the watcher's queue: one
  // debounced rebuild covers both sources
  (void)params;
  watcherRebuildPending_ = true;
}

void LspServer::HandleDidChange(const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  if (uri == nullptr) {
    return;
  }
  const int64_t version = GetIntField(GetObjectField(params, "textDocument"), "version", 0);
  const cJSON *changes = GetObjectField(params, "contentChanges");
  if (changes == nullptr || !cJSON_IsArray(changes) || changes->child == nullptr) {
    return;
  }
  // contentChanges apply in order against the evolving text: a change
  // with a range splices (incremental sync), one without replaces the
  // whole document (full sync clients and the initial state). Positions
  // are LSP 0-based line/character in the negotiated encoding.
  DocumentStore::Doc *existing = docs_.Find(uri);
  std::string text = existing != nullptr ? existing->text : "";
  bool any = false;
  for (const cJSON *item = changes->child; item != nullptr; item = item->next) {
    const cJSON *range = GetObjectField(item, "range");
    const char *t = GetStringField(item, "text");
    if (t == nullptr) {
      continue;
    }
    any = true;
    if (range == nullptr) {
      text = t;
      continue;
    }
    const cJSON *start = GetObjectField(range, "start");
    const cJSON *end = GetObjectField(range, "end");
    const int sl = GetIntField(start, "line", 0);
    const int sc = GetIntField(start, "character", 0);
    const int el = GetIntField(end, "line", 0);
    const int ec = GetIntField(end, "character", 0);
    const frontend::LineTable lines(text);
    if (sl < 0 || el < 0 || sl >= lines.LineCount() || el >= lines.LineCount()) {
      continue;  // out-of-range change: skip it, keep the text consistent
    }
    const size_t startByte =
      static_cast<size_t>(frontend::CharColToByteCol(lines.LineText(sl), static_cast<size_t>(sc), encoding_));
    const size_t endByte =
      static_cast<size_t>(frontend::CharColToByteCol(lines.LineText(el), static_cast<size_t>(ec), encoding_));
    if (startByte > lines.LineText(sl).size() || endByte > lines.LineText(el).size()) {
      continue;
    }
    const size_t startOff = lines.LineStart(sl) + startByte;
    const size_t endOff = lines.LineStart(el) + endByte;
    if (startOff > text.size() || endOff > text.size() || startOff > endOff) {
      continue;
    }
    text = text.substr(0, startOff) + t + text.substr(endOff);
  }
  if (!any) {
    return;
  }
  DocumentStore::Doc *doc = docs_.Change(uri, version, std::move(text));
  if (doc == nullptr) {
    return;
  }
  // Debounced: the poll loop publishes once 200ms elapse without further
  // changes (a request touching the doc re-analyzes on demand).
}

void LspServer::HandleDidClose(const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  if (uri == nullptr) {
    return;
  }
  DocumentStore::Doc *doc = docs_.Find(uri);
  if (doc == nullptr) {
    return;
  }
  cJSON *diags = NewArray();
  cJSON *outParams = NewObject();
  jsonrpc::AddToObject(outParams, "uri", NewString(uri));
  jsonrpc::AddToObject(outParams, "diagnostics", diags);
  Notify("textDocument/publishDiagnostics", outParams);
  cJSON_Delete(outParams);
  docs_.Close(uri);
  index_.RebuildOpenDocuments(docs_);
}

void LspServer::HandleHover(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/hover", cJSON_CreateNull());
    return;
  }
  // Note: TextDocumentPosition re-analyzed the doc on demand, so the
  // parse is live; BuildHover reads it without retaining AST refs.
  cJSON *result = BuildHover(*doc, line, byteCol, index_, encoding_);
  if (result == nullptr) {
    Respond(id, "textDocument/hover", cJSON_CreateNull());
    return;
  }
  Respond(id, "textDocument/hover", result);
  cJSON_Delete(result);
}

void LspServer::HandleCompletion(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/completion", cJSON_CreateNull());
    return;
  }
  // Cursor right after a typed partial word completes that prefix; the
  // byteCol then points one past the word tail.
  cJSON *result = BuildCompletion(*doc, line, byteCol, index_);
  Respond(id, "textDocument/completion", result);
  cJSON_Delete(result);
}

void LspServer::HandleSignatureHelp(int64_t id, const cJSON *params) {
  DocumentStore::Doc *doc = nullptr;
  int line = 0;
  int byteCol = 0;
  if (!TextDocumentPosition(params, &doc, &line, &byteCol)) {
    Respond(id, "textDocument/signatureHelp", cJSON_CreateNull());
    return;
  }
  // TextDocumentPosition re-analyzed the doc on demand; the token walk
  // reads the live parse without retaining AST refs.
  cJSON *result = BuildSignatureHelp(*doc, line, byteCol, index_);
  if (result == nullptr) {
    Respond(id, "textDocument/signatureHelp", cJSON_CreateNull());
    return;
  }
  Respond(id, "textDocument/signatureHelp", result);
  cJSON_Delete(result);
}

void LspServer::HandleInlayHint(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *hints = doc != nullptr ? BuildInlayHints(*doc, encoding_) : NewArray();
  Respond(id, "textDocument/inlayHint", hints);
  cJSON_Delete(hints);
}

void LspServer::HandleCodeAction(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *out = NewArray();
  if (doc != nullptr) {
    // The requested range's start drives the action lookup; LSP clients
    // send the cursor (or the selection's start) here.
    const cJSON *range = GetObjectField(params, "range");
    const cJSON *start = GetObjectField(range, "start");
    const int line = GetIntField(start, "line", -1) + 1;  // LSP 0-based -> 1-based
    const int character = GetIntField(start, "character", -1);
    if (line >= 1 && character >= 0 && line - 1 < frontend::LineTable(doc->text).LineCount()) {
      const frontend::LineTable lines(doc->text);
      const int byteCol = static_cast<int>(
        frontend::CharColToByteCol(lines.LineText(line - 1), static_cast<size_t>(character), encoding_));
      cJSON_Delete(out);
      out = BuildCodeActions(*doc, uri != nullptr ? uri : "", line, byteCol, encoding_);
    }
  }
  Respond(id, "textDocument/codeAction", out);
  cJSON_Delete(out);
}

void LspServer::HandlePrepareCallHierarchy(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *out = NewArray();
  if (doc != nullptr) {
    int line = 0;
    int byteCol = 0;
    if (TextDocumentPosition(params, &doc, &line, &byteCol)) {
      cJSON_Delete(out);
      out = BuildPrepareCallHierarchy(*doc, uri != nullptr ? uri : "", line, byteCol, encoding_);
    }
  }
  Respond(id, "textDocument/prepareCallHierarchy", out);
  cJSON_Delete(out);
}

void LspServer::HandlePrepareTypeHierarchy(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *out = NewArray();
  if (doc != nullptr) {
    int line = 0;
    int byteCol = 0;
    if (TextDocumentPosition(params, &doc, &line, &byteCol)) {
      cJSON_Delete(out);
      out = BuildPrepareTypeHierarchy(*doc, uri != nullptr ? uri : "", line, byteCol, encoding_);
    }
  }
  Respond(id, "textDocument/prepareTypeHierarchy", out);
  cJSON_Delete(out);
}

// The echoed item for the follow-up hierarchy calls.
cJSON *ItemOf(const cJSON *params) { return const_cast<cJSON *>(GetObjectField(params, "item")); }

void LspServer::HandleCallHierarchyIncoming(int64_t id, const cJSON *params) {
  cJSON *item = ItemOf(params);
  cJSON *out = item != nullptr ? BuildIncomingCalls(docs_, index_, item, encoding_) : NewArray();
  Respond(id, "callHierarchy/incomingCalls", out);
  cJSON_Delete(out);
}

void LspServer::HandleCallHierarchyOutgoing(int64_t id, const cJSON *params) {
  cJSON *item = ItemOf(params);
  cJSON *out = item != nullptr ? BuildOutgoingCalls(docs_, index_, item, encoding_) : NewArray();
  Respond(id, "callHierarchy/outgoingCalls", out);
  cJSON_Delete(out);
}

void LspServer::HandleTypeHierarchySupertypes(int64_t id, const cJSON *params) {
  cJSON *item = ItemOf(params);
  cJSON *out = item != nullptr ? BuildSupertypes(docs_, index_, item, encoding_) : NewArray();
  Respond(id, "typeHierarchy/supertypes", out);
  cJSON_Delete(out);
}

void LspServer::HandleTypeHierarchySubtypes(int64_t id, const cJSON *params) {
  cJSON *item = ItemOf(params);
  cJSON *out = item != nullptr ? BuildSubtypes(docs_, index_, item, encoding_) : NewArray();
  Respond(id, "typeHierarchy/subtypes", out);
  cJSON_Delete(out);
}

void LspServer::HandleDocumentSymbol(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  if (doc == nullptr) {
    cJSON *empty = NewArray();
    Respond(id, "textDocument/documentSymbol", empty);
    cJSON_Delete(empty);
    return;
  }
  cJSON *symbols = BuildDocumentSymbols(*doc, encoding_);
  Respond(id, "textDocument/documentSymbol", symbols);
  cJSON_Delete(symbols);
}

void LspServer::HandleFoldingRange(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *folds = doc != nullptr ? BuildFoldingRanges(*doc) : NewArray();
  Respond(id, "textDocument/foldingRange", folds);
  cJSON_Delete(folds);
}

void LspServer::HandleSelectionRange(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *out = NewArray();
  if (doc != nullptr) {
    frontend::LineTable lines(doc->text);
    std::vector<std::pair<int, int>> bytePositions;
    const cJSON *positions = GetObjectField(params, "positions");
    if (positions != nullptr && cJSON_IsArray(positions)) {
      for (const cJSON *pos = positions->child; pos != nullptr; pos = pos->next) {
        const int64_t line = GetIntField(pos, "line", 0);
        const int64_t character = GetIntField(pos, "character", 0);
        // Incoming LSP character -> byte column for AST matching.
        const size_t byteCol =
          frontend::CharColToByteCol(lines.LineText(static_cast<int>(line)), static_cast<size_t>(character), encoding_);
        bytePositions.emplace_back(static_cast<int>(line) + 1, static_cast<int>(byteCol));
      }
    }
    cJSON *chains = BuildSelectionRanges(*doc, bytePositions, encoding_);
    cJSON_Delete(out);
    out = chains;
  }
  Respond(id, "textDocument/selectionRange", out);
  cJSON_Delete(out);
}

void LspServer::HandleSemanticTokensFull(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  cJSON *tokens = doc != nullptr ? BuildSemanticTokensLexical(*doc, encoding_) : NewObject();
  Respond(id, "textDocument/semanticTokens/full", tokens);
  cJSON_Delete(tokens);
}

void LspServer::HandleFormatting(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  if (doc == nullptr) {
    cJSON *empty = NewArray();
    Respond(id, "textDocument/formatting", empty);
    cJSON_Delete(empty);
    return;
  }
  std::string err;
  cJSON *edits = BuildFormattingEdits(*doc, encoding_, &err);
  if (!err.empty()) {
    cJSON_Delete(edits);
    RespondError(id, kErrInternal, "format declined: " + err);
    return;
  }
  Respond(id, "textDocument/formatting", edits);
  cJSON_Delete(edits);
}

void LspServer::HandleRangeFormatting(int64_t id, const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  DocumentStore::Doc *doc = AnalyzeUri(uri);
  if (doc == nullptr) {
    cJSON *empty = NewArray();
    Respond(id, "textDocument/rangeFormatting", empty);
    cJSON_Delete(empty);
    return;
  }
  std::string err;
  cJSON *edits = BuildRangeFormattingEdits(*doc, GetObjectField(params, "range"), encoding_, &err);
  if (!err.empty()) {
    cJSON_Delete(edits);
    RespondError(id, kErrInternal, "format declined: " + err);
    return;
  }
  Respond(id, "textDocument/rangeFormatting", edits);
  cJSON_Delete(edits);
}

void LspServer::HandleWorkspaceSymbol(int64_t id, const cJSON *params) {
  const char *query = GetStringField(params, "query", "");
  index_.RebuildOpenDocuments(docs_);
  const std::vector<IndexEntry> hits = index_.Search(query != nullptr ? query : "");
  cJSON *out = NewArray();
  for (const auto &hit : hits) {
    cJSON *item = NewObject();
    jsonrpc::AddToObject(item, "name", NewString(hit.name.c_str()));
    jsonrpc::AddToObject(item, "kind", NewInt(hit.kind));
    if (!hit.containerName.empty()) {
      jsonrpc::AddToObject(item, "containerName", NewString(hit.containerName.c_str()));
    }
    // Anchored entries (open documents and workspace files) carry the
    // identifier span converted against the file text; stub knowledge
    // has no anchor and stays name-only for the client to filter.
    if (!hit.path.empty()) {
      std::string text;
      DocumentStore::Doc *doc = docs_.Find(PathToUri(hit.path));
      if (doc != nullptr) {
        text = doc->text;
      } else {
        std::ifstream in(hit.path, std::ios::binary);
        if (in.is_open()) {
          text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
      }
      if (!text.empty()) {
        jsonrpc::AddToObject(item, "location",
                             LocationJson(PathToUri(hit.path), text, features::Span{hit.line, hit.col, hit.nameLen}));
      }
    }
    jsonrpc::AddToArray(out, item);
  }
  Respond(id, "workspace/symbol", out);
  cJSON_Delete(out);
}

int LspServer::HandleMessage(const char *method, bool hasId, int64_t id, const cJSON *params) {
  if (method == nullptr) {
    return -1;  // response to an unknown request: ignore
  }
  const std::string m = method;
  if (m == "initialize") {
    if (hasId) {
      HandleInitialize(id, params);
    }
    return -1;
  }
  if (m == "initialized") {
    return -1;
  }
  if (m == "shutdown") {
    shutdownRequested_ = true;
    if (hasId) {
      cJSON *result = cJSON_CreateNull();
      Respond(id, "shutdown", result);
      cJSON_Delete(result);
    }
    return -1;
  }
  if (m == "exit") {
    return shutdownRequested_ ? 0 : 1;
  }
  if (m == "textDocument/didOpen") {
    HandleDidOpen(params);
    return -1;
  }
  if (m == "textDocument/didChange") {
    HandleDidChange(params);
    return -1;
  }
  if (m == "textDocument/didClose") {
    HandleDidClose(params);
    return -1;
  }
  if (m == "workspace/didChangeWatchedFiles") {
    HandleDidChangeWatchedFiles(params);
    return -1;
  }
  if (m == "textDocument/hover" && hasId) {
    HandleHover(id, params);
    return -1;
  }
  if (m == "textDocument/completion" && hasId) {
    HandleCompletion(id, params);
    return -1;
  }
  if (m == "textDocument/signatureHelp" && hasId) {
    HandleSignatureHelp(id, params);
    return -1;
  }
  if (m == "textDocument/inlayHint" && hasId) {
    HandleInlayHint(id, params);
    return -1;
  }
  if (m == "textDocument/codeAction" && hasId) {
    HandleCodeAction(id, params);
    return -1;
  }
  if (m == "textDocument/prepareCallHierarchy" && hasId) {
    HandlePrepareCallHierarchy(id, params);
    return -1;
  }
  if (m == "callHierarchy/incomingCalls" && hasId) {
    HandleCallHierarchyIncoming(id, params);
    return -1;
  }
  if (m == "callHierarchy/outgoingCalls" && hasId) {
    HandleCallHierarchyOutgoing(id, params);
    return -1;
  }
  if (m == "textDocument/prepareTypeHierarchy" && hasId) {
    HandlePrepareTypeHierarchy(id, params);
    return -1;
  }
  if (m == "typeHierarchy/supertypes" && hasId) {
    HandleTypeHierarchySupertypes(id, params);
    return -1;
  }
  if (m == "typeHierarchy/subtypes" && hasId) {
    HandleTypeHierarchySubtypes(id, params);
    return -1;
  }
  if (m == "textDocument/documentSymbol" && hasId) {
    HandleDocumentSymbol(id, params);
    return -1;
  }
  if (m == "textDocument/foldingRange" && hasId) {
    HandleFoldingRange(id, params);
    return -1;
  }
  if (m == "textDocument/selectionRange" && hasId) {
    HandleSelectionRange(id, params);
    return -1;
  }
  if (m == "textDocument/semanticTokens/full" && hasId) {
    HandleSemanticTokensFull(id, params);
    return -1;
  }
  if (m == "textDocument/formatting" && hasId) {
    HandleFormatting(id, params);
    return -1;
  }
  if (m == "textDocument/rangeFormatting" && hasId) {
    HandleRangeFormatting(id, params);
    return -1;
  }
  if (m == "workspace/symbol" && hasId) {
    HandleWorkspaceSymbol(id, params);
    return -1;
  }
  if (m == "textDocument/definition" && hasId) {
    HandleDefinition(id, params);
    return -1;
  }
  if (m == "textDocument/references" && hasId) {
    HandleReferences(id, params);
    return -1;
  }
  if (m == "textDocument/documentHighlight" && hasId) {
    HandleDocumentHighlight(id, params);
    return -1;
  }
  if (m == "textDocument/prepareRename" && hasId) {
    HandlePrepareRename(id, params);
    return -1;
  }
  if (m == "textDocument/rename" && hasId) {
    HandleRename(id, params);
    return -1;
  }
  // $/cancelRequest and other client-only notifications: ignore silently.
  if (!hasId) {
    return -1;
  }
  RespondError(id, kErrMethodNotFound, "method not found: " + m);
  return -1;
}

int LspServer::Run() {
  for (EVER) {
    jsonrpc::Message msg;
    std::string err;
    // Wake at least every 200ms so debounced diagnostics flush even when
    // the client sends nothing (design sec.2: 200ms debounce).
    if (!WaitReadable(0, static_cast<int>(kDiagDebounceMs))) {
      FlushDueDiagnostics();
      // watcher events share the loop's wake cadence: drain the queue and
      // rebuild the index debounced (the watcher only posts paths)
      std::set<std::string> changed;
      if (watcher_.Drain(&changed)) {
        watcherRebuildPending_ = true;
      }
      if (watcherRebuildPending_ && NowMs() - lastWatcherRebuildMs >= 500) {
        watcherRebuildPending_ = false;
        lastWatcherRebuildMs = NowMs();
        if (!index_.workspaceRoot().empty()) {
          index_.RebuildWorkspace(index_.workspaceRoot());
        }
      }
      continue;
    }
    if (!jsonrpc::ReadMessage(0, &msg, &err)) {
      if (!err.empty()) {
        std::fprintf(stderr, "als: protocol error: %s\n", err.c_str());
        return 1;
      }
      return 0;  // EOF
    }
    const int rc = HandleMessage(msg.method.c_str(), msg.hasId, msg.id, msg.params.get());
    if (rc >= 0) {
      return rc;
    }
  }
}

}  // namespace lsp
}  // namespace lang
