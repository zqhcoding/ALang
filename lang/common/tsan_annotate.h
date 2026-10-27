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

// Suppression annotations for deliberately-racy forensic reads. The dead-ref
// canary probes read freed/reallocated slab slots without synchronization BY
// CONTRACT - a lossy diagnostic (same discipline as the free-site ring), not
// a synchronization bug. The annotations mark those accesses intentional so
// a ThreadSanitizer run judges the real races; builds without TSan expand
// them to nothing. The declarations match the interface exposed by both
// libtsan (gcc) and compiler-rt (clang); declaring them here keeps the
// header independent of sanitizer-headers availability per toolchain.

#if defined(__SANITIZE_THREAD__) || (defined(__has_feature) && __has_feature(thread_sanitizer))
extern "C" {
void __tsan_read_ignore(void *addr, unsigned long size);
void __tsan_write_ignore(void *addr, unsigned long size);
}
#define AL_TSAN_READ_IGNORE(addr, size) __tsan_read_ignore((addr), (size))
#define AL_TSAN_WRITE_IGNORE(addr, size) __tsan_write_ignore((addr), (size))
#else
#define AL_TSAN_READ_IGNORE(addr, size) ((void)0)
#define AL_TSAN_WRITE_IGNORE(addr, size) ((void)0)
#endif

#endif  // __COMMON_TSAN_ANNOTATE_H__
