#ifndef __COMMON_STABLE_VECTOR_H__
#define __COMMON_STABLE_VECTOR_H__

#include <cstddef>
#include <new>
#include <atomic>
#include <iterator>
#include <utility>

#include "common/platform.h"

namespace lang {
namespace vm {

// Chunked array whose element and chunk addresses are stable across growth.
// Concurrency contract: mutators (push_back / emplace_back / clear / reserve,
// copy and move assignment) are NOT internally serialized - callers that can
// mutate from several threads must serialize externally. The published length
// is an atomic with release stores on append, so a reader may call size() /
// empty() and index elements without a lock: a reader that observes a size
// also observes every element and chunk pointer published before it.
// Retired pointer arrays are intentionally never freed: a reader may have
// loaded the array before a grow and index it after; every array version
// keeps valid chunk pointers for all elements that existed in its era, and
// the leaked arrays are bounded by the geometric growth of the container.
template <typename T, size_t ChunkShift = 5>
class StableVector {
 public:
  static constexpr size_t kChunkSize = size_t{1} << ChunkShift;
  static constexpr size_t kMask = kChunkSize - 1;
  static constexpr size_t kInlineChunkPtrs = 4;

  using value_type = T;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = T &;
  using const_reference = const T &;
  using pointer = T *;
  using const_pointer = const T *;

 private:
  T **ptrs_{inlinePtrs_};
  std::atomic<size_t> size_{0};
  size_t numChunks_{0};
  size_t ptrsCap_{kInlineChunkPtrs};
  T *inlinePtrs_[kInlineChunkPtrs] = {};

  static T *AllocChunk() { return static_cast<T *>(::operator new(sizeof(T) * kChunkSize)); }

  static void FreeChunk(T *chunk) { ::operator delete(chunk); }

  void GrowPtrs() {
    size_t newCap = ptrsCap_ * 2;
    T **newPtrs = static_cast<T **>(::operator new(newCap * sizeof(T *)));
    for (size_t i = 0; i < numChunks_; ++i) {
      newPtrs[i] = ptrs_[i];
    }
    // The retired array is deliberately kept (see the class contract): a
    // concurrent reader may still be indexing through it.
    ptrs_ = newPtrs;
    ptrsCap_ = newCap;
  }

 public:
  StableVector() = default;

  ~StableVector() {
    clear();
    for (size_t i = 0; i < numChunks_; ++i) {
      FreeChunk(ptrs_[i]);
    }
    if (ptrs_ != inlinePtrs_) {
      ::operator delete(ptrs_);
    }
  }

  StableVector(const StableVector &o) : ptrs_(inlinePtrs_) {
    const size_t oSize = o.size_.load(std::memory_order_acquire);
    for (size_t i = 0; i < oSize; ++i) {
      push_back(o[i]);
    }
  }

  StableVector &operator=(const StableVector &o) {
    if (this != &o) {
      clear();
      for (size_t i = 0; i < numChunks_; ++i) {
        FreeChunk(ptrs_[i]);
      }
      numChunks_ = 0;
      size_.store(0, std::memory_order_release);
      const size_t oSize = o.size_.load(std::memory_order_acquire);
      for (size_t i = 0; i < oSize; ++i) {
        push_back(o[i]);
      }
    }
    return *this;
  }

