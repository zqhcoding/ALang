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

#include "cache/bytecode_cache.h"
#include "compiler/cache/module_path.h"
#include "parser/module_loader.h"
#include "common/path_utf8.h"
#include "compiler/compiler.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#else
#include <sys/stat.h>
#include <direct.h>
#endif

#ifdef _WIN32
using StatT = struct _stat64;
inline int StatFunc(const char *path, StatT *buf) { return _stat64(path, buf); }
#else
using StatT = struct stat;
inline int StatFunc(const char *path, StatT *buf) { return stat(path, buf); }
#endif

namespace fs = std::filesystem;

#include "common/common.h"
#include "common/logger.h"
#include "ir/ops/ops_name.h"  // For ops::ToStr
#include "lexer/lexer.h"      // For ToStr(LtId)

#include <sstream>
#include <stdexcept>

namespace lang {
namespace compiler {

namespace {
// Deserialization failure marker: any malformed read inside Load throws this
// so the loader falls back to recompilation instead of executing garbage.
struct CacheCorruptionError {};

// FNV-1a 64 over the serialized payload (integrity gate for the .alc body).
uint64_t HashPayload(const std::string &payload) {
  constexpr uint64_t kFNVOffset64 = 0xcbf29ce484222325ULL;
  constexpr uint64_t kFNVPrime64 = 0x100000001b3ULL;
  uint64_t h = kFNVOffset64;
  for (size_t i = 0; i < payload.size(); ++i) {
    h ^= static_cast<uint8_t>(payload[i]);
    h *= kFNVPrime64;
  }
  return h;
}

// Bytes left in the stream; used to bound counts/lengths before allocation.
size_t RemainingBytes(std::istream &in) {
  const std::streampos cur = in.tellg();
  in.seekg(0, std::ios::end);
  const std::streampos end = in.tellg();
  in.seekg(cur);
  if (cur < 0 || end < cur) {
    throw CacheCorruptionError{};
  }
  return static_cast<size_t>(end - cur);
}

}  // namespace

BytecodeCache::BytecodeCache() {}

BytecodeCache::~BytecodeCache() {}

std::string BytecodeCache::GetCachePath(const std::string &moduleName, const std::string &sourceFile,
                                        const std::string &baseDir) {
  // Cache path derives purely from the (canonical) module id and the entry
  // directory, so every caller -- CLI load, CLI dump walk, compiler save, VM
  // runtime -- computes the same path for the same module:
  //   <entryDir>/.alc/<id>.alc
  // Entry-escaped ids keep their "__alc_parent_dir__" marker segments as
  // subdirectories (still under the entry's .alc/), which is stable and
  // unique. sourceFile is no longer used: the id already encodes the full
  // entry-relative path, so two modules sharing a basename can never collide.
  (void)sourceFile;
  return lang::compiler::ModuleCacheFilePath(moduleName, baseDir);
}

// FNV-1a 64 over the opcode table (names in declaration order, both the
// core and the optional instruction lists), the compiler semantics version,
// and the compiler source fingerprint. Any compiler-side change to the
// instruction set changes this fingerprint through the table names; a
// serialized-payload change changes it through the semantics version; a
// change that only shifts what bytecode gets emitted changes it through the
// source fingerprint (the build folds a content hash of the
// bytecode-producing source set in via the generated header). Either way
// every existing cache invalidates and forces a clean recompile instead of
// executing bytecode the current compiler would have written differently -
// without the source fingerprint such an emission-only change would leave
// stale downstream caches valid until an unrelated opcode-table change
// forced a rebuild (the stale-cache masking face).
static std::string BuildOpcodeTableSeed() {
  std::string seed = "alang-opcodes-v1:";
  // The generated header comes from the cmake configure (the content hash of
  // the bytecode-producing source set). Builds without it - the UT language
  // archive compiles the cache TU with its own include set - skip the term;
  // each process computes its own build id, so the two need not agree.
#if __has_include("compiler_fingerprint.h")
#include "compiler_fingerprint.h"
#endif
#ifdef ALANG_COMPILER_FINGERPRINT
  seed += "srcfp:" ALANG_COMPILER_FINGERPRINT ";";
#endif
#define INSTRUCTION(I) seed += #I ";";
#include "../instruction.list"
#undef INSTRUCTION
#define INSTRUCTION(I) seed += #I ";";
#include "../instruction_opt.list"
#undef INSTRUCTION
  return seed;
}

static std::array<uint8_t, kBuildIdSize> HashToBuildId(const std::string &seed) {
  uint64_t h = 1469598103934665603ull;
  for (char c : seed) {
    h ^= static_cast<uint8_t>(c);
    h *= 1099511628211ull;
  }
  std::array<uint8_t, kBuildIdSize> out;
  for (size_t i = 0; i < kBuildIdSize; ++i) {
    out[i] = static_cast<uint8_t>((h >> (8 * i)) & 0xFF);
  }
  return out;
}

const std::array<uint8_t, kBuildIdSize> &CompilerBuildId() {
  static const std::array<uint8_t, kBuildIdSize> id = HashToBuildId(BuildOpcodeTableSeed());
  return id;
}

static bool BuildIdMatches(const std::array<uint8_t, kBuildIdSize> &stored) {
  return std::equal(stored.begin(), stored.end(), CompilerBuildId().begin());
}

bool BytecodeCache::IsValid(const std::string &cachePath, const std::string &sourceFile, bool skipSourceValidation,
                            const std::string &entryDir) {
  // Check cache file exists
  StatT cacheStat;
  if (StatFunc(cachePath.c_str(), &cacheStat) != 0) {
    return false;
  }

  // Read cached header. Any read failure (truncated/corrupt file) invalidates
  // the cache; the payload body itself is integrity-checked by Load.
  std::ifstream in(cachePath, std::ios::binary);
  if (!in) {
    return false;
  }

  CachedHeader header;
  try {
    uint32_t magic = ReadU32(in);
    if (magic != kCacheMagic) {
      return false;
    }

    uint32_t version = ReadU32(in);
    if (version != kCacheVersion) {
      return false;
    }

    std::array<uint8_t, kBuildIdSize> storedBuildId;
    in.read(reinterpret_cast<char *>(storedBuildId.data()), kBuildIdSize);
    if (!in || !BuildIdMatches(storedBuildId)) {
      // Bytecode from a different compiler build: executing it would run
      // opcode values whose semantics may have shifted. Degrade to a
      // recompile, never to a crash.
      return false;
    }
    header.buildId = storedBuildId;

    header.moduleName = ReadString(in);
    header.sourcePath = ReadString(in);
    header.timestamp = ReadU64(in);
    header.fileSize = ReadU64(in);
    in.read(reinterpret_cast<char *>(header.contentHash.data()), kHashSize);
    if (!in) {
      return false;
    }
    const uint32_t depCount = ReadVarintU32(in);
    if (!in || depCount > 4096) {
      return false;
    }
    header.headerDependencyNames.clear();
    header.headerDependencyPaths.clear();
    header.headerDependencyHashes.clear();
    for (uint32_t di = 0; di < depCount; ++di) {
      header.headerDependencyNames.push_back(ReadString(in));
      header.headerDependencyPaths.push_back(ReadString(in));
      std::array<uint8_t, kHashSize> depHash{};
      in.read(reinterpret_cast<char *>(depHash.data()), kHashSize);
      if (!in) {
        return false;
      }
      header.headerDependencyHashes.push_back(depHash);
    }
    (void)ReadU64(in);  // payload checksum (integrity-verified by Load)
    if (!in) {
      return false;
    }
  } catch (...) {
    return false;
  }

  in.close();

  if (skipSourceValidation) {
    // For standalone .alc execution: only check magic + version + header,
    // skip source file checks. Payload integrity is still enforced by Load.
    return true;
  }

  // Check source file exists
  StatT sourceStat;
  if (StatFunc(sourceFile.c_str(), &sourceStat) != 0) {
    return false;
  }

  // Compare file size first (fast check)
  if (static_cast<uint64_t>(sourceStat.st_size) != header.fileSize) {
    return false;
  }

  // Compare content hash (most reliable, catches all content changes)
  auto currentHash = ComputeHash(sourceFile);
  if (currentHash != header.contentHash) {
    return false;
  }

  // Timestamp check (allow 1 second tolerance for precision issues)
  // st_mtime has nanosecond precision, but we store as integer seconds
  // So source may appear newer (e.g., 1779159428.03 > cached 1779159428)
  if (sourceStat.st_mtime > static_cast<time_t>(header.timestamp) + 1) {
    return false;
  }

  // Anchor check: the header records the absolute source path at save time.
  // A moved checkout must not run anchored there (module search, relative
  // imports and backtraces would resolve against the old tree, and new
  // caches would land in it). Canonical paths differ -> recompile.
  {
    std::error_code anchorEc;
    const auto currentAnchor = std::filesystem::weakly_canonical(Utf8ToPath(sourceFile), anchorEc);
    const auto storedAnchor = std::filesystem::weakly_canonical(Utf8ToPath(header.sourcePath), anchorEc);
    if (!anchorEc && PathToU8(currentAnchor) != PathToU8(storedAnchor)) {
      return false;
    }
  }

  // Dependency closure fingerprints: every module the compiled unit
  // transitively depends on must still exist at its recorded path with the
  // recorded content. Module ids are entry-relative and pin their file, so
  // one path+hash check per closure entry covers direct and transitive
  // changes alike, within the same run.
  const size_t count = std::min(
    {header.headerDependencyNames.size(), header.headerDependencyPaths.size(), header.headerDependencyHashes.size()});
  for (size_t di = 0; di < count; ++di) {
    const std::array<uint8_t, kHashSize> &stored = header.headerDependencyHashes[di];
    const bool storedHashIsZero = std::all_of(stored.begin(), stored.end(), [](uint8_t b) { return b == 0; });
    if (storedHashIsZero) {
      continue;
    }
    const std::string &storedPath = header.headerDependencyPaths[di];
    if (storedPath.empty()) {
      continue;
    }
    fs::path p = Utf8ToPath(storedPath);
    if (p.is_relative() && !entryDir.empty()) {
      p = Utf8ToPath(entryDir) / p;
    }
    std::array<uint8_t, kHashSize> h = ComputeHash(PathToU8(p));
    if (h != stored) {
      return false;
    }
  }

  return true;
}

bool BytecodeCache::Save(const std::string &cachePath, const std::vector<Code> &codes, const std::string &moduleName,
                         const std::string &sourceFile, const std::vector<CachedDiagnostic> &diagnostics,
                         const CacheDepContext &depContext, std::vector<DepFingerprintEntry> *outSelfAndClosure) {
  // Atomic write: stage into a temp file and rename over the target. The
  // old truncate-in-place write let two concurrent processes for the same
  // entry tear each other's caches and left a truncated cache on a full
  // disk (Save reported success on the unwritten tail).
  const std::string tmpPath = cachePath + ".tmp";
  {
    // A stale temp file from a crashed writer must not block the rename.
    std::error_code rmEc;
    fs::remove(Utf8ToPath(tmpPath), rmEc);
  }
  std::ofstream out(tmpPath, std::ios::binary);
  if (!out) {
    LOG_E << "Failed to open cache file for writing: " << tmpPath;
    return false;
  }

  // Get source file metadata
  StatT sourceStat;
  if (StatFunc(sourceFile.c_str(), &sourceStat) != 0) {
    LOG_E << "Failed to stat source file: " << sourceFile;
    return false;
  }

  auto contentHash = ComputeHash(sourceFile);

  // Extract dependencies from codes
  auto dependencies = ExtractDependencies(codes);

  // Write header
  WriteU32(out, kCacheMagic);
  WriteU32(out, kCacheVersion);
  const auto buildId = CompilerBuildId();
  out.write(reinterpret_cast<const char *>(buildId.data()), kBuildIdSize);
  WriteString(out, moduleName);
  WriteString(out, sourceFile);
  WriteU64(out, static_cast<uint64_t>(sourceStat.st_mtime));
  WriteU64(out, static_cast<uint64_t>(sourceStat.st_size));
  out.write(reinterpret_cast<const char *>(contentHash.data()), kHashSize);

  // Header dependency fingerprints: the unit's transitive dependency
  // closure. Each direct dependency contributes its own self entry (path +
  // content hash recorded when that module's cache was saved or its header
  // was adopted) plus its whole dependency closure, so any content change
  // anywhere in the chain is visible to this cache's validation. Absent
  // records (native and pre-compiled dependencies resolve by name at
  // runtime) contribute nothing. A source-shaped dependency without any
  // record is worth a warning: that silence is exactly how the module-path
  // cascade gap stayed invisible.
  std::vector<DepFingerprintEntry> headerDeps;
  {
    std::map<std::string, DepFingerprintEntry> merged;
    if (depContext.closureEntries != nullptr) {
      for (const auto &dep : dependencies) {
        auto it = depContext.closureEntries->find(dep);
        if (it == depContext.closureEntries->end()) {
          if (dep.find('/') != std::string::npos || IsEntryEscapedModule(dep)) {
            LOG_W << "dependency fingerprint skipped (no closure record for source-shaped import): " << dep;
          }
          continue;
        }
        for (const auto &entry : it->second) {
          merged[entry.name] = entry;
        }
      }
    }
    headerDeps.reserve(merged.size());
    for (auto &kv : merged) {
      headerDeps.push_back(std::move(kv.second));
    }
  }
  WriteVarintU32(out, static_cast<uint32_t>(headerDeps.size()));
  for (const auto &entry : headerDeps) {
    WriteString(out, entry.name);
    WriteString(out, entry.path);
    out.write(reinterpret_cast<const char *>(entry.hash.data()), kHashSize);
  }

  // Build string pool
  auto stringPool = BuildStringPool(codes);

  // Build hash index for fast string lookup (O(1) instead of O(n))
  auto stringIndex = BuildStringIndex(stringPool);

  // Serialize the payload (everything after the header) into memory first so
  // its checksum can be stored in the header; Load refuses bodies that do not
  // match (any failed check invalidates the cache).
  std::ostringstream payload;
  WriteVarintU32(payload, static_cast<uint32_t>(dependencies.size()));
  for (const auto &dep : dependencies) {
    WriteString(payload, dep);
  }
  WriteVarintU32(payload, static_cast<uint32_t>(stringPool.size()));
  for (const auto &s : stringPool) {
    WriteString(payload, s);  // Keep WriteString for actual string content (length prefix + data)
  }
  WriteVarintU32(payload, static_cast<uint32_t>(codes.size()));
  for (const auto &code : codes) {
    SerializeCode(payload, code, stringPool, stringIndex);
  }

  // Compile diagnostics section: always written (count even when empty) so a
  // reader can tell section-bearing caches from pre-section ones by whether
  // bytes remain after the codes block. The checksum below covers it.
  WriteVarintU32(payload, static_cast<uint32_t>(diagnostics.size()));
  for (const auto &diag : diagnostics) {
    WriteString(payload, diag.filename);
    WriteU32(payload, diag.line);
    WriteU32(payload, diag.col);
    WriteU32(payload, diag.colLen);
    WriteString(payload, diag.message);
  }

  const std::string payloadBytes = payload.str();
  const uint64_t payloadChecksum = HashPayload(payloadBytes);
  WriteU64(out, payloadChecksum);
  out.write(payloadBytes.data(), static_cast<std::streamsize>(payloadBytes.size()));

  out.close();
  if (!out) {
    // A full disk surfaces here: the buffered tail never reached the file.
    LOG_E << "Failed to write cache file completely: " << tmpPath;
    std::error_code rmEc;
    fs::remove(Utf8ToPath(tmpPath), rmEc);
    return false;
  }
  std::error_code renameEc;
  fs::rename(Utf8ToPath(tmpPath), Utf8ToPath(cachePath), renameEc);
  if (renameEc) {
    LOG_E << "Failed to move staged cache file into place: " << tmpPath;
    std::error_code rmEc;
    fs::remove(Utf8ToPath(tmpPath), rmEc);
    return false;
  }
  if (outSelfAndClosure != nullptr) {
    DepFingerprintEntry self;
    self.name = moduleName;
    self.path = RecordedDepPath(sourceFile, depContext.entryDir);
    self.hash = contentHash;
    outSelfAndClosure->clear();
    outSelfAndClosure->push_back(std::move(self));
    outSelfAndClosure->insert(outSelfAndClosure->end(), headerDeps.begin(), headerDeps.end());
  }
  LOG_D << "Saved bytecode cache: " << cachePath << " (" << codes.size() << " codes, " << stringPool.size()
        << " strings)";
  return true;
}

bool BytecodeCache::Load(const std::string &cachePath, std::vector<Code> &codes, CachedHeader &header,
                         std::vector<CachedDiagnostic> *diagnostics) {
  try {
    std::ifstream in(cachePath, std::ios::binary);
    if (!in) {
      LOG_E << "Failed to open cache file for reading: " << cachePath;
      return false;
    }

    // Read header
    uint32_t magic = ReadU32(in);
    if (magic != kCacheMagic) {
      LOG_E << "Invalid cache magic number";
      return false;
    }

    uint32_t version = ReadU32(in);
    if (version != kCacheVersion) {
      LOG_E << "Cache version mismatch: expected " << kCacheVersion << ", got " << version;
      return false;
    }

    std::array<uint8_t, kBuildIdSize> storedBuildId;
    in.read(reinterpret_cast<char *>(storedBuildId.data()), kBuildIdSize);
    if (!in || !BuildIdMatches(storedBuildId)) {
      // Bytecode from a different compiler build: recompile, never execute.
      LOG_E << "Cache build fingerprint mismatch: recompiling";
      return false;
    }
    header.buildId = storedBuildId;

    header.moduleName = ReadString(in);
    header.sourcePath = ReadString(in);
    header.timestamp = ReadU64(in);
    header.fileSize = ReadU64(in);
    in.read(reinterpret_cast<char *>(header.contentHash.data()), kHashSize);
    if (!in) {
      throw CacheCorruptionError{};
    }
    // Header dependency fingerprints: transitive closure entries (name +
    // recorded path + content hash), the same section the validator reads.
    const uint32_t loadDepCount = ReadVarintU32(in);
    if (!in) {
      throw CacheCorruptionError{};
    }
    header.headerDependencyNames.clear();
    header.headerDependencyPaths.clear();
    header.headerDependencyHashes.clear();
    for (uint32_t di = 0; di < loadDepCount; ++di) {
      header.headerDependencyNames.push_back(ReadString(in));
      header.headerDependencyPaths.push_back(ReadString(in));
      std::array<uint8_t, kHashSize> depHash{};
      in.read(reinterpret_cast<char *>(depHash.data()), kHashSize);
      if (!in) {
        throw CacheCorruptionError{};
      }
      header.headerDependencyHashes.push_back(depHash);
    }
    const uint64_t payloadHash = ReadU64(in);

    // Buffer the payload and verify its checksum BEFORE trusting any of it:
    // a corrupted body must invalidate the cache (recompile), never execute
    // as garbage bytecode.
    std::string payload((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (payload.empty() || HashPayload(payload) != payloadHash) {
      LOG_E << "Cache payload integrity check failed: " << cachePath;
      return false;
    }

    std::istringstream pin(payload);

    // Read dependency list (after content hash + payload checksum)
    uint32_t depCount = ReadVarintU32(pin);
    if (depCount > RemainingBytes(pin)) {
      throw CacheCorruptionError{};
    }
    header.dependencies.resize(depCount);
    for (uint32_t i = 0; i < depCount; ++i) {
      header.dependencies[i] = ReadString(pin);
    }

    // Read string pool - use varint for size
    uint32_t poolSize = ReadVarintU32(pin);
    if (poolSize > RemainingBytes(pin)) {
      throw CacheCorruptionError{};
    }
    std::deque<std::string> stringPool(poolSize);
    for (uint32_t i = 0; i < poolSize; ++i) {
      stringPool[i] = ReadString(pin);  // Keep ReadString for actual string content
    }

    // Read codes - use varint for size
    uint32_t codeCount = ReadVarintU32(pin);
    if (codeCount > RemainingBytes(pin)) {
      throw CacheCorruptionError{};
    }
    codes.resize(codeCount);
    for (uint32_t i = 0; i < codeCount; ++i) {
      codes[i] = DeserializeCode(pin, stringPool);
    }

    // Compile diagnostics section (optional): caches written before the
    // section existed end exactly at the codes block - no bytes remain and
    // the header checksum covers deps+pool+codes only. Section-bearing
    // caches carry a count (possibly zero) and the checksum covers it too,
    // so the peek-and-read below stays inside the integrity-verified body.
    if (RemainingBytes(pin) > 0) {
      uint32_t diagCount = ReadVarintU32(pin);
      if (diagCount > RemainingBytes(pin)) {
        throw CacheCorruptionError{};
      }
      if (diagnostics != nullptr) {
        diagnostics->clear();
        diagnostics->reserve(diagCount);
        for (uint32_t i = 0; i < diagCount; ++i) {
          CachedDiagnostic diag;
          diag.filename = ReadString(pin);
          diag.line = ReadU32(pin);
          diag.col = ReadU32(pin);
          diag.colLen = ReadU32(pin);
          diag.message = ReadString(pin);
          diagnostics->push_back(std::move(diag));
        }
      } else {
        for (uint32_t i = 0; i < diagCount; ++i) {
          ReadString(pin);
          ReadU32(pin);
          ReadU32(pin);
          ReadU32(pin);
          ReadString(pin);
        }
      }
    }

    // Stabilize string pointers into each Code's own stringPool
    // before the local stringPool goes out of scope
    Compiler::StabilizeModuleCodes(codes);

    LOG_D << "Loaded bytecode cache: " << cachePath << " (" << codes.size() << " codes)";
    return true;

  } catch (const std::exception &e) {
    LOG_E << "Cache load failed (falling back to recompilation): " << e.what();
    codes.clear();
    return false;
  } catch (...) {
    LOG_E << "Cache load failed (falling back to recompilation) [unknown exception]";
    codes.clear();
    return false;
  }
}

bool BytecodeCache::ClearCache(const std::string &cacheDir) {
  // Filesystem iteration, not a shell glob: the old `rm -f <dir>/*.alc`
  // split unquoted paths on spaces and expanded the glob against the
  // process cwd, deleting unrelated files.
  std::error_code ec;
  const fs::path dir = Utf8ToPath(cacheDir);
  if (!fs::is_directory(dir, ec)) {
    return false;
  }
  for (const auto &entry : fs::directory_iterator(dir, ec)) {
    if (ec) {
      break;
    }
    if (entry.is_regular_file(ec) && entry.path().extension() == ".alc") {
      fs::remove(entry.path(), ec);
    }
  }
  return !ec;
}

std::vector<std::string> BytecodeCache::ExtractDependencies(const std::vector<Code> &codes) {
  std::vector<std::string> dependencies;
  std::unordered_set<std::string> seen;
  auto pushDep = [&seen, &dependencies](const std::string &modName) {
    if (!seen.count(modName)) {
      seen.insert(modName);
      dependencies.push_back(modName);
    }
  };
  for (const auto &code : codes) {
    for (size_t i = 0; i < code.insts.size(); ++i) {
      const auto &inst = code.insts[i];
      if (inst.inst == Inst_ImportModule) {
        auto packed = static_cast<uint64_t>(inst.offset);
        size_t constIdx = static_cast<size_t>(packed >> 20);
        if (constIdx < code.constants.size()) {
          const auto &cons = code.constants[constIdx];
          if (cons.type == ConstType_str && cons.value.str != nullptr) {
            pushDep(std::string(cons.value.str));
          }
        }
      } else if (inst.inst == Inst_ImportNativeModule) {
        // Native imports take the module name from the stack: the compiler
        // emits LoadConst(moduleName) immediately before this instruction.
        if (i > 0) {
          const auto &prev = code.insts[i - 1];
          if (prev.inst == Inst_LoadConst && prev.offset >= 0 &&
              static_cast<size_t>(prev.offset) < code.constants.size()) {
            const auto &cons = code.constants[static_cast<size_t>(prev.offset)];
            if (cons.type == ConstType_str && cons.value.str != nullptr) {
              pushDep(std::string(cons.value.str));
            }
          }
        }
      }
    }
  }
  return dependencies;
}

bool BytecodeCache::SaveStandalone(const std::string &cachePath, const std::vector<Code> &codes,
                                   const std::string &moduleName) {
  std::ofstream out(cachePath, std::ios::binary);
  if (!out) {
    LOG_E << "Failed to open cache file for writing: " << cachePath;
    return false;
  }

  // Extract dependencies from codes
  auto dependencies = ExtractDependencies(codes);

  // Write header with zero source metadata (no source dependency)
  WriteU32(out, kCacheMagic);
  WriteU32(out, kCacheVersion);
  // Same build fingerprint as Save: standalone caches (bundle/pack output)
  // are loaded by IsValid/Load, which reject any header lacking the current
  // fingerprint - a writer without this field would produce caches that the
  // loader always reads as a fingerprint mismatch.
  const auto standaloneBuildId = CompilerBuildId();
  out.write(reinterpret_cast<const char *>(standaloneBuildId.data()), kBuildIdSize);
  WriteString(out, moduleName);
  WriteString(out, moduleName);  // sourcePath = moduleName for standalone
  WriteU64(out, 0);              // timestamp = 0
  WriteU64(out, 0);              // fileSize = 0
  std::array<uint8_t, kHashSize> zeroHash = {};
  out.write(reinterpret_cast<const char *>(zeroHash.data()), kHashSize);

  // Header dependency fingerprints section (readers parse it right after the
  // content hash, before the payload checksum). Standalone caches have no
  // source layout to fingerprint, so every dependency stores the zero hash
  // and empty path the validator skips - the section shape stays identical
  // to Save's.
  WriteVarintU32(out, static_cast<uint32_t>(dependencies.size()));
  for (size_t di = 0; di < dependencies.size(); ++di) {
    WriteString(out, dependencies[di]);
    WriteString(out, std::string());
    out.write(reinterpret_cast<const char *>(zeroHash.data()), kHashSize);
  }

  // Build string pool
  auto stringPool = BuildStringPool(codes);
  auto stringIndex = BuildStringIndex(stringPool);

  // Serialize the payload into memory first so its checksum lands in the
  // header (same integrity gate as the regular Save path).
  std::ostringstream payload;
  WriteVarintU32(payload, static_cast<uint32_t>(dependencies.size()));
  for (const auto &dep : dependencies) {
    WriteString(payload, dep);
  }
  WriteVarintU32(payload, static_cast<uint32_t>(stringPool.size()));
  for (const auto &s : stringPool) {
    WriteString(payload, s);
  }
  WriteVarintU32(payload, static_cast<uint32_t>(codes.size()));
  for (const auto &code : codes) {
    SerializeCode(payload, code, stringPool, stringIndex);
  }

  const std::string payloadBytes = payload.str();
  WriteU64(out, HashPayload(payloadBytes));
  out.write(payloadBytes.data(), static_cast<std::streamsize>(payloadBytes.size()));

  out.close();
  LOG_D << "Saved standalone bytecode cache: " << cachePath << " (" << codes.size() << " codes)";
  return true;
}

void BytecodeCache::Dump(const std::vector<Code> &codes, const std::string &moduleName) {
  std::cout << "--------------------" << std::endl;
  std::cout << "----- bytecode [" << moduleName << "] -----" << std::endl;
  std::cout << "total codes: " << codes.size() << std::endl;
  for (size_t codeIndex = 0; codeIndex < codes.size(); ++codeIndex) {
    const auto &code = codes[codeIndex];
    std::cout << "----------" << std::endl;
    std::cout << "code: <" << ToStr(code.type) << " '" << code.name << "'>";
    if (!code.sourceFile.empty()) {
      std::cout << " source: " << code.sourceFile;
    }
    std::cout << std::endl;
    if (!code.argNames.empty()) {
      std::cout << "arguments:" << std::endl;
      for (size_t i = 0; i < code.argNames.size(); ++i) {
        const auto &arg = code.argNames[i];
        // Class codes carry attribute names in argNames (kw-arg instantiation
        // slots) without parallel argIndexes/argDefaults entries; only real
        // call parameters have all three vectors in lockstep. Guard the
        // parallel access so dumping a class never reads out of bounds.
        const bool hasMeta = i < code.argIndexes.size() && i < code.argDefaults.size();
        const auto idx = hasMeta ? code.argIndexes[i] : -1;
        // Handle pre-converted constants based on type
        bool hasDefault = false;
        std::string defaultStr;
        if (hasMeta) {
          const auto &def = code.argDefaults[i];
          switch (def.type) {
            case ConstType_int:
              hasDefault = true;
              defaultStr = std::to_string(def.value.int_);
              break;
            case ConstType_float:
              hasDefault = true;
              defaultStr = std::to_string(def.value.float_);
              break;
            case ConstType_bool:
              hasDefault = true;
              defaultStr = def.value.bool_ ? "true" : "false";
              break;
            case ConstType_str:
            case ConstType_fstr:
              hasDefault = (def.value.str != nullptr);
              if (hasDefault) {
                defaultStr = def.value.str;
              }
              break;
            case ConstType_void:
              hasDefault = true;
              defaultStr = "void";
              break;
            default:
              hasDefault = false;
              break;
          }
        }
        if (hasDefault && !defaultStr.empty()) {
          std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
          std::cout << std::setfill(' ') << std::setw(8) << std::left << arg << ' ' << idx << ' ';
          std::cout << defaultStr;
        } else {
          std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
          std::cout << arg;
          if (hasMeta) {
            std::cout << ' ' << idx;
          } else {
            std::cout << " -";  // class attribute entry: no call-arg metadata
          }
        }
        std::cout << std::endl;
      }
    }

    std::cout << "instructions:" << std::endl;
    ssize_t lastLineno = -1;
    for (size_t i = 0; i < code.insts.size(); ++i) {
      const auto &inst = code.insts[i];
      // Print lineno.
      std::cout << std::setfill(' ') << std::setw(8) << std::left;
      if (lastLineno != inst.lineno) {
        if (lastLineno != -1) {  // Print blank line between lines.
          std::cout << std::endl;
        }
        lastLineno = inst.lineno;
        std::cout << lastLineno;
      } else {
        std::cout << ' ';
      }
      // Print instruction number.
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      // Print instruction.
      // Determine if this instruction has parameters that need alignment.
      // Every instruction is explicitly listed — no implicit default value.
      bool hasParam;
      switch (inst.inst) {
        // --- Instructions with parameters (hasParam = true) ---
        case Inst_LoadConst:                   // offset = constant pool index
        case Inst_LoadName:                    // offset = symbol pool index
        case Inst_StoreName:                   // offset = symbol pool index
        case Inst_LoadLocal:                   // offset = symbol pool index
        case Inst_StoreLocal:                  // offset = symbol pool index
        case Inst_DeclareVar:                  // offset = symbol pool index
        case Inst_LoadGlobal:                  // offset = global symbol pool index
        case Inst_StoreGlobal:                 // offset = global symbol pool index
        case Inst_LoadIntrin:                  // offset = global symbol pool index
        case Inst_LoadOps:                     // offset = ops enum index
        case Inst_StdCin:                      // offset = symbol pool index
        case Inst_Compare:                     // offset = compare op id
        case Inst_JumpTrue:                    // offset = jump target
        case Inst_JumpFalse:                   // offset = jump target
        case Inst_Jump:                        // offset = jump target
        case Inst_CallDirect:                  // offset packs (codeIndex << 32) | argc
        case Inst_CallDirectLocalConstSub:     // offset packs (code << 32) | (local << 16) | const
        case Inst_CompareLocalConstJumpFalse:  // offset packs (op << 56) | (local << 40) | (const << 24) | jump
        case Inst_LoadLocalReturn:             // offset = symbol pool index
        case Inst_IncLocal:                    // offset packs (local << 16) | const
        case Inst_IncLocalInt:                 // offset packs (local << 16) | const
        case Inst_IncLocalFloat:               // offset packs (local << 16) | const
        case Inst_EnterBlock:                  // offset = sub-code index
        case Inst_DefineClass:                 // offset = sub-code index
        case Inst_NewObject:                   // offset = class code index
        case Inst_LoadAttr:                    // offset = symbol pool index
        case Inst_StoreAttr:                   // offset = symbol pool index
        case Inst_CallMethod:                  // offset packs (methodIdx << 20) | argc
        case Inst_CallMethodExplicit:          // offset packs (classIdx << 32) | (methodIdx << 16) | argc
        case Inst_DoCallKw:                    // offset packs (posCount << 20) | kwPairCount
        case Inst_CallMethodKw:                // offset packs (posCount << 20) | kwPairCount
        case Inst_ImportModule:                // offset packs (constIdx << 20) | pairCount
        case Inst_ImportNativeModule:          // offset = initializer pair count
        case Inst_TryEnter:                    // offset packs (catchPc << 32) | catchVarIndex (low 32 bits)
        case Inst_Throw:                       // offset = -1 for bare re-throw, 0 for throw value
        case Inst_TypeCheck:                   // offset = constant pool index (type name str)
        case Inst_LoadUpvalue:                 // offset = upvalue index
        case Inst_StoreUpvalue:                // offset = upvalue index
        case Inst_Co:                          // offset = argc
        case Inst_BinaryAddConst:              // offset = const pool index
        case Inst_BinarySubConst:              // offset = const pool index
        case Inst_BinaryMulConst:              // offset = const pool index
        case Inst_BinaryDivConst:              // offset = const pool index
        case Inst_BinaryMulConstInt:           // offset = const pool index (type-specialized)
        case Inst_BinaryDivConstInt:           // offset = const pool index (type-specialized)
        case Inst_CompareJumpTrue:             // offset packs (op << 8) | jumpTarget
        case Inst_CompareJumpFalse:            // offset packs (op << 8) | jumpTarget
        case Inst_ArithAddLocal:               // offset packs (a << 16) | b
        case Inst_ArithSubLocal:               // offset packs (a << 16) | b
        case Inst_ArithMulLocal:               // offset packs (a << 16) | b
        case Inst_ArithDivLocal:               // offset packs (a << 16) | b
        case Inst_DecLocalInt:                 // offset packs (local << 16) | const
        case Inst_DecLocalFloat:               // offset packs (local << 16) | const
        case Inst_MulLocalInt:                 // offset packs (local << 16) | const
        case Inst_MulLocalFloat:               // offset packs (local << 16) | const
        case Inst_DivLocalInt:                 // offset packs (local << 16) | const
        case Inst_DivLocalFloat:               // offset packs (local << 16) | const
        case Inst_CompareLocalLocalJumpFalse:  // offset packs (op << 56) | (a << 40) | (b << 24) | jump
        case Inst_TailCallSelf:                // offset = argc
        case Inst_StoreLocalFast:              // offset = local index
        case Inst_CallMethodImm:               // offset packs (argCount << 24) | constIdx
        case Inst_LoadLocalCallMethodImm:      // offset packs (argCount << 40) | (localOffset << 24) | constIdx
        case Inst_LoadAttrImm:                 // offset = flat attr index
        case Inst_StoreAttrImm:                // offset = flat attr index
        case Inst_LoadLocalAttrImm:            // offset = (localOffset << 24) | flatAttrIndex
        case Inst_LoadLocalStoreAttrImm:       // offset = (localOffset << 24) | flatAttrIndex
        case Inst_LoadAttrReturn:              // offset = attrNameIdx / flat attr index
        case Inst_CloseSlotUpvalue:            // offset = local slot index
        case Inst_ClearSlot:                   // offset = local slot index
        case Inst_ResetSlot:                   // offset = local slot index
          hasParam = true;
          break;
        // --- Instructions without parameters (hasParam = false) ---
        case Inst_PopTop:            // no offset
        case Inst_BinaryAdd:         // no offset (pops 2, pushes result)
        case Inst_BinarySub:         // no offset (pops 2, pushes result)
        case Inst_BinaryMul:         // no offset (pops 2, pushes result)
        case Inst_BinaryDiv:         // no offset (pops 2, pushes result)
        case Inst_BinaryMod:         // no offset (pops 2, pushes result)
        case Inst_BinaryAddInt:      // no offset (type-specialized int+int)
        case Inst_BinarySubInt:      // no offset (type-specialized int-int)
        case Inst_BinaryMulInt:      // no offset (type-specialized int*int)
        case Inst_BinaryModInt:      // no offset (type-specialized int%int)
        case Inst_BinaryBitwiseAnd:  // no offset (pops 2, pushes result)
        case Inst_BinaryBitwiseOr:   // no offset (pops 2, pushes result)
        case Inst_BinaryBitwiseXor:  // no offset (pops 2, pushes result)
        case Inst_BinaryShiftLeft:   // no offset (pops 2, pushes result)
        case Inst_BinaryShiftRight:  // no offset (pops 2, pushes result)
        case Inst_UnaryMinus:        // no offset (pops 1, pushes result)
        case Inst_UnaryNot:          // no offset (pops 1, pushes result)
        case Inst_UnaryTilde:        // no offset (pops 1, pushes result)
        case Inst_BinaryAddReturn:   // no offset (pops 2, pushes result, returns)
        case Inst_DoCall:            // no offset (argc on stack)
        case Inst_CallIntrin:        // no offset (argc on stack)
        case Inst_CallOps:           // no offset (argc on stack)
        case Inst_ReturnVal:         // no offset (return value on stack)
        case Inst_DefineFunc:        // offset handled by sub-code (name from codes[])
        case Inst_DefineGraph:       // offset handled by sub-code
        case Inst_StdCout:           // no offset (value on stack)
        case Inst_TryExit:           // no offset (pop handler)
        case Inst_DupTop:            // no offset (dup stack top)
        case Inst_LoadSelf:          // no offset (running closure)
        case Inst_LoadSubscript:     // no offset (args on stack)
        case Inst_StoreSubscript:    // no offset (args on stack)
        case Inst_LoadSlice:         // no offset (args on stack)
        case Inst_StoreSlice:        // no offset (args on stack)
          hasParam = false;
          break;
        default:
          hasParam = false;
          break;
      }
      // Print instruction name: use setw(16) for alignment if has params, otherwise just the name.
      if (hasParam) {
        std::cout << std::setfill(' ') << std::setw(16) << std::left << GetInstStr(inst.inst);
      } else {
        std::cout << GetInstStr(inst.inst);
      }
      // Print variable names or constants.
      switch (inst.inst) {
        case Inst_LoadName:
        case Inst_StoreName:
        case Inst_LoadLocal:
        case Inst_StoreLocal:
        case Inst_LoadUpvalue:
        case Inst_StoreUpvalue: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.freeVarNames.size()) {
            std::cout << inst.offset << " (" << code.freeVarNames[inst.offset] << ')';
          } else if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (symbol:" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset << " (out of bounds)";
          }
          break;
        }
        case Inst_LoadGlobal:
        case Inst_StoreGlobal:
        case Inst_LoadIntrin: {
          // Global pool is code 0's symbols
          if (codes.size() > 0 && inst.offset >= 0 && static_cast<size_t>(inst.offset) < codes[0].symbols.size()) {
            std::cout << inst.offset << " (" << codes[0].symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset
                      << " (out of bounds: global symbol pool size=" << (codes.size() > 0 ? codes[0].symbols.size() : 0)
                      << ")";
          }
          break;
        }
        case Inst_LoadOps: {
          std::cout << inst.offset << " (" << ops::ToStr((ops::Op)inst.offset) << ')';
          break;
        }
        case Inst_StdCin: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset << " (out of bounds: symbol pool size=" << code.symbols.size() << ")";
          }
          break;
        }
        case Inst_DeclareVar: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset;
          }
          break;
        }
        case Inst_CloseSlotUpvalue:
        case Inst_ClearSlot:
        case Inst_ResetSlot: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset;
          }
          break;
        }
        case Inst_JumpTrue:
        case Inst_JumpFalse: {
          std::cout << inst.offset;
          break;
        }
        case Inst_Jump: {
          std::cout << inst.offset;
          break;
        }
        case Inst_CallDirect: {
          const auto codeIdx = static_cast<size_t>(static_cast<uint64_t>(inst.offset) >> 32);
          const auto argc = static_cast<size_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFFFFFULL);
          std::cout << "code=" << codeIdx << " argc=" << argc;
          if (codeIdx < codes.size()) {
            std::cout << " (" << codes[codeIdx].name << ')';
          }
          break;
        }
        case Inst_CallDirectLocalConstSub: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto targetCode = static_cast<size_t>(packed >> 32);
          const auto localIndex = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
          const auto constIndex = static_cast<size_t>(packed & 0xFFFFULL);
          std::cout << "code=" << targetCode << " local=" << localIndex << " const=" << constIndex;
          if (targetCode < codes.size()) {
            std::cout << " (" << codes[targetCode].name << ')';
          }
          break;
        }
        case Inst_CompareLocalConstJumpFalse: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto compareOp = static_cast<size_t>(packed >> 56);
          const auto localIndex = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
          const auto constIndex = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
          const auto jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
          std::cout << "op=" << compareOp << " local=" << localIndex << " const=" << constIndex
                    << " jump=" << jumpTarget;
          break;
        }
        case Inst_CompareLocalLocalJumpFalse: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto compareOp = static_cast<size_t>(packed >> 56);
          const auto localA = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
          const auto localB = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
          const auto jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
          std::cout << "op=" << compareOp << " localA=" << localA << " localB=" << localB << " jump=" << jumpTarget;
          break;
        }
        case Inst_LoadLocalReturn: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset << " (out of bounds: symbol pool size=" << code.symbols.size() << ")";
          }
          break;
        }
        case Inst_IncLocal: {
          const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) >> 16);
          const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFULL);
          std::cout << "local=" << localIndex << " (" << code.symbols[localIndex] << ") += const=" << constIndex;
          break;
        }
        case Inst_IncLocalInt:
        case Inst_IncLocalFloat: {
          const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) >> 16);
          const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFULL);
          std::cout << "local=" << localIndex << " const=" << constIndex;
          break;
        }
        case Inst_Compare: {
          std::cout << inst.offset << " (";
          switch (inst.offset) {
            case OpId_Equal: {
              std::cout << "==" << ')';
              break;
            }
            case OpId_NotEqual: {
              std::cout << "!=" << ')';
              break;
            }
            case OpId_GreaterThan: {
              std::cout << ">" << ')';
              break;
            }
            case OpId_LessThan: {
              std::cout << "<" << ')';
              break;
            }
            case OpId_GreaterEqual: {
              std::cout << ">=" << ')';
              break;
            }
            case OpId_LessEqual: {
              std::cout << "<=" << ')';
              break;
            }
            default: {
              std::cout << "error" << ')';
              break;
            }
          }
          break;
        }
        case Inst_LoadConst: {
          std::cout << inst.offset << " (";
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.constants.size()) {
            const auto &cons = code.constants[inst.offset];
            switch (cons.type) {
              case ConstType_int:
                std::cout << cons.value.int_;
                break;
              case ConstType_float:
                std::cout << cons.value.float_;
                break;
              case ConstType_bool:
                std::cout << (cons.value.bool_ ? "true" : "false");
                break;
              case ConstType_str:
              case ConstType_fstr:
                std::cout << "'";
                if (cons.value.str != nullptr) {
                  std::cout << ConvertEscapeString(ConstantString(cons));
                }
                std::cout << "'";
                break;
              case ConstType_void:
                std::cout << "void";
                break;
              default:
                if (cons.value.str != nullptr) {
                  std::cout << ConvertEscapeString(std::string(cons.value.str));
                }
                break;
            }
          } else {
            std::cout << "out of bounds";
          }
          std::cout << ')';
          break;
        }
        case Inst_EnterBlock: {
          std::cout << inst.offset;
          break;
        }
        case Inst_DefineClass: {
          std::cout << inst.offset;
          if (static_cast<size_t>(inst.offset) < codes.size()) {
            std::cout << " (" << codes[inst.offset].name << ')';
          }
          break;
        }
        case Inst_NewObject: {
          std::cout << inst.offset;
          if (static_cast<size_t>(inst.offset) < codes.size()) {
            std::cout << " (" << codes[inst.offset].name << ')';
          }
          break;
        }
        case Inst_ImportModule: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto constIdx = static_cast<size_t>(packed >> 20);
          const auto pairCount = static_cast<size_t>(packed & 0xFFFFULL);
          std::cout << "const=" << constIdx << " pairs=" << pairCount;
          if (constIdx < code.constants.size()) {
            const auto &cons = code.constants[constIdx];
            if (cons.type == ConstType_str && cons.value.str != nullptr) {
              std::cout << " (" << cons.value.str << ")";
            }
          }
          break;
        }
        case Inst_ImportNativeModule: {
          std::cout << "pairs=" << inst.offset;
          break;
        }
        case Inst_TryEnter: {
          // CompileTry packs (catchPc << 32) | catchVarIndex; decode with the
          // same layout so the dump shows the real landing pc.
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto catchPc = static_cast<size_t>(packed >> 32);
          const auto catchVarIndex = static_cast<size_t>(packed & 0xFFFFFFFFULL);
          std::cout << "catchPc=" << catchPc << " catchVar=" << catchVarIndex;
          break;
        }
        case Inst_Throw: {
          std::cout << inst.offset;
          break;
        }
        case Inst_TypeCheck: {
          std::cout << inst.offset;
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.constants.size()) {
            const auto &cons = code.constants[inst.offset];
            if (cons.type == ConstType_str && cons.value.str != nullptr) {
              std::cout << " (" << cons.value.str << ")";
            }
          }
          break;
        }
        case Inst_LoadAttr:
        case Inst_StoreAttr: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset << " (out of bounds: symbol pool size=" << code.symbols.size() << ")";
          }
          break;
        }
        case Inst_CallMethod: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto methodIdx = static_cast<size_t>(packed >> 20);
          const auto argc = static_cast<size_t>(packed & 0xFFFFULL);
          std::cout << "method=" << methodIdx << " argc=" << argc;
          break;
        }
        case Inst_CallMethodImm: {
          const auto argCount = static_cast<size_t>(inst.offset) >> 24;
          const auto constIdx = static_cast<size_t>(inst.offset) & 0xFFFFFF;
          std::cout << "argc=" << argCount << " const=" << constIdx;
          if (constIdx < code.constants.size()) {
            std::cout << " (" << code.constants[constIdx].value.str << ')';
          }
          break;
        }
        case Inst_LoadLocalCallMethodImm: {
          const auto argCount = static_cast<size_t>(inst.offset) >> 40;
          const auto localIdx = static_cast<size_t>(inst.offset >> 24) & 0xFFFF;
          const auto constIdx = static_cast<size_t>(inst.offset) & 0xFFFFFF;
          std::cout << "local=" << localIdx << " argc=" << argCount << " const=" << constIdx;
          if (constIdx < code.constants.size()) {
            std::cout << " (" << code.constants[constIdx].value.str << ')';
          }
          break;
        }
        case Inst_LoadLocalAttrImm:
        case Inst_LoadLocalStoreAttrImm: {
          const auto localIdx = static_cast<size_t>(inst.offset) >> 24;
          const auto flatIdx = static_cast<size_t>(inst.offset) & 0xFFFFFF;
          std::cout << "local=" << localIdx << " flat=" << flatIdx;
          break;
        }
        case Inst_LoadAttrReturn: {
          std::cout << " attr=" << static_cast<size_t>(inst.offset);
          break;
        }
        case Inst_CallMethodExplicit: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto classIdx = static_cast<size_t>(packed >> 32);
          const auto methodIdx = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
          const auto argc = static_cast<size_t>(packed & 0xFFFFULL);
          std::cout << "class=" << classIdx << " method=" << methodIdx << " argc=" << argc;
          break;
        }
        case Inst_DoCallKw: {
          const auto posCount = static_cast<size_t>(inst.offset >> 20);
          const auto kwPairCount = static_cast<size_t>(inst.offset & 0xFFFFF);
          std::cout << "posCount=" << posCount << " kwPairCount=" << kwPairCount;
          break;
        }
        case Inst_CallMethodKw: {
          const auto posCount = static_cast<size_t>(inst.offset >> 20);
          const auto kwPairCount = static_cast<size_t>(inst.offset & 0xFFFFF);
          std::cout << "posCount=" << posCount << " kwPairCount=" << kwPairCount;
          break;
        }
        case Inst_Co: {
          std::cout << "argc=" << inst.offset;
          break;
        }
        case Inst_BinaryAddConst:
        case Inst_BinarySubConst:
        case Inst_BinaryMulConst:
        case Inst_BinaryDivConst:
        case Inst_BinaryMulConstInt:
        case Inst_BinaryDivConstInt: {
          std::cout << inst.offset;
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.constants.size()) {
            const auto &cons = code.constants[inst.offset];
            std::cout << " (" << cons.value.int_ << ')';
          }
          break;
        }
        case Inst_CompareJumpTrue:
        case Inst_CompareJumpFalse: {
          const auto packed = static_cast<uint64_t>(inst.offset);
          const auto compareOp = static_cast<size_t>(packed >> 8);
          const auto jumpTarget = static_cast<size_t>(packed & 0xFFULL);
          std::cout << "op=" << compareOp << " jump=" << jumpTarget;
          break;
        }
        case Inst_ArithAddLocal:
        case Inst_ArithSubLocal:
        case Inst_ArithMulLocal:
        case Inst_ArithDivLocal: {
          const auto localA = static_cast<size_t>(static_cast<uint64_t>(inst.offset) >> 16);
          const auto localB = static_cast<size_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFULL);
          std::cout << "a=" << localA << " b=" << localB;
          break;
        }
        case Inst_DecLocalInt:
        case Inst_DecLocalFloat:
        case Inst_MulLocalInt:
        case Inst_MulLocalFloat:
        case Inst_DivLocalInt:
        case Inst_DivLocalFloat: {
          const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) >> 16);
          const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFULL);
          std::cout << "local=" << localIndex << " const=" << constIndex;
          break;
        }
        case Inst_TailCallSelf: {
          std::cout << "argc=" << inst.offset;
          break;
        }
        case Inst_StoreLocalFast: {
          if (inst.offset >= 0 && static_cast<size_t>(inst.offset) < code.symbols.size()) {
            std::cout << inst.offset << " (" << code.symbols[inst.offset] << ')';
          } else {
            std::cout << inst.offset;
          }
          break;
        }
        case Inst_BinaryAddReturn: {
          // No meaningful offset to display
          break;
        }
        default:
          break;
      }
      std::cout << std::endl;
    }

    std::cout << "symbols:" << std::endl;
    for (size_t i = 0; i < code.symbols.size(); ++i) {
      const auto &var = code.symbols[i];
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      std::cout << var << std::endl;
    }

    std::cout << "constants:" << std::endl;
    for (size_t i = 0; i < code.constants.size(); ++i) {
      const auto &cons = code.constants[i];
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      std::cout << std::setfill(' ') << std::setw(8) << std::left << lexer::ToStr(static_cast<LtId>(cons.type));
      switch (cons.type) {
        case ConstType_int:
          std::cout << cons.value.int_;
          break;
        case ConstType_float:
          std::cout << cons.value.float_;
          break;
        case ConstType_bool:
          std::cout << (cons.value.bool_ ? "true" : "false");
          break;
        case ConstType_str:
        case ConstType_fstr:
          std::cout << "'";
          if (cons.value.str != nullptr) {
            std::cout << ConvertEscapeString(ConstantString(cons));
          }
          std::cout << "'";
          break;
        case ConstType_void:
          std::cout << "void";
          break;
        default:
          std::cout << "(invalid type)";
          break;
      }
      std::cout << std::endl;
    }
  }
}

