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

#include "lsp/gen_stubs.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "api/lang_module.h"
#include "cJSON.h"
#include "lsp/frontend.h"
#include "lsp/jsonrpc.h"
#include "parser/ast_node.h"
#include "common/corpus_hints.h"
#include "vm/core/builtin/method_names.h"
#include "vm/exceptions.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

namespace lang {
namespace compiler {
// InitIntrinsicSymbols' name table, defined in compiler.cc; shared with
// als --gen-stubs so the intrinsics manifest cannot drift from the pool.
extern const char *const kCompilerIntrinsicNames[];
extern const size_t kCompilerIntrinsicNameCount;
}  // namespace compiler

namespace lsp {

namespace {

using jsonrpc::AddToObject;
using jsonrpc::NewArray;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

// ---- native subprocess: recording module API -----------------------------

struct NativeRegistry {
  struct Func {
    std::string name;
    int argCount = 0;
    std::vector<std::string> argNames;
  };
  std::vector<Func> funcs;
};

NativeRegistry *gRegistry = nullptr;

LangSlot StubMakeInt(LangModuleApi *, int64_t) {
  LangSlot s{};
  s.type = LANG_SLOT_INT;
  return s;
}
LangSlot StubMakeFloat(LangModuleApi *, double) {
  LangSlot s{};
  s.type = LANG_SLOT_FLOAT;
  return s;
}
LangSlot StubMakeBool(LangModuleApi *, int) {
  LangSlot s{};
  s.type = LANG_SLOT_BOOL;
  return s;
}
LangSlot StubMakeString(LangModuleApi *, const char *data, size_t len) {
  (void)len;
  LangSlot s{};
  s.type = LANG_SLOT_STRING;
  s.value.strVal = data;
  return s;
}
LangSlot StubMakeVoid(LangModuleApi *) {
  LangSlot s{};
  s.type = LANG_SLOT_VOID;
  return s;
}
LangSlot StubNewContainer(LangModuleApi *, int) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  return s;
}
LangSlot StubContainerVoidSlot(LangModuleApi *) {
  LangSlot s{};
  s.type = LANG_SLOT_VOID;
  return s;
}
int StubContainerKind(LangModuleApi *, LangSlot) { return 0; }
int StubContainerLen(LangModuleApi *, LangSlot) { return 0; }
LangSlot StubContainerGet(LangModuleApi *api, LangSlot, LangSlot, uint32_t) { return StubContainerVoidSlot(api); }
void StubContainerSet(LangModuleApi *, LangSlot, LangSlot, LangSlot, uint32_t) {}
bool StubContainerHas(LangModuleApi *, LangSlot, LangSlot) { return false; }
void StubContainerDelete(LangModuleApi *, LangSlot, LangSlot) {}
LangSlot StubContainerIter(LangModuleApi *api, LangSlot, uint32_t) { return StubContainerVoidSlot(api); }
bool StubContainerNext(LangModuleApi *, LangSlot, LangSlot *, LangSlot *) { return false; }
LangSlot StubNewIteratorStub(LangModuleApi *api, void *, bool (*)(LangModuleApi *, void *, LangSlot *),
                             void (*)(LangModuleApi *, void *)) {
  return StubContainerVoidSlot(api);
}

void RecordFunction(const char *name, int argCount, const char *const *argNames) {
  // A row without a name creates a function value that is stored under an
  // attribute name of the module's choosing; it is not an export.
  if (gRegistry == nullptr || name == nullptr || name[0] == '\0') {
    return;
  }
  NativeRegistry::Func f;
  f.name = name;
  f.argCount = argCount;
  if (argNames != nullptr) {
    for (int i = 0; i < argCount; ++i) {
      if (argNames[i] == nullptr) {
        break;
      }
      f.argNames.emplace_back(argNames[i]);
    }
  }
  gRegistry->funcs.push_back(std::move(f));
}

LangStatus StubNewFunction(LangModuleApi *, const LangFunctionReg *reg, LangSlot *out) {
  if (out != nullptr) {
    out->type = LANG_SLOT_VOID;
  }
  if (reg == nullptr || reg->structSize < sizeof(LangFunctionReg)) {
    return LANG_INVALID_ARG;
  }
  RecordFunction(reg->name, reg->argCount, reg->argNames);
  return LANG_OK;
}

LangStatus StubRegisterFunctions(LangModuleApi *, const LangFunctionReg *regs, int *failedIndex) {
  if (failedIndex != nullptr) {
    *failedIndex = -1;
  }
  if (regs == nullptr || regs[0].structSize < sizeof(LangFunctionReg)) {
    return LANG_INVALID_ARG;
  }
  // The first row's structSize is the stride of the table.
  const size_t stride = regs[0].structSize;
  for (int index = 0;; ++index) {
    auto *reg = reinterpret_cast<const LangFunctionReg *>(reinterpret_cast<const char *>(regs) +
                                                          static_cast<size_t>(index) * stride);
    if (reg->name == nullptr) {
      break;
    }
    RecordFunction(reg->name, reg->argCount, reg->argNames);
  }
  return LANG_OK;
}

// Inert domain table: every entry is null, so a module that checks an entry
// for nullptr before using it at registration time skips the hook.
template <typename T>
const T *StubTable(LangModuleApi *) {
  static const T kTable = [] {
    T table{};
    table.structSize = sizeof(T);
    return table;
  }();
  return &kTable;
}

// An object slot without a backing object: a module stores the slot at
// registration time and the inert Set accepts it.
LangSlot StubEmptyObject(LangModuleApi *) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  return s;
}

bool StubFalse(LangModuleApi *) { return false; }

// The VM table of the recording api answers the shutdown probe and the two
// script-environment reads a module performs at registration; every other
// entry of every domain table stays null.
const LangVmApi *StubVmTable(LangModuleApi *) {
  static const LangVmApi kTable = [] {
    LangVmApi table{};
    table.structSize = sizeof(LangVmApi);
    table.IsVmShuttingDown = StubFalse;
    table.GetScriptArgv = StubEmptyObject;
    table.GetScriptOpts = StubEmptyObject;
    return table;
  }();
  return &kTable;
}

// No object model behind the recording api: the receiver and the module
// namespace do not exist while signatures are recorded.
LangSlot StubVoidContext(LangModuleApi *api) { return StubContainerVoidSlot(api); }

// Populate a module API whose registration calls are recorded and whose
// remaining entry points are inert stubs. Modules only touch these during
// LangModuleInit registration; inert values keep any unexpected call from
// crashing the subprocess.
void PopulateRecordingApi(LangModuleApi *api) {
  std::memset(api, 0, sizeof(*api));
  api->version = LANG_MODULE_API_VERSION;
  api->structSize = sizeof(LangModuleApi);
  api->RegisterFunctions = StubRegisterFunctions;
  api->NewFunction = StubNewFunction;
  api->coro = StubTable<LangCoroApi>(api);
  api->debug = StubTable<LangDebugApi>(api);
  api->loop = StubTable<LangLoopApi>(api);
  api->vm = StubVmTable(api);
  api->object = StubTable<LangObjectApi>(api);
  api->policy = StubTable<LangPolicyApi>(api);
  api->MakeInt = StubMakeInt;
  api->MakeFloat = StubMakeFloat;
  api->MakeBool = StubMakeBool;
  api->MakeString = StubMakeString;
  api->MakeVoid = StubMakeVoid;
  api->NewContainer = StubNewContainer;
  api->ContainerKind = StubContainerKind;
  api->Len = StubContainerLen;
  api->Get = StubContainerGet;
  api->Set = StubContainerSet;
  api->Has = StubContainerHas;
  api->Delete = StubContainerDelete;
  api->Iter = StubContainerIter;
  api->Next = StubContainerNext;
  api->NewIterator = StubNewIteratorStub;
  api->MakeBytes = nullptr;  // never needed at registration time
  api->Receiver = StubVoidContext;
  api->Module = StubVoidContext;
}

cJSON *RegistryToJson(const std::string &moduleName, const NativeRegistry &reg) {
  cJSON *root = NewObject();
  AddToObject(root, "name", NewString(moduleName.c_str()));
  cJSON *funcs = NewArray();
  for (const auto &f : reg.funcs) {
    cJSON *item = NewObject();
    AddToObject(item, "name", NewString(f.name.c_str()));
    AddToObject(item, "argCount", NewInt(f.argCount));
    cJSON *names = NewArray();
    for (const auto &n : f.argNames) {
      jsonrpc::AddToArray(names, NewString(n.c_str()));
    }
    AddToObject(item, "argNames", names);
    jsonrpc::AddToArray(funcs, item);
  }
  AddToObject(root, "functions", funcs);
  return root;
}

// ---- stdlib source stubs ---------------------------------------------------

const std::string *ExprNameText(parser::ExprConstPtr expr) {
  if (expr != nullptr && expr->type == parser::ExprType_Name) {
    return expr->expr.Name.identifier;
  }
  return nullptr;
}

cJSON *StdlibModuleToJson(const std::string &moduleName, const frontend::ParseOutcome &outcome) {
  cJSON *root = NewObject();
  AddToObject(root, "name", NewString(moduleName.c_str()));
  cJSON *functions = NewArray();
  cJSON *classes = NewArray();
  if (outcome.module != nullptr) {
    const auto &body = outcome.module->stmt.Module;
    for (size_t i = 0; i < body.len; ++i) {
      const parser::StmtNode *stmt = body.body[i];
      if (stmt == nullptr) {
        continue;
      }
      if (stmt->type == parser::StmtType_Function || stmt->type == parser::StmtType_Graph) {
        const std::string *name = ExprNameText(stmt->stmt.Function.name);
        cJSON *item = NewObject();
        AddToObject(item, "name", NewString(name != nullptr ? name->c_str() : "<anonymous>"));
        cJSON *argNames = NewArray();
        for (size_t a = 0; a < stmt->stmt.Function.argsLen; ++a) {
          const parser::StmtNode *arg = stmt->stmt.Function.args[a];
          const std::string *argName =
            arg != nullptr && arg->type == parser::StmtType_Assign ? ExprNameText(arg->stmt.Assign.target) : nullptr;
          jsonrpc::AddToArray(argNames, NewString(argName != nullptr ? argName->c_str() : ""));
        }
        AddToObject(item, "argNames", argNames);
        AddToObject(item, "kind", NewString(stmt->type == parser::StmtType_Graph ? "graph" : "function"));
        jsonrpc::AddToArray(functions, item);
      } else if (stmt->type == parser::StmtType_Class) {
        const std::string *name = ExprNameText(stmt->stmt.Class.name);
        cJSON *item = NewObject();
        AddToObject(item, "name", NewString(name != nullptr ? name->c_str() : "<class>"));
        cJSON *methods = NewArray();
        cJSON *attrs = NewArray();
        for (size_t m = 0; m < stmt->stmt.Class.len; ++m) {
          const parser::StmtNode *member = stmt->stmt.Class.body[m];
          if (member == nullptr) {
            continue;
          }
          if (member->type == parser::StmtType_Function) {
            const std::string *mname = ExprNameText(member->stmt.Function.name);
            jsonrpc::AddToArray(methods, NewString(mname != nullptr ? mname->c_str() : ""));
          } else if (member->type == parser::StmtType_Assign) {
            const std::string *aname = ExprNameText(member->stmt.Assign.target);
            jsonrpc::AddToArray(attrs, NewString(aname != nullptr ? aname->c_str() : ""));
          }
        }
        AddToObject(item, "methods", methods);
        AddToObject(item, "attributes", attrs);
        jsonrpc::AddToArray(classes, item);
      }
    }
  }
  AddToObject(root, "functions", functions);
  AddToObject(root, "classes", classes);
  return root;
}

// ---- intrinsics manifest ---------------------------------------------------

// ---- VM builtin method manifest --------------------------------------------
// Method-name tables live in vm/core/builtin/method_names.h so the VM's
// did-you-mean suggestions and this manifest share one source of truth.
struct BuiltinMethodSet {
  const char *type;
  const char *const *methods;
  size_t count;
};

const BuiltinMethodSet kBuiltinSets[] = {
  {"string", lang::vm::kStringMethods, sizeof(lang::vm::kStringMethods) / sizeof(lang::vm::kStringMethods[0])},
  {"list", lang::vm::kListMethods, sizeof(lang::vm::kListMethods) / sizeof(lang::vm::kListMethods[0])},
  {"dict", lang::vm::kDictMethods, sizeof(lang::vm::kDictMethods) / sizeof(lang::vm::kDictMethods[0])},
  {"set", lang::vm::kSetMethods, sizeof(lang::vm::kSetMethods) / sizeof(lang::vm::kSetMethods[0])},
  {"bytes", lang::vm::kBytesMethods, sizeof(lang::vm::kBytesMethods) / sizeof(lang::vm::kBytesMethods[0])},
};

// ---- shared helpers --------------------------------------------------------

bool WriteFileIfChanged(const fs::path &path, const std::string &content, std::string *err) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec) {
    if (err != nullptr) {
      *err = "cannot create " + path.parent_path().string() + ": " + ec.message();
    }
    return false;
  }
  std::FILE *f = std::fopen(path.string().c_str(), "wb");
  if (f == nullptr) {
    if (err != nullptr) {
      *err = "cannot open " + path.string() + " for writing";
    }
    return false;
  }
  std::fputs(content.c_str(), f);
  std::fputc('\n', f);
  std::fclose(f);
  return true;
}

