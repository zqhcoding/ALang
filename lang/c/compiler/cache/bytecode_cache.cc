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
#include "compiler/compiler.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "common/logger.h"

namespace lang {
namespace compiler {

BytecodeCache::BytecodeCache() {}

BytecodeCache::~BytecodeCache() {}

std::string BytecodeCache::GetCachePath(const std::string &moduleName, const std::string &sourceFile) {
  // Cache directory: .alc/ in current working directory
  // Structure: .alc/<relative_path>/<module_name>.alc

  // Get current working directory
  std::string cwd;
  char cwdBuf[PATH_MAX];
  if (getcwd(cwdBuf, sizeof(cwdBuf)) != nullptr) {
    cwd = cwdBuf;
  } else {
    cwd = ".";
  }

  // Compute relative path from cwd to sourceFile's directory
  std::string sourceDir = sourceFile;
  size_t lastSlash = sourceDir.find_last_of('/');
  if (lastSlash != std::string::npos) {
    sourceDir = sourceDir.substr(0, lastSlash);
  } else {
    sourceDir = ".";
  }

  // Get relative path from cwd to sourceDir
  std::string relativeDir;
  if (sourceDir.find(cwd) == 0 && sourceDir.length() > cwd.length()) {
    relativeDir = sourceDir.substr(cwd.length() + 1);  // Skip cwd + '/'
  } else if (sourceDir == cwd) {
    relativeDir = "";
  } else {
    // sourceDir is already relative, use it directly
    relativeDir = sourceDir;
    if (relativeDir == ".") {
      relativeDir = "";
    }
  }

  // Module basename (last segment after /)
  std::string moduleBasename = moduleName;
  size_t moduleSlash = moduleName.find_last_of('/');
  if (moduleSlash != std::string::npos) {
    moduleBasename = moduleName.substr(moduleSlash + 1);
  }

  // Build cache path: .alc/<relativeDir>/<moduleBasename>.alc
  std::string cacheDir = cwd + "/.alc";
  std::string cachePath;
  if (relativeDir.empty()) {
    cachePath = cacheDir + "/" + moduleBasename + ".alc";
  } else {
    cachePath = cacheDir + "/" + relativeDir + "/" + moduleBasename + ".alc";
  }

  // Create cache directory structure
  mkdir(cacheDir.c_str(), 0755);
  if (!relativeDir.empty()) {
    // Create subdirectories recursively
    std::string fullPath = cacheDir;
    std::istringstream iss(relativeDir);
    std::string token;
    while (std::getline(iss, token, '/')) {
      if (!token.empty()) {
        fullPath += "/" + token;
        mkdir(fullPath.c_str(), 0755);
      }
    }
  }

  return cachePath;
}

bool BytecodeCache::IsValid(const std::string &cachePath, const std::string &sourceFile) {
  // Check cache file exists
  struct stat cacheStat {};
  if (stat(cachePath.c_str(), &cacheStat) != 0) {
    return false;
  }

  // Check source file exists
  struct stat sourceStat {};
  if (stat(sourceFile.c_str(), &sourceStat) != 0) {
    return false;
  }

  // Read cached header
  std::ifstream in(cachePath, std::ios::binary);
  if (!in) {
    return false;
  }

  uint32_t magic = ReadU32(in);
  if (magic != kCacheMagic) {
    return false;
  }

  uint32_t version = ReadU32(in);
  if (version != kCacheVersion) {
    return false;
  }

  CachedHeader header;
  header.moduleName = ReadString(in);
  header.sourcePath = ReadString(in);
  header.timestamp = ReadU64(in);
  header.fileSize = ReadU32(in);
  in.read(reinterpret_cast<char *>(header.contentHash.data()), kHashSize);

  in.close();

  // Compare timestamps (source newer than cache)
  if (sourceStat.st_mtime > static_cast<time_t>(header.timestamp)) {
    return false;
  }

  // Compare file size
  if (static_cast<uint32_t>(sourceStat.st_size) != header.fileSize) {
    return false;
  }

  // Compare content hash (most reliable)
  auto currentHash = ComputeHash(sourceFile);
  if (currentHash != header.contentHash) {
    return false;
  }

  return true;
}

bool BytecodeCache::Save(const std::string &cachePath, const std::vector<Code> &codes, const std::string &moduleName,
                         const std::string &sourceFile) {
  std::ofstream out(cachePath, std::ios::binary);
  if (!out) {
    LOG_ERROR << "Failed to open cache file for writing: " << cachePath;
    return false;
  }

  // Get source file metadata
  struct stat sourceStat {};
  if (stat(sourceFile.c_str(), &sourceStat) != 0) {
    LOG_ERROR << "Failed to stat source file: " << sourceFile;
    return false;
  }

  auto contentHash = ComputeHash(sourceFile);

  // Write header
  WriteU32(out, kCacheMagic);
  WriteU32(out, kCacheVersion);
  WriteString(out, moduleName);
  WriteString(out, sourceFile);
  WriteU64(out, static_cast<uint64_t>(sourceStat.st_mtime));
  WriteU32(out, static_cast<uint32_t>(sourceStat.st_size));
  out.write(reinterpret_cast<const char *>(contentHash.data()), kHashSize);

  // Build string pool
  auto stringPool = BuildStringPool(codes);

  // Write string pool
  WriteU32(out, static_cast<uint32_t>(stringPool.size()));
  for (const auto &s : stringPool) {
    WriteString(out, s);
  }

  // Write codes
  WriteU32(out, static_cast<uint32_t>(codes.size()));
  for (const auto &code : codes) {
    SerializeCode(out, code, stringPool);
  }

  out.close();
  LOG_OUT << "Saved bytecode cache: " << cachePath << " (" << codes.size() << " codes, " << stringPool.size()
          << " strings)";
  return true;
}

bool BytecodeCache::Load(const std::string &cachePath, std::vector<Code> &codes, CachedHeader &header) {
  std::ifstream in(cachePath, std::ios::binary);
  if (!in) {
    LOG_ERROR << "Failed to open cache file for reading: " << cachePath;
    return false;
  }

  // Read header
  uint32_t magic = ReadU32(in);
  if (magic != kCacheMagic) {
    LOG_ERROR << "Invalid cache magic number";
    return false;
  }

  uint32_t version = ReadU32(in);
  if (version != kCacheVersion) {
    LOG_ERROR << "Cache version mismatch: expected " << kCacheVersion << ", got " << version;
    return false;
  }

  header.moduleName = ReadString(in);
  header.sourcePath = ReadString(in);
  header.timestamp = ReadU64(in);
  header.fileSize = ReadU32(in);
  in.read(reinterpret_cast<char *>(header.contentHash.data()), kHashSize);

  // Read string pool
  uint32_t poolSize = ReadU32(in);
  std::vector<std::string> stringPool(poolSize);
  for (uint32_t i = 0; i < poolSize; ++i) {
    stringPool[i] = ReadString(in);
  }

  // Stable pool for string pointers (lifetime management)
  std::set<std::string> stablePool;

  // Read codes
  uint32_t codeCount = ReadU32(in);
  codes.resize(codeCount);
  for (uint32_t i = 0; i < codeCount; ++i) {
    codes[i] = DeserializeCode(in, stringPool, stablePool);
  }

  in.close();
  LOG_OUT << "Loaded bytecode cache: " << cachePath << " (" << codes.size() << " codes)";
  return true;
}

void BytecodeCache::ClearCache(const std::string &cacheDir) {
  // Remove all .alc files in directory
  std::string cmd = "rm -f " + cacheDir + "/*.alc 2>/dev/null";
  system(cmd.c_str());
}

// Binary I/O helpers (little-endian)

void BytecodeCache::WriteU32(std::ostream &out, uint32_t v) { out.write(reinterpret_cast<const char *>(&v), 4); }

void BytecodeCache::WriteU64(std::ostream &out, uint64_t v) { out.write(reinterpret_cast<const char *>(&v), 8); }

void BytecodeCache::WriteS64(std::ostream &out, ssize_t v) { out.write(reinterpret_cast<const char *>(&v), 8); }

void BytecodeCache::WriteString(std::ostream &out, const std::string &s) {
  WriteU32(out, static_cast<uint32_t>(s.size()));
  out.write(s.data(), s.size());
}

void BytecodeCache::WriteStringRef(std::ostream &out, uint32_t ref) { WriteU32(out, ref); }

uint32_t BytecodeCache::ReadU32(std::istream &in) {
  uint32_t v;
  in.read(reinterpret_cast<char *>(&v), 4);
  return v;
}

uint64_t BytecodeCache::ReadU64(std::istream &in) {
  uint64_t v;
  in.read(reinterpret_cast<char *>(&v), 8);
  return v;
}

ssize_t BytecodeCache::ReadS64(std::istream &in) {
  ssize_t v;
  in.read(reinterpret_cast<char *>(&v), 8);
  return v;
}

std::string BytecodeCache::ReadString(std::istream &in) {
  uint32_t len = ReadU32(in);
  std::string s(len, '\0');
  in.read(&s[0], len);
  return s;
}

uint32_t BytecodeCache::ReadStringRef(std::istream &in) { return ReadU32(in); }

std::array<uint8_t, kHashSize> BytecodeCache::ComputeHash(const std::string &filepath) {
  std::array<uint8_t, kHashSize> hash{};

  // Read file content
  std::ifstream in(filepath, std::ios::binary);
  if (!in) {
    return hash;
  }

  std::vector<uint8_t> content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();

  // Simple XOR-based hash for content validation
  // Not cryptographically secure, but good enough for cache invalidation
  for (size_t i = 0; i < content.size(); ++i) {
    hash[i % kHashSize] ^= content[i];
  }

  // Add size-based mixing
  uint64_t size = content.size();
  for (size_t i = 0; i < kHashSize; ++i) {
    hash[i] ^= static_cast<uint8_t>(size >> (i * 8));
  }

  return hash;
}

std::vector<std::string> BytecodeCache::BuildStringPool(const std::vector<Code> &codes) {
  std::vector<std::string> pool;
  std::unordered_map<std::string, size_t> seen;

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

    // Symbols
    for (const auto &sym : code.symbols) {
      if (seen.find(sym) == seen.end()) {
        pool.push_back(sym);
        seen[sym] = pool.size() - 1;
      }
    }

    // Constants (string constants)
    for (const auto &cons : code.constants) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          std::string str(cons.value.str);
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

    // Arg defaults (string constants)
    for (const auto &cons : code.argDefaults) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          std::string str(cons.value.str);
          if (seen.find(str) == seen.end()) {
            pool.push_back(str);
            seen[str] = pool.size() - 1;
          }
        }
      }
    }
  }

  return pool;
}

