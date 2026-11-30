#ifndef __VM_FLAT_HASH_MAP_H__
#define __VM_FLAT_HASH_MAP_H__

#include <cassert>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace lang {
namespace vm {

template <typename K, typename V, typename Hash, typename Equal, template <typename> class Alloc = std::allocator>
class FlatHashMap {
 public:
  FlatHashMap() = default;  // Lazy: buckets allocated on first Insert.

  V *Find(const K &key) {
    if (buckets_.empty()) {
      return nullptr;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        return nullptr;
      }
      if (b.state == kStateOccupied && Equal()(b.key, key)) {
        return &b.value;
      }
      idx = (idx + 1) & mask_;
    }
    return nullptr;
  }

  const V *Find(const K &key) const {
    if (buckets_.empty()) {
      return nullptr;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      const Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        return nullptr;
      }
      if (b.state == kStateOccupied && Equal()(b.key, key)) {
        return &b.value;
      }
      idx = (idx + 1) & mask_;
    }
    return nullptr;
  }

  V &Insert(const K &key, const V &value) {
    MaybeGrow();
    return DoInsert(key, value);
  }

  V &Insert(const K &key, V &&value) {
    MaybeGrow();
    return DoInsertMove(key, std::move(value));
  }

  V &operator[](const K &key) {
    V *found = Find(key);
    if (found != nullptr) {
      return *found;
    }
    MaybeGrow();
    return DoInsert(key, V());
  }

  bool Erase(const K &key) {
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        return false;
      }
      if (b.state == kStateOccupied && Equal()(b.key, key)) {
        load_--;
        b.state = kStateEmpty;
        b.key = K{};
        b.value = V{};
        ShiftBack(idx);
        return true;
      }
      idx = (idx + 1) & mask_;
    }
    return false;
  }

  bool Contains(const K &key) const { return Find(key) != nullptr; }
  size_t Size() const { return load_; }
  bool Empty() const { return load_ == 0; }
  size_t Capacity() const { return buckets_.size(); }

  void Reserve(size_t n) {
    size_t needed = n * 2;
    if (needed > buckets_.size()) {
      Rehash(needed);
    }
  }

  void Clear() {
    for (auto &b : buckets_) {
      b.state = kStateEmpty;
      b.key = K{};
      b.value = V{};
    }
    load_ = 0;
  }

  void ForEach(const std::function<void(const K &, V &)> &fn) {
    for (auto &b : buckets_) {
      if (b.state == kStateOccupied) {
        fn(b.key, b.value);
      }
    }
  }

  class Iterator {
   public:
    Iterator(FlatHashMap *map, size_t idx) : map_(map), idx_(idx) { AdvancePastEmpty(); }
    Iterator &operator++() {
      ++idx_;
      AdvancePastEmpty();
      return *this;
    }
    bool operator!=(const Iterator &other) const { return idx_ != other.idx_; }
    const K &Key() const { return map_->buckets_[idx_].key; }
    V &Value() { return map_->buckets_[idx_].value; }

   private:
    void AdvancePastEmpty() {
      while (idx_ < map_->buckets_.size() && map_->buckets_[idx_].state != kStateOccupied) {
        ++idx_;
      }
    }
    FlatHashMap *map_;
    size_t idx_;
  };

  class ConstIterator {
   public:
    ConstIterator(const FlatHashMap *map, size_t idx) : map_(map), idx_(idx) { AdvancePastEmpty(); }
    ConstIterator &operator++() {
      ++idx_;
      AdvancePastEmpty();
      return *this;
    }
    bool operator!=(const ConstIterator &other) const { return idx_ != other.idx_; }
    const K &Key() const { return map_->buckets_[idx_].key; }
    const V &Value() const { return map_->buckets_[idx_].value; }

   private:
    void AdvancePastEmpty() {
      while (idx_ < map_->buckets_.size() && map_->buckets_[idx_].state != kStateOccupied) {
        ++idx_;
      }
    }
    const FlatHashMap *map_;
    size_t idx_;
  };

  Iterator begin() { return Iterator(this, 0); }
  Iterator end() { return Iterator(this, buckets_.size()); }
  ConstIterator begin() const { return ConstIterator(this, 0); }
  ConstIterator end() const { return ConstIterator(this, buckets_.size()); }

 private:
  static constexpr uint8_t kStateEmpty = 0;
  static constexpr uint8_t kStateOccupied = 1;
  static constexpr size_t kInitialCapacity = 32;

  struct Bucket {
    uint8_t state{kStateEmpty};
    K key{};
    V value{};
  };

  std::vector<Bucket, Alloc<Bucket>> buckets_;
  size_t mask_{kInitialCapacity - 1};
  size_t load_{0};

  size_t HashToIdx(size_t hash) const { return hash & mask_; }

  void MaybeGrow() {
    if (buckets_.empty()) {
      Rehash(kInitialCapacity);
      return;
    }
    if (load_ * 2 >= buckets_.size()) {
      Rehash(buckets_.size() * 2);
    }
  }

  void Rehash(size_t newCap) {
    std::vector<Bucket, Alloc<Bucket>> old = std::move(buckets_);
    buckets_.resize(newCap);
    mask_ = newCap - 1;
    load_ = 0;
    for (auto &b : old) {
      if (b.state == kStateOccupied) {
        DoInsert(b.key, std::move(b.value));
      }
    }
  }

  V &DoInsert(const K &key, const V &value) {
    if (buckets_.empty()) {
      Rehash(kInitialCapacity);
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        b.state = kStateOccupied;
        b.key = key;
        b.value = value;
        ++load_;
        return b.value;
      }
      if (Equal()(b.key, key)) {
        b.value = value;
        return b.value;
      }
      idx = (idx + 1) & mask_;
    }
    Rehash((std::max)(buckets_.size() * 2, kInitialCapacity));
    return DoInsert(key, value);
  }

  V &DoInsert(const K &key, V &&value) {
    if (buckets_.empty()) {
      Rehash(kInitialCapacity);
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        b.state = kStateOccupied;
        b.key = key;
        b.value = std::move(value);
        ++load_;
        return b.value;
      }
      if (Equal()(b.key, key)) {
        b.value = std::move(value);
        return b.value;
      }
      idx = (idx + 1) & mask_;
    }
    Rehash((std::max)(buckets_.size() * 2, kInitialCapacity));
    return DoInsert(key, std::move(value));
  }

  V &DoInsertMove(const K &key, V &&value) { return DoInsert(key, std::move(value)); }

  void ShiftBack(size_t holeIdx) {
    size_t idx = (holeIdx + 1) & mask_;
    while (buckets_[idx].state == kStateOccupied) {
      size_t idealIdx = HashToIdx(Hash()(buckets_[idx].key));
      bool canMove =
        (idx > holeIdx) ? (idealIdx <= holeIdx || idealIdx > idx) : (idealIdx <= holeIdx && idealIdx > idx);
      if (!canMove) {
        idx = (idx + 1) & mask_;
        continue;
      }
      buckets_[holeIdx].state = kStateOccupied;
      buckets_[holeIdx].key = std::move(buckets_[idx].key);
      buckets_[holeIdx].value = std::move(buckets_[idx].value);
      buckets_[idx].state = kStateEmpty;
      buckets_[idx].key = K{};
      buckets_[idx].value = V{};
      holeIdx = idx;
      idx = (idx + 1) & mask_;
    }
  }
};

