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

#ifndef __API_C_API_H__
#define __API_C_API_H__

#include "common/visible.h"
#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "tensor/tensor.h"
#include "vm/vm.h"

using Callable = lang::vm::VM;
using Argument = lang::vm::Argument;
using Result = lang::vm::Result;
using Tensor = lang::tensor::ALTensor;

#ifdef __cplusplus
extern "C" {
#endif
/// \brief Compile the source code with the ALang compiler, and return a callable.
/// \param[in] source The source code string.
/// \param[in] graph If force use graph mode.
/// \param[in] dump If dump the compiler information.
/// \return A callable object, which should be freed by user outside.
AL_API Callable *LANG_API_Compile(const char *source, bool graph, bool dump);
#ifdef __cplusplus
}
#endif

/// \brief Run the callable object returned from 'LANG_API_Compile()'.
/// \param[in] callable The callable object.
/// \param[in] args The arguments.
/// \return The result of running callable.
AL_API Result LANG_API_Run(Callable *callable, const std::vector<Argument> &args);
#endif  // __API_C_API_H__