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

// `als --gen-stubs` (docs/design/als.md sec.3): build/ packaging-time
// generation of the stub/manifest files the language server READS (the
// server itself never dlopens a native module -- dlopen happens only in
// the `--gen-stubs-native` subprocess spawned here).
//
// Outputs (all JSON, one file each, written under --out):
//   modules.json    native modules: functions with arity/argNames
//   stdlib.json     source modules (.al): functions/classes with members
//   intrinsics.json global intrinsic function names
//   builtins.json   VM builtin methods per value type (string/list/...)

#ifndef __LSP_GEN_STUBS_H__
#define __LSP_GEN_STUBS_H__

#include <string>

namespace lang {
namespace lsp {

// Parent mode: scan inputs and write the four manifests.
bool RunGenStubs(const std::string &outDir, std::string *err, bool llmBundle = false);

// Absolute path of the running executable (platform-resolved).
std::string SelfExecutablePath();

// Subprocess mode: dlopen ONE native module, record its registrations,
// print the JSON to stdout. Never returns on success (exits).
int RunGenStubsNative(const std::string &modulePath);

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_GEN_STUBS_H__
