// `al --capability-scan` implementation: token-scan the script (plus every
// transitively imported source module resolvable through the module search
// chain) and emit a JSON capability manifest. The scan maps
// module-qualified calls onto the capability vocabulary of the gate
// (fs/net/env/run/eval/signal/native/exit-handler/terminal) so the output
// mirrors the --allow-* flag grammar.

#include "capability_scan.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "common/diagnostic.h"
#include "common/path_utf8.h"
#include "lexer/lexer.h"
#include "self_extract.h"

namespace lang {
namespace cli {

namespace {
namespace fs = std::filesystem;
using namespace lexer;

struct Need {
  std::string capability;
  std::string source;  // the call shape that requires it
  std::string file;
  int line{0};

  bool operator<(const Need &other) const {
    if (capability != other.capability) {
      return capability < other.capability;
    }
    if (source != other.source) {
      return source < other.source;
    }
    if (file != other.file) {
      return file < other.file;
    }
    return line < other.line;
  }
};

static std::string gScanFile;
static int gScanLine = 0;

static void AddNeed(std::set<Need> *needs, const std::string &cap, const std::string &source) {
  needs->insert({cap, source, gScanFile, gScanLine});
}

// One dot-form import (`import os.system as run2`): the bound name is a
// FUNCTION value resolved from module <mod>, symbol <fn>. Calls through the
// bound name (directly or via a local alias) demand the symbol's capability.
struct SymbolImport {
  std::string mod;
  std::string fn;
};

// One import statement of a file: the module path it names and the line it
// is written on. Discovery resolves an import against the directory of the
// file that contains it, so the record keeps the two together.
struct FileImport {
  std::string path;
  int line{0};
};

bool IsRegularFile(const fs::path &candidate) {
  std::error_code ec;
  const bool regular = fs::is_regular_file(candidate, ec);
  return !ec && regular;
}

// Probe one module-search candidate: canonicalize, test existence. A search
// root that cannot be probed (permissions, bad encoding) is skipped, never a
// process-fatal error.
std::string ProbeSourceFile(const fs::path &dir, const std::string &leaf) {
  std::error_code ec;
  const fs::path candidate = fs::weakly_canonical(dir / Utf8ToPath(leaf), ec);
  if (ec || !IsRegularFile(candidate)) {
    return "";
  }
  return PathToU8(candidate);
}

// The module search chain for source (.al) modules, mirroring the runtime
// loader's order: the importing file's directory first (subdirectory and
// parent-directory segments inside <modPath> are honored - a hierarchical
// import resolves into its real subdirectory), then AL_MODULE_PATH entries,
// then the interpreter-relative lib directory. Only .al sources are probed:
// .alc/.so modules carry no scannable source, and their capability
// contributions come from the module vocabulary map below.
std::string ResolveModuleSource(const std::string &modPath, const std::string &currentFile) {
  const std::string leaf = modPath + ".al";
  std::string found;
  if (!currentFile.empty()) {
    const fs::path currentDir = Utf8ToPath(currentFile).parent_path();
    if (!currentDir.empty()) {
      found = ProbeSourceFile(currentDir, leaf);
      if (!found.empty()) {
        return found;
      }
    }
  }
  const char *langPath = std::getenv("AL_MODULE_PATH");
  if (langPath != nullptr) {
    const std::string paths(langPath);
    size_t start = 0;
    while (start <= paths.size()) {
      const size_t end = paths.find_first_of(
#ifdef _WIN32
        ";"
#else
        ":"
#endif
        ,
        start);
      const std::string entry = end == std::string::npos ? paths.substr(start) : paths.substr(start, end - start);
      if (!entry.empty()) {
        found = ProbeSourceFile(Utf8ToPath(entry), leaf);
        if (!found.empty()) {
          return found;
        }
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }
  const std::string selfExe = sfx::SelfExePath();
  if (!selfExe.empty()) {
    const fs::path libDir = Utf8ToPath(selfExe).parent_path() / ".." / "lib";
    found = ProbeSourceFile(libDir, leaf);
    if (!found.empty()) {
      return found;
    }
  }
  return "";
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

// Resolve a bare call name to a dot-form symbol import: the name itself, or
// a local alias assigned from it (m = run2). Alias chains resolve with the
// same depth cap as ResolveReceiver.
const SymbolImport *ResolveBareSymbol(const std::string &name, const std::map<std::string, SymbolImport> &symbolImports,
                                      const std::map<std::string, std::string> &aliases) {
  auto it = symbolImports.find(name);
  if (it != symbolImports.end()) {
    return &it->second;
  }
  std::string cur = name;
  for (int depth = 0; depth < 8; ++depth) {
    auto ait = aliases.find(cur);
    if (ait == aliases.end()) {
      return nullptr;
    }
    auto sit = symbolImports.find(ait->second);
    if (sit != symbolImports.end()) {
      return &sit->second;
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
        AddNeed(needs, "fs.read", shape);
        return true;
      }
    }
    for (const char *w : kWrite) {
      if (fn == w) {
        AddNeed(needs, "fs.write", shape);
        return true;
      }
    }
    // open is authorized by MODE at runtime (write modes need fs.write,
    // read/+ modes need fs.read); the token scan cannot see the argument,
    // so report both to keep the manifest a superset.
    if (fn == "open") {
      AddNeed(needs, "fs.read", shape);
      AddNeed(needs, "fs.write", shape);
      return true;
    }
    return false;
  }
  if (mod == "os") {
    if (fn == "system" || fn == "popen" || fn == "popenBytes" || fn == "spawn" || fn == "spawnProcess" ||
        fn == "kill") {
      AddNeed(needs, "run.spawn", shape);
    } else if (fn == "getEnv") {
      AddNeed(needs, "env.read", shape);
    } else if (fn == "setEnv" || fn == "unsetEnv") {
      AddNeed(needs, "env.write", shape);
    } else if (fn == "chDir" || fn == "chmod") {
      AddNeed(needs, "fs.write", shape);
    } else {
      return false;
    }
    return true;
  }
  if (mod == "socket") {
    if (fn == "tcpListen" || fn == "udpBind") {
      AddNeed(needs, "net.listen", shape);
    } else {
      AddNeed(needs, "net.connect", shape);
    }
    return true;
  }
  if (mod == "http") {
    if (fn == "server") {
      AddNeed(needs, "net.listen", shape);
      return true;
    }
    // staticFile reads a local file (the module enforces fs.read on the
    // resolved served path); it performs no network I/O.
    if (fn == "staticFile") {
      AddNeed(needs, "fs.read", shape);
      return true;
    }
    AddNeed(needs, "net.connect", shape);
    return true;
  }
  if (mod == "pty") {
    AddNeed(needs, "run.spawn", shape);
    return true;
  }
  if (mod == "signal") {
    if (fn == "enableSignals" || fn == "waitSignal") {
      AddNeed(needs, "signal", shape);
      return true;
    }
    return false;
  }
  if (mod == "debug") {
    if (fn == "printExpr" || fn == "setHook") {
      AddNeed(needs, "eval", shape);
      return true;
    }
    return false;
  }
  if (mod == "gc") {
    if (fn == "collect") {
      AddNeed(needs, "gc.collect", shape);
      return true;
    }
    return false;
  }
  return false;
}

// Map a dot-form symbol call (direct or relayed) onto its capability entry,
// with the same vocabulary fallback a module receiver gets.
void MapSymbolCall(const SymbolImport &sym, const std::string &shape, std::set<Need> *needs) {
  if (MapModuleCall(sym.mod, sym.fn, shape, needs)) {
    return;
  }
  std::vector<std::string> vocab;
  ModuleVocabulary(sym.mod, &vocab);
  for (const std::string &cap : vocab) {
    AddNeed(needs, cap, shape);
  }
}

// Scan one file's tokens. modulePrefixes maps import-bound names to their
// module id ("fs", "os", "utils/helper..."); symbolImports maps dot-form
// import bindings to their (module, symbol) pair; aliases maps local names
// assigned from a bound import (m = f) to that source name; bareCalls are
// handled inline. The collect phase builds the import/alias tables only -
// call mapping runs in a second pass over all files, so a relay assigned
// after its use site still resolves.
void ScanTokens(const std::vector<lexer::Token> &tokens, std::map<std::string, std::string> &modulePrefixes,
                std::map<std::string, SymbolImport> &symbolImports, std::map<std::string, std::string> &aliases,
                std::set<Need> &needs, std::vector<std::string> *risks, bool collectPhase, const std::string &file = "",
                std::vector<FileImport> *fileImports = nullptr) {
  const size_t n = tokens.size();
  gScanFile = file.empty() ? gScanFile : file;
  for (size_t i = 0; i < n; ++i) {
    const auto &tok = tokens[i];
    gScanLine = tok.lineStart;
    if (tok.type == lexer::TokenType_Keyword && tok.data.kw == lexer::KwId_import) {
      // import PATH[/PATH...][.symbol][: init(...)] [as ALIAS]: the head
      // ends at the first token the grammar cannot continue (newlines are
      // not tokens). Path segments join with '/'; a ".." pair navigates to
      // the parent directory (two adjacent Dot separators, as the parser's
      // import grammar reads them); a single Dot starts the symbol. The
      // bound name is the alias, or the symbol for dot form, or the last
      // path segment (module namespace rule).
      size_t j = i + 1;
      std::vector<std::string> pathSegs;
      std::string symbol;
      std::string alias;
      bool symbolPhase = false;
      bool malformed = false;
      for (; j < n; ++j) {
        const auto &t = tokens[j];
        if (t.type == lexer::TokenType_Identifier) {
          if (symbolPhase) {
            symbol = t.name;
            break;
          }
          // A path segment continues only after '/' (the parser's rule);
          // an identifier right after the path head or after a ".."
          // segment starts the next statement (newlines are not tokens,
          // so adjacency is the boundary).
          if (!pathSegs.empty() && tokens[j - 1].type != lexer::TokenType_Operator) {
            break;
          }
          pathSegs.push_back(t.name);
          continue;
        }
        if (t.type == lexer::TokenType_Operator) {
          if (symbolPhase || t.data.op != OpId_Div) {
            break;
          }
          continue;  // '/' path separators
        }
        if (t.type == lexer::TokenType_Separator && t.data.sp == lexer::SpId_Dot) {
          if (symbolPhase) {
            malformed = true;
            break;
          }
          // A second Dot means the parent-directory segment (".."); a
          // single Dot starts the symbol. The parser continues the path
          // after ".." only on '/', so an identifier right after ends the
          // import head (handled by the identifier rule above).
          if (j + 1 < n && tokens[j + 1].type == lexer::TokenType_Separator &&
              tokens[j + 1].data.sp == lexer::SpId_Dot) {
            pathSegs.push_back("..");
            ++j;  // consume the second dot; the loop head skips the first
            continue;
          }
          symbolPhase = true;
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
      if (malformed || pathSegs.empty()) {
        i = j > i ? j - 1 : i;
        continue;
      }
      std::string path;
      for (size_t s = 0; s < pathSegs.size(); ++s) {
        if (s > 0) {
          path += "/";
        }
        path += pathSegs[s];
      }
      if (fileImports != nullptr) {
        fileImports->push_back({path, tok.lineStart});
      }
      if (!symbol.empty()) {
        // Dot form: the bound name resolves ONE symbol from module <path>;
        // the import loads the module immediately, so the manifest names
        // it for native.load (the module id, which is what the gate
        // compares), and calls through the bound name demand the symbol's
        // capability (mapped in the call pass).
        const std::string bound = alias.empty() ? symbol : alias;
        symbolImports[bound] = {path, symbol};
        AddNeed(&needs, "native.load", path);
      } else {
        const std::string bound = alias.empty() ? pathSegs.back() : alias;
        modulePrefixes[bound] = path;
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
          AddNeed(&needs, cap, shape);
        }
        if (risks != nullptr) {
          risks->push_back("dynamic-dispatch");
        }
      }
      i += 2;
      continue;
    }
    // Local alias assignment: X = Y where Y is (or routes to) a bound
    // import name. Recorded in the collect phase; the call pass resolves
    // these receivers through ResolveReceiver/ResolveBareSymbol. In the
    // call pass the branch only skips the left-hand name, so a member shape
    // on the right side (g = f.readFile) still gets its precise entry.
    if (tok.type == lexer::TokenType_Identifier && i + 2 < n && tokens[i + 1].type == lexer::TokenType_Operator &&
        tokens[i + 1].data.op == OpId_Assign && tokens[i + 2].type == lexer::TokenType_Identifier) {
      if (collectPhase) {
        aliases[tok.name] = tokens[i + 2].name;
        i += 2;
      }
      continue;
    }
    // Bare-call shapes on the unqualified space. Name-based (no argument
    // inspection): the superset contract counts a bare occurrence even
    // when runtime control flow would not reach it.
    if (!collectPhase && tok.type == lexer::TokenType_Identifier) {
      if (tok.name == "eval" || tok.name == "exec") {
        AddNeed(&needs, "eval", tok.name);
      } else if (tok.name == "registerExitHandler") {
        AddNeed(&needs, "exit.handler", tok.name);
      } else if (tok.name == "setRawMode" || tok.name == "feedInput" || tok.name == "readRaw") {
        AddNeed(&needs, "terminal", tok.name);
      } else {
        // A bare call of a dot-form symbol import (directly or through a
        // local alias): map the symbol's capability with the same
        // vocabulary fallback a module receiver gets.
        const SymbolImport *sym = ResolveBareSymbol(tok.name, symbolImports, aliases);
        if (sym != nullptr) {
          MapSymbolCall(*sym, sym->mod + "." + sym->fn, &needs);
        }
      }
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
  std::map<std::string, SymbolImport> symbolImports;
  std::map<std::string, std::string> aliases;
  std::set<Need> needs;
  std::set<std::string> scanned;
  std::vector<std::string> queue;
  for (int i = 0; i < argc; ++i) {
    queue.push_back(argv[i]);
  }
  // Collected token streams: the call-mapping pass reruns after discovery so
  // the import/alias tables are complete for every file.
  std::map<std::string, std::vector<lexer::Token>> tokenCache;
  bool incomplete = false;
  std::string incompleteReason;
  std::map<std::string, std::pair<std::string, int>> nativeModules;
  std::set<std::string> missingDependencies;
  std::vector<std::string> diagnostics;
  std::vector<std::string> risks;
  std::string entryName = fs::path(argv[0]).filename().string();
  const std::string entryDir = fs::path(argv[0]).parent_path().string();
  auto relativeFile = [&](const std::string &fullPath) {
    std::error_code relEc;
    fs::path rel =
      fs::relative(Utf8ToPath(fullPath), Utf8ToPath(entryDir.empty() ? std::string(".") : entryDir), relEc);
    std::string text = relEc ? fs::path(fullPath).filename().string() : rel.generic_string();
    if (text.empty()) {
      text = fs::path(fullPath).filename().string();
    }
    return text;
  };
  while (!queue.empty()) {
    const std::string file = queue.back();
    queue.pop_back();
    if (!scanned.insert(file).second) {
      continue;
    }
    if (!IsRegularFile(Utf8ToPath(file))) {
      std::fprintf(stderr, "capability-scan: cannot read %s\n", file.c_str());
      return 2;
    }
    try {
      // The file-based lexer reads the source line by line from disk - the
      // same input path a real run takes, so a NUL byte inside the source
      // lexes as data instead of silently truncating the scan at it.
      lexer::Lexer lexer(file);
      tokenCache[file] = lexer.Tokens();
    } catch (const frontend::FrontendFatal &e) {
      // Lex-fatal source: the diagnostic is already on stderr (the raise
      // prints it before throwing). A token-dropped manifest that exits 0
      // would read to a gating host as "needs no capability" - mark the
      // manifest incomplete and fail the scan instead.
      incomplete = true;
      incompleteReason = file + ": " + e.what();
      continue;
    }
    // Collect phase: imports and alias assignments only.
    const std::string relFile = relativeFile(file);
    std::vector<FileImport> fileImports;
    ScanTokens(tokenCache[file], modulePrefixes, symbolImports, aliases, needs, &risks, true, relFile, &fileImports);
    // Follow the imports of this file transitively through the module search
    // chain (the importing file's directory first, then AL_MODULE_PATH, then
    // the interpreter-relative lib directory); the scanned set breaks cycles.
    // Only this file's imports are resolved here, against this file: the
    // import tables are cumulative, and resolving another file's import from
    // a different directory reports a module that exists as missing.
    static const std::set<std::string> kKnownNative = {
      "array", "codec",  "debug",  "fs",  "http", "json", "math", "os",         "path",   "pty",
      "re",    "signal", "socket", "sys", "time", "uuid", "gc",   "capability", "random",
    };
    for (const FileImport &imp : fileImports) {
      const std::string &modPath = imp.path;
      const std::string source = ResolveModuleSource(modPath, file);
      if (!source.empty()) {
        if (scanned.count(source) == 0) {
          queue.push_back(source);
        }
      } else if (kKnownNative.count(modPath) != 0) {
        if (nativeModules.find(modPath) == nativeModules.end()) {
          nativeModules[modPath] = {relFile, imp.line};
        }
        gScanFile = relFile;
        gScanLine = imp.line;
        AddNeed(&needs, "native.load", "import " + modPath);
      } else {
        missingDependencies.insert(modPath);
        diagnostics.push_back("missing dependency: " + modPath);
        risks.push_back("unresolved-dependency");
      }
    }
  }
  // Call-mapping pass over the complete import/alias tables.
  for (const auto &entry : tokenCache) {
    ScanTokens(entry.second, modulePrefixes, symbolImports, aliases, needs, &risks, false, relativeFile(entry.first));
  }
  bool hasEval = false;
  for (const auto &need : needs) {
    if (need.capability == "eval") {
      hasEval = true;
    }
  }
  if (hasEval) {
    risks.push_back("dynamic-evaluation");
  }
  if (incomplete) {
    risks.push_back("lex-error");
  }
  std::string out = "{\"schemaVersion\":1,\"complete\":";
  const bool complete = !incomplete && missingDependencies.empty();
  out += complete ? "true" : "false";
  out += ",\"entry\":\"" + JsonEscape(entryName) + "\"";
  out += ",\"capabilities\":[";
  bool first = true;
  for (const auto &need : needs) {
    if (!first) {
      out += ",";
    }
    first = false;
    out += "{\"capability\":\"" + JsonEscape(need.capability) + "\",\"source\":\"" + JsonEscape(need.source) +
           "\",\"file\":\"" + JsonEscape(need.file) + "\",\"line\":" + std::to_string(need.line) + "}";
  }
  out += "]";
  out += ",\"nativeModules\":[";
  first = true;
  for (const auto &entry : nativeModules) {
    if (!first) {
      out += ",";
    }
    first = false;
    std::vector<std::string> vocab;
    ModuleVocabulary(entry.first, &vocab);
    out += "{\"name\":\"" + JsonEscape(entry.first) + "\",\"source\":\"" + JsonEscape(entry.second.first) +
           "\",\"line\":" + std::to_string(entry.second.second) + ",\"required\":true,\"capabilities\":[";
    for (size_t i = 0; i < vocab.size(); ++i) {
      if (i > 0) {
        out += ",";
      }
      out += "\"" + JsonEscape(vocab[i]) + "\"";
    }
    out += "]}";
  }
  out += "]";
  out += ",\"missingDependencies\":[";
  first = true;
  for (const auto &mod : missingDependencies) {
    if (!first) {
      out += ",";
    }
    first = false;
    out += "\"" + JsonEscape(mod) + "\"";
  }
  out += "]";
  out += ",\"diagnostics\":[";
  first = true;
  for (const auto &diag : diagnostics) {
    if (!first) {
      out += ",";
    }
    first = false;
    out += "{\"message\":\"" + JsonEscape(diag) + "\"}";
  }
  out += "]";
  out += ",\"risks\":[";
  first = true;
  std::set<std::string> uniqueRisks(risks.begin(), risks.end());
  for (const auto &risk : uniqueRisks) {
    if (!first) {
      out += ",";
    }
    first = false;
    out += "\"" + JsonEscape(risk) + "\"";
  }
  out += "]";
  out += ",\"manifestSource\":\"static-token-scan\"";
  if (incomplete) {
    out += ",\"incomplete\":true,\"reason\":\"" + JsonEscape(incompleteReason) + "\"";
  }
  out += "}";
  std::fputs(out.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  return complete ? 0 : 1;
}

}  // namespace cli
}  // namespace lang
