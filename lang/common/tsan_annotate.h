// Copyright 2024 ZQH
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef __COMMON_TSAN_ANNOTATE_H__
#define __COMMON_TSAN_ANNOTATE_H__

// Suppression scope for deliberately-racy forensic reads. The dead-ref canary
// probes read freed/reallocated slab slots without synchronization BY
// CONTRACT - a lossy diagnostic (same discipline as the free-site ring), not
// a synchronization bug. The scope marks those accesses intentional so a
// ThreadSanitizer run judges the real races; builds without TSan expand it
// to nothing.
//
// Uses the AnnotateIgnoreReadsBegin/End pair - the one suppression surface
// exported by both libtsan (gcc) and compiler-rt (clang) - declared here so
// the header stays independent of per-toolchain sanitizer headers. The
// annotations are plain calls (never used inside signal handlers).
//
// The feature probes are fully nested conditionals: MSVC's traditional
// preprocessor errors on __has_feature(...) even in a short-circuited #if
// operand, but never evaluates directives inside a group it skips.

#if defined(__SANITIZE_THREAD__)
#define AL_TSAN_ENABLED 1
#else
#if defined(__clang__)
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define AL_TSAN_ENABLED 1
#endif
#endif
#endif
#endif

#if defined(AL_TSAN_ENABLED)
extern "C" {
void AnnotateIgnoreReadsBegin(const char *file, int line);
void AnnotateIgnoreReadsEnd(const char *file, int line);
}
struct AlTsanIgnoreReadsScope {
  explicit AlTsanIgnoreReadsScope(const char *file, int line) { AnnotateIgnoreReadsBegin(file, line); }
  ~AlTsanIgnoreReadsScope() { AnnotateIgnoreReadsEnd(__FILE__, __LINE__); }
};
#else
struct AlTsanIgnoreReadsScope {
  explicit AlTsanIgnoreReadsScope(const char *, int) {}
};
#endif

#define AL_TSAN_IGNORE_READS_SCOPE ::AlTsanIgnoreReadsScope alTsanIgnoreReadsScope(__FILE__, __LINE__)

#endif  // __COMMON_TSAN_ANNOTATE_H__