struct Uint32Hash {
  size_t operator()(uint32_t k) const noexcept { return static_cast<size_t>(k) * 0x9E3779B9ULL; }
};

struct Uint32Equal {
  bool operator()(uint32_t a, uint32_t b) const noexcept { return a == b; }
};

struct Uint64Hash {
  size_t operator()(uint64_t k) const noexcept {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
  }
};

struct Uint64Equal {
  bool operator()(uint64_t a, uint64_t b) const noexcept { return a == b; }
};

template <typename V>
using Uint32FlatMap = FlatHashMap<uint32_t, V, Uint32Hash, Uint32Equal>;

template <typename V>
using Uint64FlatMap = FlatHashMap<uint64_t, V, Uint64Hash, Uint64Equal>;

class StringInternTable {
 public:
  uint32_t Intern(const std::string &str) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = map_.find(str);
    if (it != map_.end()) {
      return it->second;
    }
    uint32_t id = nextId_++;
    strings_.push_back(str);
    map_[str] = id;
    return id;
  }

  uint32_t Intern(const char *str) { return Intern(std::string(str)); }

  // Returns a reference into the table; it stays valid until the next Intern
  // may have reallocated strings_. Callers that keep it across an Intern
  // call (or across threads) must copy it. Recursive lock: attribute lookups
  // can re-enter interning while a message/path is being assembled.
  const std::string &GetString(uint32_t id) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return strings_[id];
  }

  bool Has(const std::string &str) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return map_.count(str) > 0;
  }

  uint32_t FindId(const std::string &str) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = map_.find(str);
    return it != map_.end() ? it->second : kUnknownId;
  }

  static constexpr uint32_t kUnknownId = 0xFFFFFFFF;

 private:
  std::vector<std::string> strings_;
  std::unordered_map<std::string, uint32_t> map_;
  uint32_t nextId_{0};
  // Serializes table growth (strings_ reallocation) once interning runs on
  // multiple scheduler threads; recursive because GetString callers may
  // intern again while assembling output from the returned string.
  mutable std::recursive_mutex mutex_;
};

template <typename K, typename Hash, typename Equal, template <typename> class Alloc = std::allocator>
class FlatHashSet {
 public:
  FlatHashSet() = default;  // Lazy: buckets allocated on first insert.