// Binary I/O helpers (little-endian)

void BytecodeCache::WriteU32(std::ostream &out, uint32_t v) { out.write(reinterpret_cast<const char *>(&v), 4); }

void BytecodeCache::WriteU64(std::ostream &out, uint64_t v) { out.write(reinterpret_cast<const char *>(&v), 8); }

void BytecodeCache::WriteS64(std::ostream &out, ssize_t v) { out.write(reinterpret_cast<const char *>(&v), 8); }

void BytecodeCache::WriteString(std::ostream &out, const std::string &s) {
  // Use varint for length (saves bytes for short strings)
  WriteVarintU32(out, static_cast<uint32_t>(s.size()));
  out.write(s.data(), s.size());
}

// Full parameter annotation round-trip: base name, wildcard flag, the
// parameter name list, and the nested structured annotations (parallel to
// the name list). Field order matches DeserializeTypeAnnotation.
void BytecodeCache::SerializeTypeAnnotation(std::ostream &out, const TypeAnnotation &ann) {
  WriteString(out, ann.baseType);
  WriteVarintU32(out, ann.wildcard ? 1u : 0u);
  WriteVarintU32(out, static_cast<uint32_t>(ann.paramTypes.size()));
  for (const auto &param : ann.paramTypes) {
    WriteString(out, param);
  }
  WriteVarintU32(out, static_cast<uint32_t>(ann.paramAnnotations.size()));
  for (const auto &nested : ann.paramAnnotations) {
    SerializeTypeAnnotation(out, nested);
  }
}

