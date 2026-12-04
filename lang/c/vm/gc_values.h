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

#ifndef __VM_GC_VALUES_H__
#define __VM_GC_VALUES_H__

#include "vm/gc_collector.h"

#include <atomic>

namespace lang {
namespace vm {

// ========== GcGuard: RAII re-entrancy guard ==========
//
// Prevents GC sweep while C++ code holds GC-referenced Slots in
// local variables not visible to GcMarkRoots. Deferred GC runs
// when the guard goes out of scope.
class GcGuard {
 public:
  GcGuard() { gc_.DisableGC(); }
  ~GcGuard() { gc_.EnableGC(); }
  GcGuard(const GcGuard &) = delete;
  GcGuard &operator=(const GcGuard &) = delete;

 private:
  GcCollector &gc_ = GcCollector::instance();
};

// ========== SlabAlloc: allocator routed through the GC slab ==========
//
// GC-managed objects (Object/Dict/Set) own internal heap buffers (flat hash
// map bucket arrays, flatAttrs vectors). Using this allocator for those
// buffers pools them through the slab so a freed object's buffers are reused
// by the next object instead of being returned to the global allocator. This
// bounds memory to the peak live set and avoids churning the global allocator
// (which, under ASan, keeps every freed buffer in its quarantine, inflating
// RSS). Sizes beyond the slab's largest bucket fall back to malloc/free.
template <typename T>
struct SlabAlloc {
  using value_type = T;

  SlabAlloc() = default;
  template <typename U>
  SlabAlloc(const SlabAlloc<U> &) noexcept {}

  T *allocate(std::size_t n) {
    void *p = GcCollector::instance().slab().Alloc(n * sizeof(T));
    return static_cast<T *>(p);
  }

  void deallocate(T *p, std::size_t n) noexcept { GcCollector::instance().slab().DeferFree(p, n * sizeof(T)); }

  template <typename U>
  bool operator==(const SlabAlloc<U> &) const noexcept {
    return true;
  }
  template <typename U>
  bool operator!=(const SlabAlloc<U> &) const noexcept {
    return false;
  }
};

// ========== GcStrData: slab-routed string buffer ==========
//
// GcString's char buffer uses SlabAlloc<char> instead of std::allocator<char>,
// so large (non-SSO) strings are pooled through the slab and reused when freed
// instead of being returned to the global allocator. Under ASan the global
// allocator keeps every freed buffer in its quarantine, inflating RSS linearly
// (the mem_suite rc_string FAIL_LEAK). Sizes beyond the slab's largest bucket
// fall back to malloc/free via SlabAlloc. SlabAlloc is stateless, so libc++'s
// EBO keeps sizeof(GcStrData) == sizeof(std::string) == 24.
using SlabCharAlloc = SlabAlloc<char>;
using GcStrData = std::basic_string<char, std::char_traits<char>, SlabCharAlloc>;

// ========== GcString ==========

// UTF-8 codepoint utilities (free functions, operate on any byte string).
// UTF-8 codepoint helpers (Utf8CharByteLen / ValidSeqLenAt) live in
// lang/common/utf8.h -- the single implementation shared with the lexer
// (identifier/keyword matching) and the error renderer.

// Count codepoints in a UTF-8 byte string, stepping by ValidSeqLenAt: a
// maximal valid sequence counts as one codepoint, and EVERY byte that does
// not begin one (lone continuation, invalid lead, truncated/malformed
// sequence) counts as exactly one (invalid) codepoint -- one codepoint per
// bad byte, matching the bytes.decode(replace) policy. No byte is skipped,
// so len() never loses bytes of a readRaw result.
inline size_t CountCodepoints(std::string_view str, bool *hasInvalid = nullptr) {
  size_t count = 0;
  size_t i = 0;
  if (hasInvalid != nullptr) {
    *hasInvalid = false;
  }
  while (i < str.size()) {
    size_t l = ValidSeqLenAt(str, i);
    if (hasInvalid != nullptr && l == 1 && static_cast<unsigned char>(str[i]) >= 0x80) {
      // ValidSeqLenAt collapses every bad byte (lone continuation, invalid
      // lead, truncated sequence, overlong, surrogate) to a 1-byte step;
      // flag the buffer as carrying raw invalid bytes. Callers need this to
      // decide trusted-concat soundness: raw bytes from adjacent pieces can
      // join into a valid sequence, making the pieces' codepoint counts
      // non-additive over the join.
      *hasInvalid = true;
    }
    ++count;
    i += l;
  }
  return count;
}

// True when appending another string after `a` cannot merge a truncated
// UTF-8 sequence across the seam: count(a + b) == count(a) + count(b) holds
// only then (the per-byte bad-byte policy is otherwise additive). `a` ends
// seam-clean when its last byte is ASCII, an invalid lead byte (consumes
// nothing), or the tail continuation run completes the sequence its lead
// byte announced - or when the run reaches the string start (no lead
// precedes it). A truncated tail lead - exactly the readRaw byte-at-a-time
// accumulation shape - merges with the next append and must rewalk.
inline bool ConcatCountSafe(std::string_view a) {
  if (a.empty()) {
    return true;
  }
  size_t i = a.size();
  size_t cont = 0;
  while (i > 0 && (static_cast<unsigned char>(a[i - 1]) & 0xC0) == 0x80) {
    --i;
    ++cont;
  }
  if (cont == 0) {
    unsigned char last = static_cast<unsigned char>(a[a.size() - 1]);
    return last < 0x80 || last < 0xC2 || last > 0xF4;  // ASCII or invalid lead
  }
  if (i == 0) {
    return true;  // the tail run starts the string: no lead precedes it
  }
  unsigned char lead = static_cast<unsigned char>(a[i - 1]);
  size_t expected = 0;
  if (lead >= 0xC2 && lead <= 0xDF) {
    expected = 2;
  } else if (lead >= 0xE0 && lead <= 0xEF) {
    expected = 3;
  } else if (lead >= 0xF0 && lead <= 0xF4) {
    expected = 4;
  }
  return expected == 0 || cont + 1 == expected;
}

// Convert codepoint index -> byte position. Returns str.size() if cpIndex is
// out of range (past the last codepoint). Used to implement s[i]: find the
// byte position of the i-th codepoint, then slice ValidSeqLenAt bytes.
// Stepping matches CountCodepoints exactly so len() and s[i] stay in sync
// even for strings carrying raw invalid bytes.
inline size_t CodepointToByteIndex(std::string_view str, size_t cpIndex) {
  size_t cp = 0;
  size_t i = 0;
  while (i < str.size() && cp < cpIndex) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    i += clen;
    ++cp;
  }
  return i;
}

// Convert byte position -> codepoint index. Counts codepoint starts in
// str[0..bytePos). If bytePos falls mid-character, returns the codepoint
// index of the previous char start (i.e., the index of the char that
// contains bytePos). Returns codepoint_count for bytePos >= size.
inline size_t ByteToCodepointIndex(std::string_view str, size_t bytePos) {
  if (bytePos > str.size()) {
    bytePos = str.size();
  }
  size_t cp = 0;
  size_t i = 0;
  while (i < bytePos) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    if (i + clen > bytePos) {
      // bytePos is mid-character; the codepoint starting at i contains it.
      break;
    }
    i += clen;
    ++cp;
  }
  return cp;
}

