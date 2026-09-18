// Unit tests for the JIT trace recorder's callee-skip mechanism (frame-depth
// based) and the void-call placeholder ref. These internals are not
// observable from .al programs: the tests drive TraceRecorder::RecordInstruction
// directly with a synthetic VM (hand-built Code objects + frames) through the
// JitTestAccess friend seam in vm.h.
//
// Regression coverage:
//   - old opcode-pattern skip desyncs: void callees (no Return terminator),
//     native callees (CallIntrin counted but frame-less), frame-pushing
//     callees the old counter missed (CallDirect) — recording must resume
//     exactly when the entry frame is back, and never record callee bytecode
//     as caller IR.
//   - void-call placeholder must be a REAL node (a nodeless ref id gets
//     reused by the next recorded node; consuming the void result then read
//     a garbage register — the inlined attr-store crash class).
//   - entry-frame early return aborts recording instead of mis-tracking.

#include "jit/trace_recorder.h"
#include "vm/vm.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace lang;
using lang::compiler::Code;
using lang::compiler::Constant;
using lang::compiler::InstCall;
using lang::jit::IrRef;
using lang::jit::Trace;
using lang::jit::TraceRecorder;
using lang::vm::Frame;
using lang::vm::JitTestAccess;
using lang::vm::Object;
using lang::vm::Slot;
using lang::vm::SlotStack;
using lang::vm::VM;

namespace lang {
namespace vm {
// The friend seam declared in vm.h. Defined here (and only here) for the
// recorder UTs to construct synthetic frames without running the interpreter.
struct JitTestAccess {
  // Synthetic frame push. VM::PushFrame is always_inline (no linkable symbol
  // exists for a UT to call), so the friend replicates its essential body:
  // frame fields + vars sized to the code's symbol pool.
  static Frame *PushFrame(VM &vm, size_t codeIndex) {
    if (vm.E().frameDepth_ >= vm.E().frameStack_.size()) {
      vm.E().frameStack_.resize(vm.E().frameStack_.size() * 2 + 1);
    }
    Frame &frame = vm.E().frameStack_[vm.E().frameDepth_];
    ++vm.E().frameDepth_;
    const Code &callCode = vm.codes_[codeIndex];
    frame.type = callCode.type;
    frame.code = codeIndex;
    frame.pc = 0;
    frame.slots.Clear();
    size_t nVars = callCode.symbols.size();
    size_t oldVars = frame.vars.size();
    frame.vars.resize(nVars);
    size_t needReset = std::min(nVars, oldVars);
    for (size_t i = 0; i < needReset; ++i) {
      frame.vars[i] = Slot();
    }
    frame.names.reset();
    frame.moduleObject = nullptr;
    frame.returnModuleToCaller = false;
    frame.cacheModule = false;
    frame.initializerOverrides.reset();
    frame.usedInitializerOverrides.reset();
    frame.instsBase = callCode.insts.data();
    frame.instsCount = callCode.insts.size();
    frame.numVars = nVars;
    frame.numArgs = callCode.argNames.size();
    frame.symbolIndex.reset();
    frame.returnStack.reset();
    frame.savedVars.reset();
    frame.retainedCallable = Slot();
    vm.E().frame_ = &frame;
    return &frame;
  }
  static void PopFrame(VM &vm) {
    vm.PopFrame();
    if (vm.E().frameDepth_ > 0) {
      vm.E().frame_ = &vm.E().frameStack_[vm.E().frameDepth_ - 1];
    }
  }
  static size_t FrameDepth(VM &vm) { return vm.E().frameDepth_; }
  static SlotStack &Stack(VM &vm) { return vm.CurrentStack(); }
  static Code &CodeAt(VM &vm, size_t index) { return vm.codes_[index]; }
  static void AddClassMethod(VM &vm, size_t classCodeIndex, uint32_t nameId, size_t methodCodeIndex) {
    vm.codes_[classCodeIndex].methodTableFlat.Insert(nameId, methodCodeIndex);
  }
};
}  // namespace vm
}  // namespace lang