void BytecodeCache::WriteStringRef(std::ostream &out, uint32_t ref) { WriteVarintU32(out, ref); }

uint32_t BytecodeCache::ReadU32(std::istream &in) {
  uint32_t v;
  if (!in.read(reinterpret_cast<char *>(&v), 4)) {
    throw CacheCorruptionError{};
  }
  return v;
}

uint64_t BytecodeCache::ReadU64(std::istream &in) {
  uint64_t v;
  if (!in.read(reinterpret_cast<char *>(&v), 8)) {
    throw CacheCorruptionError{};
  }
  return v;
}

ssize_t BytecodeCache::ReadS64(std::istream &in) {
  ssize_t v;
  if (!in.read(reinterpret_cast<char *>(&v), 8)) {
    throw CacheCorruptionError{};
  }
  return v;
}

std::string BytecodeCache::ReadString(std::istream &in) {
  // Use varint for length; bound it by the remaining stream so a corrupted
  // length cannot force a huge allocation.
  const uint32_t len = ReadVarintU32(in);
  if (len > RemainingBytes(in)) {
    throw CacheCorruptionError{};
  }
  std::string s(len, '\0');
  if (len > 0 && !in.read(&s[0], len)) {
    throw CacheCorruptionError{};
  }
  return s;
}

// Mirror of SerializeTypeAnnotation; every count is bounded by the remaining
// stream so a corrupted cache fails fast instead of allocating wildly.
TypeAnnotation BytecodeCache::DeserializeTypeAnnotation(std::istream &in) {
  TypeAnnotation ann;
  ann.baseType = ReadString(in);
  ann.wildcard = ReadVarintU32(in) != 0;
  const uint32_t paramCount = ReadVarintU32(in);
  if (paramCount > RemainingBytes(in)) {
    throw CacheCorruptionError{};
  }
  ann.paramTypes.resize(paramCount);
  for (uint32_t i = 0; i < paramCount; ++i) {
    ann.paramTypes[i] = ReadString(in);
  }
  const uint32_t nestedCount = ReadVarintU32(in);
  if (nestedCount > RemainingBytes(in)) {
    throw CacheCorruptionError{};
  }
  ann.paramAnnotations.resize(nestedCount);
  for (uint32_t i = 0; i < nestedCount; ++i) {
    ann.paramAnnotations[i] = DeserializeTypeAnnotation(in);
  }
  return ann;
}

