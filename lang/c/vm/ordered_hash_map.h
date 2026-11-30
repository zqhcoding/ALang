#ifndef __VM_ORDERED_HASH_MAP_H__
#define __VM_ORDERED_HASH_MAP_H__

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace lang {
namespace vm {

// Insertion-ordered hash map with CPython compact-dict layout: a dense
// entries vector holding (key, value) pairs in first-insertion order plus a
// sparse int32 index table mapping hash probes to entry positions.
//
// Semantics (Python 3.7+ dict):
// - Iteration (ForEach / begin / end) yields live entries in insertion order.
// - Inserting a key that already exists overwrites its value in place and
//   keeps its original position.
// - Erasing marks the entry dead (O(1)) and its index slot becomes a probe
//   dummy; dead entries are compacted by the next Rebuild, so the relative
//   order of live entries never changes.
//
// Layout notes:
// - The entries vector is the single OWNING storage for keys and values. The
//   index table stores only positions, no key slots, so GC passes that visit
//   dict entries go through ForEach and need no knowledge of the index.
// - The index table holds int32 slots: 0 = empty, -1 = dead (probe dummy),
//   v > 0 = entries[v - 1]. Probes are sequential over 4-byte slots, which
//   keeps collision chains far denser in cache than bucket-per-key layouts.
// - Load factor <= 0.5: Rebuild is triggered on insert when the occupied
//   slots (live + dead) reach half the table, and also compacts when dead
//   entries outnumber live ones.
template <typename K, typename V, typename Hash, typename Equal, template <typename> class Alloc = std::allocator>
class OrderedHashMap {
 public:
  OrderedHashMap() = default;

  V *Find(const K &key) {
    if (index_.empty()) {
      return nullptr;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < index_.size(); ++i) {
      int32_t v = index_[idx];
      if (v == 0) {
        return nullptr;
      }
      if (v > 0 && Equal()(entries_[static_cast<size_t>(v - 1)].key, key)) {
        return &entries_[static_cast<size_t>(v - 1)].value;
      }
      idx = (idx + 1) & mask_;
    }
    return nullptr;
  }

  const V *Find(const K &key) const {
    if (index_.empty()) {
      return nullptr;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < index_.size(); ++i) {
      int32_t v = index_[idx];
      if (v == 0) {
        return nullptr;
      }
      if (v > 0 && Equal()(entries_[static_cast<size_t>(v - 1)].key, key)) {
        return &entries_[static_cast<size_t>(v - 1)].value;
      }
      idx = (idx + 1) & mask_;
    }
    return nullptr;
  }

  V &Insert(const K &key, const V &value) { return DoInsert(key, value); }

  V &Insert(const K &key, V &&value) { return DoInsert(key, std::move(value)); }

  V &operator[](const K &key) {
    V *found = Find(key);
    if (found != nullptr) {
      return *found;
    }
    return DoInsert(key, V());
  }

  bool Erase(const K &key) {
    if (index_.empty()) {
      return false;
    }
    size_t idx = HashToIdx(Hash()(key));
    for (size_t i = 0; i < index_.size(); ++i) {
      int32_t v = index_[idx];
      if (v == 0) {
        return false;
      }
      if (v > 0) {
        Entry &e = entries_[static_cast<size_t>(v - 1)];
        if (Equal()(e.key, key)) {
          // Dead entries must not hold slot references: GC passes skip them,
          // so release the key/value slots here.
          e.alive = false;
          e.key = K{};
          e.value = V{};
          index_[idx] = -1;
          ++dead_;
          --used_;
          return true;
        }
      }
      idx = (idx + 1) & mask_;
    }
    return false;
  }

  bool Contains(const K &key) const { return Find(key) != nullptr; }
  size_t Size() const { return used_; }
  bool Empty() const { return used_ == 0; }
  size_t Capacity() const { return index_.size(); }

  void Reserve(size_t n) {
    size_t want = n * 2;
    if (want > index_.size()) {
      Rebuild(NextPow2(want < kInitialCapacity ? kInitialCapacity : want));
    }
  }

  void Clear() {
    entries_.clear();
    for (auto &slot : index_) {
      slot = 0;
    }
    used_ = 0;
    dead_ = 0;
  }

  void ForEach(const std::function<void(const K &, V &)> &fn) {
    for (auto &e : entries_) {
      if (e.alive) {
        fn(e.key, e.value);
      }
    }
  }

  class Iterator {
   public:
    Iterator(OrderedHashMap *map, size_t idx) : map_(map), idx_(idx) { AdvancePastDead(); }
    Iterator &operator++() {
      ++idx_;
      AdvancePastDead();
      return *this;
    }
    bool operator!=(const Iterator &other) const { return idx_ != other.idx_; }
    const K &Key() const { return map_->entries_[idx_].key; }
    V &Value() { return map_->entries_[idx_].value; }

   private:
    void AdvancePastDead() {
      while (idx_ < map_->entries_.size() && !map_->entries_[idx_].alive) {
        ++idx_;
      }
    }
    OrderedHashMap *map_;
    size_t idx_;
  };

  class ConstIterator {
   public:
    ConstIterator(const OrderedHashMap *map, size_t idx) : map_(map), idx_(idx) { AdvancePastDead(); }
    ConstIterator &operator++() {
      ++idx_;
      AdvancePastDead();
      return *this;
    }
    bool operator!=(const ConstIterator &other) const { return idx_ != other.idx_; }
    const K &Key() const { return map_->entries_[idx_].key; }
    const V &Value() const { return map_->entries_[idx_].value; }

   private:
    void AdvancePastDead() {
      while (idx_ < map_->entries_.size() && !map_->entries_[idx_].alive) {
        ++idx_;
      }
    }
    const OrderedHashMap *map_;
    size_t idx_;
  };

  Iterator begin() { return Iterator(this, 0); }
  Iterator end() { return Iterator(this, entries_.size()); }
  ConstIterator begin() const { return ConstIterator(this, 0); }
  ConstIterator end() const { return ConstIterator(this, entries_.size()); }

  // Iterator positioned at the ordinal-th LIVE entry (0-based). Iteration
  // cursors that survive mid-loop erasures must be live ordinals, not raw
  // positions: raw-position cursors shift when tombstones appear before them
  // (begin() plus increments skips dead entries, so each earlier death moves
  // the cursor one entry past its target). The live ordinal of an entry never
  // changes when OTHER entries die, and Rebuild compaction preserves live
  // order, so the ordinal is stable across both. Returns end() when the
  // ordinal is past the last live entry.
  Iterator OrdinalAt(size_t ordinal) {
    size_t live = 0;
    for (size_t raw = 0; raw < entries_.size(); ++raw) {
      if (!entries_[raw].alive) {
        continue;
      }
      if (live == ordinal) {
        return Iterator(this, raw);
      }
      ++live;
    }
    return end();
  }

 private:
  static constexpr size_t kInitialCapacity = 32;

  struct Entry {
    K key{};
    V value{};
    bool alive{true};
  };

  std::vector<Entry, Alloc<Entry>> entries_;    // owning storage, insertion order
  std::vector<int32_t, Alloc<int32_t>> index_;  // probe table: 0 empty, -1 dead, v>0 -> entries[v-1]
  size_t mask_{0};
  size_t used_{0};
  size_t dead_{0};

  static size_t NextPow2(size_t n) {
    size_t p = kInitialCapacity;
    while (p < n) {
      p <<= 1;
    }
    return p;
  }

  size_t HashToIdx(size_t hash) const { return hash & mask_; }

  // Ensure a new entry always has an empty probe slot to land on, and compact
  // away tombstones once they dominate the table.
  void MaybeGrow() {
    if (index_.empty() || (used_ + dead_ + 1) * 2 > index_.size()) {
      size_t want = (used_ + 1) * 2;
      Rebuild(NextPow2(want < kInitialCapacity ? kInitialCapacity : want));
    } else if (dead_ > used_ && dead_ > 8) {
      Rebuild(index_.size());
    }
  }

  // Rebuild the index table at the given capacity, compacting dead entries
  // while preserving the relative insertion order of live entries.
  void Rebuild(size_t newCap) {
    std::vector<Entry, Alloc<Entry>> fresh;
    // Reserve the entries vector to the next growth threshold (newCap/2 =
    // the most live entries the load factor allows before the following
    // Rebuild): push_back then never reallocates between rebuilds, aligning
    // the entries storage's reallocation cadence with the index table's
    // doubling instead of the vector's own power-of-two churn.
    fresh.reserve(std::max(used_, newCap / 2));
    for (auto &e : entries_) {
      if (e.alive) {
        fresh.push_back(std::move(e));
      }
    }
    entries_.swap(fresh);
    index_.assign(newCap, 0);
    mask_ = newCap - 1;
    for (size_t i = 0; i < entries_.size(); ++i) {
      PlaceEntry(entries_[i].key, static_cast<int32_t>(i));
    }
    dead_ = 0;
  }

  // Probe-place one entry position into the index table (no dead slots exist
  // during a rebuild, so the first empty slot wins).
  void PlaceEntry(const K &key, int32_t pos) {
    size_t idx = HashToIdx(Hash()(key));
    while (index_[idx] != 0) {
      idx = (idx + 1) & mask_;
    }
    index_[idx] = pos + 1;
  }

  template <typename VV>
  V &DoInsert(const K &key, VV &&value) {
    MaybeGrow();
    size_t firstDead = SIZE_MAX;
    size_t idx = HashToIdx(Hash()(key));
    while (true) {
      int32_t v = index_[idx];
      if (v == 0) {
        size_t pos = entries_.size();
        entries_.push_back(Entry{key, std::forward<VV>(value), true});
        index_[firstDead != SIZE_MAX ? firstDead : idx] = static_cast<int32_t>(pos) + 1;
        ++used_;
        return entries_.back().value;
      }
      if (v < 0) {
        if (firstDead == SIZE_MAX) {
          firstDead = idx;
        }
      } else {
        Entry &e = entries_[static_cast<size_t>(v - 1)];
        if (Equal()(e.key, key)) {
          e.value = std::forward<VV>(value);
          return e.value;
        }
      }
      idx = (idx + 1) & mask_;
    }
  }
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_ORDERED_HASH_MAP_H__
