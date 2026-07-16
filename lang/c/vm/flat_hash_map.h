#ifndef __VM_FLAT_HASH_MAP_H__
#define __VM_FLAT_HASH_MAP_H__

#include <cstdint>
#include <vector>
#include <functional>
#include <string>
#include <unordered_map>

namespace lang {
namespace vm {

template <typename V>
class FlatHashMap {
 public:
  FlatHashMap() : buckets_(kInitialCapacity, Entry{}) {}

  V *Find(uint32_t key) {
    size_t idx = KeyToIdx(key);
    for (size_t i = 0; i < buckets_.size(); i++) {
      Entry &e = buckets_[idx];
      if (e.key == kEmptyKey) {
        return nullptr;
      }
      if (e.key == key) {
        return &e.value;
      }
      idx = (idx + 1) & (buckets_.size() - 1);
    }
    return nullptr;
  }

  V &Insert(uint32_t key, const V &value) {
    if (load_ * 2 >= buckets_.size()) {
      Grow();
    }
    size_t idx = KeyToIdx(key);
    for (size_t i = 0; i < buckets_.size(); i++) {
      Entry &e = buckets_[idx];
      if (e.key == kEmptyKey || e.key == kTombstoneKey) {
        e.key = key;
        e.value = value;
        load_++;
        return e.value;
      }
      if (e.key == key) {
        e.value = value;
        return e.value;
      }
      idx = (idx + 1) & (buckets_.size() - 1);
    }
    Grow();
    return Insert(key, value);
  }

  V &operator[](uint32_t key) {
    V *found = Find(key);
    if (found != nullptr) {
      return *found;
    }
    V defaultVal{};
    return Insert(key, defaultVal);
  }

  bool Contains(uint32_t key) const {
    size_t idx = KeyToIdx(key);
    for (size_t i = 0; i < buckets_.size(); i++) {
      const Entry &e = buckets_[idx];
      if (e.key == kEmptyKey) {
        return false;
      }
      if (e.key == key) {
        return true;
      }
      idx = (idx + 1) & (buckets_.size() - 1);
    }
    return false;
  }

  size_t Size() const { return load_; }

  void Clear() {
    for (auto &e : buckets_) {
      e.key = kEmptyKey;
    }
    load_ = 0;
  }

  void ForEach(const std::function<void(uint32_t, V &)> &fn) {
    for (auto &e : buckets_) {
      if (e.key != kEmptyKey && e.key != kTombstoneKey) {
        fn(e.key, e.value);
      }
    }
  }

 private:
  static constexpr uint32_t kEmptyKey = 0xFFFFFFFF;
  static constexpr uint32_t kTombstoneKey = 0xFFFFFFFE;
  static constexpr size_t kInitialCapacity = 8;

  struct Entry {
    uint32_t key{kEmptyKey};
    V value{};
  };

  std::vector<Entry> buckets_;
  size_t load_{0};

  size_t KeyToIdx(uint32_t key) const {
    return (static_cast<size_t>(key) * 0x9E3779B9ULL) & (buckets_.size() - 1);
  }

  void Grow() {
    std::vector<Entry> old = std::move(buckets_);
    buckets_.resize(old.size() * 2, Entry{});
    load_ = 0;
    for (auto &e : old) {
      if (e.key != kEmptyKey && e.key != kTombstoneKey) {
        Insert(e.key, e.value);
      }
    }
  }
};

class StringInternTable {
 public:
  uint32_t Intern(const std::string &str) {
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

  const std::string &GetString(uint32_t id) const { return strings_[id]; }

  bool Has(const std::string &str) const { return map_.count(str) > 0; }

  uint32_t FindId(const std::string &str) const {
    auto it = map_.find(str);
    return it != map_.end() ? it->second : kUnknownId;
  }

  static constexpr uint32_t kUnknownId = 0xFFFFFFFF;

 private:
  std::vector<std::string> strings_;
  std::unordered_map<std::string, uint32_t> map_;
  uint32_t nextId_{0};
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_FLAT_HASH_MAP_H__