uint32_t BytecodeCache::ReadStringRef(std::istream &in) { return ReadVarintU32(in); }

// Variable-length integer encoding (varint)
// Format: Each byte has 7 data bits + 1 continuation bit (MSB)
// Continuation bit=1 means more bytes follow, bit=0 means last byte
// Example: 5 → 0x05 (1 byte)
// Example: 300 → 0xAC 0x02 (2 bytes: 300 = 0x2AC = (0x2C | 0x80) << 7 | 0x02)

void BytecodeCache::WriteVarint(std::ostream &out, uint64_t v) {
  while (v >= 0x80) {
    out.put(static_cast<char>((v & 0x7F) | 0x80));  // Write 7 bits + continuation flag
    v >>= 7;
  }
  out.put(static_cast<char>(v));  // Write last 7 bits (no continuation)
}

uint64_t BytecodeCache::ReadVarint(std::istream &in) {
  uint64_t result = 0;
  int shift = 0;
  while (true) {
    char c;
    if (!in.get(c)) {
      throw CacheCorruptionError{};
    }
    uint8_t byte = static_cast<uint8_t>(c);
    result |= static_cast<uint64_t>(byte & 0x7F) << shift;
    if ((byte & 0x80) == 0) {
      break;  // No continuation bit
    }
    shift += 7;
    if (shift >= 64) {
      throw CacheCorruptionError{};
    }
  }
  return result;
}

