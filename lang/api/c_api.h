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

#include <cstdint>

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

/// Configure bytecode caching for subsequent LANG_API_Compile calls.
///
/// The setting is process-wide because the compiler cache and module loader
/// share process-wide state. Hosts should set it before compiling a program.
AL_API void LANG_API_SetBytecodeCacheEnabled(bool enabled);

/// Redirect bytecode caches for subsequent LANG_API_Compile calls.
///
/// Passing nullptr or an empty string restores the default cache location.
AL_API void LANG_API_SetBytecodeCacheRoot(const char *root);

/// Inject the deterministic clock used by subsequent execution of callable.
AL_API void LANG_API_SetDeterministicClock(Callable *callable, int64_t wallEpochNs, int64_t monoStartNs);

/// Advance the callable's virtual clock and wake due timers and waiters.
AL_API void LANG_API_AdvanceTime(Callable *callable, int64_t milliseconds);

/// Pump the callable's virtual event loop once.
AL_API void LANG_API_Pump(Callable *callable);

/// Set the callable-local random seed used by random-producing modules.
AL_API void LANG_API_SetRandomSeed(Callable *callable, uint64_t seed);

/// Configure verification roots on an already compiled callable.
AL_API void LANG_API_SetTempRoot(Callable *callable, const char *root);
AL_API void LANG_API_SetCacheRoot(Callable *callable, const char *root);

/// Record the source and lock state of an injected policy.
AL_API void LANG_API_SetPolicySource(Callable *callable, const char *source);
AL_API void LANG_API_SetPolicyLocked(Callable *callable, bool locked);
#ifdef __cplusplus
}
#endif

/// \brief Run the callable object returned from 'LANG_API_Compile()'.
/// \param[in] callable The callable object.
/// \param[in] args The arguments.
/// \return The result of running callable.
AL_API Result LANG_API_Run(Callable *callable, const std::vector<Argument> &args);
#endif  // __API_C_API_H__
