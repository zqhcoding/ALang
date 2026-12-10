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

// LSP protocol types/serialization and capabilities
// (the protocol.{h,cc} module). Owns:
//   - the LSP range/position serialization (frontend byte spans -> LSP
//     ranges under the negotiated encoding)
//   - the initialize-result capabilities document
//   - position-encoding negotiation (prefer utf-8, fall back to utf-16)

#ifndef __LSP_PROTOCOL_H__
#define __LSP_PROTOCOL_H__

#include <string>

#include "cJSON.h"
#include "lsp/position.h"
#include "lsp/jsonrpc.h"

namespace lang {
namespace lsp {
namespace protocol {

// LSP SymbolKind values used by the symbol producers.
constexpr int kSymbolKindModule = 2;
constexpr int kSymbolKindClass = 5;
constexpr int kSymbolKindMethod = 6;
constexpr int kSymbolKindProperty = 7;
constexpr int kSymbolKindField = 8;
constexpr int kSymbolKindFunction = 12;
constexpr int kSymbolKindVariable = 13;
constexpr int kSymbolKindConstant = 14;

// LSP DiagnosticSeverity.
constexpr int kSeverityError = 1;
constexpr int kSeverityWarning = 2;

// TextDocumentSyncKind: the server applies both full replacements and
// ranged (incremental) contentChanges; the advertisement says incremental
// (2) so capable clients stop resending whole documents per keystroke.
constexpr int kSyncKindFull = 1;
constexpr int kSyncKindIncremental = 2;

// Semantic-token legend (index order is part of the wire contract; appended
// entries keep existing clients valid. features/semantic_tokens.cc emits
// against it: the lexical pass classifies 0-4, the analysis pass adds
// 5 "type" (annotation/class names) and 6 "function" (definitions/callees)).
constexpr const char *const kTokenTypes[] = {"keyword", "operator", "comment", "string", "number", "type", "function"};
constexpr int kTokenTypeCount = 7;

// Convert a frontend span (1-based line, 0-based byte col, byte length)
// into an LSP range object under the negotiated encoding.
cJSON *MakeRange(const frontend::LineTable &lines, int line, int byteCol, int byteLen, frontend::CharEncoding enc);

// Negotiate the position encoding from the client capabilities: prefer
// utf-8 (byte columns pass through), fall back to utf-16 when not offered.
frontend::CharEncoding NegotiateEncoding(const cJSON *clientCapabilities, std::string *chosenName);

// Build the initialize result: capabilities + serverInfo.
cJSON *MakeInitializeResult(const std::string &serverName, const std::string &serverVersion, frontend::CharEncoding enc,
                            const std::string &encodingName);

}  // namespace protocol
}  // namespace lsp
}  // namespace lang

#endif  // __LSP_PROTOCOL_H__