  StableVector(StableVector &&o) noexcept : ptrs_(inlinePtrs_) {
    if (o.ptrs_ == o.inlinePtrs_) {
      for (size_t i = 0; i < o.numChunks_; ++i) {
        inlinePtrs_[i] = o.inlinePtrs_[i];
        o.inlinePtrs_[i] = nullptr;
      }
      numChunks_ = o.numChunks_;
      size_.store(o.size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
      o.numChunks_ = 0;
      o.size_.store(0, std::memory_order_relaxed);
    } else {
      ptrs_ = o.ptrs_;
      ptrsCap_ = o.ptrsCap_;
      numChunks_ = o.numChunks_;
      size_.store(o.size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
      o.ptrs_ = o.inlinePtrs_;
      o.ptrsCap_ = kInlineChunkPtrs;
      o.numChunks_ = 0;
      o.size_.store(0, std::memory_order_relaxed);
    }
  }

  StableVector &operator=(StableVector &&o) noexcept {
    if (this != &o) {
      clear();
      for (size_t i = 0; i < numChunks_; ++i) {
        FreeChunk(ptrs_[i]);
      }
      if (ptrs_ != inlinePtrs_) {
        ::operator delete(ptrs_);
      }
      ptrs_ = inlinePtrs_;
      ptrsCap_ = kInlineChunkPtrs;
      numChunks_ = 0;
      size_.store(0, std::memory_order_release);
      if (o.ptrs_ == o.inlinePtrs_) {
        for (size_t i = 0; i < o.numChunks_; ++i) {
          inlinePtrs_[i] = o.inlinePtrs_[i];
          o.inlinePtrs_[i] = nullptr;
        }
        numChunks_ = o.numChunks_;
        size_.store(o.size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        o.numChunks_ = 0;
        o.size_.store(0, std::memory_order_relaxed);
      } else {
        ptrs_ = o.ptrs_;
        ptrsCap_ = o.ptrsCap_;
        numChunks_ = o.numChunks_;
        size_.store(o.size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        o.ptrs_ = o.inlinePtrs_;
        o.ptrsCap_ = kInlineChunkPtrs;
        o.numChunks_ = 0;
        o.size_.store(0, std::memory_order_relaxed);
      }
    }
    return *this;
  }

  __attribute__((always_inline)) T &operator[](size_t i) { return ptrs_[i >> ChunkShift][i & kMask]; }

  __attribute__((always_inline)) const T &operator[](size_t i) const { return ptrs_[i >> ChunkShift][i & kMask]; }

  __attribute__((always_inline)) size_t size() const { return size_.load(std::memory_order_acquire); }

  __attribute__((always_inline)) bool empty() const { return size_.load(std::memory_order_acquire) == 0; }

  // Pre-allocates the chunks needed for `n` elements (elements are default-
  // constructed lazily per chunk on push/emplace, matching the chunked
  // layout; the reserve only removes the pointer-array growth from the hot
  // path).
  void reserve(size_t n) {
    const size_t needChunks = (n + kChunkSize - 1) / kChunkSize;
    while (numChunks_ < needChunks) {
      if (numChunks_ == ptrsCap_) {
        GrowPtrs();
      }
      ptrs_[numChunks_++] = AllocChunk();
    }
  }

  __attribute__((always_inline)) T &back() { return (*this)[size() - 1]; }

  __attribute__((always_inline)) const T &back() const { return (*this)[size() - 1]; }

  void push_back(const T &val) {
    const size_t curSize = size_.load(std::memory_order_relaxed);
    size_t chunkIdx = curSize >> ChunkShift;
    size_t offset = curSize & kMask;
    if (chunkIdx >= numChunks_) {
      if (chunkIdx >= ptrsCap_) {
        GrowPtrs();
      }
      ptrs_[chunkIdx] = AllocChunk();
      ++numChunks_;
    }
    new (ptrs_[chunkIdx] + offset) T(val);
    size_.store(curSize + 1, std::memory_order_release);
  }

  void push_back(T &&val) {
    const size_t curSize = size_.load(std::memory_order_relaxed);
    size_t chunkIdx = curSize >> ChunkShift;
    size_t offset = curSize & kMask;
    if (chunkIdx >= numChunks_) {
      if (chunkIdx >= ptrsCap_) {
        GrowPtrs();
      }
      ptrs_[chunkIdx] = AllocChunk();
      ++numChunks_;
    }
    new (ptrs_[chunkIdx] + offset) T(std::move(val));
    size_.store(curSize + 1, std::memory_order_release);
  }

  template <class... Args>
  T &emplace_back(Args &&...args) {
    const size_t curSize = size_.load(std::memory_order_relaxed);
    size_t chunkIdx = curSize >> ChunkShift;
    size_t offset = curSize & kMask;
    if (chunkIdx >= numChunks_) {
      if (chunkIdx >= ptrsCap_) {
        GrowPtrs();
      }
      ptrs_[chunkIdx] = AllocChunk();
      ++numChunks_;
    }
    T *ptr = ptrs_[chunkIdx] + offset;
    new (ptr) T(std::forward<Args>(args)...);
    size_.store(curSize + 1, std::memory_order_release);
    return *ptr;
  }

  void clear() {
    const size_t curSize = size_.load(std::memory_order_acquire);
    for (size_t i = 0; i < curSize; ++i) {
      (*this)[i].~T();
    }
    size_.store(0, std::memory_order_release);
  }

  template <bool IsConst>
  class StableVectorIterator {
   public:
    using iterator_category = std::random_access_iterator_tag;
    using value_type = T;
    using difference_type = ptrdiff_t;
    using pointer = std::conditional_t<IsConst, const T *, T *>;
    using reference = std::conditional_t<IsConst, const T &, T &>;
    using VecType = std::conditional_t<IsConst, const StableVector, StableVector>;

   private:
    VecType *vec_;
    size_t idx_;

   public:
    StableVectorIterator(VecType *vec, size_t idx) : vec_(vec), idx_(idx) {}

    reference operator*() const { return (*vec_)[idx_]; }
    pointer operator->() const { return &(*vec_)[idx_]; }

    StableVectorIterator &operator++() {
      ++idx_;
      return *this;
    }
    StableVectorIterator operator++(int) {
      auto tmp = *this;
      ++idx_;
      return tmp;
    }
    StableVectorIterator &operator--() {
      --idx_;
      return *this;
    }
    StableVectorIterator operator--(int) {
      auto tmp = *this;
      --idx_;
      return tmp;
    }

    StableVectorIterator &operator+=(difference_type n) {
      idx_ += n;
      return *this;
    }
    StableVectorIterator &operator-=(difference_type n) {
      idx_ -= n;
      return *this;
    }

    reference operator[](difference_type n) const { return (*vec_)[idx_ + n]; }

    friend StableVectorIterator operator+(const StableVectorIterator &it, difference_type n) {
      return StableVectorIterator(it.vec_, it.idx_ + n);
    }
    friend StableVectorIterator operator-(const StableVectorIterator &it, difference_type n) {
      return StableVectorIterator(it.vec_, it.idx_ - n);
    }
    friend difference_type operator-(const StableVectorIterator &a, const StableVectorIterator &b) {
      return static_cast<difference_type>(a.idx_) - static_cast<difference_type>(b.idx_);
    }

    friend bool operator==(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ == b.idx_; }
    friend bool operator!=(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ != b.idx_; }
    friend bool operator<(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ < b.idx_; }
    friend bool operator>(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ > b.idx_; }
    friend bool operator<=(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ <= b.idx_; }
    friend bool operator>=(const StableVectorIterator &a, const StableVectorIterator &b) { return a.idx_ >= b.idx_; }
  };

  using iterator = StableVectorIterator<false>;
  using const_iterator = StableVectorIterator<true>;

  iterator begin() { return iterator(this, 0); }
  iterator end() { return iterator(this, size()); }
  const_iterator begin() const { return const_iterator(this, 0); }
  const_iterator end() const { return const_iterator(this, size()); }
};

}  // namespace vm
}  // namespace lang

#endif
