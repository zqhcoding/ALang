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

// Validate a module name / manifest-relative path used to build or load the
// bundle layout ("subpkg/helper" -> "subpkg/helper.alc"). The parser accepts
// '..' segments in import statements, so a module name (and everything in a
// bundle manifest) is attacker-controlled data and must never be joined onto
// a bundle or extraction directory unchecked. Rejects: empty, >4096 bytes,
// leading '/', backslashes, colons (drive letters / ADS), control characters,
// and any empty, "." or ".." segment.
inline bool IsSafeModuleRelPath(const std::string &name) {
  if (name.empty() || name.size() > 4096) {
    return false;
  }
  if (name[0] == '/' || name.find('\\') != std::string::npos) {
    return false;
  }
  size_t segStart = 0;
  for (size_t i = 0; i <= name.size(); ++i) {
    char c = (i < name.size()) ? name[i] : '/';
    if (i == name.size() || c == '/') {
      size_t segLen = i - segStart;
      bool dot = (segLen == 1 && name[segStart] == '.');
      bool dotdot = (segLen == 2 && name[segStart] == '.' && name[segStart + 1] == '.');
      if (segLen == 0 || dot || dotdot) {
        return false;
      }
      segStart = i + 1;
      continue;
    }
    if (c == ':' || static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) == 0x7f) {
      return false;
    }
  }
  return true;
}

// Build an .alb bundle (main.alc + hierarchical module .alc + manifest.alb)
// for the already-compiled entry program into `bundleDir` (created as
// needed). Shared by --bundle and --pack. Module names are validated with
// IsSafeModuleRelPath so a bundle can never escape its root. Returns false
// with a message in errOut; `moduleCount` (when non-null) receives the number
// of manifest entries written.
bool BuildBundleDir(compiler::Compiler *compiler, const std::string &mainModuleName, const std::string &bundleDir,
                    std::string &errOut, size_t *moduleCount = nullptr);

// Pack the compiled entry program together with the running interpreter and
// the runtime closure into a single self-extracting executable at
// `outputPath`. `extraLibs` are additional files (--pack-lib) copied into the
// extraction root by basename. `extraDirs` are directories (--pack-dir) whose
// every file is copied under its path relative to the directory, so the
// subdirectory layout and same-named files survive. `appTagOverride`/
// `appVersionOverride` fill the trailer (--app-tag/--app-version); an empty
// override derives the tag from the output name and leaves the version empty.
// Returns a process exit code (0 on success).
int PackApp(compiler::Compiler *compiler, const std::string &mainModuleName, const std::string &entryFile,
            const std::string &outputPath, const std::vector<std::string> &extraLibs,
            const std::vector<std::string> &extraDirs, bool silent, const std::string &appTagOverride,
            const std::string &appVersionOverride);

}  // namespace pack
}  // namespace lang

#endif  // __CLI_PACK_H__
