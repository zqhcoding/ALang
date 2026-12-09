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

#ifndef __CACHE_BYTECODE_CACHE_H__
#define __CACHE_BYTECODE_CACHE_H__

#include "common/platform.h"
#include <array>
#include <cstdint>
#include <deque>
#include <fstream>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Forward declarations (avoid circular dependency with compiler.h)
namespace lang {
namespace compiler {
struct Code;
struct Constant;
struct InstCall;
struct TypeAnnotation;
}  // namespace compiler
}  // namespace lang

namespace lang {
namespace compiler {

// Cache file magic number: "ALC1" (ALang Cache version 1)
constexpr uint32_t kCacheMagic = 0x31434C41;  // "ALC1" in little-endian
// Pre-release rule: kCacheVersion stays 1. No cross-version compatibility is
// maintained; before a release run, delete existing .alc caches and rebuild
// (stale/corrupt caches also self-invalidate via the payload checksum).
constexpr uint32_t kCacheVersion = 1;

// Build fingerprint bound into every cache header: a hash over the opcode
// table (names in declaration order) plus the compiler semantics version
// below, so bytecode compiled by a different compiler build - shifted
// opcode values, changed dispatch semantics, changed emission patterns -
// can never pass validation. Any mismatch invalidates the cache, which is
// then silently recompiled: a stale cache must degrade to a rebuild, never
// to a crash.
constexpr size_t kBuildIdSize = 8;
// Compiler semantics version folded into the build fingerprint. The opcode
// table hash alone cannot see compiler changes that alter emitted bytecode
// without renaming opcodes (constraint checks, instruction pairing, symbol
// binding, diagnostics). Bump this constant in the same commit whenever a
// compiler change shifts what bytecode gets emitted or the cache payload
// layout; caches written by older compilers then fail the header check and
// recompile cleanly.
constexpr uint32_t kCompilerSemanticsVersion = 4;
const std::array<uint8_t, kBuildIdSize> &CompilerBuildId();

// Simple hash size (16 bytes for quick validation)
constexpr size_t kHashSize = 16;

/**
 * Binary File Layout (.alc files)
 *
 * +-------------------------------------+
 * | Header (variable size)              |
 * |   Magic: "ALC1" (4 bytes)           |
 * |   Version: uint32 (4 bytes)         |
 * |   Module name length + bytes        |
 * |   Source path length + bytes        |
 * |   Timestamp: uint64 (8 bytes)       |
 * |   File size: uint64 (8 bytes)       |
 * |   Content hash: 16 bytes            |
 * |   Dependency count: varint_uint32   |
 * |   Dependencies: [name, recorded     |
 * |                  path, content hash |
 * |                  16, cache payload  |
 * |                  checksum 8]..      |
 * |   Payload checksum: uint64          |
 * |   (FNV-1a 64 over everything below) |
 * +-------------------------------------+
 * | String Pool (all strings pooled)    |
 * |   Count: uint32                     |
 * |   Strings: [len + bytes]...         |
 * +-------------------------------------+
 * | Code Vector                         |
 * |   Count: uint32                     |
 * |   For each Code:                    |
 * |     type: uint32                    |
 * |     name: string_ref (uint32)       |
 * |     sourceFile: string_ref (uint32) |
 * |     symbols: [string_refs]          |
 * |     symbolIndex: [(string_ref,      |
 * |                    ssize_t)]        |
 * |     constants: [(type, value)]      |
 * |     instructions: [(inst, offset,   |
 * |                     lineno)]        |
 * |     argNames: [string_refs]         |
 * |     argIndexes: [ssize_t]           |
 * |     argTypes: [uint32]              |
 * |     varTypes: [uint32]              |
 * |     argDefaults: [(type, value)]    |
 * |     baseClassNames: [string_refs]   |
 * |     returnType: string_ref          |
 * |     isGenerator: uint32            |
 * |     parentClassCodeIndex: uint32    |
 * |     methodTable: [(string_ref,      |
 * |                    uint32)]         |
 * |     freeVarNames: [string_refs]     |
 * +-------------------------------------+
 * | Compile diagnostics (optional)      |
 * |   Count: varint_uint32              |
 * |   For each: filename (string),      |
 * |             line (uint32),          |
 * |             col (uint32),           |
 * |             colLen (uint32),        |
 * |             message (string)        |
 * +-------------------------------------+
 *
 * Notes:
 * - string_ref: uint32 index into String Pool (avoids duplicate storage)
 * - All integers stored in little-endian format
 * - Content hash: FNV-1a dual 64-bit hash for content validation
 * - Payload checksum: FNV-1a 64 over the serialized body (deps + pool +
 *   codes + diagnostics when present); a mismatch makes Load report the
 *   cache as invalid so the module is recompiled instead of executing
 *   corrupted bytecode
 * - Timestamp: source file modification time (cache invalidation)
 * - Dependency fingerprints: per dependency the recorded resolution path and
 *   content hash, plus the dependency cache's payload checksum. Validation
 *   hashes the recorded file, re-resolves the name against the current
 *   environment, and compares the dependency cache checksum, so any content
 *   change or resolution drift anywhere in the import chain invalidates the
 *   importer. Native and pre-compiled dependencies store zero hashes (they
 *   resolve by name at runtime) and are skipped.
 * - Compile diagnostics: warnings captured during the fresh compile that
 *   produced this cache. Load exposes them so the run path can replay them
 * - a cache hit must stay observably identical to the
 *   fresh compile. The section is read only when bytes remain after the
 *   codes block, so caches written before the section existed (no trailing
 *   bytes, checksum over deps+pool+codes only) still load cleanly.
 */

struct CachedHeader {
  std::string moduleName;
  std::string sourcePath;
  uint64_t timestamp;
  uint64_t fileSize;
  std::array<uint8_t, kHashSize> contentHash;
  std::array<uint8_t, kBuildIdSize> buildId;
  std::vector<std::string> dependencies;  // Imported module names for transitive discovery
  // Transitive dependency closure fingerprints (deduplicated by module id).
  // A changed dependency anywhere in the closure invalidates the importer:
  // a child class's bytecode bakes in base class layouts and literal
  // defaults transitively, so executing a cached importer after any edit in
  // its dependency chain silently ran stale values. Native and
  // pre-compiled dependencies resolve by name at runtime and carry no
  // entry.
  std::vector<std::string> headerDependencyNames;
  // The file path the compile-time resolution picked, entry-relative when
  // the file sits under the entry directory, absolute otherwise. Module ids
  // are entry-relative and pin their file, so validation only needs to hash
  // this file; a missing file invalidates (a fresh run would fail to
  // resolve the import too).
  std::vector<std::string> headerDependencyPaths;
  std::vector<std::array<uint8_t, kHashSize>> headerDependencyHashes;
};

// One compile-time diagnostic (warning) captured for cache replay: the same
// fields ReportWarning takes, with the message text WITHOUT the "warning: "
// headline (ReportWarning adds it back at replay time).
struct CachedDiagnostic {
  std::string filename;
  uint32_t line;
  uint32_t col;
  uint32_t colLen;
  std::string message;
};

// One dependency fingerprint entry: a module in the compiled unit's
// transitive dependency closure, the file the compile-time resolution picked
// (entry-relative when under the entry directory, absolute otherwise), and
// that file's content hash at compile time.
struct DepFingerprintEntry {
  std::string name;
  std::string path;
  std::array<uint8_t, kHashSize> hash;
};

// Compile-time dependency context captured while the unit compiled. Save
// assembles the transitive dependency closure from it and fingerprints the
// exact files the import resolution picked (including dependencies resolved
// through AL_MODULE_PATH, which a name-only re-resolution missed and thereby
// dropped from the cascade).
struct CacheDepContext {
  // Entry directory the compile anchored its module resolution at.
  std::string entryDir;
  // Per completed module: its self entry plus its own dependency closure
  // (self-inclusive, see SharedModuleData::moduleClosureEntries). May be
  // null; absent modules (native, pre-compiled) simply contribute nothing.
  const std::unordered_map<std::string, std::vector<DepFingerprintEntry>> *closureEntries = nullptr;
};

class BytecodeCache {
 public:
  BytecodeCache();
  ~BytecodeCache();

