// `al --capability-scan` implementation: token-scan the script (plus one
// level of sibling .al imports) and emit a JSON capability manifest. The
// scan maps module-qualified calls onto the capability vocabulary of the
// gate (fs/net/env/run/eval/signal/native) so the output mirrors the
// --allow-* flag grammar.

#include "capability_scan.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "lexer/lexer.h"
#include "self_extract.h"

namespace lang {
namespace cli {

namespace {
using namespace lexer;

struct Need {
  std::string capability;
  std::string source;  // the call shape that requires it

  bool operator<(const Need &other) const {
    if (capability != other.capability) {
      return capability < other.capability;
    }
    return source < other.source;
  }
};

bool ReadText(const std::string &path, std::string *out) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return false;
  }
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  *out = std::move(text);
  return true;
}

// The .al sibling of an imported module, when it lives next to the current
// file (one level deep; deeper graphs are not followed).
std::string SiblingModulePath(const std::string &currentFile, const std::string &modulePath) {
  size_t slash = currentFile.find_last_of("/\\");
  std::string dir = slash == std::string::npos ? std::string(".") : currentFile.substr(0, slash);
  // Namespace = last path segment; module file = <namespace>.al next to the
  // importing file (SPEC 13.1 first search hit).
  std::string ns = modulePath;
  size_t sep = ns.find_last_of("/\\");
  if (sep != std::string::npos) {
    ns = ns.substr(sep + 1);
  }
  return dir + "/" + ns + ".al";
}

std::string JsonEscape(const std::string &s) {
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
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += c;
        }
        break;
    }
  }
  return out;
}

// Scan one file's tokens. modulePrefixes maps import-bound names to their
// module id ("fs", "os", "http.server"...); bareCalls collects unqualified
// calls that map onto capabilities (eval/exec).
void ScanTokens(const std::vector<lexer::Token> &tokens, std::map<std::string, std::string> &modulePrefixes,
                std::set<Need> &needs) {
  const size_t n = tokens.size();
  for (size_t i = 0; i < n; ++i) {
    const auto &tok = tokens[i];
    if (tok.type == lexer::TokenType_Keyword && tok.data.kw == lexer::KwId_import) {
      // import PATH[/PATH...][.symbol][: init(...)] [as ALIAS]: the head
      // ends at the first token the grammar cannot continue (newlines are
      // not tokens). segments join with '/'; the bound name is the alias or
      // the last segment (module namespace rule, SPEC 13.1).
      size_t j = i + 1;
      std::vector<std::string> segments;
      std::string alias;
      bool dotForm = false;
      for (; j < n; ++j) {
        const auto &t = tokens[j];
        if (t.type == lexer::TokenType_Identifier) {
          // Two adjacent identifiers (no '/', '.' or ':' between them) cannot
          // both belong to the import path: the second one starts the next
          // statement (newlines are not tokens, so adjacency is the boundary).
          if (!segments.empty() && tokens[j - 1].type == lexer::TokenType_Identifier) {
            break;
          }
          segments.push_back(t.name);
          continue;
        }
        if (t.type == lexer::TokenType_Operator) {
          continue;  // '/' path separators
        }
        if (t.type == lexer::TokenType_Separator && t.data.sp == lexer::SpId_Dot) {
          dotForm = true;
          continue;
        }
        if (t.type == lexer::TokenType_Separator && t.data.sp == lexer::SpId_Colon) {
          continue;  // initializer colon; the arg list carries no capability data
        }
        if (t.type == lexer::TokenType_Keyword && t.data.kw == lexer::KwId_as) {
          ++j;
          while (j < n && tokens[j].type != lexer::TokenType_Identifier) {
            ++j;
          }
          if (j < n) {
            alias = tokens[j].name;
          }
          break;
        }
        break;  // any other token ends the import head
      }
      if (!segments.empty()) {
        std::string path;
        for (size_t s = 0; s < segments.size(); ++s) {
          if (s > 0) {
            path += "/";
          }
          path += segments[s];
        }
        const std::string bound = alias.empty() ? segments.back() : alias;
        modulePrefixes[bound] = path;
        if (dotForm) {
          // Symbol import: the imported symbol joins the unqualified space.
          needs.insert({"native.load", path});
        }
      }
      i = j > i ? j - 1 : i;
      continue;
    }
    // module.member call shape: Identifier '.' Identifier
    if (tok.type == lexer::TokenType_Identifier && i + 2 < n && tokens[i + 1].type == lexer::TokenType_Separator &&
        tokens[i + 1].data.sp == lexer::SpId_Dot && tokens[i + 2].type == lexer::TokenType_Identifier) {
      const std::string prefix = tok.name;
      auto mit = modulePrefixes.find(prefix);
      if (mit == modulePrefixes.end()) {
        continue;
      }
      const std::string &mod = mit->second;
      const std::string fn = tokens[i + 2].name;
      const std::string shape = mod + "." + fn;
      if (mod == "fs") {
        static const char *const kRead[] = {"open",     "readFile", "readBytes",  "exists", "isDir",
                                            "isFile",   "isLink",   "isWritable", "size",   "stat",
                                            "realpath", "listDir",  "scanDir",    "walk"};
        static const char *const kWrite[] = {"writeFile",  "writeBytes", "appendFile", "removeFile",
                                             "removeTree", "rename",     "copyFile",   "copyTree",
                                             "mkDir",      "removeDir",  "chmod",      "touch"};
        for (const char *r : kRead) {
          if (fn == r) {
            needs.insert({"fs.read", shape});
            break;
          }
        }
        for (const char *w : kWrite) {
          if (fn == w) {
            needs.insert({"fs.write", shape});
            break;
          }
        }
      } else if (mod == "os") {
        if (fn == "system" || fn == "popen" || fn == "popenBytes" || fn == "spawn" || fn == "kill") {
          needs.insert({"run.spawn", shape});
        } else if (fn == "getEnv") {
          needs.insert({"env.read", shape});
        } else if (fn == "setEnv" || fn == "unsetEnv") {
          needs.insert({"env.write", shape});
        } else if (fn == "chDir" || fn == "chmod") {
          needs.insert({"fs.write", shape});
        }
      } else if (mod == "socket") {
        if (fn == "tcpListen" || fn == "udpBind") {
          needs.insert({"net.listen", shape});
        } else {
          needs.insert({"net.connect", shape});
        }
      } else if (mod == "http") {
        if (fn == "server") {
          needs.insert({"net.listen", shape});
        } else {
          needs.insert({"net.connect", shape});
        }
      } else if (mod == "pty") {
        needs.insert({"run.spawn", shape});
      } else if (mod == "signal") {
        if (fn == "enableSignals" || fn == "waitSignal") {
          needs.insert({"signal", shape});
        }
      } else if (mod == "debug") {
        if (fn == "printExpr" || fn == "setHook") {
          needs.insert({"eval", shape});
        }
      } else if (mod == "gc") {
        if (fn == "collect") {
          needs.insert({"gc.collect", shape});
        }
      }
      i += 2;
      continue;
    }
    // Unqualified dynamic evaluation.
    if (tok.type == lexer::TokenType_Identifier && (tok.name == "eval" || tok.name == "exec")) {
      needs.insert({"eval", tok.name});
    }
  }
}

}  // namespace

