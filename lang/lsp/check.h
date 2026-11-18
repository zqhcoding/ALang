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

#ifndef __LSP_CHECK_H__
#define __LSP_CHECK_H__

#include <string>

namespace lang {
namespace lsp {

// `als --check <file>`: parse (recovery on) and print one JSON array of
// diagnostics to stdout:
//   [{"file":..., "line":1-based, "col":1-based, "len":bytes,
//     "severity":"error"|"warning", "message":...}, ...]
// With `semantic` a clean parse additionally runs the compiler pass.
// Returns 1 when any error diagnostic was produced, 0 otherwise.
int RunCheck(const std::string &path, bool semantic, bool strict = false);

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_CHECK_H__