uint32_t BytecodeCache::GetStringIndex(const std::vector<std::string> &pool, const std::string &s) {
  // Empty string is always index 0 (add empty string to pool first)
  if (s.empty()) {
    return 0;
  }
  for (uint32_t i = 0; i < pool.size(); ++i) {
    if (pool[i] == s) {
      return i;
    }
  }
  LOG_ERROR << "String not found in pool: " << s;
  return 0;  // Should never happen
}

void BytecodeCache::SerializeCode(std::ostream &out, const Code &code, const std::vector<std::string> &stringPool) {
  // Type (enum as uint32)
  WriteU32(out, static_cast<uint32_t>(code.type));

  // Name (string ref)
  WriteStringRef(out, GetStringIndex(stringPool, code.name));

  // Symbols
  WriteU32(out, static_cast<uint32_t>(code.symbols.size()));
  for (const auto &sym : code.symbols) {
    WriteStringRef(out, GetStringIndex(stringPool, sym));
  }

  // SymbolIndex hash map (as vector of pairs)
  SerializeHashMap(out, code.symbolIndex, stringPool);

  // Constants
  WriteU32(out, static_cast<uint32_t>(code.constants.size()));
  for (const auto &cons : code.constants) {
    SerializeConstant(out, cons, stringPool);
  }

  // Instructions
  WriteU32(out, static_cast<uint32_t>(code.insts.size()));
  for (const auto &inst : code.insts) {
    SerializeInstCall(out, inst);
  }

  // Arg names
  WriteU32(out, static_cast<uint32_t>(code.argNames.size()));
  for (const auto &arg : code.argNames) {
    WriteStringRef(out, GetStringIndex(stringPool, arg));
  }

  // Arg indexes
  WriteU32(out, static_cast<uint32_t>(code.argIndexes.size()));
  for (const auto &idx : code.argIndexes) {
    WriteS64(out, idx);
  }

  // Arg types
  WriteU32(out, static_cast<uint32_t>(code.argTypes.size()));
  for (const auto &type : code.argTypes) {
    WriteU32(out, static_cast<uint32_t>(type));
  }

  // Arg defaults
  WriteU32(out, static_cast<uint32_t>(code.argDefaults.size()));
  for (const auto &cons : code.argDefaults) {
    SerializeConstant(out, cons, stringPool);
  }

  // Base class names
  WriteU32(out, static_cast<uint32_t>(code.baseClassNames.size()));
  for (const auto &base : code.baseClassNames) {
    WriteStringRef(out, GetStringIndex(stringPool, base));
  }

  // Return type (string ref)
  WriteStringRef(out, GetStringIndex(stringPool, code.returnType));

  // Parent class code index
  WriteU32(out, static_cast<uint32_t>(code.parentClassCodeIndex));

  // Method table hash map
  SerializeHashMapSize(out, code.methodTable, stringPool);
}