  bool Contains(const K &key) const {
    if (buckets_.empty()) {
      return false;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      const Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        return false;
      }
      if (b.state == kStateOccupied && Equal()(b.key, key)) {
        return true;
      }
      idx = (idx + 1) & mask_;
    }
    return false;
  }

  bool Insert(const K &key) {
    MaybeGrow();
    return DoInsert(key);
  }

  bool Erase(const K &key) {
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        return false;
      }
      if (b.state == kStateOccupied && Equal()(b.key, key)) {
        load_--;
        b.state = kStateEmpty;
        b.key = K{};
        ShiftBack(idx);
        return true;
      }
      idx = (idx + 1) & mask_;
    }
    return false;
  }

  size_t Size() const { return load_; }
  bool Empty() const { return load_ == 0; }

  void Clear() {
    for (auto &b : buckets_) {
      b.state = kStateEmpty;
      b.key = K{};
    }
    load_ = 0;
  }

  void ForEach(const std::function<void(const K &)> &fn) const {
    for (auto &b : buckets_) {
      if (b.state == kStateOccupied) {
        fn(b.key);
      }
    }
  }

  class ConstIterator {
   public:
    ConstIterator(const FlatHashSet *map, size_t idx) : map_(map), idx_(idx) { AdvancePastEmpty(); }
    ConstIterator &operator++() {
      ++idx_;
      AdvancePastEmpty();
      return *this;
    }
    bool operator!=(const ConstIterator &other) const { return idx_ != other.idx_; }
    const K &operator*() const { return map_->buckets_[idx_].key; }

   private:
    void AdvancePastEmpty() {
      while (idx_ < map_->buckets_.size() && map_->buckets_[idx_].state != kStateOccupied) {
        ++idx_;
      }
    }
    const FlatHashSet *map_;
    size_t idx_;
  };

  ConstIterator begin() const { return ConstIterator(this, 0); }
  ConstIterator end() const { return ConstIterator(this, buckets_.size()); }

  // Iterator positioned at the ordinal-th occupied bucket (0-based). Same
  // live-ordinal contract as the dict side: iteration cursors that survive
  // mid-loop erasures must count occupied buckets from the start, because
  // raw-position cursors shift when removals (backshift deletion) move
  // entries before them. Returns end() past the last occupied bucket.
  ConstIterator OrdinalAt(size_t ordinal) const {
    size_t live = 0;
    for (size_t raw = 0; raw < buckets_.size(); ++raw) {
      if (buckets_[raw].state != kStateOccupied) {
        continue;
      }
      if (live == ordinal) {
        return ConstIterator(this, raw);
      }
      ++live;
    }
    return end();
  }

 private:
  static constexpr uint8_t kStateEmpty = 0;
  static constexpr uint8_t kStateOccupied = 1;
  static constexpr size_t kInitialCapacity = 32;

  struct Bucket {
    uint8_t state{kStateEmpty};
    K key{};
  };

  std::vector<Bucket, Alloc<Bucket>> buckets_;
  size_t mask_{kInitialCapacity - 1};
  size_t load_{0};

  size_t HashToIdx(size_t hash) const { return hash & mask_; }

  void MaybeGrow() {
    if (buckets_.empty()) {
      Rehash(kInitialCapacity);
      return;
    }
    if (load_ * 2 >= buckets_.size()) {
      Rehash(buckets_.size() * 2);
    }
  }

  void Rehash(size_t newCap) {
    std::vector<Bucket, Alloc<Bucket>> old = std::move(buckets_);
    buckets_.resize(newCap);
    mask_ = newCap - 1;
    load_ = 0;
    for (auto &b : old) {
      if (b.state == kStateOccupied) {
        DoInsert(b.key);
      }
    }
  }

  bool DoInsert(const K &key) {
    if (buckets_.empty()) {
      Rehash(kInitialCapacity);
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[idx];
      if (b.state == kStateEmpty) {
        b.state = kStateOccupied;
        b.key = key;
        ++load_;
        return true;
      }
      if (Equal()(b.key, key)) {
        return false;
      }
      idx = (idx + 1) & mask_;
    }
    Rehash((std::max)(buckets_.size() * 2, kInitialCapacity));
    return DoInsert(key);
  }

  void ShiftBack(size_t holeIdx) {
    size_t idx = (holeIdx + 1) & mask_;
    while (buckets_[idx].state == kStateOccupied) {
      size_t idealIdx = HashToIdx(Hash()(buckets_[idx].key));
      // Move the element into the hole only when the hole lies on its probe
      // path (cyclic interval [idealIdx, idx)); otherwise it must stay where
      // probing placed it. Mirrors FlatHashMap::ShiftBack.
      bool canMove =
        (idx > holeIdx) ? (idealIdx <= holeIdx || idealIdx > idx) : (idealIdx <= holeIdx && idealIdx > idx);
      if (!canMove) {
        idx = (idx + 1) & mask_;
        continue;
      }
      buckets_[holeIdx].state = kStateOccupied;
      buckets_[holeIdx].key = std::move(buckets_[idx].key);
      buckets_[idx].state = kStateEmpty;
      buckets_[idx].key = K{};
      holeIdx = idx;
      idx = (idx + 1) & mask_;
    }
  }
};

using Uint64FlatSet = FlatHashSet<uint64_t, Uint64Hash, Uint64Equal>;

}  // namespace vm
}  // namespace lang
#endif  // __VM_FLAT_HASH_MAP_H__
