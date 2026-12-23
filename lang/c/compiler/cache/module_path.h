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

#ifndef __COMPILER_CACHE_MODULE_PATH_H__
#define __COMPILER_CACHE_MODULE_PATH_H__

#include <string>

namespace lang {
namespace compiler {

// Marker segment used to encode ".." inside a canonical module id, so an
// entry-escaped module keeps a plain, path-safe id that still maps to a
// unique, entry-anchored location under the entry's .alc/ cache directory.
constexpr const char *kAlcParentMarker = "__alc_parent_dir__";

// True when moduleId is entry-escaped (contains kAlcParentMarker segments).
bool IsEntryEscapedModule(const std::string &moduleId);

// Canonical module id for a real module .al file, anchored at entryDir:
//   - id is the entry-relative path (no ".al" suffix), with each ".." segment
//     encoded as kAlcParentMarker. e.g.  <entry>/../../agent/core.al
//     ->  "__alc_parent_dir__/__alc_parent_dir__/agent/core"
//   - full relative path is preserved, so two files sharing a basename in
//     different directories never collide on the same canonical id, and the
//     same physical file always maps to the same id no matter which entry
//     imports it.
//   - when the file cannot be expressed relative to entryDir (empty entry or a
//     file on a different volume), falls back to a stable per-file flat id
//     "<basename>_<pathhash>".
std::string CanonicalModuleId(const std::string &moduleFile, const std::string &entryDir);

// Decode a canonical id back to an entry-relative path (marker segments back
// to ".."). Encoded ids keep their segments untouched.
std::string DecodeModuleId(const std::string &moduleId);

// Resolve a canonical module id to its physical .al file under entryDir.
// Returns empty string when the file does not exist.
std::string ResolveEntryModuleFile(const std::string &moduleId, const std::string &entryDir);

// The path form stored in a dependency fingerprint: entry-relative when the
// file sits under the entry directory, absolute otherwise (a dependency
// outside the entry tree cannot be expressed relatively, and cross-volume
// layouts yield the flat module-id fallback that only an absolute path can
// pin down).
std::string RecordedDepPath(const std::string &depFile, const std::string &entryDir);

// .alc cache file path under "<entryDir>/.alc/<id>.alc", keeping marker
// segments as subdirectories so the cache never escapes the entry's .alc/
// directory. Creates parent directories on demand unless createDirs is false
// (validation-time lookups must not create directories as a side effect).
std::string ModuleCacheFilePath(const std::string &moduleId, const std::string &entryDir, bool createDirs = true);

// Verification runtime cache-root override (empty = default entry-local
// .alc directory). Host/CLI injected before compilation.
void SetModuleCacheRoot(const std::string &root);
std::string ModuleCacheRoot();

}  // namespace compiler
}  // namespace lang

#endif  // __COMPILER_CACHE_MODULE_PATH_H__