void BytecodeCache::SerializeConstant(std::ostream &out, const Constant &cons,
                                      const std::vector<std::string> &stringPool) {
  WriteU32(out, static_cast<uint32_t>(cons.type));

  switch (cons.type) {
    case ConstType_int:
      WriteS64(out, cons.value.int_);
      break;
    case ConstType_float:
      // Store float as int64 representation (for binary compatibility)
      union {
        double f;
        int64_t i;
      } floatConv;
      floatConv.f = cons.value.float_;
      WriteS64(out, floatConv.i);
      break;
    case ConstType_bool:
      WriteU32(out, static_cast<uint32_t>(cons.value.bool_));
      break;
    case ConstType_str:
    case ConstType_fstr:
      if (cons.value.str != nullptr) {
        WriteStringRef(out, GetStringIndex(stringPool, std::string(cons.value.str)));
      } else {
        WriteStringRef(out, 0);  // Null string
      }
      break;
    default:
      WriteU32(out, 0);  // Placeholder
      break;
  }
}

void BytecodeCache::SerializeInstCall(std::ostream &out, const InstCall &inst) {
  WriteU32(out, static_cast<uint32_t>(inst.inst));
  WriteS64(out, inst.offset);
  WriteS64(out, inst.lineno);
}

void BytecodeCache::SerializeHashMap(std::ostream &out, const std::unordered_map<std::string, ssize_t> &map,
                                     const std::vector<std::string> &stringPool) {
  WriteU32(out, static_cast<uint32_t>(map.size()));
  for (const auto &kv : map) {
    WriteStringRef(out, GetStringIndex(stringPool, kv.first));
    WriteS64(out, kv.second);
  }
}

