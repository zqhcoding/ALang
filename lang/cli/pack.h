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

// Single-file app packer ("al --pack entry.al -o app").
//
// Produces [interpreter binary][ALPA payload][ALANGSFX trailer]: the payload
// carries the compiled bundle (main.alc + module .alc + manifest.alb), any
// external stdlib .alc modules, the native module libraries the import tree
// reaches, and their non-system dynamic-library dependency closure. Running
// the packed file extracts the payload (see self_extract.h) and executes the
// embedded bundle.

#ifndef __CLI_PACK_H__
#define __CLI_PACK_H__

#include <string>
#include <vector>

namespace lang {
namespace compiler {
class Compiler;
}

namespace pack {

// Build an .alb bundle (main.alc + hierarchical module .alc + manifest.alb)
// for the already-compiled entry program into `bundleDir` (created as
// needed). Shared by --bundle and --pack. Returns false with a message in
// errOut.
bool BuildBundleDir(compiler::Compiler *compiler, const std::string &mainModuleName,
                    const std::string &bundleDir, std::string &errOut);

// Pack the compiled entry program together with the running interpreter and
// the runtime closure into a single self-extracting executable at
// `outputPath`. `extraLibs` are additional files (--pack-lib) copied into the
// extraction root by basename. Returns a process exit code (0 on success).
int PackApp(compiler::Compiler *compiler, const std::string &mainModuleName, const std::string &entryFile,
            const std::string &outputPath, const std::vector<std::string> &extraLibs, bool silent);

}  // namespace pack
}  // namespace lang

#endif  // __CLI_PACK_H__
