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

#include "lsp/protocol.h"

#include <cstring>

namespace lang {
namespace lsp {
namespace protocol {

namespace {

using frontend::ByteColToCharCol;
using frontend::CharEncoding;
using frontend::LineTable;
using jsonrpc::AddToObject;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

}  // namespace

cJSON *MakeRange(const LineTable &lines, int line1based, int byteCol, int byteLen, CharEncoding enc) {
  const int line = line1based - 1;
  cJSON *range = NewObject();
  cJSON *start = NewObject();
  AddToObject(start, "line", NewInt(line));
  AddToObject(start, "character", NewInt(static_cast<int64_t>(ByteColToCharCol(lines.LineText(line), byteCol, enc))));
  cJSON *end = NewObject();
  AddToObject(end, "line", NewInt(line));
  AddToObject(end, "character",
              NewInt(static_cast<int64_t>(ByteColToCharCol(lines.LineText(line), byteCol + byteLen, enc))));
  AddToObject(range, "start", start);
  AddToObject(range, "end", end);
  return range;
}

frontend::CharEncoding NegotiateEncoding(const cJSON *clientCapabilities, std::string *chosenName) {
  const cJSON *general = jsonrpc::GetObjectField(clientCapabilities, "general");
  const cJSON *encodings = jsonrpc::GetObjectField(general, "positionEncodings");
  *chosenName = "utf-16";
  if (encodings != nullptr && cJSON_IsArray(encodings)) {
    for (const cJSON *item = encodings->child; item != nullptr; item = item->next) {
      if (cJSON_IsString(item) && std::strcmp(item->valuestring, "utf-8") == 0) {
        *chosenName = "utf-8";
        return CharEncoding::Utf8;
      }
    }
  }
  return CharEncoding::Utf16;
}

cJSON *MakeInitializeResult(const std::string &serverName, const std::string &serverVersion, CharEncoding enc,
                            const std::string &encodingName) {
  (void)enc;
  cJSON *result = NewObject();
  cJSON *caps = NewObject();
  AddToObject(caps, "positionEncoding", NewString(encodingName.c_str()));

  cJSON *sync = NewObject();
  AddToObject(sync, "openClose", jsonrpc::NewBool(true));
  AddToObject(sync, "change", NewInt(kSyncKindIncremental));
  AddToObject(caps, "textDocumentSync", sync);

  AddToObject(caps, "documentSymbolProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "definitionProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "referencesProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "documentHighlightProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "hoverProvider", jsonrpc::NewBool(true));
  cJSON *completion = NewObject();
  cJSON *triggers = jsonrpc::NewArray();
  jsonrpc::AddToArray(triggers, NewString("."));
  AddToObject(completion, "triggerCharacters", triggers);
  AddToObject(completion, "resolveProvider", jsonrpc::NewBool(false));
  AddToObject(caps, "completionProvider", completion);
  cJSON *signature = NewObject();
  cJSON *sigTriggers = jsonrpc::NewArray();
  jsonrpc::AddToArray(sigTriggers, NewString("("));
  jsonrpc::AddToArray(sigTriggers, NewString(","));
  AddToObject(signature, "triggerCharacters", sigTriggers);
  AddToObject(caps, "signatureHelpProvider", signature);
  AddToObject(caps, "inlayHintProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "codeActionProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "callHierarchyProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "typeHierarchyProvider", jsonrpc::NewBool(true));
  cJSON *rename = NewObject();
  AddToObject(rename, "prepareProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "renameProvider", rename);
  AddToObject(caps, "foldingRangeProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "selectionRangeProvider", jsonrpc::NewBool(true));

  cJSON *semantic = NewObject();
  cJSON *legend = NewObject();
  cJSON *tokenTypes = jsonrpc::NewArray();
  for (int i = 0; i < kTokenTypeCount; ++i) {
    jsonrpc::AddToArray(tokenTypes, NewString(kTokenTypes[i]));
  }
  AddToObject(legend, "tokenTypes", tokenTypes);
  AddToObject(legend, "tokenModifiers", jsonrpc::NewArray());
  AddToObject(semantic, "legend", legend);
  AddToObject(semantic, "full", jsonrpc::NewBool(true));
  AddToObject(caps, "semanticTokensProvider", semantic);

  AddToObject(caps, "documentFormattingProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "documentRangeFormattingProvider", jsonrpc::NewBool(true));
  AddToObject(caps, "workspaceSymbolProvider", jsonrpc::NewBool(true));

  AddToObject(result, "capabilities", caps);

  cJSON *info = NewObject();
  AddToObject(info, "name", NewString(serverName.c_str()));
  AddToObject(info, "version", NewString(serverVersion.c_str()));
  AddToObject(result, "serverInfo", info);
  return result;
}

}  // namespace protocol
}  // namespace lsp
}  // namespace lang