void BytecodeCache::SerializeHashMapSize(std::ostream &out, const std::unordered_map<std::string, size_t> &map,
                                         const std::vector<std::string> &stringPool) {
  WriteU32(out, static_cast<uint32_t>(map.size()));
  for (const auto &kv : map) {
    WriteStringRef(out, GetStringIndex(stringPool, kv.first));
    WriteU32(out, static_cast<uint32_t>(kv.second));
  }
}

Code BytecodeCache::DeserializeCode(std::istream &in, const std::vector<std::string> &stringPool,
                                    std::set<std::string> &stablePool) {
  Code code;

  // Type
  code.type = static_cast<CodeType>(ReadU32(in));

  // Name
  uint32_t nameRef = ReadStringRef(in);
  code.name = stringPool[nameRef];

  // Symbols
  uint32_t symCount = ReadU32(in);
  code.symbols.resize(symCount);
  for (uint32_t i = 0; i < symCount; ++i) {
    uint32_t ref = ReadStringRef(in);
    code.symbols[i] = stringPool[ref];
  }

  // SymbolIndex hash map
  code.symbolIndex = DeserializeHashMapSSize(in, stringPool);

  // Constants
  uint32_t consCount = ReadU32(in);
  code.constants.resize(consCount);
  for (uint32_t i = 0; i < consCount; ++i) {
    code.constants[i] = DeserializeConstant(in, stringPool, stablePool);
  }

  // Instructions
  uint32_t instCount = ReadU32(in);
  code.insts.resize(instCount);
  for (uint32_t i = 0; i < instCount; ++i) {
    code.insts[i] = DeserializeInstCall(in);
  }

  // Arg names
  uint32_t argCount = ReadU32(in);
  code.argNames.resize(argCount);
  for (uint32_t i = 0; i < argCount; ++i) {
    uint32_t ref = ReadStringRef(in);
    code.argNames[i] = stringPool[ref];
  }

  // Arg indexes
  uint32_t idxCount = ReadU32(in);
  code.argIndexes.resize(idxCount);
  for (uint32_t i = 0; i < idxCount; ++i) {
    code.argIndexes[i] = ReadS64(in);
  }

  // Arg types
  uint32_t typeCount = ReadU32(in);
  code.argTypes.resize(typeCount);
  for (uint32_t i = 0; i < typeCount; ++i) {
    code.argTypes[i] = static_cast<ConstType>(ReadU32(in));
  }

  // Arg defaults
  uint32_t defaultCount = ReadU32(in);
  code.argDefaults.resize(defaultCount);
  for (uint32_t i = 0; i < defaultCount; ++i) {
    code.argDefaults[i] = DeserializeConstant(in, stringPool, stablePool);
  }

  // Base class names
  uint32_t baseCount = ReadU32(in);
  code.baseClassNames.resize(baseCount);
  for (uint32_t i = 0; i < baseCount; ++i) {
    uint32_t ref = ReadStringRef(in);
    code.baseClassNames[i] = stringPool[ref];
  }

  // Return type
  uint32_t returnRef = ReadStringRef(in);
  code.returnType = stringPool[returnRef];

  // Parent class code index
  code.parentClassCodeIndex = ReadU32(in);

  // Method table
  code.methodTable = DeserializeHashMapSize(in, stringPool);

  return code;
}

