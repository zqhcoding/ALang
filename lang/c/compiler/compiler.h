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

#ifndef __PARSER_COMPILER_COMPILER_H__
#define __PARSER_COMPILER_COMPILER_H__

#include "common/common.h"
#include "common/diagnostic.h"
#include "common/platform.h"
#include "common/stable_vector.h"
#include <algorithm>
#include <memory>
#include <set>
#include <stack>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "vm/flat_hash_map.h"

#include "parser/ast_node.h"
#include "parser/ast_visitor.h"
#include "parser/module_loader.h"
#include "parser/parser.h"
#include "cache/bytecode_cache.h"

#include <atomic>

namespace lang {

namespace vm {
struct GcString;
}

namespace compiler {
namespace pass {
class PassManager;
}
using namespace parser;

// Forward declaration (avoid circular dependency with cache/bytecode_cache.h)
class BytecodeCache;

#define INSTRUCTION(I) Inst_##I,
typedef enum InstType {
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
  Inst_End,
} Inst;
#undef INSTRUCTION

#define TYPE(T) ConstType_##T,
enum ConstType {
#include "lexer/literal_type.list"
  End,
};
#undef TYPE

class Compiler;
class CompilerNodeVisitor;

struct TypeAnnotation;  // Forward declaration

// Type inference - tracks the inferred type of expressions during compilation
struct InferredType {
  enum Kind {
    Unknown,
    Int,
    Float,
    Bool,
    String,
    Bytes,
    List,
    Set,
    Dict,
    Function,
    Class,
    Object,
    Module,
    Void,
    Tensor,
    Wildcard,
  };
  Kind kind{Unknown};
  std::vector<InferredType> params;  // Element types for List/Set/Dict

  bool matches(const TypeAnnotation &annotation) const;
};
using StmtHandlerFunction = bool (Compiler::*)(StmtConstPtr);
using ExprHandlerFunction = bool (Compiler::*)(ExprConstPtr);
using StmtHandlerFunctions = std::unordered_map<StmtType, StmtHandlerFunction>;
using ExprHandlerFunctions = std::unordered_map<ExprType, ExprHandlerFunction>;

struct InstCall {
  Inst inst;         // Instruction type.
  ssize_t offset;    // Extra information. Such as constant pool index, jump offset,
                     // and so on.
  ssize_t lineno;    // Instruction lineno in the code.
  int colStart{-1};  // Column start (-1 = unknown)
  int colLen{-1};    // Column length (-1 = unknown)
};

// Inst_CallIntrin keyword-argument marker. Keyword calls pack
// (posCount << 20) | kwPairCount in the offset, but a kw-only call would
// decode that as a plain positional arg count (offset == kwPairCount) and
// read the first kw-name string slot as the intrinsic descriptor - dispatch
// by the string's address bits (may exit the process). Setting this bit
// makes the packed form unambiguous and keeps plain arg counts (container
// literals with >= 2^20 elements included) decoding exactly.
constexpr ssize_t kIntrinsicKwCallMark = static_cast<ssize_t>(1) << 62;
typedef InstCall *InstCallPtr;
typedef const InstCall *InstCallConstPtr;

// Compile-time container-literal constant (function-parameter defaults):
// a nested tree of scalar constants. For dict the items vector holds
// key/value pairs flattened (even length); set/list hold elements. The
// tree is immutable after compilation and shared across Code copies via
// the owning shared_ptr; the runtime builds a FRESH container from it at
// every default fill (the per-call new-value contract mirrors property
// initializers).
struct Constant;
struct ConstantAggregate {
  ConstType kind{End};  // ConstType_list / ConstType_set / ConstType_dict.
  std::vector<Constant> items;
};

struct Constant {
  ConstType type{End};  // Constant type, default to invalid sentinel.
  union {
    void *addr{nullptr};
    ssize_t int_;
    double float_;
    bool bool_;
    const char *str;
  } value;  // Constant value.
  // Byte length for ConstType_bytes/str/fstr (may contain embedded NULs;
  // C-string pointers alone cannot carry the length). Producers that cannot
  // carry embedded NULs (identifier names etc.) leave it 0.
  size_t strLen{0};
  // Container-literal payload for ConstType_list/set/dict (see
  // ConstantAggregate); null for every other constant kind.
  std::shared_ptr<ConstantAggregate> agg;
};
typedef Constant *ConstantPtr;

// NUL-safe std::string copy of a str/fstr constant's value:
// honors strLen when set; falls back to strlen for constants whose strLen
// was never recorded (identifier-name constants -- they cannot contain NUL,
// so the fallback is exact for them, including the empty string).
inline std::string ConstantString(const Constant &cons) {
  if (cons.value.str == nullptr) {
    return std::string();
  }
  if (cons.strLen != 0) {
    return std::string(cons.value.str, cons.strLen);
  }
  return std::string(cons.value.str);
}

enum CodeType { CodeBlock, CodeFunction, CodeGraph, CodeClass, CodeModule, CodeEnd };
const char *ToStr(CodeType type);

// Initializer table for one imported class: initializable attribute names
// (symbol order) and whether each has an initializer (constant or init
// instruction). Populated at import time from the module's codes; consumed by
// the imported-class construction paths for compile-time validation.
struct ImportedClassInit {
  std::vector<std::string> attrNames;
  std::vector<bool> hasDefault;
  // Parallel to attrNames: `weak`-modifier attributes. They take no
  // initializer (start void) and are exempt from the must-provide-value
  // validation.
  std::vector<bool> isWeak;
};

// Full type annotation for parameterized types (list[str], dict[str, int], list[*], etc.)
struct TypeAnnotation {
  std::string baseType;                 // "int", "float", "list", "set", "dict", "str", "bool", "tensor", "void"
  std::vector<std::string> paramTypes;  // Element type names: ["str"], ["str", "int"], ["*"] for wildcard
  // Nested annotations for parameterized params (list[list[str]]), parallel to
  // paramTypes; an empty entry means the param is a plain name / wildcard and
  // matching falls back to the paramTypes string.
  std::vector<TypeAnnotation> paramAnnotations;
  bool wildcard{false};  // true if list[*]
};

// Where a closure finds the value of one free variable when the closure is
// created. Recorded per Code, parallel to freeVarNames. The compiler resolves
// every capture to a concrete location while the nested body compiles; the
// runtime binds from these records instead of re-searching by name, because
// several same-name bindings can be alive in one frame under block scoping
// and a name search would bind whichever one the final name map holds.
enum class CaptureSourceKind : uint8_t {
  EnclosingLocal = 0,    // index = frame slot in the code that executes DefineFunc
  EnclosingUpvalue = 1,  // index = position in that frame's own upvalue array
  RuntimeLookup = 2,     // resolve by name at creation time (eval/exec code, forward-local captures)
  // index unused. The value is the closure of the function whose frame
  // executes DefineFunc: a closure defined directly inside a nested function
  // reads that function's own name. The binding never passes through the
  // enclosing closure, so that closure does not hold itself.
  EnclosingSelf = 3,
};

struct CaptureSource {
  CaptureSourceKind kind{CaptureSourceKind::RuntimeLookup};
  uint32_t index{0};
};

// A pointer that scheduler workers publish and read without a lock. The
// publisher builds the pointee completely before the publication, so a reader
// that loads the pointer also sees every field of the pointee. The first
// publication wins; a publisher that arrives later keeps the object it built
// for its own use. The owner alone releases the pointee: a copy of the owner
// starts empty, and a move hands the pointer over to the destination, which
// must be empty itself.
class PublishedPtr {
 public:
  PublishedPtr() = default;
  PublishedPtr(const PublishedPtr &) : ptr_(nullptr) {}
  PublishedPtr(PublishedPtr &&other) noexcept : ptr_(other.Exchange(nullptr)) {}
  PublishedPtr &operator=(const PublishedPtr &) { return *this; }
  PublishedPtr &operator=(PublishedPtr &&other) noexcept {
    if (this != &other) {
      Store(other.Exchange(nullptr));
    }
    return *this;
  }
  void *Load() const { return ptr_.load(std::memory_order_acquire); }
  void Store(void *ptr) { ptr_.store(ptr, std::memory_order_release); }
  // Replaces the pointer and returns the previous one.
  void *Exchange(void *ptr) { return ptr_.exchange(ptr, std::memory_order_acq_rel); }
  // Stores `ptr` when the slot is still empty. Returns false and leaves the
  // slot unchanged when another publisher got there first.
  bool Publish(void *ptr) {
    void *expected = nullptr;
    return ptr_.compare_exchange_strong(expected, ptr, std::memory_order_acq_rel, std::memory_order_acquire);
  }

 private:
  std::atomic<void *> ptr_{nullptr};
};

// An index that scheduler workers resolve lazily and then read without a
// lock. Every writer stores the same value, because the resolution reads only
// data that stays immutable after the class link; a release store publishes
// the value and an acquire load reads it. Starts at -1 (unresolved).
class PublishedIndex {
 public:
  PublishedIndex() = default;
  PublishedIndex(const PublishedIndex &other) : index_(other.Load()) {}
  PublishedIndex &operator=(const PublishedIndex &other) {
    Store(other.Load());
    return *this;
  }
  ssize_t Load() const { return index_.load(std::memory_order_acquire); }
  void Store(ssize_t index) { index_.store(index, std::memory_order_release); }