// Shared libraries that ride along as DEPENDENCIES of real modules
// (TLS/OpenSSL for http, the event loop for libhttp) and carry no
// LangModuleInit; probing them only prints noise.
bool IsKnownDependencyLib(const fs::path &p) {
  const std::string stem = p.stem().string();
  static const char *const kDeps[] = {"libcrypto", "libssl", "libhv", "libgcc_s", "libstdc++"};
  for (const char *d : kDeps) {
    if (stem == d) {
      return true;
    }
  }
  return stem.rfind("libcrypto", 0) == 0 || stem.rfind("libssl", 0) == 0;
}

bool HasSharedLibExt(const fs::path &p) {
#ifdef _WIN32
  return p.extension() == ".dll";
#elif defined(__APPLE__)
  return p.extension() == ".dylib";
#else
  return p.extension() == ".so";
#endif
}

// Run `als --gen-stubs-native <module>` (ourselves) and capture its stdout
// JSON. Using a subprocess keeps a broken module from killing generation.
bool RunNativeSubprocess(const std::string &selfExe, const std::string &modulePath, std::string *jsonOut,
                         std::string *err) {
  std::string cmd;
#ifdef _WIN32
  // The whole command sits inside an extra quote pair: _popen hands the
  // line to "cmd /c <line>", and cmd strips the first and last quote
  // whenever the line starts with one - without the outer pair the exe
  // path's opening quote is eaten and the tail keeps a dangling one
  // ("filename syntax is incorrect" from every probe).
  cmd = "\"\"" + selfExe + "\" --gen-stubs-native \"" + modulePath + "\"\"";
#else
  cmd = "\"" + selfExe + "\" --gen-stubs-native \"" + modulePath + "\"";
#endif
#ifdef _WIN32
  std::FILE *pipe = _popen(cmd.c_str(), "rb");
#else
  std::FILE *pipe = ::popen(cmd.c_str(), "r");
#endif
  if (pipe == nullptr) {
    if (err != nullptr) {
      *err = "popen failed for " + modulePath;
    }
    return false;
  }
  std::string out;
  char buf[4096];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), pipe)) > 0) {
    out.append(buf, n);
  }
