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

#include <set>

#include "common/common.h"
#include "tensor/tensor.h"

namespace lang {
namespace tensor {
DAContext *NewDAContext(size_t deviceId, size_t memSize) {
  static DAContextManager _manager;
  for (size_t i = 0; i < DA_CONTEXT_MAX_NUM; ++i) {
    if (!_manager.used[i]) {
      _manager.used[i] = true;
      auto &context = _manager.context[i];
      context.deviceId = deviceId;
      context.memSize = memSize;
      context.memPool = malloc(memSize);
      if (context.memPool == nullptr) {
        LOG_ERROR << "Failed to allocate memory pool of size " << memSize;
        return nullptr;
      }
      LOG_OUT << "Create a new DAContext " << &context << ", pool size: " << memSize;
      return &context;
    }
  }
  LOG_ERROR << "Failed to create new DAContext";
  return nullptr;
}

void FreeDAContext(DAContext *context) {
  if (context != nullptr && context->memPool != nullptr) {
    context->deviceId = -1;
    context->memSize = 0;
    free(context->memPool);
    context->memPool = nullptr;
    LOG_OUT << "Free DAContext " << context;
  } else {
    LOG_ERROR << "context is null or context.memPool is null";
    exit(EXIT_FAILURE);
  }
}

ALGraph *NewALGraph(DAContext *context) {
  CHECK_IF_NULL(context);
  CHECK_IF_NULL(context->memPool);

  constexpr size_t graphSize = sizeof(ALGraph);
  auto newSize = context->memUsed + graphSize;
  CHECK_IF_FAIL(newSize < context->memSize);

  ALGraph *graph = reinterpret_cast<ALGraph *>(reinterpret_cast<char *>(context->memPool) + context->memUsed);
  graph->nodeSize = 0;
  graph->paramSize = 0;
  context->memUsed = newSize;
  LOG_OUT << "Create ALGraph " << graph << ", size: " << sizeof(ALGraph) << ", for DAContext " << context;

  return graph;
}

void AddParameter(ALGraph *graph, ALTensor *param) {
  CHECK_IF_NULL(graph);
  CHECK_IF_FAIL(graph->paramSize < DA_GRAPH_MAX_PARAM);
  graph->param[graph->paramSize] = param;
  ++graph->paramSize;
  LOG_OUT << "Add Parameter " << param << " for ALGraph " << graph;
}

void AddTensor(ALGraph *graph, ALTensor *tensor) {
  CHECK_IF_NULL(graph);
  CHECK_IF_NULL(tensor);
  CHECK_IF_FAIL(graph->nodeSize < DA_GRAPH_MAX_NODE);
  graph->node[graph->nodeSize] = tensor;
  ++graph->nodeSize;
  LOG_OUT << "Add Tensor " << tensor << " for ALGraph " << graph;
}

ALTensor *NewALTensor(DAContext *context) {
  CHECK_IF_NULL(context);
  CHECK_IF_NULL(context->memPool);

  constexpr size_t tensorSize = sizeof(ALTensor);
  auto newSize = context->memUsed + tensorSize;
  CHECK_IF_FAIL(newSize < context->memSize);

  ALTensor *tensor = reinterpret_cast<ALTensor *>(reinterpret_cast<char *>(context->memPool) + context->memUsed);
  tensor->tensorType = UNKNOW_TENSOR;
  tensor->type = Type_F32;
  tensor->data = nullptr;
  tensor->dim = 0;
  tensor->op = ops::Op_End;
  tensor->inputSize = 0;
  context->memUsed = newSize;
  LOG_OUT << "Create ALTensor " << tensor << ", size: " << sizeof(ALTensor) << ", for DAContext " << context;
  return tensor;
}

ALTensor **NewALTensorList(DAContext *context, size_t len) {
  CHECK_IF_NULL(context);
  CHECK_IF_NULL(context->memPool);
  CHECK_IF_FAIL(len > 0);

  size_t tensorListSize = len * sizeof(ALTensor *);
  auto newSize = context->memUsed + tensorListSize;
  CHECK_IF_FAIL(newSize < context->memSize);

  ALTensor **tensorList = reinterpret_cast<ALTensor **>(reinterpret_cast<char *>(context->memPool) + context->memUsed);
  context->memUsed = newSize;
  for (size_t i = 0; i < len; ++i) {
    tensorList[i] = NewALTensor(context);
  }
  LOG_OUT << "Create ALTensorList " << tensorList << ", size: " << (len * sizeof(ALTensor *)) << ", for DAContext "
          << context;
  return tensorList;
}

ALTensor *NewALTensor(DAContext *context, Type type, size_t dim, const ShapeArray &shape, void *data, ops::Op op,
                      size_t inputSize, const TensorArrayPtr &input) {
  CHECK_IF_NULL(context);
  CHECK_IF_NULL(context->memPool);

  constexpr size_t tensorSize = sizeof(ALTensor);
  auto newSize = context->memUsed + tensorSize;
  CHECK_IF_FAIL(newSize < context->memSize);

  ALTensor *tensor = reinterpret_cast<ALTensor *>(reinterpret_cast<char *>(context->memPool) + context->memUsed);
  context->memUsed = newSize;
  tensor->tensorType = UNKNOW_TENSOR;
  tensor->type = type;
  tensor->op = op;
  tensor->data = data;

  CHECK_IF_FAIL(dim <= DA_TENSOR_MAX_DIM);
  tensor->dim = dim;
  for (size_t i = 0; i < dim; ++i) {
    tensor->shape[i] = shape[i];
  }

  CHECK_IF_FAIL(inputSize <= DA_TENSOR_MAX_INPUT);
  tensor->inputSize = inputSize;
  for (size_t i = 0; i < inputSize; ++i) {
    tensor->input[i] = input[i];
  }

  LOG_OUT << "Create ALTensor " << tensor << ", size: " << sizeof(ALTensor) << ", for DAContext " << context;
  return tensor;
}
}  // namespace tensor
}  // namespace lang