struct GcString {
  GcHeader header;
  GcStrData data;
  // True when `data` contains at least one invalid UTF-8 sequence (raw
  // external bytes, e.g. a readRaw result). Concat must not use the trusted
  // count sum over such pieces: raw bytes from adjacent pieces can join
  // into a valid sequence, so the joined buffer re-decodes to fewer
  // codepoints than the sum and len()/s[i] would disagree with ==/ord.
  // Declared before codepointCount: the validating constructors compute the
  // count with a walk that also writes this flag, so the flag must be
  // initialized first (member init order follows declaration order).
  bool hasInvalidBytes;
  // Cached count of UTF-8 codepoints in `data`. Computed once at
  // construction; ALang strings are immutable, so this never needs
  // recomputation. Enables O(1) s.len (was O(n) byte count + O(n) char
  // count via repeated Utf8CharByteLen calls).
  size_t codepointCount;
  // Last subscript anchor (codepoint index + its byte offset). Strings are
  // immutable so the mapping never goes stale; caching the last lookup lets
  // sequential s[i] scans advance in O(1) per step instead of rescanning
  // from the start, which made character loops over long strings quadratic.
  // The pair moves as ONE atomic unit: two workers subscripting the same
  // string must never observe a torn (idx, off) pair - the mismatched pair
  // anchors the next lookup at a wrong byte position and returns a wrong
  // character.
  struct SubAnchor {
    size_t idx;
    size_t off;
  };
  mutable std::atomic<SubAnchor> subAnchor{SubAnchor{0, 0}};

  // Accessors.
  size_t CodepointCount() const { return codepointCount; }
  size_t ByteLen() const { return data.size(); }

  explicit GcString(const std::string &str)
      : data(str.data(), str.size(), SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(std::string &&str)
      : data(str.data(), str.size(), SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(const char *str)
      : data(str != nullptr ? str : "", str != nullptr ? std::char_traits<char>::length(str) : 0, SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(const GcStrData &str)
      : data(str), hasInvalidBytes(false), codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(GcStrData &&str)
      : data(std::move(str)), hasInvalidBytes(false), codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  // Trusted-count construction: the buffer is assembled from already
  // validated pieces (string+string concat of fully valid operands,
  // codepoint-aligned single-char slices, repeats of a validated string,
  // ASCII renderings). UTF-8 validity and codepoint counts are additive over
  // concatenation - valid + valid is valid, and the counts sum - so
  // rewalking the whole buffer is redundant there (O(len) per append made
  // incremental string building O(n^2)). A wrong count silently breaks
  // len()/s[i], so only pass counts derived from the pieces' own
  // codepointCount values; buffers born from raw external bytes keep the
  // validating constructors above.
  GcString(GcStrData &&str, size_t trustedCodepoints)
      : data(std::move(str)), hasInvalidBytes(false), codepointCount(trustedCodepoints) {}
  GcString(std::string &&str, size_t trustedCodepoints)
      : data(str.data(), str.size(), SlabCharAlloc()), hasInvalidBytes(false), codepointCount(trustedCodepoints) {}
  GcString() : data(), hasInvalidBytes(false), codepointCount(0) {}

  const char *c_str() const { return data.c_str(); }
};

// Immutable byte sequence (the `bytes` type). Holds raw bytes without any
// UTF-8 interpretation. All byte values 0-255 are valid; GcStrData is reused
// as the storage buffer.
struct GcBytes {
  GcHeader header;
  GcStrData data;

  size_t ByteLen() const { return data.size(); }

  explicit GcBytes(const std::string &raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(std::string &&raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(const char *raw, size_t len)
      : data(raw != nullptr ? raw : "", raw != nullptr ? len : 0, SlabCharAlloc()) {}
  explicit GcBytes(const GcStrData &d) : data(d) {}
  explicit GcBytes(GcStrData &&d) : data(std::move(d)) {}
  GcBytes() : data() {}

  const char *c_str() const { return data.c_str(); }
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_VALUES_H__