// Zigzag encoding for signed integers (maps negative to positive)
// Format: (n << 1) ^ (n >> 63) for encoding, (n >> 1) ^ -(n & 1) for decoding
// Example: 0 → 0, -1 → 1, 1 → 2, -2 → 3, 2 → 4

void BytecodeCache::WriteVarintSigned(std::ostream &out, int64_t v) {
  // Zigzag encoding: maps signed integers to unsigned for efficient varint
  uint64_t zigzag = (static_cast<uint64_t>(v) << 1) ^ (v >> 63);
  WriteVarint(out, zigzag);
}

int64_t BytecodeCache::ReadVarintSigned(std::istream &in) {
  uint64_t zigzag = ReadVarint(in);
  // Zigzag decoding: maps unsigned back to signed
  return static_cast<int64_t>((zigzag >> 1) ^ -(zigzag & 1));
}

std::array<uint8_t, kHashSize> BytecodeCache::ComputeHash(const std::string &filepath) {
  std::array<uint8_t, kHashSize> hash{};

  // Read file content
  std::ifstream in(filepath, std::ios::binary);
  if (!in) {
    return hash;
  }

  std::vector<uint8_t> content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();

  // FNV-1a hash for content validation (much better collision resistance than XOR-fold)
  // Two independent 64-bit FNV-1a hashes fill the 16-byte hash array for stronger validation
  constexpr uint64_t kFNVOffset64 = 0xcbf29ce484222325ULL;
  constexpr uint64_t kFNVPrime64 = 0x100000001b3ULL;
  // Second hash uses different initial value (prime offset) for independence
  constexpr uint64_t kFNVOffset64_2 = 0x9af8d96f22b2c525ULL;

  uint64_t h1 = kFNVOffset64;
  uint64_t h2 = kFNVOffset64_2;
  for (size_t i = 0; i < content.size(); ++i) {
    h1 ^= content[i];
    h1 *= kFNVPrime64;
    h2 ^= content[i];
    h2 *= kFNVPrime64;
  }

  // Store two 64-bit hashes in the 16-byte array
  for (int i = 0; i < 8; ++i) {
    hash[i] = static_cast<uint8_t>((h1 >> (i * 8)) & 0xFF);
    hash[i + 8] = static_cast<uint8_t>((h2 >> (i * 8)) & 0xFF);
  }

  return hash;
}

