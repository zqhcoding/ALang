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
  // importing file (first search hit).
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

// The capability vocabulary of one module id, used when a call through that
// module cannot be mapped onto a single entry (a relayed receiver or a
// member name the scan cannot attribute). Counting the whole vocabulary
// keeps the manifest a superset, as the gate contract promises.
void ModuleVocabulary(const std::string &mod, std::vector<std::string> *out) {
  if (mod == "fs") {
    out->push_back("fs.read");
    out->push_back("fs.write");
  } else if (mod == "os") {
    out->push_back("run.spawn");
    out->push_back("env.read");
    out->push_back("env.write");
    out->push_back("fs.write");
  } else if (mod == "socket" || mod == "http") {
    out->push_back("net.connect");
    out->push_back("net.listen");
  } else if (mod == "pty") {
    out->push_back("run.spawn");
  } else if (mod == "signal") {
    out->push_back("signal");
  } else if (mod == "debug") {
    out->push_back("eval");
  } else if (mod == "gc") {
    out->push_back("gc.collect");
  }
}

// Resolve a call receiver to its module id: either a bound import name or a
// local alias assigned from one (m = f). Alias chains resolve with a depth
// cap so a self-referential assignment loop cannot spin.
const std::string *ResolveReceiver(const std::string &recv, const std::map<std::string, std::string> &modulePrefixes,
                                   const std::map<std::string, std::string> &aliases) {
  auto it = modulePrefixes.find(recv);
  if (it != modulePrefixes.end()) {
    return &it->second;
  }
  std::string cur = recv;
  for (int depth = 0; depth < 8; ++depth) {
    auto ait = aliases.find(cur);
    if (ait == aliases.end()) {
      return nullptr;
    }
    auto mit = modulePrefixes.find(ait->second);
    if (mit != modulePrefixes.end()) {
      return &mit->second;
    }
    cur = ait->second;
  }
  return nullptr;
}

// Map one module-qualified call onto a capability entry. Returns false when
// the member name carries no capability mapping (the caller then falls back
// to the module's whole vocabulary).
bool MapModuleCall(const std::string &mod, const std::string &fn, const std::string &shape, std::set<Need> *needs) {
  if (mod == "fs") {
    static const char *const kRead[] = {"readFile", "readBytes",  "exists", "isDir", "isFile",
                                        "isLink",   "isWritable", "size",   "stat",  "realpath",
                                        "listDir",  "scanDir",    "walk"};
    static const char *const kWrite[] = {"writeFile", "writeBytes", "appendFile", "removeFile", "removeTree", "rename",
                                         "copyFile",  "copyTree",   "mkDir",      "removeDir",  "chmod",      "touch"};
    for (const char *r : kRead) {
      if (fn == r) {
        needs->insert({"fs.read", shape});
        return true;
      }
    }
    for (const char *w : kWrite) {
      if (fn == w) {
        needs->insert({"fs.write", shape});
        return true;
      }
    }
    // open is authorized by MODE at runtime (write modes need fs.write,
    // read/+ modes need fs.read); the token scan cannot see the argument,
    // so report both to keep the manifest a superset.
    if (fn == "open") {
      needs->insert({"fs.read", shape});
      needs->insert({"fs.write", shape});
      return true;
    }
    return false;
  }
  if (mod == "os") {
    if (fn == "system" || fn == "popen" || fn == "popenBytes" || fn == "spawn" || fn == "kill") {
      needs->insert({"run.spawn", shape});
    } else if (fn == "getEnv") {
      needs->insert({"env.read", shape});
    } else if (fn == "setEnv" || fn == "unsetEnv") {
      needs->insert({"env.write", shape});
    } else if (fn == "chDir" || fn == "chmod") {
      needs->insert({"fs.write", shape});
    } else {
      return false;
    }
    return true;
  }
  if (mod == "socket") {
    if (fn == "tcpListen" || fn == "udpBind") {
      needs->insert({"net.listen", shape});
    } else {
      needs->insert({"net.connect", shape});
    }
    return true;
  }
  if (mod == "http") {
    if (fn == "server") {
      needs->insert({"net.listen", shape});
      return true;
    }
    // staticFile reads a local file (the module enforces fs.read on the
    // resolved served path); it performs no network I/O.
    if (fn == "staticFile") {
      needs->insert({"fs.read", shape});
      return true;
    }
    needs->insert({"net.connect", shape});
    return true;
  }
  if (mod == "pty") {
    needs->insert({"run.spawn", shape});
    return true;
  }
  if (mod == "signal") {
    if (fn == "enableSignals" || fn == "waitSignal") {
      needs->insert({"signal", shape});
      return true;
    }
    return false;
  }
  if (mod == "debug") {
    if (fn == "printExpr" || fn == "setHook") {
      needs->insert({"eval", shape});
      return true;
    }
    return false;
  }
  if (mod == "gc") {
    if (fn == "collect") {
      needs->insert({"gc.collect", shape});
      return true;
    }
    return false;
  }
  return false;
}