Constant BytecodeCache::DeserializeConstant(std::istream &in, const std::vector<std::string> &stringPool,
                                            std::set<std::string> &stablePool) {
  Constant cons;
  cons.type = static_cast<ConstType>(ReadU32(in));

  switch (cons.type) {
    case ConstType_int:
      cons.value.int_ = static_cast<int>(ReadS64(in));
      break;
    case ConstType_float:
      // Restore float from int64 representation
      union {
        double f;
        int64_t i;
      } floatConv;
      floatConv.i = ReadS64(in);
      cons.value.float_ = floatConv.f;
      break;
    case ConstType_bool:
      cons.value.bool_ = static_cast<bool>(ReadU32(in));
      break;
    case ConstType_str:
    case ConstType_fstr: {
      uint32_t ref = ReadStringRef(in);
      if (ref < stringPool.size()) {
        std::string str = stringPool[ref];
        // Stabilize string pointer via set (lifetime management)
        const char *stable = stablePool.insert(str).first->c_str();
        cons.value.str = stable;
      } else {
        cons.value.str = nullptr;
      }
      break;
    }
    default:
      cons.value.addr = nullptr;
      break;
  }

  return cons;
}

InstCall BytecodeCache::DeserializeInstCall(std::istream &in) {
  InstCall inst;
  inst.inst = static_cast<Inst>(ReadU32(in));
  inst.offset = ReadS64(in);
  inst.lineno = ReadS64(in);
  return inst;
}

std::unordered_map<std::string, ssize_t> BytecodeCache::DeserializeHashMapSSize(
  std::istream &in, const std::vector<std::string> &stringPool) {
  std::unordered_map<std::string, ssize_t> map;
  uint32_t size = ReadU32(in);
  for (uint32_t i = 0; i < size; ++i) {
    uint32_t ref = ReadStringRef(in);
    ssize_t value = ReadS64(in);
    map[stringPool[ref]] = value;
  }
  return map;
}

std::unordered_map<std::string, size_t> BytecodeCache::DeserializeHashMapSize(
  std::istream &in, const std::vector<std::string> &stringPool) {
  std::unordered_map<std::string, size_t> map;
  uint32_t size = ReadU32(in);
  for (uint32_t i = 0; i < size; ++i) {
    uint32_t ref = ReadStringRef(in);
    size_t value = ReadU32(in);
    map[stringPool[ref]] = value;
  }
  return map;
}

}  // namespace compiler
}  // namespace lang