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

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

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
// data is ready, false on timeout. POSIX uses poll; Windows polls the
// pipe with short sleeps (PeekNamedPipe).
bool WaitReadable(int fd, int timeoutMs) {
#ifdef _WIN32
  HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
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
    : serverName_(serverName), serverVersion_(serverVersion) {}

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

void LspServer::HandleInitialize(int64_t id, const cJSON *params) {
  const cJSON *capabilities = GetObjectField(params, "capabilities");
  std::string encodingName;
  encoding_ = protocol::NegotiateEncoding(capabilities, &encodingName);

  // Stub/manifest index: read-only load from the probed directory
  // (design sec.2: the server never dlopens native modules).
  index_.LoadStubs(ProbeStubDir());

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

void LspServer::HandleDidChange(const cJSON *params) {
  const char *uri = TextDocumentUri(params);
  if (uri == nullptr) {
    return;
  }
  const int64_t version = GetIntField(GetObjectField(params, "textDocument"), "version", 0);
  const cJSON *changes = GetObjectField(params, "contentChanges");
  // Full sync: the last change without a range is the whole document.
  std::string text;
  if (changes != nullptr && cJSON_IsArray(changes)) {
    for (const cJSON *item = changes->child; item != nullptr; item = item->next) {
      if (GetObjectField(item, "range") == nullptr) {
        const char *t = GetStringField(item, "text");
        if (t != nullptr) {
          text = t;
        }
      }
    }
  }
  if (text.empty()) {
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
    // Stub knowledge has no location; only open documents carry one.
    DocumentStore::Doc *doc = nullptr;
    for (const auto &kv : docs_.AllDocs()) {
      if (kv.second.analyzed && kv.second.parse.module != nullptr &&
          (hit.detail == kv.second.path || hit.detail == kv.second.uri)) {
        doc = docs_.Find(kv.first);
        break;
      }
    }
    if (doc != nullptr) {
      cJSON *location = NewObject();
      jsonrpc::AddToObject(location, "uri", NewString(doc->uri.c_str()));
      jsonrpc::AddToObject(location, "range", protocol::MakeRange(frontend::LineTable(doc->text), 1, 0, 1, encoding_));
      jsonrpc::AddToObject(item, "location", location);
    } else {
      cJSON *location = NewObject();
      jsonrpc::AddToObject(location, "uri", NewString(""));
      jsonrpc::AddToObject(location, "range", protocol::MakeRange(frontend::LineTable(""), 1, 0, 1, encoding_));
      jsonrpc::AddToObject(item, "location", location);
    }
    if (!hit.containerName.empty()) {
      jsonrpc::AddToObject(item, "containerName", NewString(hit.containerName.c_str()));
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
