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

// gc_sites.cc - allocation-site tracking (AL_GC_SITES=full|sample|off).
//
//   The record point is RegisterObject (every allocation funnels there);
//   the report consumers are the leak canary's island samples and the
//   diagnostic audit surface. ALang sites key on the creating frame's
//   (codeIndex, pc) - resolved to source lines at report time via
//   codes_[code].insts[pc - 1].lineno (the GetCurrentLineno convention).
//   C++ sites key on the return address at the RecordAllocSite call site -
//   GcNew/RegisterObject inline into their caller, so the RA names the
//   allocating function (function-level granularity; the raw pointer
//   prints as native+0x..).
//
//   Cost discipline: the off tier (production default) pays one cached-tier
//   load per allocation and nothing else; the sample tier adds one
//   thread-local counter increment; only the full tier takes the site mutex
//   per allocation (dev sessions only). The per-object map erases at free,
//   so its size tracks the live set; the site registry dedups and caps at
//   kMaxAllocSites with one overflow bucket.

#include "vm/vm.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lang {
namespace vm {

namespace {

constexpr int kSiteTierOff = 0;
constexpr int kSiteTierFull = 1;
constexpr int kSiteTierSample = 2;
constexpr uint32_t kOverflowSiteId = UINT32_MAX;

// Tier + period parse (once, from the collector constructor). Unknown
// spellings warn and disable - the tracker is a diagnostic, not a
// correctness surface.
void ParseSiteConfig(int &tier, int &sampleN) {
  tier = kSiteTierOff;
  sampleN = 256;
  const char *e = std::getenv("AL_GC_SITES");
  if (e == nullptr || e[0] == '\0' || std::strcmp(e, "0") == 0 || std::strcmp(e, "off") == 0) {
    return;
  }
  if (std::strcmp(e, "full") == 0 || std::strcmp(e, "1") == 0) {
    tier = kSiteTierFull;
  } else if (std::strcmp(e, "sample") == 0) {
    tier = kSiteTierSample;
    const char *n = std::getenv("AL_GC_SITES_N");
    if (n != nullptr && n[0] != '\0') {
      const long v = std::strtol(n, nullptr, 10);
      if (v >= 1) {
        sampleN = static_cast<int>(v);
      }
    }
  } else {
    std::fprintf(stderr, "[gc] invalid AL_GC_SITES '%s' (want full|sample|off), site tracking off\n", e);
  }
}

// Per-thread sample counter: the skip path touches no shared state.
uint64_t &SiteSampleCounter() {
  static thread_local uint64_t counter = 0;
  return counter;
}

}  // namespace

// Constructor-time env parse (see the GcCollector ctor in gc.cc).
void GcCollector::InitAllocSiteTracking() { ParseSiteConfig(siteTier_, siteSampleN_); }

void GcCollector::RecordAllocSite(GcHeader *h) {
  if (siteTier_ == kSiteTierOff) {
    return;
  }
  if (siteTier_ == kSiteTierSample) {
    uint64_t &counter = SiteSampleCounter();
    counter += 1;
    if (counter % static_cast<uint64_t>(siteSampleN_) != 0) {
      return;
    }
  }
  // ALang site: the creating frame's (codeIndex, pc) on the ALLOCATING
  // thread (E() binds per thread; the execCtx_ fallback covers threads that
  // never bound an exec). Threads outside any VM slice fall to the native
  // site below.
  bool isNative = true;
  size_t code = 0;
  uint32_t pc = 0;
  // The allocating thread's frame via the owner VM's per-thread exec (E()
  // falls back to execCtx_ on threads that never bound an exec). No owner
  // VM or no frame (host threads, teardown) -> native site.
  if (vm_ != nullptr && vm_->CurrentAllocSite(code, pc)) {
    isNative = false;
  }
  std::lock_guard<std::mutex> lock(siteMutex_);
  uint32_t id;
  if (isNative) {
#if defined(_MSC_VER)
    const uint64_t ra = reinterpret_cast<uintptr_t>(_ReturnAddress());
#else
    const uint64_t ra = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
#endif
    auto it = nativeSiteIds_.find(ra);
    if (it != nativeSiteIds_.end()) {
      id = it->second;
    } else if (siteDescs_.size() < kMaxAllocSites) {
      // Ids start at 1: id 0 is the reserved "unknown" sentinel consumers
      // skip, so the descriptor vector carries a placeholder at index 0.
      id = static_cast<uint32_t>(siteDescs_.size());
      if (id == 0) {
        siteDescs_.push_back(SiteDesc{false, 0, 0});
        id = 1;
      }
      siteDescs_.push_back(SiteDesc{true, ra, 0});
      nativeSiteIds_.emplace(ra, id);
    } else {
      siteOverflowed_ = true;
      id = kOverflowSiteId;
    }
  } else {
    const uint64_t key = (static_cast<uint64_t>(code) << 32) | pc;
    auto it = langSiteIds_.find(key);
    if (it != langSiteIds_.end()) {
      id = it->second;
    } else if (siteDescs_.size() < kMaxAllocSites) {
      id = static_cast<uint32_t>(siteDescs_.size());
      if (id == 0) {
        siteDescs_.push_back(SiteDesc{false, 0, 0});
        id = 1;
      }
      siteDescs_.push_back(SiteDesc{false, code, pc});
      langSiteIds_.emplace(key, id);
    } else {
      siteOverflowed_ = true;
      id = kOverflowSiteId;
    }
  }
  siteOf_[h] = id;
}

uint32_t GcCollector::AllocSiteOf(GcHeader *h) {
  if (siteTier_ == kSiteTierOff) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(siteMutex_);
  const auto it = siteOf_.find(h);
  return it == siteOf_.end() ? 0 : it->second;
}

void GcCollector::EraseAllocSite(GcHeader *h) {
  if (siteTier_ == kSiteTierOff) {
    return;
  }
  std::lock_guard<std::mutex> lock(siteMutex_);
  siteOf_.erase(h);
}

std::string GcCollector::DescribeAllocSite(uint32_t siteId, VM *vm) {
  if (siteId == 0 || siteTier_ == kSiteTierOff) {
    return "";
  }
  bool isNative = false;
  uint64_t code = 0;
  uint32_t pc = 0;
  {
    std::lock_guard<std::mutex> lock(siteMutex_);
    if (siteId == kOverflowSiteId) {
      return siteOverflowed_ ? "sites-overflow" : "";
    }
    if (siteId >= siteDescs_.size()) {
      return "";
    }
    isNative = siteDescs_[siteId].isNative;
    code = siteDescs_[siteId].code;
    pc = siteDescs_[siteId].pc;
  }
  if (isNative) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "native+%llx", static_cast<unsigned long long>(code));
    return buf;
  }
  // ALang site: resolve (code, pc) to a source line (the VM helper follows
  // GetCurrentLineno's convention: pc indexes 1..insts.size()).
  std::string line;
  if (vm != nullptr && vm->AllocSiteSourceLine(static_cast<size_t>(code), pc, line)) {
    return line;
  }
  char buf[48];
  std::snprintf(buf, sizeof(buf), "code=%llu pc=%u", static_cast<unsigned long long>(code), pc);
  return buf;
}

}  // namespace vm
}  // namespace lang
