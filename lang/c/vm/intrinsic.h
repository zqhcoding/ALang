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

#ifndef __VM_INTRINSIC_H__
#define __VM_INTRINSIC_H__

#include "tensor/tensor.h"

namespace lang {
namespace vm {
namespace intrinsic {

#define TYPE(t) IntrinsicType_##t,
enum IntrinsicType {
#include "lexer/literal_type.list"
  IntrinsicType_print,
  IntrinsicType_assert,
  IntrinsicType_eval,
  IntrinsicType_exec,
  IntrinsicType_readLine,
  IntrinsicType_type,
  IntrinsicType_len,
  IntrinsicType_range,
  IntrinsicType_chr,
  IntrinsicType_ord,
  IntrinsicType_abs,
  IntrinsicType_min,
  IntrinsicType_max,
  IntrinsicType_exit,
  IntrinsicType_registerExitHandler,
  IntrinsicType_input,
  IntrinsicType_feedInput,
  IntrinsicType_setRawMode,
  IntrinsicType_readRaw,
  IntrinsicType_waitGroup,
  IntrinsicType_waitAll,
  IntrinsicType_waitAny,
  IntrinsicType_channel,
  IntrinsicType_channelSelect,
  IntrinsicType_panic,
  IntrinsicType_recover,
  IntrinsicType_mutex,
  IntrinsicType_atomic,
  IntrinsicType_coScope,
  IntrinsicType_coroutines,
  IntrinsicType_println,
  IntrinsicType_eprint,
  IntrinsicType_repr,
  IntrinsicType_isinstance,
  IntrinsicType_hasattr,
  IntrinsicType_getattr,
  IntrinsicType_setattr,
  IntrinsicType_delattr,
  IntrinsicType_hash,
  IntrinsicType_id,
  IntrinsicType_hex,
  IntrinsicType_oct,
  IntrinsicType_bin,
  IntrinsicType_sorted,
  IntrinsicType_reversed,
  IntrinsicType_enumerate,
  IntrinsicType_zip,
  IntrinsicType_map,
  IntrinsicType_filter,
  IntrinsicType_sum,
  IntrinsicType_iter,
  IntrinsicType_next,
  IntrinsicType_callable,
  IntrinsicType_dir,
  IntrinsicType_vars,
  IntrinsicType_open,
  IntrinsicType_format,
  IntrinsicType_any,
  IntrinsicType_all,
  IntrinsicType_weakref,
  IntrinsicType_WeakKeyDict,
  IntrinsicType_WeakValueDict,
  IntrinsicType_WeakDict,
  IntrinsicType_WeakSet,
  IntrinsicType_reload,
  IntrinsicType_traceback,
};
#undef TYPE

}  // namespace intrinsic
}  // namespace vm
}  // namespace lang

#endif  // __VM_INTRINSIC_H__