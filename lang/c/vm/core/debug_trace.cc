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

// Debugger and trace API: trace hooks, breakpoints, frame introspection,
// EvalInFrame, step mode, the debug callback gate and .alc bytecode
// loading for the debugger, extracted verbatim from vm.cc.
#include "vm/vm.h"
#include "common/logger.h"
#include <filesystem>

#include <vector>

namespace lang {
namespace vm {

void VM::SetTraceHook(const Slot &func) {
  traceHook_ = func;
  traceActive_ = (func.Type() == SlotFunction);
  E().lastTraceLineno_ = 0;
}

void VM::CallTraceHook(const char *event, const Slot &arg) {
  // Hook resolution. "call" events always run the global hook: a fresh call
  // starts without a frame-local tracer (frame reuse must not leak the
  // previous occupant's tracer into the event). Other events run the
  // current frame's local tracer when one is installed, else the global
  // hook. No hook at all is a no-op.
  bool useLocal = false;
  size_t hookFrameIndex = 0;
  Slot hook;
  if (E().frameDepth_ > 0 && std::strcmp(event, "call") != 0) {
    hookFrameIndex = E().frameDepth_ - 1;
    const Slot &localHook = E().frameStack_[hookFrameIndex].traceLocalHook;
    if (localHook.Type() == SlotFunction) {
      hook = localHook;
      useLocal = true;
    }
  }
  if (!useLocal) {
    if (!traceActive_ || traceHook_.Type() != SlotFunction) {
      return;
    }
    hook = traceHook_;
  }

  // Suppress re-entrancy: temporarily disable tracing while calling the hook
  bool wasActive = traceActive_;
  traceActive_ = false;

  // Build frame info dict
  GcGuard _g;
  auto *frameDict = GcNew<Dict>();
  GcCollector::TempRootGuard frameDictGuard(reinterpret_cast<GcHeader *>(frameDict));
  auto *frameObj = GcNew<Object>();
  frameObj->className = "dict";
  frameObj->classCodeIndex = 0;
  frameObj->SetDictData(frameDict);

  // Populate frame dict entries
  Slot filenameSlot = Slot::String(InternString(GetCurrentFileName().c_str()));
  Slot linenoSlot;
  linenoSlot = Slot::Int(GetCurrentLineno());
  Slot colStartSlot;
  colStartSlot = Slot::Int(GetCurrentColStart());
  Slot codeNameSlot = Slot::String(InternString(code().name.c_str()));
  Slot codeTypeSlot;
  const char *codeTypeStr = "block";
  switch (code().type) {
    case CodeFunction:
      codeTypeStr = "function";
      break;
    case CodeModule:
      codeTypeStr = "module";
      break;
    case CodeClass:
      codeTypeStr = "class";
      break;
    case CodeBlock:
      codeTypeStr = "block";
      break;
    case CodeGraph:
      codeTypeStr = "graph";
      break;
    default:
      break;
  }
  codeTypeSlot = Slot::String(InternString(codeTypeStr));

  // Dict key strings
  GcString *keyFilename = InternString("filename");
  GcString *keyLineno = InternString("lineno");
  GcString *keyColStart = InternString("colStart");
  GcString *keyCodeName = InternString("codeName");
  GcString *keyCodeType = InternString("codeType");

  Slot keyF = Slot::String(keyFilename);
  Slot keyL = Slot::String(keyLineno);
  Slot keyC = Slot::String(keyColStart);
  Slot keyN = Slot::String(keyCodeName);
  Slot keyT = Slot::String(keyCodeType);

  frameDict->entries[keyF] = std::move(filenameSlot);
  frameDict->entries[keyL] = std::move(linenoSlot);
  frameDict->entries[keyC] = std::move(colStartSlot);
  frameDict->entries[keyN] = std::move(codeNameSlot);
  frameDict->entries[keyT] = std::move(codeTypeSlot);

  // Build event string
  Slot eventSlot = Slot::String(InternString(event));

  // Call trace hook: traceHook(frameDict, event, arg)
  Slot frameSlot = Slot::MakeObject(frameObj);
  std::vector<Slot> callArgs;
  callArgs.emplace_back(std::move(frameSlot));
  callArgs.emplace_back(std::move(eventSlot));
  callArgs.emplace_back(arg);

  auto *moduleObj = static_cast<Object *>(hook.GetCallable()->module);
  auto *upvalues = hook.GetCallable()->upvalues;
  Slot result;
  bool hookThrew = false;
  try {
    result =
      CallFunctionAndReturn(static_cast<size_t>(hook.GetCallable()->codeIndex), moduleObj, upvalues, callArgs, hook);
  } catch (...) {
    hookThrew = true;
  }

  // Restore tracing state
  traceActive_ = wasActive;

  // A hook exception auto-clears the throwing hook and is swallowed:
  // tracing observes the program and must not alter its flow (the cleared
  // hook keeps program behavior identical to an untraced run from here on).
  // The frame may have unwound past its index during the throw, in which
  // case its local tracer died with the frame and there is nothing to
  // clear.
  if (hookThrew) {
    if (useLocal && hookFrameIndex < E().frameStack_.size() && hookFrameIndex + 1 <= E().frameDepth_) {
      E().frameStack_[hookFrameIndex].traceLocalHook = Slot();
    } else if (!useLocal) {
      traceHook_ = Slot();
      traceActive_ = false;
    }
    return;
  }

  // A function result becomes the LOCAL tracer of the frame the hook ran
  // for (the documented per-frame tracer contract): the global hook keeps
  // running for every other frame. The hook call may have pushed and popped
  // deeper frames, so address the frame by index, never by a reference
  // captured before the call (frameStack_ reallocates on growth).
  if (result.Type() == SlotFunction && E().frameDepth_ > 0) {
    size_t idx = useLocal ? hookFrameIndex : E().frameDepth_ - 1;
    if (idx < E().frameStack_.size()) {
      E().frameStack_[idx].traceLocalHook = std::move(result);
    }
  }
}

// ========== Debug Module API ==========

void VM::SetBreakPoint(const std::string &filename, int lineno) {
  std::string normFile = std::filesystem::weakly_canonical(filename).string();
  for (const auto &bp : breakPoints_) {
    if (bp.filename == normFile && bp.lineno == lineno) {
      return;
    }
  }
  breakPoints_.push_back({normFile, lineno});
  UpdateDebugActive();
  if (debugActive_) {
    EvictJitTracesForDebug();
  }
}

void VM::ClearBreakPoint(const std::string &filename, int lineno) {
  std::string normFile = std::filesystem::weakly_canonical(filename).string();
  breakPoints_.erase(
    std::remove_if(breakPoints_.begin(), breakPoints_.end(),
                   [&](const BreakPoint &bp) { return bp.filename == normFile && bp.lineno == lineno; }),
    breakPoints_.end());
  UpdateDebugActive();
}

void VM::ClearAllBreakPoints() {
  breakPoints_.clear();
  UpdateDebugActive();
}

int VM::GetBreakPointCount() { return static_cast<int>(breakPoints_.size()); }

Slot VM::GetBreakPointAt(int index) {
  if (index < 0 || static_cast<size_t>(index) >= breakPoints_.size()) {
    Slot s;
    s = Slot::Void();
    return s;
  }
  const auto &bp = breakPoints_[index];
  GcGuard _g;
  auto *dict = GcNew<Dict>();
  GcCollector::TempRootGuard dictGuard2(reinterpret_cast<GcHeader *>(dict));
  auto *obj = GcNew<Object>();
  obj->className = "dict";
  obj->classCodeIndex = 0;
  obj->SetDictData(dict);

  GcString *keyFile = InternString("file");
  GcString *keyLine = InternString("lineno");
  Slot keyF = Slot::String(keyFile);
  Slot keyL = Slot::String(keyLine);

  Slot fileSlot = Slot::String(InternString(bp.filename.c_str()));
  Slot lineSlot;
  lineSlot = Slot::Int(bp.lineno);

  dict->entries[keyF] = std::move(fileSlot);
  dict->entries[keyL] = std::move(lineSlot);

  return Slot::MakeObject(obj);
}

int VM::GetFrameDepth() { return static_cast<int>(E().frameDepth_); }

Slot VM::ExceptionStackToSlots(const ExceptionCallStack &stack) {
  GcGuard _g;
  // e.stack: a list of per-frame dicts (codeName, filename, lineno),
  // innermost first. An empty captured chain yields an empty list.
  auto *listObj = GcNew<Object>();
  GcCollector::TempRootGuard listGuard(reinterpret_cast<GcHeader *>(listObj));
  listObj->className = "list";
  listObj->classCodeIndex = 0;
  List *listData = GcNew<List>();
  listObj->SetListData(listData);
  listData->intMode = false;

  for (size_t fi = 0; fi < stack.frameCount; ++fi) {
    const ExceptionFrame &frame = stack.frames[fi];
    auto *dict = GcNew<Dict>();
    GcCollector::TempRootGuard dictGuard(reinterpret_cast<GcHeader *>(dict));
    auto *obj = GcNew<Object>();
    obj->className = "dict";
    obj->classCodeIndex = 0;
    obj->SetDictData(dict);

    std::string fnName;
    std::string file;
    ssize_t lineno = 0;
    if (frame.codeIndex < codes_.size()) {
      const Code &code = codes_[frame.codeIndex];
      fnName = (code.type == CodeModule || code.name.empty()) ? std::string("<main>") : code.name;
      file = code.sourceFile;
      if (frame.pc > 0 && frame.pc <= code.insts.size()) {
        lineno = code.insts[frame.pc - 1].lineno;
      }
    }
    dict->entries[Slot::String(InternString("codeName"))] = Slot::String(InternString(fnName.c_str()));
    dict->entries[Slot::String(InternString("filename"))] = Slot::String(InternString(file.c_str()));
    dict->entries[Slot::String(InternString("lineno"))] = Slot::Int(lineno);
    listData->elements.push_back(Slot::MakeObject(obj));
  }
  return Slot::MakeObject(listObj);
}

Slot VM::GetFrameInfo(int depth) {
  GcGuard _g;
  if (depth < 0 || static_cast<size_t>(depth) >= E().frameDepth_) {
    Slot s;
    s = Slot::Void();
    return s;
  }
  const Frame &f = E().frameStack_[static_cast<size_t>(depth)];
  const Code &c = codes_[f.code];

  auto *dict = GcNew<Dict>();
  GcCollector::TempRootGuard dictGuard(reinterpret_cast<GcHeader *>(dict));
  auto *obj = GcNew<Object>();
  obj->className = "dict";
  obj->classCodeIndex = 0;
  obj->SetDictData(dict);

  // Build frame info dict
  GcString *keyFilename = InternString("filename");
  GcString *keyLineno = InternString("lineno");
  GcString *keyCodeName = InternString("codeName");
  GcString *keyCodeType = InternString("codeType");
  GcString *keyLocals = InternString("locals");

  dict->entries[Slot::String(keyFilename)] = Slot::String(InternString(c.sourceFile.c_str()));

  Slot linenoSlot;
  if (f.pc > 0 && f.pc <= c.insts.size()) {
    linenoSlot = Slot::Int(c.insts[f.pc - 1].lineno);
  } else {
    linenoSlot = Slot::Int(0);
  }
  dict->entries[Slot::String(keyLineno)] = linenoSlot;
  dict->entries[Slot::String(keyCodeName)] = Slot::String(InternString(c.name.c_str()));

  const char *codeTypeStr = "block";
  switch (c.type) {
    case CodeFunction:
      codeTypeStr = "function";
      break;
    case CodeModule:
      codeTypeStr = "module";
      break;
    case CodeClass:
      codeTypeStr = "class";
      break;
    case CodeBlock:
      codeTypeStr = "block";
      break;
    case CodeGraph:
      codeTypeStr = "graph";
      break;
    default:
      break;
  }
  dict->entries[Slot::String(keyCodeType)] = Slot::String(InternString(codeTypeStr));

  // Build locals dict
  auto *localsDict = GcNew<Dict>();
  GcCollector::TempRootGuard localsDictGuard2(reinterpret_cast<GcHeader *>(localsDict));
  auto *localsObj = GcNew<Object>();
  localsObj->className = "dict";
  localsObj->classCodeIndex = 0;
  localsObj->SetDictData(localsDict);

  for (size_t i = 0; i < c.symbols.size() && i < f.vars.size(); ++i) {
    if (f.vars[i].Type() != SlotInvalid && f.vars[i].Type() != SlotEnd) {
      GcString *varKey = InternString(c.symbols[i].c_str());
      localsDict->entries[Slot::String(varKey)] = f.vars[i];
    }
  }
  dict->entries[Slot::String(keyLocals)] = Slot::MakeObject(localsObj);

  return Slot::MakeObject(obj);
}

Slot VM::EvalInFrame(int depth, const std::string &expr) {
  if (depth < 0 || static_cast<size_t>(depth) >= E().frameDepth_) {
    Slot s;
    s = Slot::Void();
    return s;
  }

  const Frame &f = E().frameStack_[static_cast<size_t>(depth)];
  const Code &c = codes_[f.code];

  // Simple variable lookup: if expr is a plain identifier, look up directly
  bool isSimpleVar = true;
  for (char ch : expr) {
    if (ch == ' ' || ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '(' || ch == ')' || ch == '.' ||
        ch == '[' || ch == '=' || ch == '<' || ch == '>' || ch == '!' || ch == '&' || ch == '|') {
      isSimpleVar = false;
      break;
    }
  }

  if (isSimpleVar) {
    auto iter = c.symbolIndex.find(expr);
    if (iter != c.symbolIndex.end()) {
      size_t idx = static_cast<size_t>(iter->second);
      if (idx < f.vars.size() && f.vars[idx].Type() != SlotInvalid) {
        return f.vars[idx];
      }
    }
  }

  // Complex expression: evaluate using EvalOrExec with local variable dict
  GcGuard _g;
  auto *localsDict = GcNew<Dict>();
  GcCollector::TempRootGuard localsDictGuard(reinterpret_cast<GcHeader *>(localsDict));
  auto *localsObj = GcNew<Object>();
  localsObj->className = "dict";
  localsObj->classCodeIndex = 0;
  localsObj->SetDictData(localsDict);

  for (size_t i = 0; i < c.symbols.size() && i < f.vars.size(); ++i) {
    if (f.vars[i].Type() != SlotInvalid && f.vars[i].Type() != SlotEnd) {
      GcString *varKey = InternString(c.symbols[i].c_str());
      localsDict->entries[Slot::String(varKey)] = f.vars[i];
    }
  }

  Object *globalObj = f.moduleObject;
  // Isolate the evaluation from the caller's exception handlers: without
  // this, an exception inside the evaluated expression is routed directly to
  // the invoking frame's try/catch by EvalOrExec's own handler search,
  // bypassing printExpr's error mapping entirely.
  std::vector<ExceptionHandler> savedHandlers = std::move(E().exceptionHandlers_);
  E().exceptionHandlers_.clear();
  Slot result;
  try {
    result = EvalOrExec(expr.c_str(), globalObj, localsObj, true);
  } catch (Exception &ex) {
    E().exceptionHandlers_ = std::move(savedHandlers);
    // eval-in-frame error mapping:
    //  - syntax errors (parse failures) surface as ValueError
    //  - undefined variables evaluate to void (surfaces as NameError at
    //    runtime for eval'd code)
    //  - real runtime errors (1/0, arr[99], ...) propagate unchanged
    const std::string what = ex.what();
    if (what.find("eval: syntax error") != std::string::npos) {
      ValueError err("printExpr: invalid expression: " + expr, filename(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
      throw err;
    }
    if (what.find("not defined symbol") != std::string::npos) {
      Slot s;
      s = Slot::Void();
      return s;
    }
    throw;
  } catch (...) {
    E().exceptionHandlers_ = std::move(savedHandlers);
    throw;
  }
  E().exceptionHandlers_ = std::move(savedHandlers);
  return result;
}

void VM::SetDebugStepMode(int mode) {
  debugStepMode_ = mode;
  if (mode == 2) {
    // Use paused frame depth (excluding callback frames) for step-over
    stepOverFrameDepth_ = debugPaused_ ? debugPausedFrameDepth_ : static_cast<int>(E().frameDepth_);
  }
  UpdateDebugActive();
  if (debugActive_) {
    // Traces compiled before this attach bypass CheckDebugBreak; evict so
    // breakpoint/step execution stays interpreted.
    EvictJitTracesForDebug();
  }
}

void VM::SetDebugCallback(const Slot &func) {
  debugCallback_ = func;
  UpdateDebugActive();
  if (debugActive_) {
    EvictJitTracesForDebug();
  }
}

void VM::UpdateDebugActive() {
  debugActive_ =
    !debugPaused_ && debugCallback_.Type() == SlotFunction && (!breakPoints_.empty() || debugStepMode_ != 0);
}

size_t VM::LoadAlcBytecode(const std::string &alcPath, const std::string &moduleName, const std::string &sourcePath,
                           const std::string &entryDir) {
  auto alcCache = std::make_unique<compiler::BytecodeCache>();
  std::vector<compiler::Code> alcModuleCodes;
  compiler::CachedHeader alcCachedHeader;
  std::vector<compiler::CachedDiagnostic> alcDiagnostics;
  bool valid = alcCache->IsValid(alcPath, sourcePath, sourcePath.empty(), entryDir);
  if (!valid) {
    return 0;
  }
  bool loaded = alcCache->Load(alcPath, alcModuleCodes, alcCachedHeader, &alcDiagnostics);
  if (!loaded) {
    return 0;
  }
  // Replay the compile diagnostics stored with this module cache: a cache
  // hit must print the same warnings the fresh compile would have (the
  // standalone .alc form has no source file, so nothing is replayed there).
  if (!sourcePath.empty() && std::filesystem::exists(sourcePath)) {
    for (const auto &diag : alcDiagnostics) {
      ReportWarning(diag.filename, static_cast<int>(diag.line), static_cast<int>(diag.col),
                    static_cast<int>(diag.colLen), diag.message);
    }
  }
  size_t codeIndex = LoadModuleCodes(alcModuleCodes, moduleName);
  alcCachePool_.push_back(std::move(alcCache));
  return codeIndex;
}

Slot VM::GetDebugCallback() const { return debugCallback_; }

void VM::CheckDebugBreak() {
  if (debugCallback_.Type() != SlotFunction) {
    return;
  }

  const std::string &curFile = filename();
  int curLineno = GetCurrentLineno();

  // Line-change gate, PER FRAME: one debug event per line transition within
  // the current frame, mirroring the trace hook's "line" event timing. A
  // global gate would re-arm every time a callee returns to the same source
  // line (frame pushes reset the trace gate), re-firing a breakpoint that
  // sits on a line containing a call; per-frame state also gives step/next
  // their one-event-per-line contract. Frame entry resets to 0, so a
  // breakpoint on the first line of a callee still fires.
  if (E().frameDepth_ <= 0) {
    return;
  }
  Frame &topFrame = E().frameStack_[E().frameDepth_ - 1];
  if (curLineno <= 0 || curLineno == topFrame.lastDebugLineno) {
    return;
  }
  topFrame.lastDebugLineno = curLineno;

  // Check breakpoints
  bool hitBreakPoint = false;
  for (const auto &bp : breakPoints_) {
    if (bp.filename == curFile && bp.lineno == curLineno) {
      hitBreakPoint = true;
      break;
    }
  }

  // Check stepping
  bool hitStep = false;
  if (debugStepMode_ == 1) {
    // Step into: stop at every line
    hitStep = true;
  } else if (debugStepMode_ == 2) {
    // Step over: stop only when frame depth matches
    if (static_cast<int>(E().frameDepth_) <= stepOverFrameDepth_) {
      hitStep = true;
    }
  }

  if (!hitBreakPoint && !hitStep) {
    return;
  }

  // Suppress debug re-entrancy
  debugPaused_ = true;
  debugPausedFrameDepth_ = static_cast<int>(E().frameDepth_);
  Slot savedCallback = debugCallback_;

  // Reset step mode after triggering (one-shot)
  if (hitStep) {
    debugStepMode_ = 0;
  }

  // Build event string
  const char *eventType = hitBreakPoint ? "breakPoint" : "step";

  // Call debug callback: debugCallback(eventType, filename, lineno)
  std::vector<Slot> callArgs;
  callArgs.emplace_back(Slot::String(InternString(eventType)));
  callArgs.emplace_back(Slot::String(InternString(curFile.c_str())));
  Slot linenoSlot;
  linenoSlot = Slot::Int(curLineno);
  callArgs.emplace_back(std::move(linenoSlot));

  auto *moduleObj = static_cast<Object *>(savedCallback.GetCallable()->module);
  auto *upvalues = savedCallback.GetCallable()->upvalues;
  try {
    CallFunctionAndReturn(static_cast<size_t>(savedCallback.GetCallable()->codeIndex), moduleObj, upvalues, callArgs,
                          savedCallback);
  } catch (...) {
    // Exception-safety: clear the paused state, then let the callback's
    // exception propagate to the program at the breakpoint site - a hook
    // failure must not silently swallow the error the callback raised.
    debugPaused_ = false;
    UpdateDebugActive();
    throw;
  }

  debugPaused_ = false;
  UpdateDebugActive();
}

}  // namespace vm
}  // namespace lang