 private:
  std::atomic<ssize_t> index_{-1};
};

struct Code {
  CodeType type;                                         // Type of block/function/graph/module.
  std::string name;                                      // Function, graph or module name.
  std::string sourceFile;                                // Source file where this code was defined.
  std::vector<std::string> symbols;                      // Symbol pool in the namespace.
  std::unordered_map<std::string, ssize_t> symbolIndex;  // Symbol name -> index (compiler, string-keyed)
  vm::Uint32FlatMap<ssize_t> symbolIndexFlat;            // Interned name ID -> index (runtime, uint32-keyed)
  std::vector<uint32_t> symInternIds;                    // Symbol intern IDs (filled by VM at runtime)
  std::vector<Constant> constants;                       // Constant pool in the namespace.
  std::vector<InstCall> insts;                           // Instructions in the namespace.
  std::vector<std::string> argNames;                     // Parameter names.
  std::vector<ssize_t> argIndexes;                       // Parameter name index in symbol pool.
  std::vector<ConstType> argTypes;                       // Parameter types.
  // Parameter annotations that name a user class (not a builtin annotation):
  // parallel to argNames, empty when the parameter has no class annotation.
  // Runtime validation matches the argument's class name via MRO.
  std::vector<std::string> argClassTypes;
  // Full parameter annotations (parallel to argNames): base type plus the
  // parameterized element types (list[int], dict[str, int], list[list[str]]).
  // The runtime callee-entry check walks container elements against these.
  std::vector<TypeAnnotation> argAnnotations;
  std::vector<Constant> argDefaults;           // Parameter default values.
  std::vector<std::string> baseClassNames;     // Base class names (for multiple inheritance)
  std::vector<size_t> baseClassCodeIndexes;    // Lazy-cached base class code indexes (populated at runtime)
  std::vector<ConstType> varTypes;             // Per-variable type annotation (ConstType_End if unknown)
  std::vector<TypeAnnotation> varAnnotations;  // Per-variable full type annotation (for parameterized types)
  std::string returnType;                      // Return type annotation (e.g., "int", "float", "string")
  bool isGenerator{false};  // Body contains 'yield expr': calling it returns a generator object, not a direct run
  size_t parentClassCodeIndex = 0;  // For class methods: the class code index they belong to
  uintptr_t definingModulePtr_{0};  // Module where this class was defined (cast to Object* in vm.cc)
  // Dense per-class counter id allocated by the GC at DefineClass (0 =
  // unallocated / unclassified). Runtime-stamped only - not serialized, so
  // the bytecode cache format is untouched.
  uint32_t classCounterId_{0};
  // Pre-computed method table: methodName -> codeIndex (includes inherited methods via MRO)
  std::unordered_map<std::string, size_t> methodTable;  // methodName -> codeIndex (compiler, string-keyed)
  vm::Uint32FlatMap<size_t> methodTableFlat;            // interned name ID -> codeIndex (runtime, uint32-keyed)
  // True when the runtime one-time cross-module method link (VM::LinkClassMethods)
  // has run for this class. Not serialized; re-linked per session at DefineClass.
  bool methodsLinked{false};
  // Lazily resolved method-form __finalize dispatch for the deferred-finalize
  // pipeline (GcCollector::FinalizeOrDefer): -1 = unresolved, -2 = this class
  // declares no method-form __finalize (own or linked inherited), >= 0 = the
  // method code index. Runtime-only (not serialized, same discipline as
  // methodsLinked); resolved once per class from the flat per-instance
  // closure face and the linked method table, both immutable after the
  // one-time link. Worker threads resolve and read it concurrently, so the
  // stores and loads are atomic.
  PublishedIndex finalizeMethodIndex_;
  // The same lazy per-class cache for the __equals method (see
  // VM::ObjectEquals): -1 unresolved, -2 no method, otherwise the code index.
  PublishedIndex equalsMethodIndex_;
  // Lazily interned type-name object for this class, published by the VM on
  // the first type()/isinstance() use (runtime-only, not serialized - same
  // discipline as the Published caches above). The name text is immutable
  // after compilation and the VM string pool canonicalizes by content, so
  // every concurrent publisher stores an equal pointer and the first
  // publication wins.
  PublishedPtr typeNameObject_;
  vm::StableVector<std::string> stringPool;  // Stable string storage for Constant::value.str
  std::vector<std::string> freeVarNames;     // Free variables captured from enclosing scopes
  // Directly nested named function definitions of this code (name -> the
  // child code's index), recorded when the child Code is created. Compile-time
  // only (not serialized): the recursive-capture check walks these to resolve
  // a captured function name to its defining code, mirroring the runtime
  // scope chain.
  std::vector<std::pair<std::string, size_t>> nestedFuncDefs;
  // True when this named function was defined inside another function or
  // class, false for a module-scope definition. Compile-time only (not
  // serialized): the own-name read in the body consults it. A nested
  // function's own name denotes the running closure, so the read compiles to
  // LoadSelf and never captures the enclosing binding; a module-scope
  // function's own name is its module binding, which every call path serves
  // without a frame closure identity.
  bool isNestedFunction{false};
  // Where each free variable comes from, parallel to freeVarNames. Empty when
  // the code was compiled without records (eval/exec); the runtime then falls
  // back to a name search at closure creation.
  std::vector<CaptureSource> freeVarSources;
  // Names bound as real locals in this code: parameters and bindings created
  // by assignment, for-in, catch, import, type declaration or nested function
  // declaration. Symbol pools additionally hold non-local entries (attribute
  // name strings added as LoadAttr/StoreAttr offsets during this.attr
  // compilation); a closure must never capture those as upvalues -- they map
  // to frame slots nothing ever wrote.
  std::unordered_set<std::string> localDeclNames;
  std::vector<bool> symbolPrivate;  // Parallel to symbols[], true if symbol is _-prefix (private)
  std::vector<bool> symbolConst;    // Parallel to symbols[], true if declared 'const' (read-only)
  // Slot indexes whose binding is owned by a block of this code (module
  // codes only): the binding dies at block or loop-exit, so the frame slot
  // must never sync into the module namespace attrs - the namespace would
  // keep the last value of a binding that is no longer in scope readable
  // after the block ended, and a later block's same-name binding would look
  // like a namespace write.
  // Ordered set: deterministic serialization into the bytecode cache.
  std::set<ssize_t> blockScopedSyms;
  std::set<std::string> privateMethods;  // Method names starting with _ (private access restricted)
  // Member name sets for O(1) implicit this detection (populated during CompileClass)
  std::unordered_set<std::string> classMethodNames;  // Method names of this class (including inherited)
  std::unordered_set<std::string> classAttrNames;    // Attribute names of this class (including inherited)
  // Weak (`weak`-modifier) attribute names of this class (including inherited).
  // Serialized with the other member name sets; the VM re-interns them into
  // weakAttrInternIds at symbol-intern time for the runtime slot protocol.
  std::unordered_set<std::string> classWeakAttrNames;
  // Interned name IDs of the weak attributes (runtime mirror of
  // classWeakAttrNames; rebuilt per session in InternCodeSymbols, like
  // symInternIds / methodTableFlat).
  vm::Uint32FlatMap<uint8_t> weakAttrInternIds;
  // Accessor (`property`) names of this class (including inherited): the
  // getter and setter halves are tracked separately because a property may
  // declare only one side. Serialized with the other member name sets; the
  // VM re-interns them into the dispatch mirrors at symbol-intern time.
  std::unordered_set<std::string> classGetterNames;
  std::unordered_set<std::string> classSetterNames;
  // Accessor dispatch mirrors (runtime, rebuilt per session in
  // InternCodeSymbols): interned property name id -> flat slot index of the
  // hidden accessor method closure stored on the instance (obj->flatAttrs).
  // An absent entry means the class declares no accessor for that name, so
  // the attr read/write fast paths only pay one flat-map probe.
  vm::Uint32FlatMap<uint32_t> getterSlotFlat;
  vm::Uint32FlatMap<uint32_t> setterSlotFlat;
  // Inline method call cache: (classCodeIndex << 32) | methodNameIdx -> methodCodeIndex
  // Populated at runtime by InstCallMethodImm cache miss; checked on subsequent calls.
  // Not serialized -- rebuilt per session.
  vm::Uint64FlatMap<size_t> methodCallCache;
  // Cross-module base class info: (moduleName, classCodeIndexInModuleCodes)
  // Used when a parent class is defined in another .al file (cross-file inheritance).
  std::vector<std::pair<std::string, size_t>> crossModuleBaseClasses;
  // Attribute name to flat index mapping for class codes (index in symbols[]).
  // Populated during class compilation.
  std::unordered_map<std::string, size_t> attrNameToFlatIndex;
  // Inherited attributes whose default resolves only at the end of class
  // compilation: a literal parent default is patched into constants[] late,
  // a non-literal one becomes an init segment or an inherited-init marker
  // late. Recorded when a cross-module base (or a same-module base that
  // itself inherited cross-module) is merged, so construction while the class
  // is still being compiled -- from its own methods or nested classes --
  // can validate initializer coverage before those late steps run. A literal
  // entry holds the parent's constant re-interned into this code's pool; an
  // End-typed entry means an init segment fills the slot at NewObject and the
  // constructor path pushes a void placeholder. Compile-time only, not
  // serialized.
  std::unordered_map<std::string, Constant> classInheritedAttrDefaults;
  // For method codes: maps symbol pool index (used as LoadAttr offset)
  // to the class flat attr index. Populated during method body compilation.
  vm::Uint32FlatMap<size_t> symIdxToFlatAttrIndex;
  // Runtime inline attribute cache: (symOffset) -> packed(classCodeIndex<<32 | flatAttrIndex)
  // Populated at runtime by InstLoadAttr/InstStoreAttr on first hash lookup;
  // subsequent accesses for the same class skip the hash table and go directly to flatAttrs.
  vm::Uint32FlatMap<uint64_t> attrIcCache;
  // Runtime flat-index remap cache for inherited methods on classes with a
  // different flat layout (multiple inheritance): key (classCodeIndex << 32) | parentFlatIdx
  // -> child flat index. Populated by VM::RemapAttrFlatIdx on layout mismatch.
  // Not serialized -- rebuilt per session.
  vm::Uint64FlatMap<size_t> attrRemapCache;
  // Cached closure for inherited method calls (lazily built on first call, shared across calls).
  // Type-erased to avoid including vm.h in compiler.h; cast to std::unordered_map<std::string, vm::Slot>* in vm.cc.
  // Worker threads may build it at the same time: the first complete build is
  // published and the others are discarded.
  PublishedPtr cachedClosure;
  // Pre-interned GcString pointers for string constants (populated by VM at runtime).
  // Parallel to constants[]; null for non-string constants. Enables GcString pointer
  // comparison in CompareLocalConstJumpFalse hot path, avoiding strcmp entirely.
  std::vector<const void *> constInternedGcStrings;
  // Cached interned name IDs for string constants used as method names.
  // Parallel to constants[]; UINT32_MAX = not yet cached. Populated lazily by
  // InstCallMethodImm on first module-function call. Not serialized.
  mutable std::vector<uint32_t> constNameInternIds;
  // Cached closure for methods with NO free variables (created in InstDefineFunc).
  // Type-erased to avoid including vm.h in compiler.h; cast to vm::CallableExt* in vm.cc.
  // Shared across all instances of the defining class, so the refcount stays >= 1 for
  // the VM's lifetime. Released once in VM::~VM. Lazy-populated on first InstDefineFunc
  // by whichever worker gets there first; the other workers keep the closure they built.
  PublishedPtr cachedPlainMethodClosure;
  // Cached final values of a class's init vars (methods + constant fields), so
  // subsequent instantiations skip re-running the class init bytecode.
  // Type-erased std::vector<vm::Slot>* (owning refs, released with the snapshot).
  // Lazy-populated on first instantiation; freed once in VM::~VM.
  PublishedPtr cachedClassInitVars;
  // True when every method of this class has no free variables (cacheable), so
  // cachedClassInitVars reuse is semantically safe (all closures identical per
  // instance, matching the cachedPlainMethodClosure fast path). Compile-time set.
  bool classInitCacheable = true;
};
typedef Code *CodePtr;

// Intrinsic/global builtin names in IntrinsicType enum order (the
// InitIntrinsicSymbols preset). Shared data: `als --gen-stubs` builds its
// intrinsics manifest from the same table.
extern const char *const kCompilerIntrinsicNames[];
extern const size_t kCompilerIntrinsicNameCount;

class Compiler {
 public:
  explicit Compiler(const std::string &filename, bool singleFunctionMode = false, bool forceGraphMode = false,
                    bool importModule = false, bool enableBytecodeCache = true);
  explicit Compiler(Parser *parser, bool singleFunctionMode = false, bool forceGraphMode = false,
                    bool importModule = false, bool enableBytecodeCache = true);
  ~Compiler();

  void Compile();

  // Global bytecode cache control
  static void SetBytecodeCacheEnabled(bool enabled);

  // Analysis mode (tooling): record the rendered inferred type of every
  // name-target initializer while compiling (annotated declarations are
  // skipped -- their annotation already states the type). Bytecode is
  // unaffected; the CLI pipeline keeps this off.
  void SetRecordTypes(bool on) { recordTypes_ = on; }

  struct TypeRecord {
    const parser::ExprNode *target;  // the name expression (owns line/cols)
    std::string type;                // rendered inferred type ("int", "list[int]", ...)
  };

  const std::vector<TypeRecord> &RecordedTypes() const { return recordedTypes_; }

