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

#ifndef __RUNTIME_MEMPOOL_H__
#define __RUNTIME_MEMPOOL_H__

#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <utility>

#include "common/common.h"
#include "tensor/tensor.h"

namespace lang {
namespace runtime {
using tensor::ALTensor;
constexpr size_t MAX_MEM_SIZE = size_t(1024) * 1024 * 1024 * 4;
using memoryFreeFunc = std::function<void(void *)>;

class MemoryPool {
 public:
  MemoryPool() : freeFunc_(std::free), memPool_(static_cast<unsigned char *>(std::malloc(MAX_MEM_SIZE))) {}
  ~MemoryPool() { std::free(memPool_); }

  void Reset() { memUsed = 0; }

  void SetFreeFunc(memoryFreeFunc &&func) { freeFunc_ = func; }

  void *Allocate(size_t size) {
    std::lock_guard<std::mutex> lock(allocMutex_);

    auto newSize = memUsed + size;
    CHECK_IF_FAIL(newSize < MAX_MEM_SIZE);

    void *ptr = memPool_ + memUsed;
    memUsed = newSize;

    return ptr;
  }

  void Free(ALTensor *tensor) const;

 private:
  size_t memUsed{0};
  unsigned char *memPool_{nullptr};
  std::mutex allocMutex_;
  memoryFreeFunc freeFunc_;
};

class TensorDataRecycler {
 public:
  TensorDataRecycler();
  ~TensorDataRecycler();

  void ForwardRecordInputsRefCounts(ALTensor *node);
  void FreeUnusedNodes(ALTensor *node);
  void PrintRunningRefCounts() const;
  void ResetRunningRefCounts() { runningRefCounts_ = refCounts_; }

  void SetFreeFunc(memoryFreeFunc &&func) {
    CHECK_IF_NULL(memPool_);
    memPool_->SetFreeFunc(std::move(func));
  }

 protected:
  void IncreaseInner(ALTensor *tensor);
  void DecreaseInner(ALTensor *tensor);
  void AppendNodeRefRelations(ALTensor *dst, ALTensor *src);

 private:
  MemoryPool *memPool_{nullptr};
  std::mutex runningRefCountsMutex_;
  std::unordered_map<ALTensor *, size_t> runningRefCounts_;
  std::unordered_map<ALTensor *, size_t> refCounts_;
  std::unordered_map<ALTensor *, std::vector<ALTensor *>> refRelations_;
};

}  // namespace runtime
}  // namespace lang
#endif  // __RUNTIME_MEMPOOL_H__