  // Get cache file path for a module.
  // baseDir: the entry script's directory (replaces cwd for cache path computation).
  // If empty, uses the sourceFile's parent directory as base.
  std::string GetCachePath(const std::string &moduleName, const std::string &sourceFile,
                           const std::string &baseDir = "");

  // Check if cache is valid (exists and matches source). entryDir is the
  // entry directory the compiling unit anchored its module resolution at;
  // dependency fingerprints use it to reconstruct recorded dependency paths
  // and to re-resolve dependency names against the current environment.
  bool IsValid(const std::string &cachePath, const std::string &sourceFile, bool skipSourceValidation = false,
               const std::string &entryDir = "");

  // Save compiled codes to cache file, plus the compile-time diagnostics the
  // fresh compile emitted (replayed when the cache is hit). depContext
  // carries the per-module dependency closure records the fingerprint
  // assembles from; when outSelfAndClosure is non-null it receives this
  // unit's self entry followed by its dependency closure, for the caller to
  // store as the module's closure record (SharedModuleData convention).
  bool Save(const std::string &cachePath, const std::vector<Code> &codes, const std::string &moduleName,
            const std::string &sourceFile, const std::vector<CachedDiagnostic> &diagnostics = {},
            const CacheDepContext &depContext = {}, std::vector<DepFingerprintEntry> *outSelfAndClosure = nullptr);