  // Semantic token classification (analysis mode only): positions the lexer
  // cannot classify -- names inside type annotations, call callees, and
  // definition names. The frontend harvests these for textDocument/
  // semanticTokens; the CLI pipeline keeps recording off.
  enum class SemanticTokenKind : uint8_t { Type, Function };
  struct TokenRecord {
    int line;      // 1-based
    int colStart;  // 0-based byte col (parser node convention)
    int colEnd;    // exclusive
    SemanticTokenKind kind;
  };
  void RecordToken(int line, int colStart, int colEnd, SemanticTokenKind kind);
  void RecordTypeExpr(const parser::ExprNode *typeExpr);
  const std::vector<TokenRecord> &RecordedTokens() const { return recordedTokens_; }

  // True while any module body is being compiled (InstImportModule's nested
  // Compiler::Compile). The sysmon heartbeat-stall check exempts this window:
  // a module compile is one long native region with no slice cadence checks,
  // so the heartbeat legitimately goes stale and the SIGURG preemption cannot
  // interrupt it - without the exemption a fresh-checkout first boot (all
  // modules compiling) aborts in a loop, because the aborted run never writes
  // its .alc caches and every restart recompiles. Defined in symbols.cc;
  // call the free function below from other TUs.
  static bool IsCompiling();
  static bool IsBytecodeCacheEnabled();

  const std::string &filename() const { return filename_; }
  const vm::StableVector<Code> &codes() const { return codes_; }
  // Diagnostics emitted during this compile (kept for bytecode-cache replay).
  const std::vector<compiler::CachedDiagnostic> &warnings() const { return warnings_; }
  const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap() const { return sharedModuleData_->codes; }
  // Register the class codes of earlier compile units (the host module and
  // earlier eval strings) under one synthetic module. A class compiled by
  // this unit then inherits from them through the cross-module base path:
  // the parent's attribute and method names join the child, and inherited
  // attribute initializers emit the inherited-init marker the VM resolves
  // along the base chain at instantiation.
  void RegisterResidentClasses(std::vector<Code> classCodes);

  // Add an import path to the module loader (for VM to add root entry dir to child compilers)
  void AddModuleImportPath(const std::string &path) { moduleLoader_->AddImportPath(path); }

  // Re-anchor this compiler (and its module loader) to a shared entry directory.
  // Used by the VM when lazily compiling an imported module at runtime: the
  // module's own directory is not the canonical anchor -- all modules of a run
  // must anchor their canonical ids at the same root entry dir, otherwise the
  // emitted ids (and the cache keys) would not match those produced by the
  // top-level compile of the same program.
  void SetEntryDirectory(const std::string &entryDir) {
    if (entryDir.empty() || moduleLoader_ == nullptr) {
      return;
    }
    moduleLoader_->SetEntryDirectory(entryDir);
    rootEntryDirectory_ = moduleLoader_->GetEntryDirectory();
  }

  // "return function Name(){}" reaches the compiler as two sibling statements
  // (Return(null) + Function) because the parser only accepts anonymous
  // function literals as expressions. Pair them by AST adjacency: a Function
  // statement whose previous sibling was a null Return carries the one-shot
  // returnSplitPair_ flag, which alone authorizes the DefineFunc/ReturnVal
  // reorder in CompileFunction. The previous instruction-stream-adjacency
  // heuristic also matched a void return buried inside an if body followed by
  // an unrelated function definition, swapped the stream under that guard's
  // jump and turned the guard's false branch into the return itself.
  bool CallStmtHandler(StmtConstPtr stmt) {
    const bool isNullReturn = stmt->type == StmtType_Return && stmt->stmt.Return.value == nullptr;
    if (stmt->type == StmtType_Function && prevStmtNullReturn_) {
      returnSplitPair_ = true;
    }
    prevStmtNullReturn_ = false;
    // The terminator flag reflects the statement being compiled: every
    // statement starts clear, and only return/throw/break/continue set it.
    // After a body's statement loop the flag therefore reports whether the
    // LAST statement of that body ended control flow.
    lastStatementTerminated_ = false;
    const bool handled = (this->*stmtHandlers_[stmt->type])(stmt);
    if (stmt->type == StmtType_Function) {
      returnSplitPair_ = false;  // consumed by CompileFunction, or invalid here
    }
    prevStmtNullReturn_ = isNullReturn && handled;
    return handled;
  }

  // Return true if expr was handled, otherwise return false.
  // Every expression compile goes through this dispatcher, so the depth
  // scope here bounds the whole recursive expression walk (binary chains,
  // unary chains, call/attribute chains, nested containers): a flat token
  // run like "1+1+...+1" parses iteratively (parser depth stays flat) but
  // builds a left-deep AST whose compile walk would otherwise recurse once
  // per chain item with no bound and smash the C++ stack.
  bool CallExprHandler(ExprConstPtr expr) {
    ExprDepthScope depthScope{this};
    if (exprDepth_ > maxExprDepth_) {
      ReportExprDepthExceeded(expr);  // exits the process
    }
    return (this->*exprHandlers_[expr->type])(expr);
  }

  void Dump();

  // Collect direct + transitive module codes for recursive dump
  // Only called when -v (dump) is active -- no compile-time overhead
  std::unordered_map<std::string, std::vector<Code>> CollectTransitiveModuleCodes();

  // Import symbols from another module into the current code's symbol pool.
  // Used by eval() to make existing globals visible to dynamically compiled code.
  void ImportSymbols(const std::vector<std::string> &symbols) {
    for (const auto &s : symbols) {
      AddSymbol(s);
    }
  }
  // When true, module-level code uses LoadName/StoreName (dict-based resolution)
  // instead of LoadLocal/StoreLocal (index-based), for eval/exec with namespace support.
  void setUseDictAccess(bool v) { useDictAccess_ = v; }
  bool UseDictAccess() { return useDictAccess_ && CurrentCode().type == CodeModule; }

  // Record a module-scope store to a name that is currently a compiled
  // module-level function: the global slot no longer necessarily holds that
  // function, so 'co name(kwargs=...)' must not resolve statically. See
  // CompileCo's kwargs branch.
  void NoteModuleFuncRebind(const std::string &name) {
    if (CurrentCode().type == CodeModule && funcNameToCodeIndex_.count(name) > 0) {
      moduleFuncRebindNames_.insert(name);
    }
  }
  InstType LoadInst() { return UseDictAccess() ? Inst_LoadName : Inst_LoadLocal; }

  // Check if accessing a private member (name starts with _) from outside its defining scope.
  // Returns true and sets errorMsg if the access should be blocked.
  // entityName: the object/module name (e.g., "status" or "obj")
  // memberName: the attribute/method name (e.g., "_running" or "_helper")
  bool IsPrivateAccess(const std::string &entityName, const std::string &memberName, std::string &errorMsg);
  // True unless the receiver names a parameter annotated with a class the
  // compiling method provably does not belong to. An unannotated receiver has
  // no static class and the runtime check decides; an annotated one is
  // compatible when it is the method's own class or derives from it.
  bool ReceiverAllowsPrivateAccess(const std::string &entityName);
  // True when the class chain that starts at `className` is known to contain
  // `target`; an unresolvable name anywhere in the chain answers true.
  bool ClassNameChainContains(const std::string &className, const std::string &target, int depth);
  InstType StoreInst() { return UseDictAccess() ? Inst_StoreName : Inst_StoreLocal; }

 private:
  void Init();
  void InitCompileHandlers();
  void RunDefaultPassPipeline();
  static void BuildDefaultPassPipeline(pass::PassManager *pm);
  void InitIntrinsicSymbols();
  void InitNativeClasses();

  // Compile statement.
  bool CompileModule(StmtConstPtr stmt);
  bool CompileExpr(StmtConstPtr stmt);
  // Bare-name declaration: creates the binding when the name resolves to no
  // existing binding anywhere visible (flagged maybe-unassigned until a real
  // assignment clears the flag), and does nothing when the name already
  // binds (builtins, consts, imports, any enclosing binding). Returns true
  // when the statement was handled as a declaration (no instructions).
  bool CompileBareNameDeclaration(const std::string &name, ExprConstPtr nameExpr);
  bool CompileTypeDecl(StmtConstPtr stmt);
  bool CompileAssign(StmtConstPtr stmt);
  bool CompileMultiAssign(StmtConstPtr stmt);
  bool CompileAugAssign(StmtConstPtr stmt);
  bool CompileReturn(StmtConstPtr stmt);
  bool CompileGraph(StmtConstPtr stmt);
  bool CompileFunction(StmtConstPtr stmt);
  bool CompileClass(StmtConstPtr stmt);
  bool CompileProperty(StmtConstPtr stmt);
  bool CompileBlock(StmtConstPtr stmt);
  bool CompileIf(StmtConstPtr stmt);
  bool CompileWhile(StmtConstPtr stmt);
  bool CompileFor(StmtConstPtr stmt);
  // T9: Specialized lowering for 'for elem : range(N)' (single-arg range).
  // Skips list allocation; uses elem directly as the loop counter.
  bool CompileForRangeSingle(StmtConstPtr stmt, ExprConstPtr rangeArg, const std::string &elemName, ssize_t elemIndex,
                             int lineno, ExprConstPtr element, size_t len, const StmtConstPtr *body,
                             bool elemRouteExtern, const std::function<void()> &bindElement,
                             ssize_t elemReplacedBinding);
  // T8: Returns true if the loop body does not mutate the length of the
  // iterable named 'iterName' (no append/pop/clear/insert/remove/extend/erase
  // calls on it). Conservative: returns false if unsure.
  // Loop-body binding reset pre-scan: names the loop body creates at its top
  // level and that some body read (any depth, including nested function
  // bodies) reaches textually before the creating assignment get a
  // ResetSlot instruction at each iteration start, so reading them before
  // the assignment raises NameError instead of serving the previous
  // iteration's stale value.
  void ScanLoopBodyResetCandidates(const StmtConstPtr *body, size_t len, std::vector<std::string> &candidates);
  void CollectNameReadsInExpr(ExprConstPtr expr, std::unordered_set<std::string> &reads);
  void CollectNameReadsInStmt(StmtConstPtr stmt, std::unordered_set<std::string> &reads);
  bool AssignWouldCreateLocalBinding(const std::string &name, const std::unordered_set<std::string> &simulatedCreated);
  bool CompileBreak(StmtConstPtr stmt);
  bool CompileContinue(StmtConstPtr stmt);
  bool CompilePass(StmtConstPtr stmt);
  bool CompileImport(StmtConstPtr stmt);
  bool CompileStdCin(StmtConstPtr stmt);
  bool CompileStdCout(StmtConstPtr stmt);
  bool CompileTry(StmtConstPtr stmt);
  bool CompileThrow(StmtConstPtr stmt);
  bool CompileYield(StmtConstPtr stmt);
  bool CompileExtern(StmtConstPtr stmt);

