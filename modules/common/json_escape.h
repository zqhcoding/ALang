#ifndef __MODULE_JSON_ESCAPE_H__
#define __MODULE_JSON_ESCAPE_H__

#include <cstdio>
#include <string>

// JSON string escaping for hand-built JSON text. A JSON string never carries
// a raw control character (U+0000..U+001F): quote and backslash are escaped,
// the four short escapes are used where JSON defines them, and every other
// control character is written as \u00XX. Every hand-built JSON field that
// embeds a runtime string (an executable path, a command line, an argv
// entry) goes through this function, so a value holding a tab or a carriage
// return cannot corrupt the event line a host parses.
inline std::string ModuleJsonEscape(const std::string &s) {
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

inline std::string ModuleJsonString(const std::string &s) { return "\"" + ModuleJsonEscape(s) + "\""; }

#endif  // __MODULE_JSON_ESCAPE_H__