std::vector<std::string> BytecodeCache::BuildStringPool(const std::vector<Code> &codes) {
  std::vector<std::string> pool;
  std::unordered_map<std::string, size_t> seen;

  // Nested str leaves of a container-literal default: same length-aware
  // collection as flat defaults (shared trees repeat across codes - the
  // seen-set dedups). Recursive: nested containers carry their own leaves.
  auto collectAggregate = [&seen, &pool](const auto &self, const std::shared_ptr<ConstantAggregate> &agg) -> void {
    if (agg == nullptr) {
      return;
    }
    for (const auto &item : agg->items) {
      if ((item.type == ConstType_str || item.type == ConstType_fstr) && item.value.str != nullptr) {
        std::string str = ConstantString(item);
        if (seen.find(str) == seen.end()) {
          pool.push_back(str);
          seen[str] = pool.size() - 1;
        }
      } else if ((item.type == ConstType_list || item.type == ConstType_set || item.type == ConstType_dict) &&
                 item.agg != nullptr) {
        self(self, item.agg);
      }
    }
  };

  // Add empty string first (for empty returnType, etc.)
  pool.push_back("");
  seen[""] = 0;

  // Collect all strings from codes
  for (const auto &code : codes) {
    // Code name
    if (seen.find(code.name) == seen.end()) {
      pool.push_back(code.name);
      seen[code.name] = pool.size() - 1;
    }

    // Source file
    if (!code.sourceFile.empty() && seen.find(code.sourceFile) == seen.end()) {
      pool.push_back(code.sourceFile);
      seen[code.sourceFile] = pool.size() - 1;
    }

    // Symbols
    for (const auto &sym : code.symbols) {
      if (seen.find(sym) == seen.end()) {
        pool.push_back(sym);
        seen[sym] = pool.size() - 1;
      }
    }

    // SymbolIndex hash map keys
    for (const auto &kv : code.symbolIndex) {
      if (seen.find(kv.first) == seen.end()) {
        pool.push_back(kv.first);
        seen[kv.first] = pool.size() - 1;
      }
    }

    // Constants (string constants) -- length-aware: a strlen-based copy
    // would truncate at an embedded NUL and the full content could never be
    // found in the index at serialize time
    for (const auto &cons : code.constants) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          std::string str = ConstantString(cons);
          if (seen.find(str) == seen.end()) {
            pool.push_back(str);
            seen[str] = pool.size() - 1;
          }
        }
      }
    }

    // Arg names
    for (const auto &arg : code.argNames) {
      if (seen.find(arg) == seen.end()) {
        pool.push_back(arg);
        seen[arg] = pool.size() - 1;
      }
    }

    // Base class names
    for (const auto &base : code.baseClassNames) {
      if (seen.find(base) == seen.end()) {
        pool.push_back(base);
        seen[base] = pool.size() - 1;
      }
    }

    // Return type
    if (!code.returnType.empty() && seen.find(code.returnType) == seen.end()) {
      pool.push_back(code.returnType);
      seen[code.returnType] = pool.size() - 1;
    }

    // Method table keys
    for (const auto &kv : code.methodTable) {
      if (seen.find(kv.first) == seen.end()) {
        pool.push_back(kv.first);
        seen[kv.first] = pool.size() - 1;
      }
    }

    // Class member name sets (classMethodNames / classAttrNames). Cross-module
    // subclasses propagate method names into these sets without adding them to
    // the symbol pool, so they need explicit pool entries.
    for (const auto &mn : code.classMethodNames) {
      if (seen.find(mn) == seen.end()) {
        pool.push_back(mn);
        seen[mn] = pool.size() - 1;
      }
    }
    for (const auto &an : code.classAttrNames) {
      if (seen.find(an) == seen.end()) {
        pool.push_back(an);
        seen[an] = pool.size() - 1;
      }
    }
    for (const auto &wn : code.classWeakAttrNames) {
      if (seen.find(wn) == seen.end()) {
        pool.push_back(wn);
        seen[wn] = pool.size() - 1;
      }
    }

    // Arg defaults (string constants) -- length-aware, see constants above
    for (const auto &cons : code.argDefaults) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          std::string str = ConstantString(cons);
          if (seen.find(str) == seen.end()) {
            pool.push_back(str);
            seen[str] = pool.size() - 1;
          }
        }
      } else if ((cons.type == ConstType_list || cons.type == ConstType_set || cons.type == ConstType_dict) &&
                 cons.agg != nullptr) {
        // Container-literal defaults: nested str leaves need pool entries
        // too (shared trees may repeat across codes - the seen-set dedups).
        collectAggregate(collectAggregate, cons.agg);
      }
    }
  }

  return pool;
}

// Build hash index map for fast string lookup (O(1) instead of O(n) linear search)
std::unordered_map<std::string, uint32_t> BytecodeCache::BuildStringIndex(const std::vector<std::string> &pool) {
  std::unordered_map<std::string, uint32_t> index;
  for (uint32_t i = 0; i < pool.size(); ++i) {
    index[pool[i]] = i;
  }
  return index;
}

// Optimized string index lookup: O(1) hash map instead of O(n) linear search
uint32_t BytecodeCache::GetStringIndex(const std::unordered_map<std::string, uint32_t> &index, const std::string &s) {
  auto it = index.find(s);
  if (it != index.end()) {
    return it->second;
  }
  LOG_E << "String not found in index: " << s;
  return 0;  // Should never happen
}