  // Compile expression.
  bool CompileBinary(ExprConstPtr expr);
  bool CompileTernary(ExprConstPtr expr);
  bool CompileUnary(ExprConstPtr expr);
  bool CompileAttribute(ExprConstPtr expr);
  bool CompileSubscript(ExprConstPtr expr);
  bool CompileSlice(ExprConstPtr expr);
  bool CompileList(ExprConstPtr expr);
  // CompileList with per-element anonymous-function holder names: when
  // `holders` is given and holders[i] is a simple name, an anonymous
  // function literal at element i takes that name as its holder (the
  // contract of an anonymous function assigned to a single local name).
  bool CompileListWithHolders(ExprConstPtr expr, ExprConstPtr *holders);
  bool CompileDict(ExprConstPtr expr);
  bool CompileSet(ExprConstPtr expr);
  // Function-parameter default values beyond flat literals: nested
  // container literals (list/set/dict of compile-time constants) and the
  // void literal. Builds the ConstantAggregate tree for container forms;
  // returns false (with a guiding message in `err`) for any non-constant
  // expression - the existing "invalid function parameters" report site
  // renders it.
  bool BuildConstDefaultTree(ExprConstPtr expr, Constant &out, std::string &err);
  bool CompileCall(ExprConstPtr expr);
  bool CompileKwPair(ExprConstPtr expr);
  // Field-width guards for the packed call offsets. The keyword-call
  // encodings pack (posCount << 20) | kwCount into one offset; a count that
  // outgrows its 20-bit field spills into the neighbor and silently
  // corrupts the call, so the emitter rejects it at compile time.
  void GuardKwCallFieldWidth(size_t posCount, size_t kwCount, int lineno, int colStart, int colLen);
  // The CallMethodImm encodings pack (argCount << 24) | methodNameIndex;
  // same spill hazard for the 24-bit method-name constant index.
  void GuardMethodNameIndex(ssize_t methodNameIndex, int lineno, int colStart);
  void EmitKeywordArgs(const std::vector<ExprConstPtr> &positionalArgs,
                       const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs, int lineno, int colStart,
                       int colLen);
  size_t DeKwargsAndEmitArgs(size_t codeIndex, size_t thisSlotOffset, const std::vector<ExprConstPtr> &positionalArgs,
                             const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                             const std::string &funcName, int lineno, int colStart, int colLen);
  // Core overload taking the callee Code directly: lets callers resolve
  // methods in imported module codes (cross-module parent classes) that do
  // not live in this compiler's codes_ vector.
  size_t DeKwargsAndEmitArgs(const Code &targetCode, size_t thisSlotOffset,
                             const std::vector<ExprConstPtr> &positionalArgs,
                             const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                             const std::string &funcName, int lineno, int colStart, int colLen);
  // Emits a qualified parent-class method call (ParentName.Method(args) or
  // mod.ParentName.Method(args)) as LoadLocal this + CallMethodExplicit, so
  // the parent body keeps this bound to the current instance.
  // Returns false when 'this' is not in scope (top-level code): the caller
  // falls through to the generic method paths. targetClassName is the
  // DEFINING class name the runtime class lookup resolves; importedParent
  // selects the shared-module code search used for kw-arg reordering;
  // displayPath is only used for log/error text.
  bool EmitParentClassMethodCall(const std::string &targetClassName, bool importedParent,
                                 const std::string &displayPath, const std::string &funcName, ExprConstPtr expr,
                                 ExprConstPtr funcNameExpr, const std::vector<ExprConstPtr> &posArgs,
                                 const std::vector<std::pair<std::string, ExprConstPtr>> &kwPairs, bool hasKw,
                                 const std::string &definingModule = std::string());
  // Resolves a method's Code across the class's MRO for kw-arg reordering
  // (mirrors the runtime LinkClassMethods lookup). Same-module bases are
  // already merged into the class's methodTable; cross-module bases are
  // resolved through the shared module codes by base class name. *outOwner
  // is the codes vector the returned Code lives in (nullptr = this
  // compiler's codes_). Returns nullptr when unresolvable.
  const Code *FindMethodCodeForKwargs(const Code &cls, const std::vector<Code> *ownerCodes,
                                      const std::string &methodName, const std::vector<Code> **outOwner, int depth);
  bool CompileName(ExprConstPtr expr);
  bool CompileLiteral(ExprConstPtr expr);
  bool CompileAnonFunc(ExprConstPtr expr);
  bool CompileTypeAnnotated(ExprConstPtr expr);
  bool CompileWildcard(ExprConstPtr expr);
  bool CompileCo(ExprConstPtr expr);

  // Bind arguments with function for JIT.
  void CompileJitCallFunction(const std::string &funcName, ssize_t funcSymIndex, int lineno);

