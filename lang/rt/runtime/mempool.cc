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

#include <vector>

#include "runtime/mempool.h"
#include "runtime/utils.h"

namespace lang {
namespace runtime {
void MemoryPool::Free(ALTensor *tensor) const {
  CHECK_IF_NULL(tensor);
  CHECK_IF_NULL(tensor->data);
  if (tensor->type == tensor::Type_Tensor) {
    auto **tensorList = reinterpret_cast<ALTensor **>(tensor->data);
    CHECK_IF_NULL(tensorList);
    for (size_t i = 0; i < tensor->shape[0]; ++i) {
      CHECK_IF_NULL(tensorList[i]);
      CHECK_IF_NULL(tensorList[i]->data);
      freeFunc_(tensorList[i]->data);
    }
  } else {
    freeFunc_(tensor->data);
  }
}

TensorDataRecycler::TensorDataRecycler() {
  memPool_ = new MemoryPool();
  CHECK_IF_NULL(memPool_);
}

TensorDataRecycler::~TensorDataRecycler() {
  CHECK_IF_NULL(memPool_);
  delete memPool_;
  memPool_ = nullptr;
}

void TensorDataRecycler::ForwardRecordInputsRefCounts(ALTensor *node) {
  CHECK_IF_NULL(node);
  if (IsSkipRecordRefCount(node)) {
    return;
  }
  for (size_t i = 0; i < node->inputSize; ++i) {
    if (IsSkipRecordRefCount(node->input[i])) {
      continue;
    }
    CHECK_IF_NULL(node->input[i]);
    AppendNodeRefRelations(node, node->input[i]);
  }
}

void TensorDataRecycler::AppendNodeRefRelations(ALTensor *dst, ALTensor *src) {
  CHECK_IF_NULL(dst);
  CHECK_IF_NULL(src);
  std::vector<ALTensor *> relations;
  if (IsDummyALTensorNode(src)) {
    for (auto related : refRelations_[src]) {
      (void)relations.emplace_back(related);
    }
  } else {
    (void)relations.emplace_back(src);
  }
  for (auto relation : relations) {
    if (!IsDummyALTensorNode(dst)) {
      IncreaseInner(relation);
    }
    (void)refRelations_[dst].emplace_back(relation);
  }
}

void TensorDataRecycler::FreeUnusedNodes(ALTensor *node) {
  CHECK_IF_NULL(node);
  if (IsSkipRecordRefCount(node) || IsDummyALTensorNode(node)) {
    return;
  }
  for (auto related : refRelations_[node]) {
    DecreaseInner(related);
  }
}

void TensorDataRecycler::IncreaseInner(ALTensor *tensor) {
  CHECK_IF_NULL(tensor);
  LOG_OUT << "Increase refCount for ops." << ops::ToStr(tensor->op) << ", ALTensor: " << tensor;
  ++refCounts_[tensor];
}

void TensorDataRecycler::DecreaseInner(ALTensor *tensor) {
  CHECK_IF_NULL(tensor);
  std::lock_guard<std::mutex> lock(runningRefCountsMutex_);
  CHECK_IF_FAIL(runningRefCounts_.count(tensor) != 0);
  CHECK_IF_FAIL(runningRefCounts_[tensor] > 0);
  LOG_OUT << "Decrease refCount for ops." << ops::ToStr(tensor->op) << ", ALTensor: " << tensor;
  --runningRefCounts_[tensor];
  if (runningRefCounts_[tensor] == 0) {
    CHECK_IF_NULL(memPool_);
    LOG_OUT << "Free memory of ops." << ops::ToStr(tensor->op) << ", ALTensor: " << tensor
            << ", is ALTensorList: " << (tensor->type == tensor::Type_Tensor);
    memPool_->Free(tensor);
  }
}

void TensorDataRecycler::PrintRunningRefCounts() const {
  for (auto refCount : runningRefCounts_) {
    LOG_OUT << "ops." << ops::ToStr(refCount.first->op) << ", ALTensor: " << refCount.first
            << ", refCount: " << refCount.second;
  }
}

}  // namespace runtime
}  // namespace lang