void BytecodeCache::SerializeCode(std::ostream &out, const Code &code, const std::vector<std::string> &stringPool,
                                  const std::unordered_map<std::string, uint32_t> &stringIndex) {
  // Type (enum as uint32) - use varint for small enum values
  WriteVarintU32(out, static_cast<uint32_t>(code.type));

  // Name (string ref) - use varint and hash lookup
  WriteVarintU32(out, GetStringIndex(stringIndex, code.name));

  // Source file (string ref) - use varint
  WriteVarintU32(out, GetStringIndex(stringIndex, code.sourceFile));

  // Symbols - use varint for size and refs
  WriteVarintU32(out, static_cast<uint32_t>(code.symbols.size()));
  for (const auto &sym : code.symbols) {
    WriteVarintU32(out, GetStringIndex(stringIndex, sym));
  }

  // SymbolIndex hash map (as vector of pairs) - use varint
  SerializeHashMap(out, code.symbolIndex, stringPool, stringIndex);

  // Constants - use varint for size
  WriteVarintU32(out, static_cast<uint32_t>(code.constants.size()));
  for (const auto &cons : code.constants) {
    SerializeConstant(out, cons, stringPool, stringIndex);
  }

  // Instructions - use varint for size (high bit = 1 indicates column info present)
  uint32_t instCountFlags = static_cast<uint32_t>(code.insts.size()) | 0x80000000u;
  WriteVarintU32(out, instCountFlags);
  for (const auto &inst : code.insts) {
    SerializeInstCall(out, inst);
  }

  // Arg names - use varint for size and refs
  WriteVarintU32(out, static_cast<uint32_t>(code.argNames.size()));
  for (const auto &arg : code.argNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, arg));
  }

  // Arg indexes - use varint for size and values
  WriteVarintU32(out, static_cast<uint32_t>(code.argIndexes.size()));
  for (const auto &idx : code.argIndexes) {
    WriteVarintS64(out, idx);
  }

  // Arg types - use varint for size and values
  WriteVarintU32(out, static_cast<uint32_t>(code.argTypes.size()));
  for (const auto &type : code.argTypes) {
    WriteVarintU32(out, static_cast<uint32_t>(type));
  }

  // Arg class-type annotations - user-class parameter types (strings)
  WriteVarintU32(out, static_cast<uint32_t>(code.argClassTypes.size()));
  for (const auto &name : code.argClassTypes) {
    WriteString(out, name);
  }

  // Full parameter annotations - parameterized element types for the runtime
  // element-level check (list[int], dict[str, int], list[list[str]]).
  WriteVarintU32(out, static_cast<uint32_t>(code.argAnnotations.size()));
  for (const auto &ann : code.argAnnotations) {
    SerializeTypeAnnotation(out, ann);
  }

  // Var types - use varint for size and values
  WriteVarintU32(out, static_cast<uint32_t>(code.varTypes.size()));
  for (const auto &type : code.varTypes) {
    WriteVarintU32(out, static_cast<uint32_t>(type));
  }

  // Arg defaults - use varint for size
  WriteVarintU32(out, static_cast<uint32_t>(code.argDefaults.size()));
  for (const auto &cons : code.argDefaults) {
    SerializeConstant(out, cons, stringPool, stringIndex);
  }

  // Base class names - use varint for size and refs
  WriteVarintU32(out, static_cast<uint32_t>(code.baseClassNames.size()));
  for (const auto &base : code.baseClassNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, base));
  }

  // Return type (string ref) - use varint
  WriteVarintU32(out, GetStringIndex(stringIndex, code.returnType));

  // Generator marker: `yield expr` present in the body
  WriteVarintU32(out, code.isGenerator ? 1u : 0u);

  // Parent class code index - use varint
  WriteVarintU32(out, static_cast<uint32_t>(code.parentClassCodeIndex));

  // Method table hash map - use varint
  SerializeHashMapSize(out, code.methodTable, stringPool, stringIndex);

  // Free variable names - use varint for size and refs
  WriteVarintU32(out, static_cast<uint32_t>(code.freeVarNames.size()));
  for (const auto &freeVar : code.freeVarNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, freeVar));
  }

  // Capture sources, parallel to the free variable names: one varint per
  // entry, packed as (slot-or-upvalue index * 4 | source kind). The kinds
  // are the compiler's CaptureSourceKind values (0 = enclosing local slot,
  // 1 = enclosing upvalue index, 2 = runtime name lookup, 3 = the executing
  // frame's running closure).
  WriteVarintU32(out, static_cast<uint32_t>(code.freeVarSources.size()));
  for (const auto &src : code.freeVarSources) {
    WriteVarintU32(out, src.index * 4 + static_cast<uint32_t>(src.kind));
  }

  // Symbol private flags - use varint for size and bit-packed values
  WriteVarintU32(out, static_cast<uint32_t>(code.symbolPrivate.size()));
  for (const auto &priv : code.symbolPrivate) {
    WriteVarintU32(out, priv ? 1u : 0u);
  }

  // Symbol const flags - use varint for size and bit-packed values
  WriteVarintU32(out, static_cast<uint32_t>(code.symbolConst.size()));
  for (const auto &isConst : code.symbolConst) {
    WriteVarintU32(out, isConst ? 1u : 0u);
  }

  // Block-scoped slot indexes (module codes): ordered set, serialized in
  // sorted order for deterministic cache bytes.
  WriteVarintU32(out, static_cast<uint32_t>(code.blockScopedSyms.size()));
  for (const auto &symIdx : code.blockScopedSyms) {
    WriteVarintS64(out, symIdx);
  }

  // Private method names - use varint for size and refs
  WriteVarintU32(out, static_cast<uint32_t>(code.privateMethods.size()));
  for (const auto &privMethod : code.privateMethods) {
    WriteVarintU32(out, GetStringIndex(stringIndex, privMethod));
  }

  // Class member name sets. Cross-module inheritance reads the parent's
  // classMethodNames to skip methods when importing attribute names; without
  // serialization, a parent loaded from cache would expose its methods as
  // attributes and break subclass compilation.
  WriteVarintU32(out, static_cast<uint32_t>(code.classMethodNames.size()));
  for (const auto &mn : code.classMethodNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, mn));
  }
  WriteVarintU32(out, static_cast<uint32_t>(code.classAttrNames.size()));
  for (const auto &an : code.classAttrNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, an));
  }
  WriteVarintU32(out, static_cast<uint32_t>(code.classWeakAttrNames.size()));
  for (const auto &wn : code.classWeakAttrNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, wn));
  }
  // Property accessor name halves: the VM rebuilds the dispatch mirrors
  // from these at symbol-intern time (same discipline as the weak set).
  WriteVarintU32(out, static_cast<uint32_t>(code.classGetterNames.size()));
  for (const auto &gn : code.classGetterNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, gn));
  }
  WriteVarintU32(out, static_cast<uint32_t>(code.classSetterNames.size()));
  for (const auto &sn : code.classSetterNames) {
    WriteVarintU32(out, GetStringIndex(stringIndex, sn));
  }
}

void BytecodeCache::SerializeConstant(std::ostream &out, const Constant &cons,
                                      const std::vector<std::string> &stringPool,
                                      const std::unordered_map<std::string, uint32_t> &stringIndex) {
  // Use varint for type (small enum value)
  WriteVarintU32(out, static_cast<uint32_t>(cons.type));

  switch (cons.type) {
    case ConstType_int:
      // Use varint for int (zigzag for negative numbers)
      WriteVarintS64(out, cons.value.int_);
      break;
    case ConstType_float:
      // Float must stay as fixed 8 bytes (binary representation)
      union {
        double f;
        int64_t i;
      } floatConv;
      floatConv.f = cons.value.float_;
      WriteVarintS64(out, floatConv.i);  // Still use varint for int64 representation
      break;
    case ConstType_bool:
      // Use varint for bool (0 or 1, 1 byte)
      WriteVarintU32(out, static_cast<uint32_t>(cons.value.bool_));
      break;
    case ConstType_str:
    case ConstType_fstr:
      if (cons.value.str != nullptr) {
        // Length-aware: embedded NULs (\xNN escapes) must survive the
        // round-trip; ConstantString falls back to strlen for
        // legacy strLen==0 constants (no NUL possible there).
        WriteVarintU32(out, GetStringIndex(stringIndex, ConstantString(cons)));
      } else {
        WriteVarintU32(out, 0);  // Null string
      }
      break;
    case ConstType_bytes: {
      // Bytes constants may contain embedded NULs; serialize the raw bytes
      // directly (length-prefixed) instead of via the shared string pool.
      if (cons.value.str != nullptr) {
        WriteVarintU32(out, static_cast<uint32_t>(cons.strLen));
        out.write(cons.value.str, static_cast<std::streamsize>(cons.strLen));
      } else {
        WriteVarintU32(out, 0);
      }
      break;
    }
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict: {
      // Container-literal defaults: kind-tagged nested constant tree (dict
      // items are flattened key/value pairs - even count, enforced by the
      // consumer).
      if (cons.agg == nullptr) {
        WriteVarintU32(out, 0);
        break;
      }
      WriteVarintU32(out, static_cast<uint32_t>(cons.agg->items.size()));
      for (const auto &item : cons.agg->items) {
        SerializeConstant(out, item, stringPool, stringIndex);
      }
      break;
    }
    default:
      // End/sentinel or other types - write placeholder
      WriteVarintS64(out, 0);  // Placeholder
      break;
  }
}

void BytecodeCache::SerializeInstCall(std::ostream &out, const InstCall &inst) {
  WriteVarintU32(out, static_cast<uint32_t>(inst.inst));
  WriteVarintS64(out, inst.offset);
  WriteVarintS64(out, inst.lineno);
  WriteVarintS64(out, inst.colStart);
  WriteVarintS64(out, inst.colLen);
}

void BytecodeCache::SerializeHashMap(std::ostream &out, const std::unordered_map<std::string, ssize_t> &map,
                                     const std::vector<std::string> &stringPool,
                                     const std::unordered_map<std::string, uint32_t> &stringIndex) {
  WriteVarintU32(out, static_cast<uint32_t>(map.size()));
  for (const auto &kv : map) {
    WriteVarintU32(out, GetStringIndex(stringIndex, kv.first));
    WriteVarintS64(out, kv.second);
  }
}

void BytecodeCache::SerializeHashMapSize(std::ostream &out, const std::unordered_map<std::string, size_t> &map,
                                         const std::vector<std::string> &stringPool,
                                         const std::unordered_map<std::string, uint32_t> &stringIndex) {
  WriteVarintU32(out, static_cast<uint32_t>(map.size()));
  for (const auto &kv : map) {
    WriteVarintU32(out, GetStringIndex(stringIndex, kv.first));
    WriteVarintU32(out, static_cast<uint32_t>(kv.second));
  }
}

