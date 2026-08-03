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

#include "ir/pass/pass.h"

namespace lang {
namespace ir {
namespace pass {
inline ALTensor *NodePass::NewTensor(ops::Op op, ALTensor **start, size_t size) {
  return GraphPassManager::Instance().NewTensor(op, start, size);
}

inline ALTensor *NodePass::NewTensor(ops::Op op, const std::vector<ALTensor *> &inputs) {
  return GraphPassManager::Instance().NewTensor(op, inputs);
}

void GraphPassManager::Run(ALGraph *graph, const TensorCreator &creator) {
  if (passes_.empty() || graph->nodeSize == 0) {
    LOG_OUT << "No pass or no node in graph. instance: " << this;
    return;
  }
  LOG_OUT << "Start running passes.";
  tensorCreator_ = creator;
  // Initialize the tensor list and map (local variable).
  OrderedNodes orderedNodes(graph);
  ud_ = UserDef(graph);

  // Do transform for each node.
  auto tensors = orderedNodes.tensorList();
  for (const ALTensor *node : tensors) {
    LOG_OUT << "Handle node: " << ToString(node);
    for (auto &pass : passes_) {
      LOG_OUT << "Handle pass '" << pass.first << "'";
      if (!pass.second->Match(node)) {
        continue;
      }
      LOG_OUT << "Matched pass '" << pass.first << "'";
      auto newNode = pass.second->Replacement();
      CHECK_IF_NULL(newNode);
      CHECK_IF_FAIL(Replace(orderedNodes, node, newNode));
    }
  }

  // Flush optimized ordered nodes into graph.
  orderedNodes.Flush(graph);
}

bool GraphPassManager::Replace(OrderedNodes &orderedNodes, const ALTensor *oldNode, const ALTensor *newNode) {
  LOG_OUT << "To replace " << ToString(oldNode) << " to " << ToString(newNode)
          << ", nodes size: " << orderedNodes.tensorList().size();
  auto users = ud_.FindUsers(oldNode);
  if (users.empty()) {
    LOG_ERROR << "No user for node: " << ToString(oldNode);
    return false;
  }
  LOG_OUT << "users size: " << users.size();

  // Replace old node with new node.
  // We add node firstly, then remove old node.
  for (auto &user : users) {
    ALTensor *owner = const_cast<ALTensor *>(user.first);
    InsertOrderedNodes(orderedNodes, owner, user.second, oldNode, newNode);
    RemoveOrderedNodes(orderedNodes, owner, user.second, oldNode);
    owner->input[user.second] = const_cast<ALTensor *>(newNode);
  }
  LOG_OUT << "Finish replace, nodes size: " << orderedNodes.tensorList().size();

  // Since we run add&delete, now we can free unused tensor safely.
  for (auto &unused : unusedList_) {
    // Fix later: free all unused tensors.
    (void)unused;
  }
  return true;
}

void GraphPassManager::RemoveOrderedNodes(OrderedNodes &orderedNodes, const ALTensor *owner, size_t index,
                                          const ALTensor *node) {
  if (!ud_.DropNode(owner, index, node)) {  // 'node' has other users.
    LOG_OUT << "Has other users, " << ToString(node);
    return;
  }
  // 'node' has no user anymore.
  LOG_OUT << "Run real remove, " << ToString(node);
  (void)unusedList_.emplace_back(node);
  if (!orderedNodes.Remove(node)) {
    return;
  }
  for (size_t i = 0; i < node->inputSize; ++i) {
    RemoveOrderedNodes(orderedNodes, node, i, node->input[i]);
  }
}

void GraphPassManager::InsertOrderedNodes(OrderedNodes &orderedNodes, const ALTensor *owner, size_t index,
                                          const ALTensor *anchor, const ALTensor *node) {
  if (!ud_.AddNode(owner, index, node)) {  // 'node' is not first insertion.
    LOG_OUT << "Has other users, " << ToString(node);
    return;
  }
  if (!orderedNodes.Insert(anchor, node)) {
    LOG_OUT << "Insert failed, " << ToString(node);
    return;
  }
  LOG_OUT << "Insert for inputs, " << ToString(node);
  for (size_t i = 0; i < node->inputSize; ++i) {
    InsertOrderedNodes(orderedNodes, node, i, anchor, node->input[i]);
  }
}

bool GraphPassManager::OrderedNodes::Insert(const ALTensor *anchor, const ALTensor *node) {
  if (tensorMap_.count(node) != 0) {
    return false;  // Already exists.
  }
  auto iter = tensorMap_.find(anchor);
  if (iter == tensorMap_.cend()) {
    return false;  // Not found anchor.
  }
  auto listIter = tensorList_.emplace(iter->second, node);
  (void)tensorMap_.emplace(node, listIter);
  return true;
}

bool GraphPassManager::OrderedNodes::Append(const ALTensor *node) {
  if (tensorMap_.find(node) != tensorMap_.cend()) {
    return false;
  }
  auto iter = tensorList_.emplace(tensorList_.end(), node);
  (void)tensorMap_.emplace(node, iter);
  return true;
}

bool GraphPassManager::OrderedNodes::Remove(const ALTensor *node) {
  auto iter = tensorMap_.find(node);
  if (iter == tensorMap_.cend()) {
    return false;
  }
  tensorList_.erase(iter->second);
  tensorMap_.erase(iter);
  return true;
}

void GraphPassManager::OrderedNodes::Init(ALGraph *graph) {
  tensorList_.clear();
  tensorMap_.clear();
  for (ssize_t i = graph->nodeSize - 1; i >= 0; --i) {
    auto tensor = graph->node[i];
    auto iter = tensorList_.emplace(tensorList_.end(), tensor);
    (void)tensorMap_.emplace(tensor, iter);
  }
}

void GraphPassManager::OrderedNodes::Flush(ALGraph *graph) {
  graph->nodeSize = 0;
  for (auto iter = tensorList_.crbegin(); iter != tensorList_.crend(); ++iter) {
    CHECK_IF_FAIL(graph->nodeSize < DA_GRAPH_MAX_NODE);
    graph->node[graph->nodeSize] = const_cast<ALTensor *>(*iter);
    ++graph->nodeSize;
  }
}

class ManualSamplePass : public NodePass {
 public:
  ManualSamplePass() {}
  ~ManualSamplePass() = default;

  // If node is matched.
  bool Match(const ALTensor *node) override {
    node_ = node;
    LOG_OUT << "To match " << ToString(node);
    return node->op == ops::Op_add;
  };

  // Replacement node for the matched node.
  ALTensor *Replacement() override {
    return NewTensor(ops::Op_mul, const_cast<ALTensor **>(node_->input), node_->inputSize);
  };

 private:
  const ALTensor *node_{nullptr};
};

DA_REGISTER_PASS("ManualSamplePass", ManualSamplePass);
}  // namespace pass
}  // namespace ir
}  // namespace lang
