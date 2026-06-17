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

#include "compiler/pass/pass.h"

namespace lang {
namespace compiler {
namespace pass {

PreservedAnalyses PreservedAnalyses::All() {
  PreservedAnalyses analyses;
  analyses.preservesAll_ = true;
  return analyses;
}

PreservedAnalyses PreservedAnalyses::None() { return PreservedAnalyses{}; }

void PreservedAnalyses::Preserve(const std::string &name) {
  if (preservesAll_) {
    return;
  }
  preserved_.insert(name);
}

bool PreservedAnalyses::Preserves(const std::string &name) const { return preservesAll_ || preserved_.count(name) > 0; }

PassResult AnalysisPass::Run(PassContext *context) { return RunAnalysis(context); }

PassResult TransformPass::Run(PassContext *context) { return RunTransform(context); }

PassResult ModulePass::RunTransform(PassContext *context) { return RunOnModule(context); }

PassResult CodePass::RunTransform(PassContext *context) {
  PassResult result{.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  if (context == nullptr || context->codes == nullptr) {
    return result;
  }
  for (size_t i = 0; i < context->codes->size(); ++i) {
    auto codeResult = RunOnCode(context, i, &(*context->codes)[i]);
    result.changed = result.changed || codeResult.changed;
    if (codeResult.changed) {
      result.preservedAnalyses = PreservedAnalyses::None();
    }
  }
  return result;
}

void PassManager::AddModulePass(std::unique_ptr<ModulePass> pass) { passes_.emplace_back(std::move(pass)); }

void PassManager::AddCodePass(std::unique_ptr<CodePass> pass) { passes_.emplace_back(std::move(pass)); }

PassResult PassManager::Run(PassContext *context) {
  PassResult result{.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  for (auto &pass : passes_) {
    auto passResult = pass->Run(context);
    result.changed = result.changed || passResult.changed;
    if (passResult.changed) {
      result.preservedAnalyses = PreservedAnalyses::None();
    }
  }
  return result;
}

}  // namespace pass
}  // namespace compiler
}  // namespace lang