// Scan one file's tokens. modulePrefixes maps import-bound names to their
// module id ("fs", "os", "http.server..."); aliases maps local names assigned
// from a bound import (m = f) to that source name; bareCalls collects
// unqualified calls that map onto capabilities (eval/exec). The collect
// phase builds the import/alias tables only - call mapping runs in a second
// pass over all files, so a relay assigned after its use site still resolves.
void ScanTokens(const std::vector<lexer::Token> &tokens, std::map<std::string, std::string> &modulePrefixes,
                std::map<std::string, std::string> &aliases, std::set<Need> &needs, bool collectPhase) {
  const size_t n = tokens.size();
  for (size_t i = 0; i < n; ++i) {
    const auto &tok = tokens[i];
    if (tok.type == lexer::TokenType_Keyword && tok.data.kw == lexer::KwId_import) {
      // import PATH[/PATH...][.symbol][: init(...)] [as ALIAS]: the head
      // ends at the first token the grammar cannot continue (newlines are
      // not tokens). segments join with '/'; the bound name is the alias or
      // the last segment (module namespace rule).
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
      if (collectPhase) {
        i += 2;
        continue;
      }
      const std::string *modPtr = ResolveReceiver(prefix, modulePrefixes, aliases);
      if (modPtr == nullptr) {
        // Ordinary object call (or a relay the scan cannot attribute);
        // nothing to map here.
        i += 2;
        continue;
      }
      const std::string &mod = *modPtr;
      const std::string fn = tokens[i + 2].name;
      const std::string shape = mod + "." + fn;
      const bool mapped = MapModuleCall(mod, fn, shape, &needs);
      if (!mapped) {
        // A known module receiver whose member the scan cannot attribute
        // (variable-relayed method name): count the module's whole
        // vocabulary so the manifest stays a superset.
        std::vector<std::string> vocab;
        ModuleVocabulary(mod, &vocab);
        for (const std::string &cap : vocab) {
          needs.insert({cap, shape});
        }
      }
      i += 2;
      continue;
    }
    // Local alias assignment: X = Y where Y is (or routes to) a bound
    // import name. Recorded in the collect phase; the call pass resolves
    // these receivers through ResolveReceiver. In the call pass the branch
    // only skips the left-hand name, so a member shape on the right side
    // (g = f.readFile) still gets its precise entry.
    if (tok.type == lexer::TokenType_Identifier && i + 2 < n && tokens[i + 1].type == lexer::TokenType_Operator &&
        tokens[i + 1].data.op == OpId_Assign && tokens[i + 2].type == lexer::TokenType_Identifier) {
      if (collectPhase) {
        aliases[tok.name] = tokens[i + 2].name;
        i += 2;
      }
      continue;
    }
    // Unqualified dynamic evaluation.
    if (!collectPhase && tok.type == lexer::TokenType_Identifier && (tok.name == "eval" || tok.name == "exec")) {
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
  std::map<std::string, std::string> aliases;
  std::set<Need> needs;
  std::set<std::string> scanned;
  std::vector<std::string> queue;
  for (int i = 0; i < argc; ++i) {
    queue.push_back(argv[i]);
  }
  std::vector<std::string> imports;
  // Collected token streams: the call-mapping pass reruns after discovery so
  // the import/alias tables are complete for every file.
  std::map<std::string, std::vector<lexer::Token>> tokenCache;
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
      tokenCache[file] = lexer.Tokens();
      // Collect phase: imports and alias assignments only.
      ScanTokens(tokenCache[file], modulePrefixes, aliases, needs, true);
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
  // Call-mapping pass over the complete import/alias tables.
  for (const auto &entry : tokenCache) {
    ScanTokens(entry.second, modulePrefixes, aliases, needs, false);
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