  // Save standalone .alc (no source file dependency, for bundling)
  bool SaveStandalone(const std::string &cachePath, const std::vector<Code> &codes, const std::string &moduleName);

  // Load codes from cache file. When `diagnostics` is non-null it receives
  // the stored compile diagnostics (empty for caches written before the
  // section existed).
  bool Load(const std::string &cachePath, std::vector<Code> &codes, CachedHeader &header,
            std::vector<CachedDiagnostic> *diagnostics = nullptr);

  // Dump loaded codes (same format as Compiler::Dump)
  static void Dump(const std::vector<Code> &codes, const std::string &moduleName = "(main)");

  // Extract imported module names from Inst_ImportModule instructions
  static std::vector<std::string> ExtractDependencies(const std::vector<Code> &codes);

  // Clear all cached modules (for clean rebuild)
  bool ClearCache(const std::string &cacheDir);

 private:
  // (stablePool_ removed — per-Code stringPool handles string lifetime)

  // Helper functions for binary I/O (little-endian)
  void WriteU32(std::ostream &out, uint32_t v);
  void WriteU64(std::ostream &out, uint64_t v);
  void WriteS64(std::ostream &out, ssize_t v);
  void WriteString(std::ostream &out, const std::string &s);
  void WriteStringRef(std::ostream &out, uint32_t ref);

  // Full parameter annotations (recursive: nested parameterized elements)
  void SerializeTypeAnnotation(std::ostream &out, const compiler::TypeAnnotation &ann);
  compiler::TypeAnnotation DeserializeTypeAnnotation(std::istream &in);

  uint32_t ReadU32(std::istream &in);
  uint64_t ReadU64(std::istream &in);
  ssize_t ReadS64(std::istream &in);
  std::string ReadString(std::istream &in);
  uint32_t ReadStringRef(std::istream &in);

  // Variable-length integer encoding (similar to protobuf varint)
  // Small values use fewer bytes: <128 uses 1 byte, <16384 uses 2 bytes, etc.
  void WriteVarint(std::ostream &out, uint64_t v);
  uint64_t ReadVarint(std::istream &in);
  void WriteVarintSigned(std::ostream &out, int64_t v);
  int64_t ReadVarintSigned(std::istream &in);

  // Convenience wrappers for common types
  void WriteVarintU32(std::ostream &out, uint32_t v) { WriteVarint(out, v); }
  uint32_t ReadVarintU32(std::istream &in) { return static_cast<uint32_t>(ReadVarint(in)); }
  void WriteVarintS64(std::ostream &out, ssize_t v) { WriteVarintSigned(out, v); }
  ssize_t ReadVarintS64(std::istream &in) { return static_cast<ssize_t>(ReadVarintSigned(in)); }

  // Compute content hash for validation
  std::array<uint8_t, kHashSize> ComputeHash(const std::string &filepath);

  // Build string pool from codes (collect all strings)
  std::vector<std::string> BuildStringPool(const std::vector<Code> &codes);

  // Build index map for fast string lookup (used during serialization)
  std::unordered_map<std::string, uint32_t> BuildStringIndex(const std::vector<std::string> &pool);

  // Serialize/deserialize individual structures
  void SerializeCode(std::ostream &out, const Code &code, const std::vector<std::string> &stringPool,
                     const std::unordered_map<std::string, uint32_t> &stringIndex);
  void SerializeConstant(std::ostream &out, const Constant &cons, const std::vector<std::string> &stringPool,
                         const std::unordered_map<std::string, uint32_t> &stringIndex);
  void SerializeInstCall(std::ostream &out, const InstCall &inst);
  void SerializeHashMap(std::ostream &out, const std::unordered_map<std::string, ssize_t> &map,
                        const std::vector<std::string> &stringPool,
                        const std::unordered_map<std::string, uint32_t> &stringIndex);
  void SerializeHashMapSize(std::ostream &out, const std::unordered_map<std::string, size_t> &map,
                            const std::vector<std::string> &stringPool,
                            const std::unordered_map<std::string, uint32_t> &stringIndex);

  Code DeserializeCode(std::istream &in, std::deque<std::string> &stringPool);
  Constant DeserializeConstant(std::istream &in, std::deque<std::string> &stringPool);
  InstCall DeserializeInstCall(std::istream &in, bool hasColumnInfo = false);
  std::unordered_map<std::string, ssize_t> DeserializeHashMapSSize(std::istream &in,
                                                                   const std::deque<std::string> &stringPool);
  std::unordered_map<std::string, size_t> DeserializeHashMapSize(std::istream &in,
                                                                 const std::deque<std::string> &stringPool);

  // String pool index lookup (optimized with hash map O(1) instead of linear search O(n))
  uint32_t GetStringIndex(const std::unordered_map<std::string, uint32_t> &index, const std::string &s);
};

}  // namespace compiler
}  // namespace lang

#endif  // __CACHE_BYTECODE_CACHE_H__
