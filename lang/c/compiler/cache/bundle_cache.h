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

#ifndef __CACHE_BUNDLE_CACHE_H__
#define __CACHE_BUNDLE_CACHE_H__

#include <cstdint>
#include <string>
#include <vector>

namespace lang {
namespace compiler {

// Bundle file magic: "ALB1" (A-Lang Bundle version 1)
constexpr uint32_t kBundleMagic = 0x31424C41;
constexpr uint32_t kBundleVersion = 1;

struct BundleModuleEntry {
  std::string moduleName;       // e.g., "subpkg/helper"
  std::string alcRelativePath;  // e.g., "subpkg/helper.alc" (relative within bundle)
  std::vector<std::string> dependencies;
};

struct BundleManifest {
  std::string mainModule;
  std::vector<BundleModuleEntry> modules;
};

class BundleCache {
 public:
  bool SaveManifest(const std::string &manifestPath, const BundleManifest &manifest);
  bool LoadManifest(const std::string &manifestPath, BundleManifest &manifest);

 private:
  void WriteU32(std::ostream &out, uint32_t v);
  uint32_t ReadU32(std::istream &in);
  void WriteString(std::ostream &out, const std::string &s);
  std::string ReadString(std::istream &in);
};

}  // namespace compiler
}  // namespace lang

#endif  // __CACHE_BUNDLE_CACHE_H__