  size_t CurrentCodeIndex() {
    // Strict bounds guard: an index >= codes_.size() reads reserved-but-
    // unconstructed Code memory (the ASan container-overflow and the
    // downstream 17-function compile SIGSEGV both came through here).
    // Controlled bust with the index/size captured for the fix.
    const size_t idx = codeStack_.top();
    if (idx >= codes_.size()) {
      std::fprintf(stderr, "[CODESTACK] CurrentCodeIndex out of range: idx=%zu codes_.size=%zu codeStack_.size=%zu\n",
                   idx, codes_.size(), codeStack_.size());
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
    return idx;
  }
  Code &CurrentCode() {
    const size_t idx = codeStack_.top();
    if (idx >= codes_.size()) {
      std::fprintf(stderr, "[CODESTACK] CurrentCode out of range: idx=%zu codes_.size=%zu codeStack_.size=%zu\n", idx,
                   codes_.size(), codeStack_.size());
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
    return codes_[idx];
  }
  Code &code(size_t index) { return codes_[index]; }

  std::vector<std::string> &symbolPool(size_t index) { return code(index).symbols; }
  std::unordered_map<std::string, ssize_t> &symbolIndexMap(size_t index) { return code(index).symbolIndex; }
  std::vector<Constant> &constantPool(size_t index) { return code(index).constants; }
  std::vector<InstCall> &instructions(size_t index) { return code(index).insts; }
  void AddInstruction(const InstCall &inst) {
    CurrentCode().insts.emplace_back(inst);
    lastInst_ = inst;
  }
  // Emits into a specific code (block-exit slot clears fire at the owning
  // block's code, which may differ from the current top while nested
  // functions compile).
  void AddInstructionTo(size_t codeIndex, const InstCall &inst) {
    codes_[codeIndex].insts.emplace_back(inst);
    lastInst_ = inst;
  }
  // Add symbol to both vector and hash map, return index (reuse existing if found)
  ssize_t AddSymbol(const std::string &name) {
    auto &indexMap = symbolIndexMap(CurrentCodeIndex());
    auto iter = indexMap.find(name);
    if (iter != indexMap.end()) {
      return iter->second;  // Symbol already exists, return existing index
    }
    auto &symbols = symbolPool(CurrentCodeIndex());
    ssize_t index = symbols.size();
    symbols.emplace_back(name);
    indexMap[name] = index;
    // Mark _-prefix symbols as private
    CurrentCode().symbolPrivate.emplace_back(!name.empty() && name[0] == '_');
    CurrentCode().symbolConst.emplace_back(false);
    return index;
  }
  // Force-creates a new symbol even when the name already exists: the old
  // pool entry keeps its index (earlier instructions carry it verbatim) and
  // the name map now points at the new slot. Used by for-in elements (a
  // fresh binding per loop under block scoping) and by re-creation after a
  // block exit erased the name.
  ssize_t AddSymbolForceNew(const std::string &name) {
    const ssize_t index = AddSymbolNoMap(name);
    BindSymbolName(name, index);
    return index;
  }
  // Pool entry + parallel arrays WITHOUT a name-map write: the caller binds
  // the name later (for-in elements bind after the iterator expression so
  // the iterator sees the pre-loop bindings).
  ssize_t AddSymbolNoMap(const std::string &name) {
    auto &symbols = symbolPool(CurrentCodeIndex());
    const ssize_t index = symbols.size();
    symbols.emplace_back(name);
    CurrentCode().symbolPrivate.emplace_back(!name.empty() && name[0] == '_');
    CurrentCode().symbolConst.emplace_back(false);
    return index;
  }
  void BindSymbolName(const std::string &name, ssize_t index) { symbolIndexMap(CurrentCodeIndex())[name] = index; }
  // Block scoping: open block scopes within the current function. Each entry
  // lists the symbol indexes created inside that block; names die at block
  // exit (the name map entry is erased; the frame slot stays allocated for
  // closures that captured it while the block was alive). An empty stack
  // means function-root level, where bindings persist.
  // replacedBindings records the name-map entries a block binding displaced:
  // a block-level assignment to a builtin-function name shadows the builtin
  // with a fresh slot, and the pop restores the builtin binding (the preset
  // slot's map entry) so the builtin recovers at block exit.
  struct BlockOwnedScope {
    size_t codeIndex;
    std::vector<ssize_t> syms;
    std::unordered_map<std::string, ssize_t> replacedBindings;
  };
  std::vector<BlockOwnedScope> blockOwnedScopes_;

  void PushBlockScope() { blockOwnedScopes_.push_back({CurrentCodeIndex(), {}, {}}); }

  // Registers a freshly created symbol index into the innermost block scope
  // (a no-op at function root level: root bindings persist). Re-creating a
  // name in a later block creates a new binding: a name whose binding ended
  // resolves normally again once it is re-created. A scope records its
  // owning code index: a nested function
  // compiling inside an open block must not register its own-frame slots
  // there (the indexes belong to a different code's pool).
  // replacedBinding is the name-map entry the new binding displaced (-1 when
  // the name was unmapped); the pop restores it instead of leaving the name
  // without a binding. Only builtin preset slots produce a non-negative
  // entry today: an assignment to a plain pre-existing binding updates that
  // binding, which is never shadowed. A for-in element also passes the
  // binding it shadows (a parameter, a local, an import namespace or a
  // builtin), restored at loop exit.
  void RegisterBlockOwned(ssize_t symIdx, ssize_t replacedBinding = -1) {
    if (symIdx < 0) {
      return;
    }
    auto &pool = symbolPool(CurrentCodeIndex());
    if (static_cast<size_t>(symIdx) < pool.size()) {
      // A live binding (re-created after an earlier block expired the name,
      // or a fresh one) is authoritative: a stale expiry must not gate reads.
      expiredNamesByCode_[CurrentCodeIndex()].erase(pool[static_cast<size_t>(symIdx)]);
      // The binding this registration creates is the one forward-local
      // captures of this name have been waiting for: rewrite their
      // RuntimeLookup records to a slot-based capture before anything else
      // can observe them.
      ResolveForwardCapturedSlots(pool[static_cast<size_t>(symIdx)], symIdx);
    }
    if (blockOwnedScopes_.empty()) {
      return;
    }
    auto &scope = blockOwnedScopes_.back();
    if (scope.codeIndex != CurrentCodeIndex()) {
      return;
    }
    // Module-frame bookkeeping: the slot's binding is owned by an open block
    // of this module code, so the namespace sync paths must skip it (the
    // binding dies at block exit; the namespace never sees its value). Root
    // bindings (no open block) keep syncing - the module namespace is their
    // storage face.
    if (codes_[CurrentCodeIndex()].type == CodeModule) {
      codes_[CurrentCodeIndex()].blockScopedSyms.insert(symIdx);
    }
    scope.syms.emplace_back(symIdx);
    if (replacedBinding >= 0 && static_cast<size_t>(symIdx) < pool.size()) {
      scope.replacedBindings[pool[static_cast<size_t>(symIdx)]] = replacedBinding;
    }
  }

  // True when compiling inside an open block scope of the current code:
  // names created now die at scope exit.
  bool InsideBlockScope() {
    return !blockOwnedScopes_.empty() && blockOwnedScopes_.back().codeIndex == CurrentCodeIndex();
  }

  // True when symIdx is a binding that a still-open block of codeIndex owns:
  // the binding dies when that block exits. Used to decide whether a nested
  // function must capture a module-level name as a frame slot (per-iteration
  // loop elements and block-owned names stay live per iteration) instead of
  // loading the module global.
  bool IsLiveBlockBinding(size_t codeIndex, ssize_t symIdx) const {
    if (symIdx < 0) {
      return false;
    }
    for (const auto &scope : blockOwnedScopes_) {
      if (scope.codeIndex != codeIndex) {
        continue;
      }
      for (ssize_t owned : scope.syms) {
        if (owned == symIdx) {
          return true;
        }
      }
    }
    return false;
  }

  // Pops the innermost block scope, erases its names, and CLEARS the frame
  // slots of names no closure captured (an unused slot would otherwise keep
  // its last heap value alive until frame exit). Captured slots keep their value: the
  // capturing closure legitimately extends the binding's lifetime.
  // The captureSnapshot is the value SnapshotCapturedSlots() returned before
  // the block compiled: slots logged as captured during the block keep their
  // value, everything else is cleared.
  // PopBlockScopeWithClear pops a LOOP-BODY scope: the names die at the
  // LOOP EXIT, so the slot-clear instructions are DEFERRED to
  // FlushLoopClears (called at the exit patch point, after the back-edge --
  // emitting them inside the loop would release per-iteration values while
  // the loop still runs, e.g. a coroutine handle whose result the next
  // iteration's scheduler state still consults).
  std::vector<ssize_t> pendingLoopClears_;

  // deferClear: loop-body scopes defer the slot clears to the loop exit
  // (FlushLoopClears) -- emitting them at the back-edge would release
  // per-iteration values while the loop still runs. If/bare-block scopes
  // emit inline (the block exit IS the scope exit).
  void PopBlockScopeWithClear(size_t captureSnapshot, int lineno, int colStart, bool deferClear) {
    if (blockOwnedScopes_.empty()) {
      return;
    }
    BlockOwnedScope scope = blockOwnedScopes_.back();
    blockOwnedScopes_.pop_back();
    std::vector<ssize_t> capturedSlice = CapturedSlotsSince(captureSnapshot);
    std::unordered_set<ssize_t> captured(capturedSlice.cbegin(), capturedSlice.cend());
    auto &indexMap = symbolIndexMap(scope.codeIndex);
    auto &pool = symbolPool(scope.codeIndex);
    // Dict-based frames (eval/exec) resolve names through the code's
    // symbolIndexFlat at runtime, so the name->index entries must persist
    // there; visibility is gated at compile time by expiredNamesByCode_.
    const bool keepMapEntries = useDictAccess_ && codes_[scope.codeIndex].type == CodeModule;
    for (ssize_t symIdx : scope.syms) {
      if (symIdx < 0 || static_cast<size_t>(symIdx) >= pool.size()) {
        continue;
      }
      const std::string &name = pool[static_cast<size_t>(symIdx)];
      // The block-owned binding dies here: its maybe-unassigned flag dies
      // with it (a bare declaration inside the block cannot outlive the
      // binding it describes).
      ClearNameMaybeUnassignedIn(scope.codeIndex, name);
      // Forward-local captures log only the NAME (the slot did not exist at
      // capture time); they keep and close the slot like slot-logged ones.
      const bool symCaptured = captured.count(symIdx) > 0 || NameForwardCaptured(scope.codeIndex, name);
      // A displaced binding (a builtin preset slot, or the outer binding a
      // loop element shadowed) is restored: the map points back at it and
      // the expiry registration unwinds, and only the block binding's own
      // slot is released. The restored binding's own intrinsic-shadow
      // registration (an import or a module-level rebind occupying a preset
      // slot) stays: it still shadows the builtin after the block, and reads
      // must keep resolving to it instead of falling back to LoadIntrin.
      auto replacedIter = scope.replacedBindings.find(name);
      if (replacedIter != scope.replacedBindings.end() && replacedIter->second >= 0) {
        if (!keepMapEntries) {
          indexMap[name] = replacedIter->second;
        }
        expiredNamesByCode_[scope.codeIndex].erase(name);
        if (!symCaptured) {
          if (deferClear) {
            pendingLoopClears_.emplace_back(symIdx);
          } else {
            AddInstructionTo(
              scope.codeIndex,
              {.inst = Inst_ClearSlot, .offset = symIdx, .lineno = lineno, .colStart = colStart, .colLen = 1});
          }
        }
        continue;
      }
      if (!keepMapEntries) {
        indexMap.erase(name);
      }
      expiredNamesByCode_[scope.codeIndex].insert(name);
      if (!symCaptured) {
        if (deferClear) {
          pendingLoopClears_.emplace_back(symIdx);
        } else {
          AddInstructionTo(
            scope.codeIndex,
            {.inst = Inst_ClearSlot, .offset = symIdx, .lineno = lineno, .colStart = colStart, .colLen = 1});
        }
      }
    }
  }

  // Emits the deferred loop-exit slot clears (into the current code).
  void FlushLoopClears() {
    for (ssize_t symIdx : pendingLoopClears_) {
      AddInstruction({.inst = Inst_ClearSlot, .offset = symIdx, .lineno = 0, .colStart = 0, .colLen = 1});
    }
    pendingLoopClears_.clear();
  }

  // Names whose block-scoped bindings died (per code): reads of these names
  // must not fall through to the deferred runtime-global resolution (the
  // name map entry is erased, but the deferred tier would re-add the name
  // and the runtime global scan would still find the slot).
  std::unordered_map<size_t, std::unordered_set<std::string>> expiredNamesByCode_;

  // Bare-name declarations ("a lone identifier on its own line") create a
  // binding flagged MAYBE-UNASSIGNED: until a real assignment clears the
  // flag, every read of the name is a compile error, because the declaration
  // itself assigns nothing and control flow may reach the read through a
  // path that never assigned it. The flag lives on the DECLARING code; the
  // per-resolution read checks consult the code that owns the binding.
  // Clears: a statement-level assignment to the name. Branches that end in
  // return/throw/break/continue are exempt from the every-branch clearing
  // rule (control never reaches past them). A loop body's clears lift while
  // the body compiles and the pre-body flags return afterwards, because the
  // body may run zero times; closures created after the in-body assignment
  // read the assigned binding. The flags die with their bindings at block
  // exit.
  std::unordered_map<size_t, std::unordered_set<std::string>> maybeUnassignedNames_;

  void MarkNameMaybeUnassigned(const std::string &name) { maybeUnassignedNames_[CurrentCodeIndex()].insert(name); }

  void ClearNameMaybeUnassigned(const std::string &name) { maybeUnassignedNames_[CurrentCodeIndex()].erase(name); }

  void ClearNameMaybeUnassignedIn(size_t codeIndex, const std::string &name) {
    auto it = maybeUnassignedNames_.find(codeIndex);
    if (it != maybeUnassignedNames_.end()) {
      it->second.erase(name);
    }
  }

  bool NameMaybeUnassignedIn(size_t codeIndex, const std::string &name) const {
    auto it = maybeUnassignedNames_.find(codeIndex);
    return it != maybeUnassignedNames_.end() && it->second.count(name) > 0;
  }

  // Snapshot of the current code's maybe-unassigned flags: a control-flow
  // body lifts the clearing effect of its assignments while it compiles
  // (same-body assignments dominate later reads in the same body), and the
  // pre-body flags return afterwards, because the body may run zero times.
  std::unordered_set<std::string> SnapshotMaybeUnassigned() {
    auto it = maybeUnassignedNames_.find(CurrentCodeIndex());
    return it != maybeUnassignedNames_.end() ? it->second : std::unordered_set<std::string>{};
  }

  void RestoreMaybeUnassigned(const std::unordered_set<std::string> &snapshot) {
    maybeUnassignedNames_[CurrentCodeIndex()] = snapshot;
  }

  // Guiding error for a read of a bare-declared name that no path has
  // assigned yet. Both remedies the message names fix it: an initial value
  // right after the declaration, or an assignment in every branch that
  // reaches the read.
  void RejectMaybeUnassignedRead(const std::string &name, int lineno, int colStart, int colLen) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                 "'" + name +
                                   "' may be uninitialized here: its bare-name declaration has not been assigned "
                                   "on every path before this read; assign it an initial value right after the "
                                   "declaration, or assign it in every branch before reading it");
  }

  // True when the last compiled statement of the current body ended control
  // flow (return/throw/break/continue): such a branch is exempt from the
  // every-branch clearing rule, since nothing after it executes.
  bool lastStatementTerminated_{false};

  void ExpireName(size_t codeIndex, const std::string &name) { expiredNamesByCode_[codeIndex].insert(name); }

  bool NameExpired(size_t codeIndex, const std::string &name) const {
    auto it = expiredNamesByCode_.find(codeIndex);
    return it != expiredNamesByCode_.end() && it->second.count(name) > 0;
  }

  // Frame slots of a code captured by nested closures, in discovery order.
  // A capture is logged when the compiler records an EnclosingLocal source:
  // the slot lives in the defining scope's frame, and the logging code index
  // is that scope's code. Loop-exit close and clear decisions read the slice
  // since a snapshot taken before the loop body compiled.
  std::unordered_map<size_t, std::vector<ssize_t>> captureLogByCode_;

  // Names nested closures captured FORWARD-LOCALLY (the binding did not
  // exist when the closure compiled, so no slot could be logged). Loop-exit
  // keep and back-edge close decisions consult this set in addition to the
  // slot log: a forward-captured binding stays live and isolates per
  // iteration exactly like a slot-logged capture.
  std::unordered_map<size_t, std::unordered_set<std::string>> captureNamesByCode_;

  bool NameForwardCaptured(size_t codeIndex, const std::string &name) const {
    auto it = captureNamesByCode_.find(codeIndex);
    return it != captureNamesByCode_.end() && it->second.count(name) > 0;
  }

  // Forward-local captures waiting for their defining binding to compile.
  // A closure reading a name the enclosing body assigns LATER registers
  // here (keyed by the defining code): no slot exists at capture time, so
  // the record stays RuntimeLookup and the runtime name search would bind
  // whichever same-name pool entry it finds first -- under block scoping a
  // re-bound name has several entries and the search picks an earlier
  // block's dead slot, leaving the closure reading void. When the later
  // assignment compiles and creates the binding, ResolveForwardCapturedSlots
  // rewrites the waiting records to EnclosingLocal on that slot.
  struct PendingForwardCapture {
    std::string name;
    size_t closureCodeIndex;
    size_t recordIndex;
  };
  std::unordered_map<size_t, std::vector<PendingForwardCapture>> pendingForwardCapturesByCode_;

  // Capture-time defining code per captured name, keyed by the capturing
  // code. The nested capture-cycle check resolves a captured name through
  // these records instead of re-resolving it against the check-time scope
  // chain: a same-name definition compiled AFTER the capturing body would
  // otherwise invent capture edges that do not exist (a shadow defined later
  // is not what the earlier capture bound). A name captured before its
  // binding existed records here when the binding's slot resolves.
  std::unordered_map<size_t, std::vector<std::pair<std::string, size_t>>> captureDefiners_;

  // The assignment target an anonymous function literal is being compiled
  // for (set by the assignment compiler just before the value compiles,
  // consumed by the function compiler). The literal takes the holder as its
  // code name: the body's read of the holder then denotes the running
  // closure (the named-function rule) instead of capturing the enclosing
  // binding, which would make the closure hold itself through its upvalue.
  std::string pendingAnonHolderName_;

