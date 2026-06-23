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
  IntrinsicType_input,
  IntrinsicType_feedInput,
  IntrinsicType_setRawMode,
  IntrinsicType_readRaw,
  IntrinsicType_waitGroup,
};
#undef TYPE

}  // namespace intrinsic
}  // namespace vm
}  // namespace lang

#endif  // __VM_INTRINSIC_H__