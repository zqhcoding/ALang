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

// Builtin bytes methods (VM::HandleBytesMethod and the shared
// DecodeUtf8Bytes helper), extracted verbatim from vm.cc.

#include "vm/vm.h"

#include "common/spell.h"
#include "vm/core/builtin/method_names.h"
#include "common/logger.h"
#include "builtin_internal.h"

#include <string_view>

namespace lang {
namespace vm {

// Decode a UTF-8 byte sequence into a string. In "replace" mode invalid
// bytes become U+FFFD; in "strict" mode the first invalid sequence throws.
// Returns false if strict mode hit an invalid byte (caller throws).
bool DecodeUtf8Bytes(const std::string_view &raw, GcStrData &out, bool strict, int errors) {
  size_t i = 0;
  const size_t len = raw.size();
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(raw[i]);
    if (c < 0x80) {
      out += static_cast<char>(c);
      ++i;
      continue;
    }
    size_t seqLen = Utf8CharByteLen(raw, i);
    bool valid = seqLen >= 2 && i + seqLen <= len;
    if (valid) {
      // Validate continuation bytes and overlong/surrogate encoding.
      for (size_t k = 1; k < seqLen; ++k) {
        unsigned char cc = static_cast<unsigned char>(raw[i + k]);
        if (cc < 0x80 || cc > 0xBF) {
          valid = false;
          break;
        }
      }
      if (valid) {
        unsigned char c0 = c;
        if (seqLen == 2) {
          valid = c0 >= 0xC2;  // reject overlong 0xC0/0xC1
        } else if (seqLen == 3) {
          unsigned char c1 = static_cast<unsigned char>(raw[i + 1]);
          valid = !(c0 == 0xE0 && c1 < 0xA0) &&  // reject overlong
                  !(c0 == 0xED && c1 > 0x9F);    // reject surrogate D800-DFFF
        } else if (seqLen == 4) {
          unsigned char c1 = static_cast<unsigned char>(raw[i + 1]);
          valid = c0 <= 0xF4 &&                  // reject > U+10FFFF heads (F5-F7, RFC 3629)
                  !(c0 == 0xF0 && c1 < 0x90) &&  // reject overlong
                  !(c0 == 0xF4 && c1 > 0x8F);    // reject > U+10FFFF
        }
      }
    }
    if (valid) {
      out.append(raw.data() + i, seqLen);
      i += seqLen;
    } else if (strict) {
      return false;
    } else if (errors == 2) {
      // ignore: drop the invalid byte instead of emitting the replacement
      // character (bytes.decode(..., "ignore") used to behave as replace).
      ++i;
    } else {
      out += "\xEF\xBF\xBD";  // U+FFFD
      ++i;
    }
  }
  return true;
}

// Handle bytes method dispatch (decode, hex).
Slot VM::HandleBytesMethod(GcBytes *gb, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  static const GcStrData kEmpty;
  const GcStrData &data = gb != nullptr ? gb->data : kEmpty;
  Slot result;

  if (method == "decode") {
    std::string_view raw(data.data(), data.size());
    bool strict = false;
    bool ignoreMode = false;
    if (!args.empty()) {
      const Slot &encoding = args[0];
      if (encoding.IsString()) {
        std::string_view enc(encoding.GetString()->data.data(), encoding.GetString()->data.size());
        if (enc == "strict") {
          strict = true;
        } else if (enc != "utf-8" && enc != "utf8" && enc != "replace") {
          throw ValueError("unknown encoding '" + std::string(enc) + "' for bytes.decode, only utf-8 is supported",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
      }
      if (args.size() > 1) {
        const Slot &mode = args[1];
        if (mode.IsString()) {
          std::string_view m(mode.GetString()->data.data(), mode.GetString()->data.size());
          if (m == "strict") {
            strict = true;
          } else if (m == "ignore") {
            ignoreMode = true;
          } else if (m != "replace") {
            throw ValueError(
              "unknown decode error mode '" + std::string(m) + "' for bytes.decode, expected replace/strict/ignore",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
        }
      }
    }
    // Mode plumbing: the validated mode strings must actually change the
    // behavior - "ignore" used to decode exactly like "replace".
    int errors = strict ? 1 : (ignoreMode ? 2 : 0);
    GcStrData decoded;
    if (!DecodeUtf8Bytes(raw, decoded, strict, errors)) {
      throw ValueError("invalid UTF-8 sequence in bytes.decode with strict mode", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(decoded)));
  } else if (method == "hex") {
    static const char kHex[] = "0123456789abcdef";
    GcStrData hexStr;
    hexStr.reserve(data.size() * 2);
    for (size_t i = 0; i < data.size(); ++i) {
      unsigned char c = static_cast<unsigned char>(data[i]);
      hexStr += kHex[c >> 4];
      hexStr += kHex[c & 0xF];
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(hexStr)));
  } else {
    throw AttributeError(al::AppendSuggestion("unknown bytes method '" + method + "'",
                                              al::SuggestName(method, al::CandidatesFrom(lang::vm::kBytesMethods))),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  return result;
}

}  // namespace vm
}  // namespace lang