  void ResolveForwardCapturedSlots(const std::string &name, ssize_t slotIdx) {
    auto iter = pendingForwardCapturesByCode_.find(CurrentCodeIndex());
    if (iter == pendingForwardCapturesByCode_.end() || slotIdx < 0) {
      return;
    }
    auto &pending = iter->second;
    for (size_t k = 0; k < pending.size();) {
      if (pending[k].name != name) {
        ++k;
        continue;
      }
      auto &closureCode = codes_[pending[k].closureCodeIndex];
      if (pending[k].recordIndex < closureCode.freeVarSources.size()) {
        closureCode.freeVarSources[pending[k].recordIndex] =
          CaptureSource{CaptureSourceKind::EnclosingLocal, static_cast<uint32_t>(slotIdx)};
      }
      // The capture resolves here: record the defining code for the nested
      // capture-cycle check (the capture compiled before the binding existed,
      // so only this rewrite knows where it landed).
      captureDefiners_[pending[k].closureCodeIndex].emplace_back(name, CurrentCodeIndex());
      pending.erase(pending.begin() + static_cast<ptrdiff_t>(k));
    }
    if (pending.empty()) {
      pendingForwardCapturesByCode_.erase(iter);
    }
  }

  // Drops a code's unresolved forward-capture registrations at its compile
  // end: a name the body never binds leaves its records as RuntimeLookup,
  // which the runtime resolves as before, and nothing leaks across codes.
  void ClearPendingForwardCaptures(size_t codeIndex) { pendingForwardCapturesByCode_.erase(codeIndex); }

  size_t SnapshotCapturedSlots() {
    auto iter = captureLogByCode_.find(CurrentCodeIndex());
    return iter == captureLogByCode_.end() ? 0 : iter->second.size();
  }

  std::vector<ssize_t> CapturedSlotsSince(size_t snapshot) {
    auto iter = captureLogByCode_.find(CurrentCodeIndex());
    if (iter == captureLogByCode_.end() || snapshot >= iter->second.size()) {
      return {};
    }
    return std::vector<ssize_t>(iter->second.begin() + static_cast<ptrdiff_t>(snapshot), iter->second.end());
  }

  // Add symbol to global (module) scope (reuse existing if found)
  ssize_t AddGlobalSymbol(const std::string &name) {
    auto &indexMap = symbolIndexMap(0);
    auto iter = indexMap.find(name);
    if (iter != indexMap.end()) {
      return iter->second;  // Symbol already exists, return existing index
    }
    auto &symbols = symbolPool(0);
    ssize_t index = symbols.size();
    symbols.emplace_back(name);
    indexMap[name] = index;
    // Mark _-prefix symbols as private
    codes_[0].symbolPrivate.emplace_back(!name.empty() && name[0] == '_');
    codes_[0].symbolConst.emplace_back(false);
    return index;
  }
  // Add symbol to a specific code index (reuse existing if found)
  ssize_t AddSymbolTo(size_t codeIndex, const std::string &name) {
    auto &indexMap = symbolIndexMap(codeIndex);
    auto iter = indexMap.find(name);
    if (iter != indexMap.end()) {
      return iter->second;  // Symbol already exists, return existing index
    }
    auto &symbols = symbolPool(codeIndex);
    ssize_t index = symbols.size();
    symbols.emplace_back(name);
    indexMap[name] = index;
    // Mark _-prefix symbols as private
    codes_[codeIndex].symbolPrivate.emplace_back(!name.empty() && name[0] == '_');
    codes_[codeIndex].symbolConst.emplace_back(false);
    return index;
  }

  ssize_t FindSymbolIndex(const std::string &name);
  // Like FindSymbolIndex, but only returns entries that are real locals of
  // the current scope (parameters, assignment targets, for-in element binds,
  // catch binds, imports, nested declarations, this). The pool also holds
  // attribute-name strings interned as LoadAttr/StoreAttr offsets during
  // obj.attr compilation; those share the local namespace but own no frame
  // slot, and loading one as a local reads an unwritten frame slot.
  ssize_t FindRealLocalIndex(const std::string &name);
  ssize_t FindGlobalSymbolIndex(const std::string &name);
  ssize_t FindSymbolInScopeChain(const std::string &name, size_t &foundCodeIndex, int &depth);
  ssize_t FindNearestEnclosingSymbol(const std::string &name, size_t &foundCodeIndex, int &depth);
  ssize_t FindConstantIndex(const std::string &str, int kind);
  // Reject nested function definitions whose closures capture each other in
  // a cycle (including a self-capture through extern): the closures hold
  // each other through closed upvalues and can never be freed. Resolves
  // captured names against the compile-time scope chain and raises a
  // frontend fatal naming the cycle ring.
  void RejectNestedCaptureCycles(size_t selfCodeIndex, int lineno, int colStart);

 private:
  Parser *parser_;
  std::string filename_;
  bool selfManagedParser_{false};
  bool singleFunctionMode_{false};
  bool forceGraphMode_{false};
  // Expression-compile recursion guard (CallExprHandler dispatcher). See
  // kDefaultMaxExprDepth in compiler.cc. Resolved once in Init() via the
  // shared strict env-limit resolver (AL_COMPILE_DEPTH, default 1000).
  int maxExprDepth_{1000};
  int exprDepth_{0};
  struct ExprDepthScope {
    Compiler *c;
    explicit ExprDepthScope(Compiler *comp) : c{comp} { ++c->exprDepth_; }
    ~ExprDepthScope() { --c->exprDepth_; }
    ExprDepthScope(const ExprDepthScope &) = delete;
    ExprDepthScope &operator=(const ExprDepthScope &) = delete;
  };
  [[noreturn]] void ReportExprDepthExceeded(ExprConstPtr expr);
  // Previous sibling statement compiled to a null Return (see CallStmtHandler).
  bool prevStmtNullReturn_{false};
  // One-shot: the current Function statement is the second half of a
  // "return function Name(){}" parse split (see CallStmtHandler).
  bool returnSplitPair_{false};
  bool useDictAccess_{false};
  CompilerNodeVisitor *walker_;
  InstCall lastInst_;
  std::stack<size_t> codeStack_;
  ssize_t intrinsicSize_{0};
  // Tracks intrinsic-named slots bound in module scope (by assignment, e.g.
  // 'sum = sum + 1', or by import, e.g. 'import x/input') so that CompileName
  // does not emit LoadIntrin for a name the user is using as a module binding.
  std::unordered_set<ssize_t> moduleScopeShadowedIntrinsics_;
  // Global symbol indexes of defined graphs: CompileGraph records each, and
  // CompileCall rejects a call to one from inside another graph body (the
  // nested graph context is not propagated and crashes the graph executor).
  std::unordered_set<ssize_t> graphSymbolIndexes_;
  // Function-scope intrinsic names explicitly shadowed by import or
  // assignment (e.g. 'import mod.Add as sum'). Name-based because
  // AddSymbol() for LoadAttr offsets (e.g. "len" in for-loops) pollutes
  // the symbol pool but does NOT represent a real local binding.
  std::unordered_set<std::string> functionShadowedIntrinsics_;
  // Module-level function names whose global slot has been reassigned after
  // their definition (assignment/import/loop-bind at module scope). A 'co'
  // kwargs call must not de-kwargs against the pre-reassignment signature.
  std::unordered_set<std::string> moduleFuncRebindNames_;
  ModuleLoader *moduleLoader_{nullptr};    // Module loader for imports
  friend class BytecodeCache;              // Allow cache to stabilize string pools
  BytecodeCache *bytecodeCache_{nullptr};  // Bytecode cache for modules

  // Global bytecode cache control (shared across all Compiler instances)
  static bool bytecodeCacheEnabled_;

  // Compile result records start.
  // Do serialization or deserialization of them for compilation reuse.
  // Stable addresses: raw Code&/Code* are held across nested compiles
  // (closures push new codes mid-hold) - a realloc here dangled them and
  // produced the void-upvalue/SIGSEGV family.
  vm::StableVector<Code> codes_;
  // Compile result records end.

  StmtHandlerFunctions stmtHandlers_;  // Notice: Do not change.
  ExprHandlerFunctions exprHandlers_;  // Notice: Do not change.

  // Track class definitions
  std::set<std::string> declaredClasses_;

  // Track class attributes for initializer compilation (analogous to function parameters)
  struct ClassInfo {
    std::vector<std::string> attrNames;         // Attribute names list (in definition order)
    std::vector<ExprConstPtr> attrDefaults;     // Default value expressions (null means no default)
    std::vector<bool> attrPrivate;              // Parallel to attrNames[], true if _-prefix (private)
    std::vector<std::string> baseClassNames;    // Base class names (for inheritance tracking)
    std::vector<std::string> nestedClassNames;  // Nested class names (for initializer compilation)
    size_t classCodeIndex;                      // Code index of this class
  };
  std::map<std::string, ClassInfo> classInfos_;
  // Imported class initializer tables keyed by the importing module's binding
  // name (the alias). Populated alongside aliasToClass_; lets the alias
  // construction paths (sequential + runtime-kw) validate bare-attribute
  // coverage and argument counts at compile time.
  std::unordered_map<std::string, ImportedClassInit> importedClassInits_;

  // Track module variables for initializer compilation (analogous to function parameters)
  struct ModuleInfo {
    std::vector<std::string> varNames;           // Variable names list (in definition order)
    std::vector<ExprConstPtr> varDefaults;       // Default value expressions (null means no default)
    std::vector<bool> varPrivate;                // Parallel to varNames[], true if _-prefix (private)
    bool isNative{false};                        // true for .so native modules
    bool isAlc{false};                           // true for .alc pre-compiled bytecode modules
    std::string nativePath;                      // Path to .so/.alc file (if isNative or isAlc)
    std::unordered_set<std::string> classNames;  // Class names defined in this module
    // Top-level function names defined in this module. Lets cross-module
    // callers resolve mod.func(..) at compile time (LoadAttr + DoCall)
    // instead of runtime method dispatch. Not serialized with bytecode
    // caches: cached modules keep using the method-dispatch path.
    std::unordered_set<std::string> funcNames;
    // Per-class initializer tables for imported classes (class name -> attrs).
    // Computed from the module's codes at import time (fresh or cache load);
    // lets the imported-class construction paths validate argument counts and
    // bare-attribute coverage at compile time.
    std::unordered_map<std::string, ImportedClassInit> classInits;
  };
  // Map resolved file path to first-used module name for deduplication.
  // When the same physical file is imported under different names, ensures
  // only one set of codes is stored and one module namespace is created.
  // The stored name is a canonical module name (relative to rootEntryDirectory_),
  // so that different import paths to the same file produce the same name.
  std::shared_ptr<std::unordered_map<std::string, std::string>> moduleFilePathToName_;

  // Root entry directory (the entry script's directory). Shared across child compilers
  // so that canonical module name computation always uses the same anchor point.
  std::string rootEntryDirectory_;

  // Shared module data accessible by this compiler and all its children.
  // Child compilers inherit parent's module codes/infos so cross-module class
  // inheritance lookups (CompileClass) can find base class methods regardless
  // of which compiler level loaded the module.
  struct SharedModuleData {
    std::map<std::string, ModuleInfo> infos;
    std::unordered_map<std::string, std::vector<Code>> codes;
    // Per completed module: its self entry (canonical id, recorded path,
    // content hash) followed by its whole dependency closure, in the form
    // the bytecode-cache fingerprint stores. Written when the module's
    // cache is saved (fresh compile) or adopted from its loaded header
    // (cache hit). Importers assemble their own transitive closure from
    // these records, so any content change anywhere in the dependency
    // chain shows up as a fingerprint mismatch - including through
    // AL_MODULE_PATH resolutions, which a name-only re-resolution never
    // covered.
    std::unordered_map<std::string, std::vector<DepFingerprintEntry>> moduleClosureEntries;
  };
  std::shared_ptr<SharedModuleData> sharedModuleData_;