Code BytecodeCache::DeserializeCode(std::istream &in, std::deque<std::string> &stringPool) {
  Code code;

  // Corrupt-file guards: every count is bounded by the remaining bytes and
  // every pool reference is bounds-checked, so garbage input fails fast
  // instead of resizing huge vectors or reading out of bounds.
  auto boundedCount = [&](uint32_t n) {
    if (n > RemainingBytes(in)) {
      throw CacheCorruptionError{};
    }
    return n;
  };
  auto poolString = [&](uint32_t ref) -> const std::string & {
    if (ref >= stringPool.size()) {
      throw CacheCorruptionError{};
    }
    return stringPool[ref];
  };

  // Type - use varint
  code.type = static_cast<CodeType>(ReadVarintU32(in));

  // Name - use varint
  uint32_t nameRef = ReadVarintU32(in);
  code.name = poolString(nameRef);

  // Source file - use varint
  uint32_t sourceRef = ReadVarintU32(in);
  code.sourceFile = poolString(sourceRef);

  // Symbols - use varint
  uint32_t symCount = boundedCount(ReadVarintU32(in));
  code.symbols.resize(symCount);
  for (uint32_t i = 0; i < symCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.symbols[i] = poolString(ref);
  }

  // SymbolIndex hash map - use varint
  code.symbolIndex = DeserializeHashMapSSize(in, stringPool);

  // Constants - use varint for size
  uint32_t consCount = boundedCount(ReadVarintU32(in));
  code.constants.resize(consCount);
  for (uint32_t i = 0; i < consCount; ++i) {
    code.constants[i] = DeserializeConstant(in, stringPool);
  }

  // Instructions - use varint for size (high bit = 1 indicates column info present)
  uint32_t instCountFlags = ReadVarintU32(in);
  bool hasColumnInfo = (instCountFlags & 0x80000000u) != 0;
  uint32_t instCount = boundedCount(instCountFlags & 0x7FFFFFFFu);
  code.insts.resize(instCount);
  for (uint32_t i = 0; i < instCount; ++i) {
    code.insts[i] = DeserializeInstCall(in, hasColumnInfo);
  }

  // Arg names - use varint
  uint32_t argCount = boundedCount(ReadVarintU32(in));
  code.argNames.resize(argCount);
  for (uint32_t i = 0; i < argCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.argNames[i] = poolString(ref);
  }

  // Arg indexes - use varint
  uint32_t idxCount = boundedCount(ReadVarintU32(in));
  code.argIndexes.resize(idxCount);
  for (uint32_t i = 0; i < idxCount; ++i) {
    code.argIndexes[i] = ReadVarintS64(in);
  }

  // Arg types - use varint
  uint32_t typeCount = boundedCount(ReadVarintU32(in));
  code.argTypes.resize(typeCount);
  for (uint32_t i = 0; i < typeCount; ++i) {
    code.argTypes[i] = static_cast<ConstType>(ReadVarintU32(in));
  }

  // Arg class-type annotations - user-class parameter types (strings)
  uint32_t argClassTypeCount = boundedCount(ReadVarintU32(in));
  code.argClassTypes.resize(argClassTypeCount);
  for (uint32_t i = 0; i < argClassTypeCount; ++i) {
    code.argClassTypes[i] = ReadString(in);
  }

  // Full parameter annotations - parameterized element types
  uint32_t argAnnotationCount = boundedCount(ReadVarintU32(in));
  code.argAnnotations.resize(argAnnotationCount);
  for (uint32_t i = 0; i < argAnnotationCount; ++i) {
    code.argAnnotations[i] = DeserializeTypeAnnotation(in);
  }

  // Var types - use varint
  uint32_t vtCount = boundedCount(ReadVarintU32(in));
  code.varTypes.resize(vtCount);
  for (uint32_t i = 0; i < vtCount; ++i) {
    code.varTypes[i] = static_cast<ConstType>(ReadVarintU32(in));
  }

  // Arg defaults - use varint for size
  uint32_t defaultCount = boundedCount(ReadVarintU32(in));
  code.argDefaults.resize(defaultCount);
  for (uint32_t i = 0; i < defaultCount; ++i) {
    code.argDefaults[i] = DeserializeConstant(in, stringPool);
  }

  // Base class names - use varint
  uint32_t baseCount = boundedCount(ReadVarintU32(in));
  code.baseClassNames.resize(baseCount);
  for (uint32_t i = 0; i < baseCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.baseClassNames[i] = poolString(ref);
  }

  // Return type - use varint
  uint32_t returnRef = ReadVarintU32(in);
  code.returnType = poolString(returnRef);

  // Generator marker: `yield expr` present in the body
  code.isGenerator = ReadVarintU32(in) != 0;

  // Parent class code index - use varint
  code.parentClassCodeIndex = ReadVarintU32(in);

  // Method table - use varint
  code.methodTable = DeserializeHashMapSize(in, stringPool);

  // Free variable names - use varint
  uint32_t freeVarCount = boundedCount(ReadVarintU32(in));
  code.freeVarNames.resize(freeVarCount);
  for (uint32_t i = 0; i < freeVarCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.freeVarNames[i] = poolString(ref);
  }

  // Capture sources (see SerializeCode for the packing).
  uint32_t freeVarSourceCount = boundedCount(ReadVarintU32(in));
  code.freeVarSources.resize(freeVarSourceCount);
  for (uint32_t i = 0; i < freeVarSourceCount; ++i) {
    uint32_t packed = ReadVarintU32(in);
    code.freeVarSources[i].kind = static_cast<compiler::CaptureSourceKind>(packed & 3u);
    code.freeVarSources[i].index = packed >> 2;
  }

  // Symbol private flags - use varint
  uint32_t privCount = boundedCount(ReadVarintU32(in));
  code.symbolPrivate.resize(privCount);
  for (uint32_t i = 0; i < privCount; ++i) {
    code.symbolPrivate[i] = ReadVarintU32(in) != 0;
  }

  // Symbol const flags - use varint
  uint32_t constCount = boundedCount(ReadVarintU32(in));
  code.symbolConst.resize(constCount);
  for (uint32_t i = 0; i < constCount; ++i) {
    code.symbolConst[i] = ReadVarintU32(in) != 0;
  }

  // Block-scoped slot indexes (module codes)
  uint32_t blockScopedCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < blockScopedCount; ++i) {
    code.blockScopedSyms.insert(static_cast<ssize_t>(ReadVarintS64(in)));
  }

  // Private method names - use varint
  uint32_t privMethodCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < privMethodCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.privateMethods.insert(poolString(ref));
  }

  // Class member name sets (see SerializeCode for why these are needed).
  uint32_t classMethodNameCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < classMethodNameCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.classMethodNames.insert(poolString(ref));
  }
  uint32_t classAttrNameCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < classAttrNameCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.classAttrNames.insert(poolString(ref));
  }
  uint32_t classWeakAttrNameCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < classWeakAttrNameCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.classWeakAttrNames.insert(poolString(ref));
  }
  uint32_t classGetterNameCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < classGetterNameCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.classGetterNames.insert(poolString(ref));
  }
  uint32_t classSetterNameCount = boundedCount(ReadVarintU32(in));
  for (uint32_t i = 0; i < classSetterNameCount; ++i) {
    uint32_t ref = ReadVarintU32(in);
    code.classSetterNames.insert(poolString(ref));
  }

  return code;
}

Constant BytecodeCache::DeserializeConstant(std::istream &in, std::deque<std::string> &stringPool) {
  Constant cons;
  cons.type = static_cast<ConstType>(ReadVarintU32(in));

  switch (cons.type) {
    case ConstType_int:
      // Keep the full 64-bit value. An earlier static_cast<int> here
      // truncated int64 constants to sign-extended int32 on every cache-hit
      // run (e.g. 4000000000 -> -294967296); the zigzag varint round-trip
      // itself is lossless for all int64 values.
      cons.value.int_ = ReadVarintS64(in);
      break;
    case ConstType_float:
      // Restore float from int64 representation
      union {
        double f;
        int64_t i;
      } floatConv;
      floatConv.i = ReadVarintS64(in);
      cons.value.float_ = floatConv.f;
      break;
    case ConstType_bool:
      cons.value.bool_ = static_cast<bool>(ReadVarintU32(in));
      break;
    case ConstType_str:
    case ConstType_fstr: {
      uint32_t ref = ReadVarintU32(in);
      if (ref < stringPool.size()) {
        cons.value.str = stringPool[ref].c_str();
        cons.strLen = stringPool[ref].size();  // embedded NULs survive
      } else {
        cons.value.str = nullptr;
      }
      break;
    }
    case ConstType_bytes: {
      uint32_t len = ReadVarintU32(in);
      std::string raw;
      raw.resize(len);
      if (len > 0) {
        in.read(raw.data(), static_cast<std::streamsize>(len));
      }
      // Append to the temp string pool so the pointer stays valid until
      // StabilizeModuleCodes copies it into the Code's own pool (which
      // preserves embedded NULs via strLen).
      stringPool.push_back(std::move(raw));
      cons.value.str = stringPool.back().c_str();
      cons.strLen = len;
      break;
    }
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict: {
      // Always materialize the aggregate (even for an empty literal): the
      // has-default predicate keys on the aggregate's presence, so an empty
      // `{}`/`[]`/`{...}` default must deserialize into a non-null tree.
      auto agg = std::make_shared<ConstantAggregate>();
      agg->kind = cons.type;
      uint32_t itemCount = ReadVarintU32(in);
      agg->items.reserve(itemCount);
      for (uint32_t i = 0; i < itemCount; ++i) {
        agg->items.emplace_back(DeserializeConstant(in, stringPool));
      }
      cons.agg = std::move(agg);
      break;
    }
    default:
      // End/sentinel or other types - read placeholder
      cons.value.addr = nullptr;
      ReadVarintS64(in);  // Read and discard placeholder
      break;
  }

  return cons;
}

InstCall BytecodeCache::DeserializeInstCall(std::istream &in, bool hasColumnInfo) {
  InstCall inst;
  inst.inst = static_cast<Inst>(ReadVarintU32(in));
  inst.offset = ReadVarintS64(in);
  inst.lineno = ReadVarintS64(in);
  if (hasColumnInfo) {
    inst.colStart = static_cast<int>(ReadVarintS64(in));
    inst.colLen = static_cast<int>(ReadVarintS64(in));
  }
  return inst;
}

std::unordered_map<std::string, ssize_t> BytecodeCache::DeserializeHashMapSSize(
  std::istream &in, const std::deque<std::string> &stringPool) {
  std::unordered_map<std::string, ssize_t> map;
  uint32_t size = ReadVarintU32(in);
  if (size > RemainingBytes(in)) {
    throw CacheCorruptionError{};
  }
  for (uint32_t i = 0; i < size; ++i) {
    uint32_t ref = ReadVarintU32(in);
    ssize_t value = ReadVarintS64(in);
    if (ref >= stringPool.size()) {
      throw CacheCorruptionError{};
    }
    map[stringPool[ref]] = value;
  }
  return map;
}

std::unordered_map<std::string, size_t> BytecodeCache::DeserializeHashMapSize(
  std::istream &in, const std::deque<std::string> &stringPool) {
  std::unordered_map<std::string, size_t> map;
  uint32_t size = ReadVarintU32(in);
  if (size > RemainingBytes(in)) {
    throw CacheCorruptionError{};
  }
  for (uint32_t i = 0; i < size; ++i) {
    uint32_t ref = ReadVarintU32(in);
    size_t value = ReadVarintU32(in);
    if (ref >= stringPool.size()) {
      throw CacheCorruptionError{};
    }
    map[stringPool[ref]] = value;
  }
  return map;
}

}  // namespace compiler
}  // namespace lang
