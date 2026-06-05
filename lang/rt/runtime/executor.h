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

#ifndef __RUNTIME_EXECUTOR_H__
#define __RUNTIME_EXECUTOR_H__

#include <utility>
#include <string>
#include <functional>
#include <unordered_map>
#include <vector>

#include "common/common.h"
#include "common/visible.h"
#include "ir/pass/pass.h"
#include "runtime/kernel_lib.h"
#include "runtime/mempool.h"
#include "runtime/utils.h"
#include "tensor/tensor.h"

#define DUMP

namespace lang {
namespace runtime {
using tensor::ALGraph;
using tensor::ALTensor;
using tensor::DAContext;
class AL_API GraphExecutor {
 public:
  GraphExecutor();
  ~GraphExecutor();

  // Start building graph.
  void BeginGraph(const std::string &name);
  // Finish building graph.
  void EndGraph();
  // Optimize the graph.
  void OptGraph();
  // Build DAKernels for graph.
  void BuildKernels();
  // Add a parameter for graph.
  void AddParameter(ALTensor *param);
  // Add parameters for graph.
  void AddParameters(const std::vector<ALTensor *> &params);

  // Add a const tensor.
  ALTensor *AddTensor(tensor::Type type = tensor::Type_F32, size_t dim = 0, const tensor::ShapeArray &shape = {0},
                      void *data = nullptr);
  // Add tensor for graph.
  void AddTensor(ALTensor *tensor);
  // Add tensor list to tensor.
  void CastToTensorList(ALTensor *tensor, size_t len);
  // Add operation result tensor.
  ALTensor *AddTensor(ops::Op op, ALTensor **start, size_t size);
  ALTensor *AddTensor(ops::Op op, const std::vector<ALTensor *> &inputs);
  // Add return node.
  ALTensor *AddReturn();

  // Run the built graph.
  void RunGraph(bool isDynamic = false);
  // If the graph had been built.
  bool HasGraph() const { return graph_ != nullptr; }
  // Set memory free func for ALTensor
  void SetFreeFunc(std::function<void(void *)> &&func) {
    CHECK_IF_NULL(recycler_);
    recycler_->SetFreeFunc(std::move(func));
  }
  // Free the memory of graph outputs
  void FreeGraphOutputs();
  // Record tensor refCount
  void RecordTensorRefCount();
#ifdef DUMP
  // Dump the built graph.
  void DumpGraph();
#endif

 private:
  void RunTensor(ALTensor *tensor);

  std::string name_;
  DAContext *context_{nullptr};
  ALGraph *graph_{nullptr};
  std::vector<ALTensor *> parameters_;
  bool isDynamic_{false};
  std::unordered_map<tensor::ALTensor *, DAKernel *> kernels_;
  TensorDataRecycler *recycler_{nullptr};
#ifdef DUMP
  std::unordered_map<const ALTensor *, ssize_t> paraNumMap_;
  std::unordered_map<const ALTensor *, ssize_t> nodeNumMap_;
#endif
};
}  // namespace runtime
}  // namespace lang

#endif  // __RUNTIME_EXECUTOR_H__