 public:
  // Dependency closure records shared across this compiler tree; the
  // bytecode-cache fingerprint layer consumes them (see CacheDepContext).
  const std::unordered_map<std::string, std::vector<DepFingerprintEntry>> &moduleClosureEntries() const {
    return sharedModuleData_->moduleClosureEntries;
  }

  // Copies string constants into each Code's own stringPool for lifetime stability.
  // Called before storing module codes into sharedModuleData_->codes (outlives the child Compiler).
  static void StabilizeModuleCodes(std::vector<Code> &moduleCodes);
  // Container-aggregate recursion for StabilizeModuleCodes: re-points every
  // nested str/bytes leaf of a container-literal default into the Code-owned
  // string pool (the deserializer's transient pool dies at Load return).
  static void StabilizeAggregateStrings(const std::shared_ptr<ConstantAggregate> &agg,
                                        vm::StableVector<std::string> &stringPool);

 private:
  // Stable string storage: inserts string into CurrentCode().stringPool
  // and returns a const char* that lives as long as the Code.
  const char *InternString(const std::string &s) {
    CurrentCode().stringPool.push_back(s);
    return CurrentCode().stringPool.back().c_str();
  }

  // Record whether an inherited attribute will receive its default by the end
  // of class compilation, judged from the parent's compiled code. Defined in
  // stmt_class.cc next to the base-class merge loops that call it.
  void RecordInheritedAttrDefault(Code &childCode, const std::string &attrName, const Code &parentCode,
                                  size_t parentSymIdx);

  // Track class aliases: aliasName -> className
  // Used to generate NewObject for alias() calls instead of DoCall
  std::map<std::string, std::string> aliasToClass_;

  // Defining module per class alias: aliasName -> canonical module name (the
  // same key the runtime's module registry uses). An explicit parent call
  // resolves its target by class name alone, and two modules can define
  // classes with one name - the defining module disambiguates which one the
  // alias imports. Empty for aliases registered without a module context.
  std::map<std::string, std::string> aliasToClassModule_;

  // Track nested initializer depth for unique temp variable names
  size_t initializerNestingDepth_{0};

  // Track symbols loaded from outer scopes (closure variables)
  // Per-scope vector: each nested scope has its own vector, indexed like codeStack_
  // These should use Inst_LoadUpvalue instead of Inst_LoadLocal
  std::vector<std::vector<std::string>> outerScopeSymbolVec_;
  // Capture source per entry of outerScopeSymbolVec_ (same indexing, same
  // push/pop sites). Every name appended to a scope's capture list gets a
  // source here; the entry stays RuntimeLookup when the capture has no
  // compile-time slot (forward-local captures, bookkeeping registrations).
  std::vector<std::vector<CaptureSource>> outerScopeSourceVec_;
  // Hash maps parallel to outerScopeSymbolVec_ for O(1) lookup (name -> index)
  std::vector<std::unordered_map<std::string, ssize_t>> outerScopeSymbolIndex_;
  // Names whose value was READ from an enclosing scope (parent local via
  // upvalue, or module global) in the current function scope, tracked per
  // scope like outerScopeSymbolIndex_. A bare assignment that then creates a
  // same-name local silently diverges from the value the code just read, so
  // that shape is rejected at compile time.
  std::vector<std::unordered_set<std::string>> outerNamesReadStack_;
  // Forward-declared locals per function scope (parallel to codeStack_):
  // names the scope's body assigns without 'extern', collected by an AST
  // pre-scan before the body compiles. A nested function reading such a name
  // captures the future parent local as an upvalue even when the assignment
  // appears after the closure expression (reads auto-resolve to
  // the parent scope; locality is decided by the assignment fact, not by
  // where in the function the name appears).
  std::vector<std::unordered_set<std::string>> forwardLocalNamesStack_;
  // Track class attribute references (this.attr in methods): separate from freeVarNames
  // These are "outer scope" for IsOuterScopeSymbol check but NOT added to freeVarNames
  std::vector<std::set<std::string>> classAttrRefs_;
  // While an accessor (property getter/setter) body compiles, the accessor's
  // own property name resolves to the backing slot directly (compile-time
  // bypass): same-name reads/writes inside the body emit the direct flat-slot
  // form, so the runtime accessor dispatch never re-enters the accessor
  // itself. Empty outside accessor bodies.
  std::string currentAccessorBypassName_;
  // True when `name` may take the direct flat-slot access form in the class
  // `classIdx`: plain names always may; accessor (property) names only inside
  // their own accessor body. Accessor names must never reach the flat-slot
  // path elsewhere -- the direct form would bypass the accessor dispatch.
  bool FlatAttrRegistrationAllowed(size_t classIdx, const std::string &name) const {
    if (classIdx >= codes_.size() || codes_[classIdx].type != CodeClass) {
      return true;
    }
    const auto &cc = codes_[classIdx];
    if (cc.classGetterNames.count(name) == 0 && cc.classSetterNames.count(name) == 0) {
      return true;
    }
    return currentAccessorBypassName_ == name;
  }
  // Accessor-body same-name bypass: emits the receiver load plus the direct
  // flat-slot access against the class's backing slot (Inst_LoadAttrImm /
  // Inst_StoreAttrImm). For stores the value must already be on the stack
  // (stack shape [value, object], like Inst_StoreAttr). Returns false when
  // the context is not a bypass; the caller falls back to the generic form.
  bool CompileAccessorSelfAccess(size_t classIdx, const std::string &name, bool isStore, int lineno, int colStart,
                                 int colLen) {
    if (currentAccessorBypassName_ != name || classIdx >= codes_.size() || codes_[classIdx].type != CodeClass) {
      return false;
    }
    ssize_t thisIndex = FindSymbolIndex("this");
    if (thisIndex == -1) {
      return false;
    }
    auto flatIt = codes_[classIdx].symbolIndex.find(name);
    if (flatIt == codes_[classIdx].symbolIndex.end()) {
      return false;
    }
    ssize_t flatIdx = flatIt->second;
    if (flatIdx < 0) {
      return false;
    }
    InstCall loadThis = {
      .inst = Inst_LoadLocal, .offset = thisIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
    AddInstruction(loadThis);
    InstCall access = {.inst = isStore ? Inst_StoreAttrImm : Inst_LoadAttrImm,
                       .offset = flatIdx,
                       .lineno = lineno,
                       .colStart = colStart,
                       .colLen = colLen};
    AddInstruction(access);
    return true;
  }
  // True when 'name' resolves as a member (attribute or method) of the class
  // enclosing the current method and no real local of this scope shadows it
  // Used to keep bare member reads/calls on the implicit-this
  // path when a module-pool name of the same identifier (e.g. an intrinsic
  // head slot) would otherwise win the global tier of entity resolution.
  bool IsEnclosingClassMember(const std::string &name) {
    const Code &cur = codes_[CurrentCodeIndex()];
    if (cur.type != CodeFunction) {
      return false;
    }
    size_t classIdx = cur.parentClassCodeIndex;
    if (classIdx == 0 || classIdx >= codes_.size() || codes_[classIdx].type != CodeClass) {
      return false;
    }
    if (codes_[classIdx].classAttrNames.count(name) == 0 && codes_[classIdx].classMethodNames.count(name) == 0) {
      return false;
    }
    for (const auto &argName : cur.argNames) {
      if (argName == name) {
        return false;
      }
    }
    return cur.localDeclNames.count(name) == 0;
  }
  std::vector<std::string> &CurrentOuterScopeSymbols() { return outerScopeSymbolVec_.back(); }
  std::vector<CaptureSource> &CurrentOuterScopeSources() { return outerScopeSourceVec_.back(); }
  ssize_t UpvalueIndexForName(const std::string &name) {
    auto &indexMap = outerScopeSymbolIndex_.back();
    auto iter = indexMap.find(name);
    if (iter != indexMap.end()) {
      return iter->second;
    }
    auto &scope = outerScopeSymbolVec_.back();
    ssize_t index = static_cast<ssize_t>(scope.size());
    scope.emplace_back(name);
    indexMap[name] = index;
    outerScopeSourceVec_.back().emplace_back(CaptureSource{});  // RuntimeLookup until a source is recorded
    return index;
  }
  bool IsOuterScopeSymbol(const std::string &name) {
    auto &indexMap = outerScopeSymbolIndex_.back();
    if (indexMap.count(name) > 0) {
      return true;
    }
    // Also check classAttrRefs_ (symbols accessed via this.attr in methods)
    if (!classAttrRefs_.empty() && classAttrRefs_.back().count(name) > 0) {
      // A method parameter takes precedence over a same-named class attribute
      // (same rule as the argNames check in the name-expression compiler): a
      // bare read/write of the name refers to the param - a real local of the
      // current frame - not to this.attr. Letting the attr name win here
      // silently demoted every param access to dynamic LoadName/StoreName.
      if (CurrentCode().type == CodeFunction) {
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == name) {
            return false;
          }
        }
      }
      return true;
    }
    return false;
  }
  void MarkClassAttrRef(const std::string &name) {
    if (!classAttrRefs_.empty()) {
      classAttrRefs_.back().insert(name);
    }
  }
  // Const (read-only) binding tracking, parallel to the symbol pool. A const
  // symbol rejects every later store: re-assignments, augmented assignment,
  // for-in element reuse, and extern writes from nested functions.
  void MarkSymbolConst(size_t codeIndex, ssize_t symIdx) {
    if (symIdx < 0) {
      return;
    }
    auto &vec = codes_[codeIndex].symbolConst;
    if (static_cast<size_t>(symIdx) >= vec.size()) {
      vec.resize(static_cast<size_t>(symIdx) + 1, false);
    }
    vec[static_cast<size_t>(symIdx)] = true;
  }
  bool IsSymbolConst(size_t codeIndex, ssize_t symIdx) const {
    if (symIdx < 0) {
      return false;
    }
    const auto &vec = codes_[codeIndex].symbolConst;
    return static_cast<size_t>(symIdx) < vec.size() && vec[static_cast<size_t>(symIdx)];
  }
  // Record that the current scope read 'name' from an enclosing scope.
  void MarkOuterNameRead(const std::string &name) {
    if (!outerNamesReadStack_.empty()) {
      outerNamesReadStack_.back().insert(name);
    }
  }
  bool OuterNameWasRead(const std::string &name) const {
    return !outerNamesReadStack_.empty() && outerNamesReadStack_.back().count(name) > 0;
  }
  // Propagates a captured name through the enclosing scopes (every scope
  // between the defining scope and the current one must capture it so the
  // closure chain can pass it down), recording where each scope's capture
  // comes from. foundDepth is the defining scope's outerScopeSymbolVec_
  // index (0 = module scope); symIndex is the name's slot in the defining
  // scope's pool; definingCodeIndex is that scope's code index.
  // symIndex < 0 means the slot is not known at this point (a forward-local
  // capture: the defining scope creates the binding later) - every scope
  // keeps the runtime name-lookup source for it.
  // captureModuleLocal extends the propagation to a module-level binding:
  // block-scoped module bindings (per-iteration loop elements, block-owned
  // names) are captured as frame slots instead of loaded as globals.
  void PropagateFreeVar(const std::string &name, int foundDepth, ssize_t symIndex, size_t definingCodeIndex,
                        bool captureModuleLocal);

