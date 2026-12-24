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

#ifndef __COMMON_JSON_ESCAPE_H__
#define __COMMON_JSON_ESCAPE_H__

#include <cstdio>
#include <string>

namespace lang {
// JSON string escaping for hand-built JSON text. A JSON string never carries
// a raw control character (U+0000..U+001F): quote and backslash are escaped,
// the four short escapes are used where JSON defines them, and every other
// control character is written as \u00XX. Every hand-built JSON field that
// embeds a runtime string goes through this function, so a value holding a
// tab or a carriage return cannot corrupt the line a host parses.
inline std::string JsonEscape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
          out += buf;
        } else {
          out += c;
        }
        break;
    }
  }
  return out;
}

inline std::string JsonString(const std::string &s) { return "\"" + JsonEscape(s) + "\""; }

}  // namespace lang

#endif  // __COMMON_JSON_ESCAPE_H__