namespace {

static const char kMethodName[] = "Set";

// Synthetic codes:
//   0: module "main"  — the traced loop frame; constants[0] = "Set" name.
//   1: function "Set" — inlinable void setter body (compiler stack order:
//        value first, then object):
//        LoadConst 0 (42); LoadLocal 0 (this); StoreAttr sym1; ReturnVal -1
//   2: class "B"      — methodTableFlat: intern("Set") -> 1
//   3: function "Native" — NOT inlinable (contains CallIntrin):
//        LoadLocal 0; CallIntrin; ReturnVal -1
//   4: function "Rec" — contains a frame-pushing CallDirect the old skip
//        counter never counted:
//        LoadLocal 0; CallDirect; ReturnVal -1
std::vector<Code> BuildCodes() {
  std::vector<Code> codes(5);

  codes[0].type = lang::compiler::CodeModule;
  codes[0].name = "main";
  codes[0].symbols = {"n", "o"};
  Constant setName{};
  setName.type = lang::compiler::ConstType_str;
  setName.value.str = kMethodName;
  codes[0].constants.push_back(setName);

  codes[1].type = lang::compiler::CodeFunction;
  codes[1].name = kMethodName;
  codes[1].symbols = {"this", "f"};
  codes[1].parentClassCodeIndex = 2;
  Constant fortyTwo{};
  fortyTwo.type = lang::compiler::ConstType_int;
  fortyTwo.value.int_ = 42;
  codes[1].constants.push_back(fortyTwo);
  codes[1].insts = {
    InstCall{.inst = lang::compiler::Inst_LoadConst, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_StoreAttr, .offset = 1, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_ReturnVal, .offset = -1, .lineno = 1, .colStart = 1, .colLen = 1},
  };
  codes[1].symIdxToFlatAttrIndex.Insert(1, 0);

  codes[2].type = lang::compiler::CodeClass;
  codes[2].name = "B";
  codes[2].symbols = {"f"};

  codes[3].type = lang::compiler::CodeFunction;
  codes[3].name = "Native";
  codes[3].symbols = {"this"};
  codes[3].parentClassCodeIndex = 2;
  codes[3].insts = {
    InstCall{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_CallIntrin, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_ReturnVal, .offset = -1, .lineno = 1, .colStart = 1, .colLen = 1},
  };

  codes[4].type = lang::compiler::CodeFunction;
  codes[4].name = "Rec";
  codes[4].symbols = {"this"};
  codes[4].parentClassCodeIndex = 2;
  codes[4].insts = {
    InstCall{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_CallDirect, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
    InstCall{.inst = lang::compiler::Inst_ReturnVal, .offset = -1, .lineno = 1, .colStart = 1, .colLen = 1},
  };

  return codes;
}

// A fake class instance for record-time reads. The refcount is pinned high so
// Slot copies/unrefs around the recorder never reach the free path; nothing
// GC-managed happens in these tests (no collection runs).
Object *MakeFakeObject() {
  auto *obj = new Object();
  obj->header.refcount = 1 << 20;
  obj->className = "B";
  obj->classCodeIndex = 2;
  obj->flatAttrs = {Slot::Int(0)};
  return obj;
}

struct Fixture {
  std::vector<Code> codes{BuildCodes()};
  VM *vm{nullptr};
  Object *obj{nullptr};
  TraceRecorder *rec{nullptr};
  uint32_t setId{0};

  Fixture() {
    vm = new VM(codes, "<ut>");
    obj = MakeFakeObject();
    rec = new TraceRecorder(*vm);
    setId = vm->InternName(kMethodName);
    // Register the synthetic method on the class code (the real VM builds
    // methodTableFlat during class instantiation).
    JitTestAccess::AddClassMethod(*vm, 2, setId, 1);
  }
  ~Fixture() {
    // Destroy the VM before the fake object: VM::~VM unrefs the object Slots
    // still referenced by E().frameStack_/operand stack. Freeing the object first
    // makes that unref touch freed memory — heap metadata corruption that
    // macOS's allocator crashes on (Linux/Windows allocators tolerate it),
    // surfacing as a bus error in a later Fixture's allocations.
    delete rec;
    delete vm;
    delete obj;
  }
};

// Start recording in the module frame with vars[0]=n(int), vars[1]=o(object).
void StartInModuleFrame(Fixture &fx, size_t loopPc) {
  Frame *f = JitTestAccess::PushFrame(*fx.vm, 0);
  f->pc = loopPc;
  f->vars[0] = Slot::Int(0);
  f->vars[1] = Slot::MakeObject(fx.obj);
  fx.rec->Start(0, loopPc);
  JitTestAccess::Stack(*fx.vm).PushBack(Slot::MakeObject(fx.obj));
}

// Record `o.Set(...)` from the caller: LoadLocal 1 (the object), then
// CallMethodImm (0 args, name const 0).
bool RecordVoidCall(Fixture &fx) {
  InstCall loadObj{.inst = lang::compiler::Inst_LoadLocal, .offset = 1, .lineno = 1, .colStart = 1, .colLen = 1};
  if (!fx.rec->RecordInstruction(loadObj, loadObj.offset)) {
    return false;
  }
  InstCall call{.inst = lang::compiler::Inst_CallMethodImm, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  return fx.rec->RecordInstruction(call, call.offset);
}

void ExpectTrueImpl(bool cond, const char *what) {
  if (!cond) {
    fprintf(stderr, "FAIL: %s\n", what);
    assert(false);
  }
}

// Run the (already-pushed) callee code through the recorder; every instruction
// must be skipped without emitting IR.
void SkipCalleeBody(Fixture &fx, size_t calleeCodeIndex) {
  JitTestAccess::PushFrame(*fx.vm, calleeCodeIndex);
  for (const auto &inst : fx.codes[calleeCodeIndex].insts) {
    size_t before = fx.rec->GetNodeCount();
    ExpectTrueImpl(fx.rec->RecordInstruction(inst, inst.offset), "callee inst skipped ok");
    ExpectTrueImpl(fx.rec->GetNodeCount() == before, "callee inst emits no IR");
  }
  JitTestAccess::PopFrame(*fx.vm);
}

// A: inlined void call — store IR emitted, placeholder is a REAL node, callee
// bytecode skipped, recording resumes exactly when the entry frame is back.
void TestInlinedVoidCallSkip() {
  Fixture fx;
  StartInModuleFrame(fx, 5);
  ExpectTrueImpl(JitTestAccess::FrameDepth(*fx.vm) == 1, "entry frame depth");

  ExpectTrueImpl(RecordVoidCall(fx), "void call recorded (inlined)");
  // Guard + LoadLocal(o) + [inline: LoadConst(42) + StoreAttr + placeholder].
  ExpectTrueImpl(fx.rec->GetNodeCount() == 5, "inlined store IR nodes emitted");

  // Callee frame: every instruction skipped, no IR emitted.
  SkipCalleeBody(fx, 1);

  // Back in the entry frame: recording resumes.
  InstCall loadN{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  size_t before = fx.rec->GetNodeCount();
  ExpectTrueImpl(fx.rec->RecordInstruction(loadN, loadN.offset), "caller inst recorded after return");
  // A fresh local emits a type guard + the load; a skipped inst emits nothing.
  ExpectTrueImpl(fx.rec->GetNodeCount() > before, "caller inst emits IR");

  fx.rec->Abort();
}

// B: native callee (CallIntrin inside the body) — the old counter incremented
// on CallIntrin and never decremented (native calls push no frame), swallowing
// the rest of the trace. Frame-depth skip must be immune.
void TestNativeCalleeNoDepthLeak() {
  Fixture fx;
  StartInModuleFrame(fx, 5);
  JitTestAccess::AddClassMethod(*fx.vm, 2, fx.vm->InternName("Native"), 3);

  ExpectTrueImpl(RecordVoidCall(fx), "native-target call recorded via runtime fallback");

  SkipCalleeBody(fx, 3);

  InstCall loadN{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  size_t before = fx.rec->GetNodeCount();
  ExpectTrueImpl(fx.rec->RecordInstruction(loadN, loadN.offset), "recording resumed after native callee");
  ExpectTrueImpl(fx.rec->GetNodeCount() > before, "post-native inst emits IR");
  fx.rec->Abort();
}

// C: callee containing a frame-pushing CallDirect — the old counter did not
// count CallDirect, so the callee's ReturnVal decremented the depth
// prematurely and the rest of the callee was recorded as caller IR.
void TestFramePushingCalleeNoPrematureResume() {
  Fixture fx;
  StartInModuleFrame(fx, 5);
  JitTestAccess::AddClassMethod(*fx.vm, 2, fx.vm->InternName("Rec"), 4);

  ExpectTrueImpl(RecordVoidCall(fx), "call recorded");
  SkipCalleeBody(fx, 4);

  InstCall loadN{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  size_t before = fx.rec->GetNodeCount();
  ExpectTrueImpl(fx.rec->RecordInstruction(loadN, loadN.offset), "recording resumed after Rec callee");
  ExpectTrueImpl(fx.rec->GetNodeCount() > before, "post-Rec inst emits IR");
  fx.rec->Abort();
}

// D: the inlined store's IR and the void placeholder, inspected via Finish().
// The placeholder must be a real node carrying the raw void-slot bits (a
// consumed result must store Slot::Void(), not an int 0), the store's obj
// operand must reference the object's LoadLocal node.
void TestPlaceholderAndStoreIR() {
  Fixture fx;
  StartInModuleFrame(fx, 5);

  ExpectTrueImpl(RecordVoidCall(fx), "void call recorded");
  SkipCalleeBody(fx, 1);

  // Finish directly: finalization is the VM's job in production; the recorder
  // itself just snapshots state.
  Trace trace = fx.rec->Finish();

  bool sawStore = false;
  bool sawPlaceholder = false;
  for (size_t i = 0; i < trace.nodes.size(); ++i) {
    const auto &node = trace.nodes[i];
    if (node.opcode == lang::jit::IR_STORE_ATTR) {
      sawStore = true;
      // obj operand must be a real pointer-producing node (LOAD_LOCAL of o).
      const auto &objRef = node.operandA;
      ExpectTrueImpl(objRef.id != 0 && objRef.id < trace.nodes.size(), "store obj ref in range");
      if (objRef.id != 0 && objRef.id < trace.nodes.size()) {
        ExpectTrueImpl(trace.nodes[objRef.id].opcode == lang::jit::IR_LOAD_LOCAL, "store obj ref is the object load");
      }
    }
    // The void placeholder carries the full raw Slot::Void() bits so a
    // consumed result stores exactly what the interpreter stores.
    if (node.opcode == lang::jit::IR_LOAD_CONST_VOID &&
        node.constIntVal == static_cast<int64_t>(lang::vm::Slot::Void().data_)) {
      sawPlaceholder = true;
    }
  }
  ExpectTrueImpl(sawStore, "inlined store present in IR");
  ExpectTrueImpl(sawPlaceholder, "void placeholder is a real void-slot node");
}

// E: the entry frame returning mid-trace (its loop can no longer close) must
// abort recording instead of mis-tracking shallower frames.
void TestEntryFrameReturnAborts() {
  Fixture fx;
  StartInModuleFrame(fx, 5);
  ExpectTrueImpl(RecordVoidCall(fx), "call recorded");
  JitTestAccess::PushFrame(*fx.vm, 1);
  JitTestAccess::PopFrame(*fx.vm);
  // Pop the ENTRY frame itself: now at depth 0 — shallower than entry.
  JitTestAccess::PopFrame(*fx.vm);
  InstCall loadN{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  ExpectTrueImpl(!fx.rec->RecordInstruction(loadN, loadN.offset), "recording aborted after entry frame returned");
  fx.rec->Abort();
}

// F: normal recording still works end to end (guard rails against regressions
// in the skip refactor's non-skip path).
void TestPlainRecording() {
  Fixture fx;
  StartInModuleFrame(fx, 5);
  InstCall loadN{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  InstCall storeN{.inst = lang::compiler::Inst_StoreLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  ExpectTrueImpl(fx.rec->RecordInstruction(loadN, loadN.offset), "plain LoadLocal recorded");
  ExpectTrueImpl(fx.rec->RecordInstruction(storeN, storeN.offset), "plain StoreLocal recorded");
  fx.rec->Abort();
  InstCall loadC{.inst = lang::compiler::Inst_LoadConst, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  ExpectTrueImpl(!fx.rec->RecordInstruction(loadC, loadC.offset), "no recording after abort");
}

// G: the inliner's ref-validity gate. A store whose receiver ref is dangling,
// non-object, or a fallback call result must be rejected (rollback -> runtime
// fallback) instead of emitting a store through a garbage register.
void TestReceiverRefValidation() {
  Fixture fx;

  // 1. Valid receiver: the object loaded from a local.
  StartInModuleFrame(fx, 5);
  InstCall loadObj{.inst = lang::compiler::Inst_LoadLocal, .offset = 1, .lineno = 1, .colStart = 1, .colLen = 1};
  ExpectTrueImpl(fx.rec->RecordInstruction(loadObj, loadObj.offset), "obj load recorded");
  IrRef goodRef = fx.rec->stackRefMap_.back();
  ExpectTrueImpl(fx.rec->TryInlineMethod(fx.codes[1], 1, goodRef, {}, Slot::MakeObject(fx.obj)),
                 "valid receiver inlines");
  fx.rec->Abort();

  // 2. Dangling receiver ref (id beyond the recorded nodes).
  StartInModuleFrame(fx, 5);
  IrRef dangling(99999, lang::jit::IR_PTR);
  ExpectTrueImpl(!fx.rec->TryInlineMethod(fx.codes[1], 1, dangling, {}, Slot::MakeObject(fx.obj)),
                 "dangling receiver rejected");
  fx.rec->Abort();

  // 3. Zero id (the no-ref sentinel).
  StartInModuleFrame(fx, 5);
  IrRef zeroRef(0, lang::jit::IR_PTR);
  ExpectTrueImpl(!fx.rec->TryInlineMethod(fx.codes[1], 1, zeroRef, {}, Slot::MakeObject(fx.obj)),
                 "zero-id receiver rejected");
  fx.rec->Abort();

  // 4. Int-local receiver: the register would hold a raw int, not a pointer.
  StartInModuleFrame(fx, 5);
  InstCall loadInt{.inst = lang::compiler::Inst_LoadLocal, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1};
  ExpectTrueImpl(fx.rec->RecordInstruction(loadInt, loadInt.offset), "int local recorded");
  IrRef intRef = fx.rec->stackRefMap_.back();
  ExpectTrueImpl(intRef.type == lang::jit::IR_INT, "int local is an IR_INT ref");
  ExpectTrueImpl(!fx.rec->TryInlineMethod(fx.codes[1], 1, intRef, {}, Slot::MakeObject(fx.obj)),
                 "int-local receiver rejected");
  fx.rec->Abort();

  // 5. Fallback call-result receiver: the result is typed IR_INT and its
  // register handling would corrupt a pointer.
  StartInModuleFrame(fx, 5);
  JitTestAccess::AddClassMethod(*fx.vm, 2, fx.vm->InternName("Native"), 3);
  ExpectTrueImpl(RecordVoidCall(fx), "fallback call recorded");
  IrRef callRef = fx.rec->stackRefMap_.back();
  ExpectTrueImpl(callRef.id != 0 && callRef.id < fx.rec->GetNodeCount(), "call result ref is a real node");
  ExpectTrueImpl(!fx.rec->TryInlineMethod(fx.codes[1], 1, callRef, {}, Slot::MakeObject(fx.obj)),
                 "call-result receiver rejected");
  fx.rec->Abort();

  // 6. Valid receiver but a dangling argument ref.
  StartInModuleFrame(fx, 5);
  ExpectTrueImpl(fx.rec->RecordInstruction(loadObj, loadObj.offset), "obj load recorded (arg case)");
  IrRef goodRef2 = fx.rec->stackRefMap_.back();
  std::vector<IrRef> badArgs = {IrRef(424242, lang::jit::IR_INT)};
  ExpectTrueImpl(!fx.rec->TryInlineMethod(fx.codes[1], 1, goodRef2, badArgs, Slot::MakeObject(fx.obj)),
                 "dangling argument ref rejected");
  fx.rec->Abort();
}

}  // namespace

int main() {
  TestInlinedVoidCallSkip();
  TestNativeCalleeNoDepthLeak();
  TestFramePushingCalleeNoPrematureResume();
  TestPlaceholderAndStoreIR();
  TestEntryFrameReturnAborts();
  TestPlainRecording();
  TestReceiverRefValidation();
  fprintf(stderr, "jit recorder skip UT passed\n");
  return 0;
}
