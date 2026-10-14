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

#ifndef __LANG_C_PASS_PASS_H__
#define __LANG_C_PASS_PASS_H__

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "common/stable_vector.h"
#include "compiler/compiler.h"

namespace lang {
namespace compiler {
namespace pass {

struct PassContext {
  std::string filename;
  // Stable addresses: the passes hold Code& across nested compiles.
  vm::StableVector<compiler::Code> *codes{nullptr};
};

class PreservedAnalyses {
 public:
  static PreservedAnalyses All();
  static PreservedAnalyses None();

  void Preserve(const std::string &name);
  bool Preserves(const std::string &name) const;
  bool PreservesAll() const { return preservesAll_; }

 private:
  bool preservesAll_{false};
  std::set<std::string> preserved_;
};

struct PassResult {
  bool changed{false};
  PreservedAnalyses preservedAnalyses{PreservedAnalyses::All()};
};

class Pass {
 public:
  virtual ~Pass() = default;
  virtual const char *Name() const = 0;
};

class AnalysisPass : public Pass {
 public:
  PassResult Run(PassContext *context);

 protected:
  virtual PassResult RunAnalysis(PassContext *context) = 0;
};

class TransformPass : public Pass {
 public:
  PassResult Run(PassContext *context);

 protected:
  virtual PassResult RunTransform(PassContext *context) = 0;
};

class ModulePass : public TransformPass {
 protected:
  PassResult RunTransform(PassContext *context) override;
  virtual PassResult RunOnModule(PassContext *context) = 0;
};

class CodePass : public TransformPass {
 protected:
  PassResult RunTransform(PassContext *context) override;
  virtual PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) = 0;
};

class PassManager {
 public:
  void AddModulePass(std::unique_ptr<ModulePass> pass);
  void AddCodePass(std::unique_ptr<CodePass> pass);
  PassResult Run(PassContext *context);

 private:
  std::vector<std::unique_ptr<TransformPass>> passes_;
};

}  // namespace pass
}  // namespace compiler
}  // namespace lang

#endif  // __LANG_C_PASS_PASS_H__
