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

#include "cache/bundle_cache.h"

#include <fstream>
#include "common/logger.h"

namespace lang {
namespace compiler {

void BundleCache::WriteU32(std::ostream &out, uint32_t v) { out.write(reinterpret_cast<const char *>(&v), sizeof(v)); }

uint32_t BundleCache::ReadU32(std::istream &in) {
  uint32_t v;
  in.read(reinterpret_cast<char *>(&v), sizeof(v));
  return v;
}

void BundleCache::WriteString(std::ostream &out, const std::string &s) {
  uint32_t len = static_cast<uint32_t>(s.size());
  WriteU32(out, len);
  out.write(s.data(), len);
}

std::string BundleCache::ReadString(std::istream &in) {
  uint32_t len = ReadU32(in);
  std::string s(len, '\0');
  in.read(&s[0], len);
  return s;
}

bool BundleCache::SaveManifest(const std::string &manifestPath, const BundleManifest &manifest) {
  std::ofstream out(manifestPath, std::ios::binary);
  if (!out) {
    LOG_ERROR << "Failed to open manifest for writing: " << manifestPath;
    return false;
  }

  // Write header
  WriteU32(out, kBundleMagic);
  WriteU32(out, kBundleVersion);

  // Write main module name
  WriteString(out, manifest.mainModule);

  // Write module entries
  WriteU32(out, static_cast<uint32_t>(manifest.modules.size()));
  for (const auto &entry : manifest.modules) {
    WriteString(out, entry.moduleName);
    WriteString(out, entry.alcRelativePath);
    WriteU32(out, static_cast<uint32_t>(entry.dependencies.size()));
    for (const auto &dep : entry.dependencies) {
      WriteString(out, dep);
    }
  }

  out.close();
  LOG_OUT << "Saved bundle manifest: " << manifestPath << " (" << manifest.modules.size() << " modules)";
  return true;
}

bool BundleCache::LoadManifest(const std::string &manifestPath, BundleManifest &manifest) {
  std::ifstream in(manifestPath, std::ios::binary);
  if (!in) {
    LOG_ERROR << "Failed to open manifest for reading: " << manifestPath;
    return false;
  }

  // Read header
  uint32_t magic = ReadU32(in);
  if (magic != kBundleMagic) {
    LOG_ERROR << "Invalid bundle manifest magic number";
    return false;
  }

  uint32_t version = ReadU32(in);
  if (version != kBundleVersion) {
    LOG_ERROR << "Bundle manifest version mismatch: expected " << kBundleVersion << ", got " << version;
    return false;
  }

  // Read main module name
  manifest.mainModule = ReadString(in);

  // Read module entries
  uint32_t moduleCount = ReadU32(in);
  manifest.modules.resize(moduleCount);
  for (uint32_t i = 0; i < moduleCount; ++i) {
    manifest.modules[i].moduleName = ReadString(in);
    manifest.modules[i].alcRelativePath = ReadString(in);
    uint32_t depCount = ReadU32(in);
    manifest.modules[i].dependencies.resize(depCount);
    for (uint32_t j = 0; j < depCount; ++j) {
      manifest.modules[i].dependencies[j] = ReadString(in);
    }
  }

  in.close();
  LOG_OUT << "Loaded bundle manifest: " << manifestPath << " (" << moduleCount << " modules)";
  return true;
}

}  // namespace compiler
}  // namespace lang