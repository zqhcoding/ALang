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

#ifndef __PASS_PASS_H__
#define __PASS_PASS_H__

#include <utility>
#include <functional>
#include <iterator>
#include <list>
#include <string>
#include <vector>
#include <unordered_map>

#include "tensor/tensor.h"
#include "tensor/ud.h"

namespace lang {
namespace ir {
namespace pass {
using tensor::ALGraph;
using tensor::ALTensor;
using tensor::UserDef;

using TensorCreator = std::function<ALTensor *(ops::Op, ALTensor **, size_t)>;

class NodePass {
 public:
  // If node is matched.
  virtual bool Match(const ALTensor *node) = 0;

  // Replacement node for the matched node.
  virtual ALTensor *Replacement() = 0;

  ALTensor *NewTensor(ops::Op op, ALTensor **start, size_t size);
  ALTensor *NewTensor(ops::Op op, const std::vector<ALTensor *> &inputs);
};

class GraphPassManager {
 public:
  GraphPassManager() = default;

  static GraphPassManager &Instance() {
    static GraphPassManager instance;
    LOG_OUT << "GraphPassManager instance: '" << &instance << "'";
    return instance;
  }

  void Run(ALGraph *graph, const TensorCreator &creator);

  void AddPass(const std::string &name, const NodePass &pass) {
    LOG_OUT << "Add pass '" << name << "'";
    (void)passes_.emplace_back(std::make_pair(name, const_cast<NodePass *>(&pass)));
  }

  ALTensor *NewTensor(ops::Op op, ALTensor **start, size_t size) {
    CHECK_IF_FAIL(tensorCreator_);
    return tensorCreator_(op, start, size);
  }

  ALTensor *NewTensor(ops::Op op, const std::vector<ALTensor *> &inputs) {
    CHECK_IF_FAIL(tensorCreator_);
    return tensorCreator_(op, const_cast<ALTensor **>(inputs.data()), inputs.size());
  }

 private:
  using TensorList = std::list<const ALTensor *>;

  class OrderedNodes {
   public:
    OrderedNodes() = default;
    explicit OrderedNodes(ALGraph *graph) { Init(graph); }

    // Return true if inserted, or false otherwise.
    bool Insert(const ALTensor *anchor, const ALTensor *node);
    // Return true if appended, or false otherwise.
    bool Append(const ALTensor *node);
    // Return true if erased, or false otherwise.
    bool Remove(const ALTensor *node);
    // Build the ordered nodes.
    void Init(ALGraph *graph);
    // Flush the nodes back into graph.
    void Flush(ALGraph *graph);

    const TensorList &tensorList() const { return tensorList_; }

   private:
    TensorList tensorList_;
    std::unordered_map<const ALTensor *, TensorList::iterator> tensorMap_;
  };

  bool Replace(OrderedNodes &orderedNodes, const ALTensor *oldNode, const ALTensor *newNode);
  void RemoveOrderedNodes(OrderedNodes &orderedNodes, const ALTensor *owner, size_t index, const ALTensor *node);
  void InsertOrderedNodes(OrderedNodes &orderedNodes, const ALTensor *owner, size_t index, const ALTensor *anchor,
                          const ALTensor *node);

  std::vector<std::pair<std::string, NodePass *>> passes_;
  UserDef ud_;
  std::vector<const ALTensor *> unusedList_;
  TensorCreator tensorCreator_;
};

class PassRegister {
 public:
  PassRegister(const std::string &name, const NodePass &pass) {
    LOG_OUT << "Register pass '" << name;
    GraphPassManager::Instance().AddPass(name, pass);
  }
};

#define DA_REGISTER_PASS(PASS_NAME, PASS) \
  static const PASS __pass_##PASS##__;    \
  static const PassRegister __passRegister_##PASS##__(PASS_NAME, __pass_##PASS##__);
}  // namespace pass
}  // namespace ir
}  // namespace lang

#endif  // __PASS_PASS_H__
