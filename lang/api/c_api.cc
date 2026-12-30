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
#include "c_api.h"

#include "compiler/cache/module_path.h"

#include <cstring>
#include <iostream>

#ifdef __cplusplus
extern "C" {
#endif
Callable *LANG_API_Compile(const char *source, bool graph, bool dump) {
  if (source == nullptr) {
    LOG_E << "no source code.";
    exit(EXIT_FAILURE);
  }
  LOG_D << "source:\n" << source;
  constexpr auto pythonDef = "def";
  const char *functionStr = strstr(source, pythonDef);
  if (functionStr == nullptr) {
    LOG_E << "keyword 'def' not found.";
    exit(EXIT_FAILURE);
  }

  auto lexer = lang::lexer::Lexer(functionStr);
  if (dump) {
    lexer.Dump();
  }

  auto parser = lang::parser::Parser(&lexer);
  parser.ParseCode();
  if (dump) {
    parser.DumpAst();
  }

  auto compiler = lang::compiler::Compiler(&parser, true, graph);  // delete by user.
  compiler.Compile();
  if (dump) {
    compiler.Dump();
  }

  auto vm = new lang::vm::VM(&compiler, true);
  LOG_D << "Return callable: " << vm;
  return vm;
}

void LANG_API_SetBytecodeCacheEnabled(bool enabled) { lang::compiler::Compiler::SetBytecodeCacheEnabled(enabled); }

void LANG_API_SetBytecodeCacheRoot(const char *root) {
  lang::compiler::SetModuleCacheRoot(root == nullptr ? std::string() : std::string(root));
}

void LANG_API_SetDeterministicClock(Callable *callable, int64_t wallEpochNs, int64_t monoStartNs) {
  CHECK_IF_NULL(callable);
  callable->SetDeterministicRuntime(true);
  callable->SetDeterministicClock(wallEpochNs, monoStartNs);
}

void LANG_API_AdvanceTime(Callable *callable, int64_t milliseconds) {
  CHECK_IF_NULL(callable);
  callable->AdvanceTime(milliseconds);
}

void LANG_API_Pump(Callable *callable) {
  CHECK_IF_NULL(callable);
  callable->Pump();
}

void LANG_API_SetRandomSeed(Callable *callable, uint64_t seed) {
  CHECK_IF_NULL(callable);
  callable->SetRandomSeed(seed);
}

void LANG_API_SetTempRoot(Callable *callable, const char *root) {
  CHECK_IF_NULL(callable);
  callable->SetTempRoot(root == nullptr ? std::string() : std::string(root));
}

void LANG_API_SetCacheRoot(Callable *callable, const char *root) {
  CHECK_IF_NULL(callable);
  callable->SetCacheRoot(root == nullptr ? std::string() : std::string(root));
}

void LANG_API_SetPolicySource(Callable *callable, const char *source) {
  CHECK_IF_NULL(callable);
  callable->SetPolicySource(source == nullptr ? std::string() : std::string(source));
}

void LANG_API_SetPolicyLocked(Callable *callable, bool locked) {
  CHECK_IF_NULL(callable);
  callable->SetPolicyLocked(locked);
}
#ifdef __cplusplus
}
#endif

Result LANG_API_Run(Callable *callable, const std::vector<Argument> &args) {
  CHECK_IF_NULL(callable);
  LOG_D << "Run callable: " << callable;
  return callable->Run(args);
}