  // Forward-local pre-scan: collect the names a function body
  // assigns without 'extern' (plain/augmented/multi assign, typed decl) so
  // nested functions compiled before the assignment still capture the future
  // parent local as an upvalue. For-in elements and catch variables are
  // handler/loop-scoped and stay excluded; so are import bindings.
  void PushForwardLocalNames(StmtConstPtr *body, size_t len);
  void ScanForwardLocalNamesBody(StmtConstPtr *body, size_t len, std::unordered_set<std::string> &locals,
                                 std::unordered_set<std::string> &externs);
  void ScanForwardLocalNamesStmt(StmtConstPtr stmt, std::unordered_set<std::string> &locals,
                                 std::unordered_set<std::string> &externs);
  // Depth (outerScopeSymbolVec_ index) of the nearest enclosing function
  // scope whose forward-local set contains 'name', or -1.
  int FindForwardLocalDepth(const std::string &name);

  // Track variables declared with 'extern' keyword in the current function scope.
  // These variables should resolve to the nearest enclosing scope (parent function -> ... -> module)
  std::unordered_set<std::string> externDeclaredNames_;
  // Assignment targets pre-bound as locals before their RHS compiled (see
  // CompileAssign's pre-bind): name -> outstanding statement count. Consumed
  // when the initializing store is emitted.
  std::unordered_map<std::string, int> preBoundAssignTargets_;

  // Extern-declared names whose store site resolved to no existing outer
  // binding and therefore created a module-level global. Held as
  // candidates until module compilation ends because the compiler is
  // single-pass: a module-level declaration appearing textually later must
  // not be flagged.
  struct ExternGlobalCandidate {
    std::string name;
    int line;
    int col;
    int colLen;
  };
  std::vector<ExternGlobalCandidate> externGlobalCandidates_;
  // Compile-time diagnostics captured this compile (emitted inline AND kept
  // so the bytecode cache can replay them on a cache hit - a cached run must
  // stay observably identical to the fresh compile).
  std::vector<compiler::CachedDiagnostic> warnings_;
  // Names already recorded in externGlobalCandidates_ (first site wins).
  std::unordered_set<std::string> externCreatedGlobalNames_;
  // Names bound by module-level statements (assignments, function/class/graph/
  // import bindings), collected from the AST before compiling. Used to resolve
  // extern global-creation candidates without false positives on declarations
  // that appear textually after the extern site.
  std::unordered_set<std::string> moduleTopLevelNames_;
  void CollectModuleTopLevelNames(StmtConstPtr stmt);
  void ReportExternGlobalWarnings();
  // Emit a compile warning through the shared reporter and keep a copy for
  // the bytecode cache diagnostics section (cache-hit replay must match the
  // fresh compile's observable output).
  void AddWarning(const std::string &filename, int line, int col, int colLen, const std::string &msg) {
    warnings_.push_back(
      {filename, static_cast<uint32_t>(line), static_cast<uint32_t>(col), static_cast<uint32_t>(colLen), msg});
    ReportWarning(filename, line, col, colLen, msg);
  }
  // Record an extern-resolved-to-nothing site (first per name) for the
  // end-of-module "extern creates a module global" warning.
  void NoteExternGlobalCreation(const std::string &name, int line, int col, int colLen) {
    if (externCreatedGlobalNames_.insert(name).second) {
      externGlobalCandidates_.push_back({name, line, col, colLen});
    }
  }
  // Emit the store for an extern-declared name: StoreUpvalue to the nearest
  // enclosing function scope, or StoreGlobal to the module scope (creating
  // the global symbol when unknown). Shared by assignments and the for-in
  // element routing.
  void EmitExternStore(const std::string &name, int lineno, int colStart, int colLen);

  // Map function names to their code indices for cross-function CallDirect optimization
  std::unordered_map<std::string, size_t> funcNameToCodeIndex_;

  // Track break/continue jump targets for loops
  // Each nested loop pushes a new vector to track its break/continue jumps
  std::vector<std::vector<size_t>> pendingBreakJumps_;
  std::vector<std::vector<size_t>> pendingContinueJumps_;
  // Code object that owns each pending loop entry. A nested/anonymous function
  // opens a new code object without popping the enclosing loop's pending
  // stacks, so break/continue must validate that the innermost loop belongs to
  // the CURRENT code object before patching (otherwise the loop would write a
  // jump offset into an arbitrary instruction of the outer code). Which try
  // handlers a break/continue may pop is tracked separately by loopTryDepths_.
  std::vector<size_t> pendingLoopCodeIndices_;

  // Monotonic sequence number for for-loop hidden variables. Hidden vars are
  // plain function-scoped symbols; without the unique suffix, nested loops
  // reusing the same element name would share (and clobber) each other's
  // counter/iterator state.
  int forHiddenSeq_ = 0;

  // Type inference state
  InferredType lastInferredType_;

  // Analysis-mode recording (see SetRecordTypes)
  bool recordTypes_ = false;
  std::vector<TypeRecord> recordedTypes_;
  std::vector<TokenRecord> recordedTokens_;
  void RecordInferredType(const parser::ExprNode *target, ExprConstPtr value, bool annotated);

  // Helper to reset inferred type tracker
  void ResetInferredType() { lastInferredType_ = InferredType{}; }

  // Infer type from expression AST (for compile-time type checking)
  InferredType InferTypeFromExpr(ExprConstPtr expr);

  // Check compiled value type against declared annotation
  void ValidateTypeAnnotation(const std::string &varName, size_t symIndex, ExprConstPtr valueExpr,
                              const TypeAnnotation &annotation);

  // Track try/catch nesting depth for proper exception handler cleanup on return/break/continue
  size_t tryDepth_{0};

  // Compile-time stack of try statements enclosing the current compile
  // position within one function. While tryDepth_ only counts live handlers,
  // each entry also carries the try's AST so that return/break/continue
  // leaving the try can inline a finally body copy on the way out: finally
  // must run on every exit path, not just fall-through and exception unwind.
  // activeHandlers is the number of this try's handlers still live at the
  // current compile position (handlerCount in the try body, the outer
  // siblings + finally inside a catch body, 0 inside the finally landing pad
  // and inside a finally copy being inlined for an outer exit).
  struct EnclosingTry {
    StmtConstPtr tryStmt;   // AST of the try statement (finallyBody/finallyLen)
    size_t handlerCount;    // handlers this try pushes (catches + finally)
    size_t activeHandlers;  // handlers still live at the current compile position
    bool hasFinally;
    // Identity within the compile unit, monotonic in push order. The exit
    // walk records the seqs of the layers it has already left on the current
    // exit path (exitHandledSeqs_) so an exit statement compiled INSIDE a
    // finally copy - return/break/continue re-entering the walk - skips
    // them: their handlers were already popped and their finally body
    // already inlined, and re-processing would inline the body twice and
    // emit handler pops for a segment of the VM handler stack that no
    // longer holds them. Tries compiled inside the copy get fresh seqs and
    // stay fully live for the nested walk.
    size_t seq{0};
  };
  std::vector<EnclosingTry> enclosingTries_;

  // Monotonic source of EnclosingTry::seq values.
  size_t trySeqCounter_{0};
  // Seqs of the enclosing-try layers already exited on the current exit
  // path (see EnclosingTry::seq). The walk pushes a seq before compiling
  // the layer's finally copy and pops it afterwards, so lexically later
  // exit statements process every layer fresh.
  std::vector<size_t> exitHandledSeqs_;

  bool TryLayerHandled(size_t seq) const {
    for (const size_t handled : exitHandledSeqs_) {
      if (handled == seq) {
        return true;
      }
    }
    return false;
  }

  // For each nested loop (parallel to pendingBreakJumps_), the number of
  // enclosingTries_ entries that existed when the loop was entered.
  // break/continue only leave tries opened INSIDE the loop body; tries that
  // wrap the loop keep their handlers armed, since the loop exit is still
  // lexically inside them and their protection must survive the jump.
  std::vector<size_t> loopTryDepths_;

  // Depth of finally bodies currently being compiled (landing pads plus the
  // inline copies a return/break/continue runs on the way out). recover() is
  // lexically legal only inside a finally body: the compiler
  // rejects it elsewhere instead of letting a misplaced call silently
  // consume (or miss) an in-flight panic at runtime.
  int finallyBodyDepth_{0};

  // Module name being compiled (empty for main program); used for private access checks
  std::string currentModuleName_;

  // Map namespace bind names to module names; used for private access checks
  // e.g., import module_test_a as mta -> importedNamespaceToModule_["mta"] = "module_test_a"
  std::map<std::string, std::string> importedNamespaceToModule_;
  // Namespace imports that bind a native .so module (bindName -> moduleName).
  // CompileCo uses this to wrap 'co <nativeModule>.<fn>(...)' in a synthetic
  // bytecode function (InstCo only starts bytecode coroutines; a NativeFunc
  // slot cannot be coerced directly).
  std::map<std::string, std::string> nativeNamespaceImports_;
  // Module namespace aliases only (not symbol imports): alias -> actual module name
  // Used by CompileCall to resolve module.ClassName() for cross-module class instantiation.
  std::map<std::string, std::string> moduleAliasToName_;

  // Static containers to track modules being compiled (for circular import detection)
  static std::set<std::string> compilingModules_;        // For fast lookup
  static std::vector<std::string> compilingModulePath_;  // For building error chain
};

// True while any module body is being compiled (see Compiler::IsCompiling).
// Defined in symbols.cc so the sysmon heartbeat check can exempt the
// module-compile window without reaching into the class.
bool CompilerIsCompiling();

class CompilerNodeVisitor : public NodeVisitor {
 public:
  CompilerNodeVisitor(Compiler *compiler) : compiler_{compiler} {}
  virtual void Visit(StmtConstPtr stmt) override {
    if (stmt == nullptr) {
    } else if (stmt->type == StmtType_End) {
    }
    if (!compiler_->CallStmtHandler(stmt)) {
      NodeVisitor::Visit(stmt);
    }
  }

  virtual void Visit(ExprConstPtr expr) override {
    if (expr == nullptr) {
    } else if (expr->type == ExprType_End) {
    }
    if (!compiler_->CallExprHandler(expr)) {
      NodeVisitor::Visit(expr);
    }
  }

  virtual void VisitList(size_t len, StmtConstPtr *stmtPtr) override { NodeVisitor::VisitList(len, stmtPtr); }

  virtual void VisitList(size_t len, ExprConstPtr *exprPtr) override { NodeVisitor::VisitList(len, exprPtr); }

 private:
  Compiler *compiler_;
};

const char *GetInstStr(Inst inst);

// Return -1 if not found.
inline ssize_t FindStringPoolIndex(std::vector<std::string> &stringPool, const std::string &name) {
  auto iter = std::find(stringPool.cbegin(), stringPool.cend(), name);
  if (iter == stringPool.cend()) {
    return -1;
  }
  auto index = std::distance(stringPool.cbegin(), iter);
  if (index < 0) {
    LOG_E << "Not found symbol, index should not be negative " << index << ", name: " << name;
    throw frontend::FrontendFatal("not found symbol, index should not be negative");
  }
  return index;
}
}  // namespace compiler
}  // namespace lang

#endif  // __PARSER_COMPILER_COMPILER_H__
