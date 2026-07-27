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

#ifndef __LANG_C_PASS_BYTECODE_PASSES_H__
#define __LANG_C_PASS_BYTECODE_PASSES_H__

#include "compiler/pass/pass.h"

namespace lang {
namespace compiler {
namespace pass {

class IncLocalFusionPass : public CodePass {
 public:
  const char *Name() const override { return "IncLocalFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class BinaryConstFusionPass : public CodePass {
 public:
  const char *Name() const override { return "BinaryConstFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class CompareJumpFusionPass : public CodePass {
 public:
  const char *Name() const override { return "CompareJumpFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class ReturnFusionPass : public CodePass {
 public:
  const char *Name() const override { return "ReturnFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class ArithLocalFusionPass : public CodePass {
 public:
  const char *Name() const override { return "ArithLocalFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class ArithAugLocalFusionPass : public CodePass {
 public:
  const char *Name() const override { return "ArithAugLocalFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class CompareLocalLocalFusionPass : public CodePass {
 public:
  const char *Name() const override { return "CompareLocalLocalFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class TailCallOptimizationPass : public CodePass {
 public:
  const char *Name() const override { return "TailCallOptimizationPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class StoreLocalFastPass : public CodePass {
 public:
  const char *Name() const override { return "StoreLocalFastPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class AttrImmFusionPass : public CodePass {
 public:
  const char *Name() const override { return "AttrImmFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class TypeSpecializeBinaryPass : public CodePass {
 public:
  const char *Name() const override { return "TypeSpecializeBinaryPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class CallMethodImmFusionPass : public CodePass {
 public:
  const char *Name() const override { return "CallMethodImmFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class LoadLocalAttrImmFusionPass : public CodePass {
 public:
  const char *Name() const override { return "LoadLocalAttrImmFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class LoadLocalStoreAttrImmFusionPass : public CodePass {
 public:
  const char *Name() const override { return "LoadLocalStoreAttrImmFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

class LoadAttrReturnFusionPass : public CodePass {
 public:
  const char *Name() const override { return "LoadAttrReturnFusionPass"; }

 protected:
  PassResult RunOnCode(PassContext *context, size_t codeIndex, compiler::Code *code) override;
};

}  // namespace pass
}  // namespace compiler
}  // namespace lang

#endif  // __LANG_C_PASS_BYTECODE_PASSES_H__