int RunCapabilityScan(int argc, char **argv) {
  if (argc < 1) {
    std::fprintf(stderr, "usage: al --capability-scan <script.al> [more.al...]\n");
    return 2;
  }
  std::map<std::string, std::string> modulePrefixes;
  std::set<Need> needs;
  std::set<std::string> scanned;
  std::vector<std::string> queue;
  for (int i = 0; i < argc; ++i) {
    queue.push_back(argv[i]);
  }
  std::vector<std::string> imports;
  while (!queue.empty()) {
    const std::string file = queue.back();
    queue.pop_back();
    if (!scanned.insert(file).second) {
      continue;
    }
    std::string text;
    if (!ReadText(file, &text)) {
      std::fprintf(stderr, "capability-scan: cannot read %s\n", file.c_str());
      return 2;
    }
    try {
      lexer::Lexer lexer(text.c_str(), file);
      const auto &tokens = lexer.Tokens();
      const size_t before = imports.size();
      ScanTokens(tokens, modulePrefixes, needs);
      // Follow sibling .al imports one level deep (recorded via module ids
      // that look like source modules).
      for (auto it = modulePrefixes.begin(); it != modulePrefixes.end(); ++it) {
        if (scanned.count(it->second) > 0) {
          continue;
        }
        std::string sibling = SiblingModulePath(file, it->second);
        std::ifstream probe(sibling, std::ios::binary);
        if (probe.is_open()) {
          probe.close();
          if (scanned.count(sibling) == 0) {
            imports.push_back(sibling);
          }
        }
      }
      (void)before;
    } catch (const std::exception &) {
      // Unreadable/lex-fatal file: report what the scan saw so far.
    }
    // One level deep only: mark the direct sibling imports as scanned after
    // processing them (handled via the scanned set above).
    for (const auto &imp : imports) {
      if (queue.size() < 64) {
        queue.push_back(imp);
      }
    }
    imports.clear();
  }
  std::string out = "{\"capabilities\":[";
  bool first = true;
  for (const auto &need : needs) {
    if (!first) {
      out += ",";
    }
    first = false;
    out += "{\"capability\":\"" + JsonEscape(need.capability) + "\",\"source\":\"" + JsonEscape(need.source) + "\"}";
  }
  out += "]}";
  std::fputs(out.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  return 0;
}

}  // namespace cli
}  // namespace lang
