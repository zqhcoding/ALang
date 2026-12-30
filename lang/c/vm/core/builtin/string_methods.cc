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

// Builtin string methods (VM::HandleStringMethod and its exclusive
// helpers), extracted verbatim from vm.cc.

#include "vm/vm.h"

#include "common/spell.h"
#include "vm/core/builtin/method_names.h"

#include <string>
#include <vector>
#include "common/logger.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace lang {
namespace vm {

bool VM::ReplaceEscapeStr(std::string &dst) {
  constexpr auto escapeSize = 4;
  const char *escapes[] = {"\\\\", "\\n", "\\r", "\\t"};
  const char *results[] = {"\\", "\n", "\r", "\t"};
  std::string::size_type pos = 0;
  for (EVER) {
    pos = dst.find('\\', pos);
    if (pos == std::string::npos) {
      return true;
    }
    if (pos + 1 == dst.size()) {  // Meet a last '\'
      return false;
    }
    std::string::size_type oldPos = pos;
    for (size_t i = 0; i < escapeSize; ++i) {
      auto escChar = escapes[i][1];
      if (dst[pos + 1] == escChar) {
        dst.replace(pos, strlen(escapes[i]), results[i]);
        LOG_D << "replace " << escapes[i] << " with " << results[i];
        pos += strlen(results[i]);
        break;
      }
    }
    if (oldPos == pos) {  // Not match any escape.
      return false;
    }
  }
  return true;
}

// Execute class initialization instructions (called by NewObject)
// UTF-8 character length from start byte. Accepts any char-based string
// (std::string or GcStrData) via std::string_view. Validation-aware
// (ValidSeqLenAt): a truncated/malformed multi-byte lead counts as ONE
// codepoint so iteration stays in sync with len()/s[i] on strings carrying
// raw invalid bytes.
static size_t CharLen(std::string_view str, size_t pos) { return ValidSeqLenAt(str, pos); }

// Slicing uses codepoint indices directly, so there's no need to backtrack
// byte positions to char boundaries. CodepointToByteIndex/Utf8CharByteLen
// (in gc.h) serve this purpose.

// Handle string method dispatch
Slot VM::HandleStringMethod(GcString *gs, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  // Avoid per-call string copy (hot in starts_ends/trim_count benchmarks):
  // operate directly on the GcString's storage via a const reference.
  static const GcStrData kEmpty;
  const GcStrData &strVal = gs ? gs->data : kEmpty;
  Slot result;

  if (method == "upper") {
    // GcStrData locals keep result buffers slab-backed (reused on free) instead
    // of churning the global allocator (ASan quarantine growth).
    GcStrData upperStr;
    upperStr.reserve(strVal.size());
    for (char c : strVal) {
      unsigned char uc = static_cast<unsigned char>(c);
      if (uc < 128) {
        upperStr += static_cast<char>(std::toupper(uc));
      } else {
        upperStr += c;
      }
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(upperStr)));
  } else if (method == "lower") {
    GcStrData lowerStr;
    lowerStr.reserve(strVal.size());
    for (char c : strVal) {
      unsigned char uc = static_cast<unsigned char>(c);
      if (uc < 128) {
        lowerStr += static_cast<char>(std::tolower(uc));
      } else {
        lowerStr += c;
      }
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(lowerStr)));
  } else if (method == "trim") {
    size_t startPos = strVal.find_first_not_of(" \t\n\r\f\v");
    size_t endPos = strVal.find_last_not_of(" \t\n\r\f\v");
    if (startPos == std::string::npos) {
      result = Slot::InternedString(stringPool_.Intern(""));
    } else {
      GcStrData trimmed = strVal.substr(startPos, endPos - startPos + 1);
      result = Slot::String(stringPool_.StoreUnique(std::move(trimmed)));
    }
  } else if (method == "find") {
    // str.find(sub[, startPos]) - returns CODEPOINT index of the
    // first occurrence. startPos is also a
    // codepoint index. Returns -1 if not found.
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.find() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t startCp = 0;
    if (args.size() >= 2 && args[1].Type() == SlotInt) {
      int64_t startRaw = args[1].GetInt();
      if (startRaw < 0) {
        // Negative start wraps from the end like every other index form.
        startRaw += static_cast<int64_t>(gs->CodepointCount());
        if (startRaw < 0) {
          startRaw = 0;
        }
      }
      startCp = static_cast<size_t>(startRaw);
      if (startCp > gs->CodepointCount()) {
        startCp = gs->CodepointCount();
      }
    }
    size_t startByte = CodepointToByteIndex(strVal, startCp);
    const GcString *needleGs = args[0].GetString();
    size_t pos = strVal.find(needleGs->data.data(), startByte, needleGs->data.size());
    if (pos == std::string::npos) {
      result = Slot::Int(-1);
    } else {
      result = Slot::Int(static_cast<ssize_t>(ByteToCodepointIndex(strVal, pos)));
    }
  } else if (method == "rfind") {
    // str.rfind(sub) - returns CODEPOINT index of last occurrence.
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.rfind() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcString *needleGs = args[0].GetString();
    size_t pos = strVal.rfind(needleGs->data.data(), strVal.size(), needleGs->data.size());
    if (pos == std::string::npos) {
      result = Slot::Int(-1);
    } else {
      result = Slot::Int(static_cast<ssize_t>(ByteToCodepointIndex(strVal, pos)));
    }
  } else if (method == "rFind") {
    throw AttributeError("'rFind' is incorrect, use 'rfind'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "contains") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.contains() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    // Length-aware search: bind the needle's buffer directly so embedded
    // NUL bytes are not truncated at the first NUL (c_str() semantics).
    const GcStrData &needle = args[0].GetString()->data;
    result = Slot::Bool(strVal.find(needle.data(), 0, needle.size()) != std::string::npos);
  } else if (method == "startsWith") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.startsWith() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &prefix = args[0].GetString()->data;
    result = Slot::Bool((strVal.size() >= prefix.size()) &&
                        (strVal.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0));
  } else if (method == "startswith") {
    throw AttributeError("'startswith' is incorrect, use 'startsWith'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "endsWith") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.endsWith() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &suffix = args[0].GetString()->data;
    result =
      Slot::Bool((strVal.size() >= suffix.size()) &&
                 (strVal.compare(strVal.size() - suffix.size(), suffix.size(), suffix.data(), suffix.size()) == 0));
  } else if (method == "endswith") {
    throw AttributeError("'endswith' is incorrect, use 'endsWith'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "replace") {
    if (args.size() != 2 || args[0].Type() != SlotString || args[1].Type() != SlotString) {
      throw TypeError("str.replace() requires exactly two string arguments", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &oldStr = args[0].GetString()->data;
    const GcStrData &newStr = args[1].GetString()->data;
    if (oldStr.empty()) {
      // Empty search string: insert the replacement between every character
      // (and at both ends), matching Python/JS/Java/C#/Kotlin.
      GcStrData replaced;
      replaced.append(newStr);
      for (size_t i = 0; i < strVal.size();) {
        size_t clen = CharLen(strVal, i);
        replaced.append(strVal, i, clen);
        replaced.append(newStr);
        i += clen;
      }
      result = Slot::String(stringPool_.StoreUnique(std::move(replaced)));
      return result;
    }
    GcStrData replaced;
    size_t pos = 0;
    size_t lastPos = 0;
    while ((pos = strVal.find(oldStr, lastPos)) != std::string::npos) {
      replaced.append(strVal, lastPos, pos - lastPos);
      replaced.append(newStr);
      lastPos = pos + oldStr.size();
    }
    replaced.append(strVal, lastPos);
    result = Slot::String(stringPool_.StoreUnique(std::move(replaced)));
  } else if (method == "split") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.split() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &delim = args[0].GetString()->data;
    Object *splitObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(splitObj));
    GcCollector::TempRootGuard splitObjGuard(reinterpret_cast<GcHeader *>(splitObj));
    splitObj->className = "list";
    splitObj->classCodeIndex = 0;
    List *splitData = GcNew<List>();
    splitObj->SetListData(splitData);
    splitData->intMode = false;

    if (delim.empty()) {
      // Split into UTF-8 characters (not bytes)
      for (size_t i = 0; i < strVal.size();) {
        size_t clen = CharLen(strVal, i);
        if (i + clen > strVal.size()) {
          clen = strVal.size() - i;
        }
        Slot elem = Slot::String(stringPool_.StoreUnique(strVal.substr(i, clen)));
        splitData->elements.emplace_back(std::move(elem));
        i += clen;
      }
    } else {
      size_t pos = 0;
      size_t lastPos = 0;
      while ((pos = strVal.find(delim, lastPos)) != std::string::npos) {
        GcStrData part = strVal.substr(lastPos, pos - lastPos);
        Slot elem = Slot::String(stringPool_.StoreUnique(std::move(part)));
        splitData->elements.emplace_back(std::move(elem));
        lastPos = pos + delim.size();
      }
      // Last part
      GcStrData part = strVal.substr(lastPos);
      Slot elem = Slot::String(stringPool_.StoreUnique(std::move(part)));
      splitData->elements.emplace_back(std::move(elem));
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(splitData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(splitData->elements.size()));
    splitObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(splitObj);
    GcUnref(reinterpret_cast<GcHeader *>(splitObj));
  } else if (method == "repeat") {
    if (args.empty() || args[0].Type() != SlotInt) {
      throw TypeError("str.repeat() requires an integer argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t n = args[0].GetInt();
    if (n <= 0) {
      result = Slot::InternedString(stringPool_.Intern(""));
    } else {
      GcStrData repeated;
      repeated.reserve(strVal.size() * static_cast<size_t>(n));
      for (ssize_t i = 0; i < n; ++i) {
        repeated += strVal;
      }
      result = Slot::String(stringPool_.StoreUnique(std::move(repeated)));
    }
  } else if (method == "reverse") {
    GcStrData reversed;
    size_t pos = strVal.size();
    while (pos > 0) {
      size_t charEnd = pos;
      --pos;
      // Backtrack to start byte of current character
      while (pos > 0) {
        unsigned char c = static_cast<unsigned char>(strVal[pos]);
        if (!(c >= 0x80 && c <= 0xBF)) {
          break;
        }
        --pos;
      }
      reversed += strVal.substr(pos, charEnd - pos);
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(reversed)));
  } else if (method == "count") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("str.count() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &sub = args[0].GetString()->data;
    if (sub.empty()) {
      // Empty substring: return codepoint count + 1 (empty match before,
      // between, and after every codepoint).
      result = Slot::Int(static_cast<ssize_t>((gs ? gs->CodepointCount() : 0) + 1));
    } else {
      ssize_t cnt = 0;
      size_t pos = 0;
      while ((pos = strVal.find(sub, pos)) != std::string::npos) {
        ++cnt;
        pos += sub.size();
      }
      result = Slot::Int(cnt);
    }
  } else if (method == "strip") {
    if (args.empty()) {
      // No-arg strip(): trim leading+trailing whitespace (same set as
      // str.trim(); the with-arg form strips a literal prefix).
      size_t startPos = strVal.find_first_not_of(" \t\n\r\f\v");
      size_t endPos = strVal.find_last_not_of(" \t\n\r\f\v");
      if (startPos == std::string::npos) {
        result = Slot::InternedString(stringPool_.Intern(""));
      } else {
        GcStrData trimmed = strVal.substr(startPos, endPos - startPos + 1);
        result = Slot::String(stringPool_.StoreUnique(std::move(trimmed)));
      }
    } else {
      if (args[0].Type() != SlotString) {
        throw TypeError("str.strip() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const GcStrData &prefix = args[0].GetString()->data;
      if (strVal.size() >= prefix.size() && strVal.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0) {
        GcStrData stripped = strVal.substr(prefix.size());
        result = Slot::String(stringPool_.StoreUnique(std::move(stripped)));
      } else {
        return Slot::String(gs);
      }
    }
  } else if (method == "lstrip") {
    if (args.empty()) {
      // No-arg lstrip(): trim leading whitespace.
      size_t startPos = strVal.find_first_not_of(" \t\n\r\f\v");
      if (startPos == std::string::npos) {
        result = Slot::InternedString(stringPool_.Intern(""));
      } else {
        GcStrData trimmed = strVal.substr(startPos);
        result = Slot::String(stringPool_.StoreUnique(std::move(trimmed)));
      }
    } else {
      if (args[0].Type() != SlotString) {
        throw TypeError("str.lstrip() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const GcStrData &prefix = args[0].GetString()->data;
      if (strVal.size() >= prefix.size() && strVal.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0) {
        GcStrData stripped = strVal.substr(prefix.size());
        result = Slot::String(stringPool_.StoreUnique(std::move(stripped)));
      } else {
        return Slot::String(gs);
      }
    }
  } else if (method == "rstrip") {
    if (args.empty()) {
      // No-arg rstrip(): trim trailing whitespace.
      size_t endPos = strVal.find_last_not_of(" \t\n\r\f\v");
      if (endPos == std::string::npos) {
        result = Slot::InternedString(stringPool_.Intern(""));
      } else {
        GcStrData trimmed = strVal.substr(0, endPos + 1);
        result = Slot::String(stringPool_.StoreUnique(std::move(trimmed)));
      }
    } else {
      if (args[0].Type() != SlotString) {
        throw TypeError("str.rstrip() requires a string argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const GcStrData &suffix = args[0].GetString()->data;
      if (strVal.size() >= suffix.size() &&
          strVal.compare(strVal.size() - suffix.size(), suffix.size(), suffix.data(), suffix.size()) == 0) {
        GcStrData stripped = strVal.substr(0, strVal.size() - suffix.size());
        result = Slot::String(stringPool_.StoreUnique(std::move(stripped)));
      } else {
        return Slot::String(gs);
      }
    }
  } else if (method == "rStrip") {
    throw AttributeError("'rStrip' is incorrect, use 'rstrip'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "char") {
    // str.char(i) - return complete UTF-8 character at codepoint index i.
    // Identical to s[i] (kept as a method-form alias for callers that
    // prefer method syntax).
    if (args.size() < 1 || args[0].Type() != SlotInt) {
      throw TypeError("str.char() requires an integer argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t strLen = static_cast<ssize_t>(gs ? gs->CodepointCount() : 0);
    ssize_t index = args[0].GetInt();
    if (index < 0) {
      index += strLen;
    }
    if (index < 0 || index >= strLen) {
      throw IndexError("str.char() index out of bounds: " + std::to_string(index), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    size_t uindex = static_cast<size_t>(index);
    size_t bytePos = CodepointToByteIndex(strVal, uindex);
    size_t clen = ValidSeqLenAt(strVal, bytePos);
    if (clen == 0) {
      clen = 1;
    }
    if (bytePos + clen > strVal.size()) {
      clen = strVal.size() - bytePos;
    }
    result = Slot::String(stringPool_.StoreUnique(strVal.substr(bytePos, clen)));
  } else if (method == "byte") {
    // str.byte(i) - return the byte value (0-255) of the UTF-8 byte at byte
    // position i. byte positions run over the raw UTF-8 encoding, not
    // codepoints (use s[i] for codepoint access).
    if (args.size() < 1 || args[0].Type() != SlotInt) {
      throw TypeError("str.byte() requires an integer argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t byteLen = static_cast<ssize_t>(strVal.size());
    ssize_t index = args[0].GetInt();
    if (index < 0) {
      index += byteLen;
    }
    if (index < 0 || index >= byteLen) {
      throw IndexError("str.byte() index out of bounds: " + std::to_string(index), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    result = Slot::Int(static_cast<unsigned char>(strVal[static_cast<size_t>(index)]));
  } else if (method == "bytes") {
    // str.bytes() - return a bytes object containing the raw UTF-8 encoding.
    auto *gb = GcNew<GcBytes>(strVal);
    result = Slot::Bytes(gb);
  } else if (method == "slice") {
    // str.slice(start[, end[, step]) - functional alternative to str[start:end:step] syntax.
    // start/end are CODEPOINT indices.
    // Mirrors InstLoadSlice semantics. Step iterates codepoints, not bytes.
    ssize_t strLen = static_cast<ssize_t>(gs ? gs->CodepointCount() : 0);
    ssize_t step = 1;
    if (args.size() >= 3) {
      if (args[2].Type() != SlotInt) {
        throw TypeError("slice step must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      step = args[2].GetInt();
    }
    if (args.size() >= 2 && args[1].Type() != SlotInt) {
      throw TypeError("slice end must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (args.size() >= 1 && args[0].Type() != SlotInt) {
      throw TypeError("slice start must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (step == 0) {
      throw ValueError("slice step cannot be zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }

    ssize_t start;
    if (args.size() >= 1 && args[0].Type() == SlotInt) {
      start = args[0].GetInt();
      if (start < 0) {
        start += strLen;
      }
    } else {
      start = step > 0 ? 0 : strLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > strLen) {
        start = strLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= strLen) {
        start = strLen - 1;
      }
    }

    ssize_t end;
    if (args.size() >= 2 && args[1].Type() == SlotInt) {
      end = args[1].GetInt();
      if (end < 0) {
        end += strLen;
      }
    } else {
      end = step > 0 ? strLen : -1;
    }
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > strLen) {
        end = strLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > strLen) {
        end = strLen;
      }
    }

    GcStrData sliceStr;
    if (step > 0 && start < end) {
      // Forward iteration by codepoint.
      size_t bytePos = CodepointToByteIndex(strVal, static_cast<size_t>(start));
      size_t cp = static_cast<size_t>(start);
      while (cp < static_cast<size_t>(end) && bytePos < strVal.size()) {
        size_t clen = ValidSeqLenAt(strVal, bytePos);
        if (clen == 0) {
          clen = 1;
        }
        if (bytePos + clen > strVal.size()) {
          clen = strVal.size() - bytePos;
        }
        sliceStr.append(strVal.data() + bytePos, clen);
        bytePos += clen;
        ++cp;
        for (ssize_t skip = step - 1; skip > 0 && cp < static_cast<size_t>(end) && bytePos < strVal.size(); --skip) {
          size_t skipLen = ValidSeqLenAt(strVal, bytePos);
          if (skipLen == 0) {
            skipLen = 1;
          }
          bytePos += skipLen;
          ++cp;
        }
      }
    } else if (step < 0 && start > end) {
      // Reverse iteration: collect (pos, len) spans for codepoints in
      // (end, start], then iterate that list in reverse stepping by |step|.
      size_t startCp = static_cast<size_t>(start);
      size_t endCp = static_cast<size_t>(end);
      size_t lowerCp = endCp + 1;
      size_t upperCp = startCp;
      size_t totalChars = (upperCp >= lowerCp && upperCp < static_cast<size_t>(strLen)) ? (upperCp - lowerCp + 1) : 0;
      if (totalChars > 0) {
        struct CharSpan {
          size_t pos;
          size_t len;
        };
        CharSpan *spans = nullptr;
        try {
          spans = new CharSpan[totalChars];
        } catch (...) {
          spans = nullptr;
        }
        if (spans != nullptr) {
          size_t bytePos = 0;
          size_t cp = 0;
          size_t spanIdx = 0;
          while (cp <= upperCp && bytePos < strVal.size() && spanIdx < totalChars) {
            size_t clen = ValidSeqLenAt(strVal, bytePos);
            if (clen == 0) {
              clen = 1;
            }
            if (bytePos + clen > strVal.size()) {
              clen = strVal.size() - bytePos;
            }
            if (cp >= lowerCp) {
              spans[spanIdx].pos = bytePos;
              spans[spanIdx].len = clen;
              ++spanIdx;
            }
            bytePos += clen;
            ++cp;
          }
          ssize_t stepMag = -step;
          for (ssize_t i = static_cast<ssize_t>(totalChars) - 1; i >= 0; i -= stepMag) {
            const CharSpan &span = spans[static_cast<size_t>(i)];
            sliceStr.append(strVal.data() + span.pos, span.len);
          }
          delete[] spans;
        }
      }
    }

    if (sliceStr.empty()) {
      result = Slot::InternedString(stringPool_.Intern(""));
    } else {
      result = Slot::String(stringPool_.StoreUnique(std::move(sliceStr)));
    }
  } else {
    if (method == "len") {
      throw AttributeError("'len' is a property, not a method -- use '.len' without parentheses", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (method == "length") {
      // Strings expose the size as '.len'; guiding a caller to '.length'
      // used to loop into a second error because no such property exists.
      throw AttributeError("'length' is not a string property or method -- use '.len'", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    throw AttributeError(al::AppendSuggestion("unknown string method '" + method + "'",
                                              al::SuggestName(method, al::CandidatesFrom(lang::vm::kStringMethods))),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  return result;
}

}  // namespace vm
}  // namespace lang