#ifdef _WIN32
  const int rc = _pclose(pipe);
#else
  const int rc = ::pclose(pipe);
#endif
  if (rc != 0) {
    if (err != nullptr) {
      *err = "native stub subprocess failed for " + modulePath + " (exit " + std::to_string(rc) + ")";
    }
    return false;
  }
  *jsonOut = std::move(out);
  return true;
}

}  // namespace

std::string SelfExecutablePath() {
#ifdef _WIN32
  char path[MAX_PATH] = {0};
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  return std::string(path);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string path(size, '\0');
  _NSGetExecutablePath(&path[0], &size);
  return std::string(path.c_str());
#else
  return std::filesystem::read_symlink("/proc/self/exe").string();
#endif
}

// Defined out-of-line so the compiler's intrinsic preset stays the single
// source of truth (compiler.cc owns the list, exposed as data there).
const char *const *CompilerIntrinsicNames(size_t *count) {
  // Defined in lang/c/compiler/compiler.cc (InitIntrinsicSymbols' data).
  *count = lang::compiler::kCompilerIntrinsicNameCount;
  return lang::compiler::kCompilerIntrinsicNames;
}

int RunGenStubsNative(const std::string &modulePath) {
  NativeRegistry registry;
  gRegistry = &registry;

#ifdef _WIN32
  HMODULE handle = LoadLibraryA(modulePath.c_str());
  if (handle == nullptr) {
    std::fprintf(stderr, "gen-stubs-native: LoadLibrary failed: %s\n", modulePath.c_str());
    return 1;
  }
  auto init =
    reinterpret_cast<int (*)(LangModuleApi *)>(reinterpret_cast<void *>(GetProcAddress(handle, "LangModuleInit")));
#else
  void *handle = dlopen(modulePath.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle == nullptr) {
    std::fprintf(stderr, "gen-stubs-native: dlopen failed: %s (%s)\n", modulePath.c_str(), dlerror());
    return 1;
  }
  auto init = reinterpret_cast<int (*)(LangModuleApi *)>(dlsym(handle, "LangModuleInit"));
#endif
  if (init == nullptr) {
    std::fprintf(stderr, "gen-stubs-native: LangModuleInit not found in %s\n", modulePath.c_str());
#ifdef _WIN32
    FreeLibrary(handle);
#else
    dlclose(handle);
#endif
    return 1;
  }

  LangModuleApi api{};
  PopulateRecordingApi(&api);
  const int rc = init(&api);
  // The module may have started background threads (event-loop watchers);
  // never let them run past the dump.
  if (rc != 0) {
    std::fprintf(stderr, "gen-stubs-native: LangModuleInit returned %d for %s\n", rc, modulePath.c_str());
  }

  fs::path p(modulePath);
  std::string moduleName = p.stem().string();
  if (moduleName.rfind("lib", 0) == 0) {
    moduleName.erase(0, 3);
  }
  cJSON *root = RegistryToJson(moduleName, registry);
  const std::string text = jsonrpc::PrintJson(root);
  cJSON_Delete(root);
  std::fputs(text.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  std::_Exit(0);
  return 0;
}

bool RunGenStubs(const std::string &outDir, std::string *err, bool llmBundle) {
  const fs::path out(outDir);
  const std::string selfExe = SelfExecutablePath();
  const fs::path exeDir = fs::path(selfExe).parent_path();
  const fs::path libDir = exeDir / ".." / "lib";

  // ---- modules.json: native modules via subprocesses --------------------
  {
    cJSON *modules = NewArray();
    std::error_code ec;
    if (fs::exists(libDir, ec)) {
      for (const auto &entry : fs::directory_iterator(libDir, ec)) {
        const fs::path &p = entry.path();
        if (!HasSharedLibExt(p) || IsKnownDependencyLib(p)) {
          continue;
        }
        std::string json;
        std::string subErr;
        if (!RunNativeSubprocess(selfExe, p.string(), &json, &subErr)) {
          // A module that cannot load is recorded with the failure; the
          // rest of generation continues.
          cJSON *item = NewObject();
          AddToObject(item, "name", NewString(p.stem().string().c_str()));
          AddToObject(item, "error", NewString(subErr.c_str()));
          jsonrpc::AddToArray(modules, item);
          continue;
        }
        jsonrpc::JsonPtr parsed = jsonrpc::ParseJson(json, nullptr);
        if (parsed == nullptr) {
          cJSON *item = NewObject();
          AddToObject(item, "name", NewString(p.stem().string().c_str()));
          AddToObject(item, "error", NewString("subprocess produced invalid JSON"));
          jsonrpc::AddToArray(modules, item);
          continue;
        }
        jsonrpc::AddToArray(modules, parsed.release());
      }
    }
    const std::string text = jsonrpc::PrintJson(modules);
    cJSON_Delete(modules);
    if (!WriteFileIfChanged(out / "modules.json", text, err)) {
      return false;
    }
  }

  // ---- stdlib.json: source modules (.al next to the binary, plus a
  // stdlib/ directory next to the executable's grandparent when running
  // in-tree) --------------------------------------------------------------
  {
    cJSON *modules = NewArray();
    std::error_code ec;
    std::vector<fs::path> sourceDirs;
    if (fs::exists(libDir, ec)) {
      sourceDirs.push_back(libDir);
    }
    const fs::path repoStdlib = exeDir / ".." / ".." / "stdlib";
    if (fs::exists(repoStdlib, ec)) {
      sourceDirs.push_back(repoStdlib);
    }
    std::vector<std::string> done;
    for (const auto &dir : sourceDirs) {
      for (const auto &entry : fs::directory_iterator(dir, ec)) {
        const fs::path &p = entry.path();
        if (p.extension() != ".al") {
          continue;
        }
        const std::string moduleName = p.stem().string();
        if (std::find(done.begin(), done.end(), moduleName) != done.end()) {
          continue;
        }
        done.push_back(moduleName);
        frontend::ParseOutcome outcome = frontend::ParseFile(p.string(), frontend::ParseOptions{});
        cJSON *item = StdlibModuleToJson(moduleName, outcome);
        outcome.Close();
        jsonrpc::AddToArray(modules, item);
      }
    }
    const std::string text = jsonrpc::PrintJson(modules);
    cJSON_Delete(modules);
    if (!WriteFileIfChanged(out / "stdlib.json", text, err)) {
      return false;
    }
  }

  // ---- intrinsics.json ----------------------------------------------------
  {
    size_t count = 0;
    const char *const *names = CompilerIntrinsicNames(&count);
    cJSON *root = NewObject();
    cJSON *arr = NewArray();
    for (size_t i = 0; i < count; ++i) {
      jsonrpc::AddToArray(arr, NewString(names[i]));
    }
    AddToObject(root, "names", arr);
    const std::string text = jsonrpc::PrintJson(root);
    cJSON_Delete(root);
    if (!WriteFileIfChanged(out / "intrinsics.json", text, err)) {
      return false;
    }
  }

  // ---- builtins.json -------------------------------------------------------
  {
    cJSON *root = NewObject();
    for (const auto &set : kBuiltinSets) {
      cJSON *arr = NewArray();
      for (size_t i = 0; i < set.count; ++i) {
        jsonrpc::AddToArray(arr, NewString(set.methods[i]));
      }
      AddToObject(root, set.type, arr);
    }
    const std::string text = jsonrpc::PrintJson(root);
    cJSON_Delete(root);
    if (!WriteFileIfChanged(out / "builtins.json", text, err)) {
      return false;
    }
  }

  // ---- llm_context.md: single-file quick reference for LLM agents ---------
  if (llmBundle) {
    std::string md;
    md += "# ALang quick reference for LLM agents\n\n";
    md += "Generated by `als --gen-stubs --llm`. Inject as system-prompt context: it covers the canonical\n";
    md += "forms, the hallucination traps, and the machine-readable API surface (see the JSON siblings\n";
    md += "for full signatures).\n\n";

    md += "## Canonical style\n\n";
    md += "Use the canonical form; equivalent spellings exist but stay canonical in new code:\n\n";
    md += "- function definitions: `function` (not func/def/method); classes: `class` (not cls)\n";
    md += "- logical not: `!` (not `not`); continue: `continue` (not cont); instance ref: `this` (not self)\n";
    md += "- f-strings: `%\"...{expr}...\"`; comments: `#`; string quotes: `\"\"`\n";
    md += "- dict: `put`/`contains`; list append: `push`; string trim: `trim`\n";
    md += "- json: `json.stringify`/`json.parse` (dumps/loads are aliases)\n";
    md += "- output: `print(x)` statement-level; `<: x` streaming/no-space\n";
    md += "- type annotations: prefix `x : int = 5` (suffix `x = 5 : int` is equivalent)\n\n";

    md += "## Hallucination traps (write X -> guiding error -> do Y)\n\n";
    md += "- `for x in arr` -> use `'for x : arr'` (the separator is ':')\n";
    md += "- `lambda x: ...` -> use `function(x) { ... }`\n";
    md += "- `__init__`/`constructor` methods -> ALang has no constructors: use attribute initializers and\n";
    md += "  `Point(name=value)` initializer calls; `function __init__` is a compile error\n";
    md += "- `catch (e)` -> `catch e {` (no parentheses)\n";
    for (const auto &hint : common::kCorpusHints) {
      md += "- `" + std::string(hint.name) + "` -> " + hint.hint + "\n";
    }
    md += "- sets are not for-in iterable -> call `s.toList()` first\n\n";

    md += "## Built-in functions (no import)\n\n";
    md += "Type constructors: bool int float str fstr bytes list set dict tensor void\n";
    md += "I/O: print println eprint readLine input feedInput setRawMode readRaw\n";
    md += "Assert/dynamic: assert panic recover eval exec\n";
    md += "Introspection: type len repr isinstance hasattr getattr setattr delattr hash id dir vars callable\n";
    md += "Numbers/format: abs min max sum hex oct bin format any all\n";
    md += "Chars/iteration: range chr ord sorted reversed enumerate zip map filter iter next\n";
    md += "Concurrency: waitGroup waitAll waitAny channel channelSelect mutex atomic coScope coroutines\n";
    md += "Process: exit registerExitHandler\n\n";

    md += "## Builtin type methods\n\n";
    for (const auto &set : kBuiltinSets) {
      md += std::string("- ") + set.type + ": ";
      for (size_t i = 0; i < set.count; ++i) {
        md += set.methods[i];
        if (i + 1 < set.count) {
          md += " ";
        }
      }
      md += "\n";
    }
    md += "\n";

    md += "## Exception hierarchy (catch by these names; MRO matching)\n\n";
    for (const auto &entry : lang::vm::ExceptionHierarchy()) {
      md += std::string("- ") + entry.first;
      if (std::strlen(entry.second) > 0) {
        md += "  <- " + std::string(entry.second);
      }
      md += "\n";
    }
    md += "\n";

    md += "## Native stdlib modules (import <name>; functions camelCase)\n\n";
    std::error_code ec;
    fs::path modulesJson = out / "modules.json";
    if (fs::exists(modulesJson, ec)) {
      std::ifstream in(modulesJson, std::ios::binary);
      std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      jsonrpc::JsonPtr parsed = jsonrpc::ParseJson(text, nullptr);
      if (parsed != nullptr && parsed->type == cJSON_Array) {
        cJSON *item = nullptr;
        cJSON_ArrayForEach(item, parsed.get()) {
          cJSON *nameItem = cJSON_GetObjectItem(item, "name");
          cJSON *funcs = cJSON_GetObjectItem(item, "functions");
          if (nameItem == nullptr || !cJSON_IsString(nameItem)) {
            continue;
          }
          md += std::string("- ") + nameItem->valuestring + ": ";
          if (funcs != nullptr && cJSON_IsArray(funcs)) {
            bool first = true;
            cJSON *fn = nullptr;
            cJSON_ArrayForEach(fn, funcs) {
              cJSON *fnName = cJSON_GetObjectItem(fn, "name");
              if (fnName != nullptr && cJSON_IsString(fnName) && std::strncmp(fnName->valuestring, "__", 2) != 0) {
                if (!first) {
                  md += " ";
                }
                first = false;
                md += fnName->valuestring;
              }
            }
          }
          md += "\n";
        }
      }
    }
    md += "\n";
    md += "Source modules: logging (import logging; Python-style API)\n\n";
    if (!WriteFileIfChanged(out / "llm_context.md", md, err)) {
      return false;
    }
  }
  return true;
}

}  // namespace lsp
}  // namespace lang
