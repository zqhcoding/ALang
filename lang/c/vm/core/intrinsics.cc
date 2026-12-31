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

// Intrinsic dispatch: InstLoadIntrin, the InstCallIntrin switch over
// every intrinsic id, and panic/recover, extracted verbatim from
// vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/json_escape.h"
#include "vm/core/builtin/builtin_internal.h"
#include "vm/core/builtin/slot_order.h"
#include "vm/core/coro/coro_internal.h"
#include "vm/core/io/terminal.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

namespace lang {
namespace vm {

// The GC header a native-iterator handout pins (null for non-heap shapes).
// Feeds the TempRootGuard that covers an advanced value between the advance
// and its stash into a rooted container.
static GcHeader *HandoutHeaderOf(const LangSlot &h) {
  if (h.type == LANG_SLOT_OBJECT) {
    return reinterpret_cast<GcHeader *>(h.value.ptrVal);
  }
  if (h.type == LANG_SLOT_ITERATOR) {
    return reinterpret_cast<GcHeader *>(h.value.ptrVal);
  }
  return nullptr;
}

// Load an intrinsic by offset.
void VM::InstLoadIntrin(ssize_t offset) {
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << "/" << GlobalVars().size() << ", name: " << name;
  if (std::getenv("AL_INTR_TRACE") != nullptr && E().currentCoro_ != nullptr) {
    std::fprintf(stderr, "[INTR-TRACE] load coroId=%llu pc=%lld stack=%zu offset=%zd\n",
                 static_cast<unsigned long long>(E().currentCoro_->logCoroId), static_cast<long long>(E().frame_->pc),
                 CurrentStack().Size(), offset);
  }
  Slot intrinSlot;
  switch (offset) {
    case intrinsic::IntrinsicType_bool: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bool);
      break;
    }
    case intrinsic::IntrinsicType_int: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_int);
      break;
    }
    case intrinsic::IntrinsicType_float: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_float);
      break;
    }
    case intrinsic::IntrinsicType_str: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_str);
      break;
    }
    case intrinsic::IntrinsicType_fstr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_fstr);
      break;
    }
    case intrinsic::IntrinsicType_bytes: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bytes);
      break;
    }
    case intrinsic::IntrinsicType_list: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_list);
      break;
    }
    case intrinsic::IntrinsicType_set: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_set);
      break;
    }
    case intrinsic::IntrinsicType_dict: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_dict);
      break;
    }
    case intrinsic::IntrinsicType_tensor: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_tensor);
      break;
    }
    case intrinsic::IntrinsicType_void: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_void);
      break;
    }
    case intrinsic::IntrinsicType_print: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_print);
      break;
    }
    case intrinsic::IntrinsicType_assert: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_assert);
      break;
    }
    case intrinsic::IntrinsicType_eval: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_eval);
      break;
    }
    case intrinsic::IntrinsicType_exec: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_exec);
      break;
    }
    case intrinsic::IntrinsicType_readLine: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_readLine);
      break;
    }
    case intrinsic::IntrinsicType_type: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_type);
      break;
    }
    case intrinsic::IntrinsicType_len: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_len);
      break;
    }
    case intrinsic::IntrinsicType_range: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_range);
      break;
    }
    case intrinsic::IntrinsicType_chr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_chr);
      break;
    }
    case intrinsic::IntrinsicType_ord: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_ord);
      break;
    }
    case intrinsic::IntrinsicType_abs: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_abs);
      break;
    }
    case intrinsic::IntrinsicType_min: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_min);
      break;
    }
    case intrinsic::IntrinsicType_max: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_max);
      break;
    }
    case intrinsic::IntrinsicType_exit: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_exit);
      break;
    }
    case intrinsic::IntrinsicType_registerExitHandler: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_registerExitHandler);
      break;
    }
    case intrinsic::IntrinsicType_input: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_input);
      break;
    }
    case intrinsic::IntrinsicType_feedInput: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_feedInput);
      break;
    }
    case intrinsic::IntrinsicType_setRawMode: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_setRawMode);
      break;
    }
    case intrinsic::IntrinsicType_readRaw: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_readRaw);
      break;
    }
    case intrinsic::IntrinsicType_waitGroup: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitGroup);
      break;
    }
    case intrinsic::IntrinsicType_waitAll: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitAll);
      break;
    }
    case intrinsic::IntrinsicType_waitAny: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitAny);
      break;
    }
    case intrinsic::IntrinsicType_channel: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_channel);
      break;
    }
    case intrinsic::IntrinsicType_channelSelect: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_channelSelect);
      break;
    }
    case intrinsic::IntrinsicType_panic: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_panic);
      break;
    }
    case intrinsic::IntrinsicType_recover: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_recover);
      break;
    }
    case intrinsic::IntrinsicType_mutex: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_mutex);
      break;
    }
    case intrinsic::IntrinsicType_atomic: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_atomic);
      break;
    }
    case intrinsic::IntrinsicType_coScope: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_coScope);
      break;
    }
    case intrinsic::IntrinsicType_coroutines: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_coroutines);
      break;
    }
    case intrinsic::IntrinsicType_println: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_println);
      break;
    }
    case intrinsic::IntrinsicType_eprint: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_eprint);
      break;
    }
    case intrinsic::IntrinsicType_repr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_repr);
      break;
    }
    case intrinsic::IntrinsicType_isinstance: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_isinstance);
      break;
    }
    case intrinsic::IntrinsicType_hasattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hasattr);
      break;
    }
    case intrinsic::IntrinsicType_getattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_getattr);
      break;
    }
    case intrinsic::IntrinsicType_setattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_setattr);
      break;
    }
    case intrinsic::IntrinsicType_delattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_delattr);
      break;
    }
    case intrinsic::IntrinsicType_hash: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hash);
      break;
    }
    case intrinsic::IntrinsicType_id: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_id);
      break;
    }
    case intrinsic::IntrinsicType_hex: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hex);
      break;
    }
    case intrinsic::IntrinsicType_oct: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_oct);
      break;
    }
    case intrinsic::IntrinsicType_bin: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bin);
      break;
    }
    case intrinsic::IntrinsicType_sorted: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_sorted);
      break;
    }
    case intrinsic::IntrinsicType_reversed: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_reversed);
      break;
    }
    case intrinsic::IntrinsicType_enumerate: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_enumerate);
      break;
    }
    case intrinsic::IntrinsicType_zip: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_zip);
      break;
    }
    case intrinsic::IntrinsicType_map: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_map);
      break;
    }
    case intrinsic::IntrinsicType_filter: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_filter);
      break;
    }
    case intrinsic::IntrinsicType_sum: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_sum);
      break;
    }
    case intrinsic::IntrinsicType_iter: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_iter);
      break;
    }
    case intrinsic::IntrinsicType_next: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_next);
      break;
    }
    case intrinsic::IntrinsicType_callable: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_callable);
      break;
    }
    case intrinsic::IntrinsicType_dir: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_dir);
      break;
    }
    case intrinsic::IntrinsicType_vars: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_vars);
      break;
    }
    case intrinsic::IntrinsicType_open: {
      // Index placeholder: the slot exists so later intrinsics keep their
      // offsets; calling it is rejected with a guiding error (
      // file access lives exclusively in fs.open).
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_open);
      break;
    }
    case intrinsic::IntrinsicType_format: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_format);
      break;
    }
    case intrinsic::IntrinsicType_any: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_any);
      break;
    }
    case intrinsic::IntrinsicType_all: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_all);
      break;
    }
    case intrinsic::IntrinsicType_weakref: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_weakref);
      break;
    }
    case intrinsic::IntrinsicType_WeakKeyDict: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_WeakKeyDict);
      break;
    }
    case intrinsic::IntrinsicType_WeakValueDict: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_WeakValueDict);
      break;
    }
    case intrinsic::IntrinsicType_WeakDict: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_WeakDict);
      break;
    }
    case intrinsic::IntrinsicType_WeakSet: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_WeakSet);
      break;
    }
    case intrinsic::IntrinsicType_reload: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_reload);
      break;
    }
    case intrinsic::IntrinsicType_traceback: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_traceback);
      break;
    }
    default:
      break;
  }

  CurrentStack().EmplaceBack(std::move(intrinSlot));
}

// Load an ops by offset.
void VM::InstCallIntrin(ssize_t offset) {
  // Per-call flag: an intrinsic that consumed its own operands (reload)
  // skips the shared epilogue below. Reset at entry so a fault between the
  // early pops and the skipped epilogue cannot leak the skip into a later
  // intrinsic call.
  E().intrinsicStackPreCleared_ = false;
  if (std::getenv("AL_INTR_TRACE") != nullptr && E().currentCoro_ != nullptr) {
    std::fprintf(stderr, "[INTR-TRACE] call coroId=%llu pc=%lld stack=%zu offset=%zd\n",
                 static_cast<unsigned long long>(E().currentCoro_->logCoroId), static_cast<long long>(E().frame_->pc),
                 CurrentStack().Size(), offset);
  }
  if (CurrentStack().Size() < 1) {
    throw RuntimeError("invalid intrinsic call. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // offset is either a plain arg count (no kwargs) or, with the
  // kIntrinsicKwCallMark bit set, a packed (posCount << 20) | kwPairCount.
  // The marker bit is mandatory for the packed form: without it a kw-only
  // call (offset == kwPairCount) is indistinguishable from a positional
  // call with that many args.
  size_t posCount;
  size_t kwPairCount;
  size_t argsSize;
  if ((offset & kIntrinsicKwCallMark) != 0) {
    posCount = static_cast<size_t>((offset & ~kIntrinsicKwCallMark) >> 20);
    kwPairCount = static_cast<size_t>(offset & 0xFFFFF);
    argsSize = posCount + 2 * kwPairCount;
  } else {
    // Plain positional call: all slots are positional args.
    argsSize = static_cast<size_t>(offset);
    posCount = argsSize;
    kwPairCount = 0;
  }
  const auto &intrinsicSlot = *(CurrentStack().crbegin() + argsSize);

  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_bool:
    case intrinsic::IntrinsicType_int:
    case intrinsic::IntrinsicType_float:
    case intrinsic::IntrinsicType_str:
    case intrinsic::IntrinsicType_bytes:
    case intrinsic::IntrinsicType_fstr:
    case intrinsic::IntrinsicType_list:
    case intrinsic::IntrinsicType_set:
    case intrinsic::IntrinsicType_dict:
    case intrinsic::IntrinsicType_tensor:
    case intrinsic::IntrinsicType_void:
      resultSlot = IntrConv(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_print:
    case intrinsic::IntrinsicType_assert:
      resultSlot = IntrPrint(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_eval:
    case intrinsic::IntrinsicType_exec:
      EnforceCapability(CheckToggle(CapabilityKind::Eval), CapabilityKind::Eval, "eval");
      resultSlot = IntrEvalExec(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_readLine:
      resultSlot = IntrRead(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_type:
    case intrinsic::IntrinsicType_len:
    case intrinsic::IntrinsicType_range:
    case intrinsic::IntrinsicType_chr:
    case intrinsic::IntrinsicType_ord:
    case intrinsic::IntrinsicType_abs:
    case intrinsic::IntrinsicType_min:
    case intrinsic::IntrinsicType_max:
      resultSlot = IntrObj(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_exit:
    case intrinsic::IntrinsicType_registerExitHandler:
      if (intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_registerExitHandler) {
        EnforceCapability(CheckToggle(CapabilityKind::ExitHandler), CapabilityKind::ExitHandler, "registerExitHandler");
      }
      resultSlot = IntrLifecycle(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_input:
    case intrinsic::IntrinsicType_feedInput:
    case intrinsic::IntrinsicType_setRawMode:
    case intrinsic::IntrinsicType_readRaw:
      if (intrinsicSlot.GetIntrinsic() != intrinsic::IntrinsicType_input) {
        EnforceCapability(CheckToggle(CapabilityKind::Terminal), CapabilityKind::Terminal, "raw terminal access");
      }
      resultSlot = IntrRead(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_waitGroup:
    case intrinsic::IntrinsicType_waitAll:
    case intrinsic::IntrinsicType_waitAny:
    case intrinsic::IntrinsicType_channel:
    case intrinsic::IntrinsicType_channelSelect:
    case intrinsic::IntrinsicType_panic:
    case intrinsic::IntrinsicType_recover:
    case intrinsic::IntrinsicType_mutex:
    case intrinsic::IntrinsicType_atomic:
    case intrinsic::IntrinsicType_coroutines:
    case intrinsic::IntrinsicType_coScope:
      resultSlot = IntrSync(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_println:
    case intrinsic::IntrinsicType_eprint:
    case intrinsic::IntrinsicType_repr:
      resultSlot = IntrPrint(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_isinstance:
    case intrinsic::IntrinsicType_hasattr:
    case intrinsic::IntrinsicType_getattr:
    case intrinsic::IntrinsicType_setattr:
    case intrinsic::IntrinsicType_delattr:
      resultSlot = IntrAttr(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_hash:
    case intrinsic::IntrinsicType_id:
    case intrinsic::IntrinsicType_hex:
    case intrinsic::IntrinsicType_oct:
    case intrinsic::IntrinsicType_bin:
      resultSlot = IntrObj(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_sorted:
    case intrinsic::IntrinsicType_reversed:
    case intrinsic::IntrinsicType_enumerate:
    case intrinsic::IntrinsicType_zip:
    case intrinsic::IntrinsicType_map:
    case intrinsic::IntrinsicType_filter:
    case intrinsic::IntrinsicType_sum:
    case intrinsic::IntrinsicType_any:
    case intrinsic::IntrinsicType_all:
    case intrinsic::IntrinsicType_iter:
    case intrinsic::IntrinsicType_next:
    case intrinsic::IntrinsicType_callable:
    case intrinsic::IntrinsicType_dir:
    case intrinsic::IntrinsicType_vars:
      resultSlot = IntrSeq(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_open:
      resultSlot = IntrRead(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_format:
      resultSlot = IntrObj(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_weakref:
      resultSlot = IntrWeakRef(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_WeakKeyDict:
    case intrinsic::IntrinsicType_WeakValueDict:
    case intrinsic::IntrinsicType_WeakDict:
    case intrinsic::IntrinsicType_WeakSet:
      resultSlot = IntrWeakContainer(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_reload:
      EnforceCapability(CheckToggle(CapabilityKind::Eval), CapabilityKind::Eval, "reload");
      resultSlot = IntrReload(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    case intrinsic::IntrinsicType_traceback:
      resultSlot = IntrTraceback(argsSize, posCount, kwPairCount, intrinsicSlot);
      break;
    default: {
      std::string dump;
      for (size_t d = 0; d < CurrentStack().Size(); ++d) {
        dump += " [";
        dump += std::to_string(static_cast<int>(CurrentStack()[d].Type()));
        if (CurrentStack()[d].IsString()) {
          dump += ":";
          dump += CurrentStack()[d].GetString()->c_str();
        }
        dump += "]";
      }
      throw RuntimeError("invalid intrinsic (slot type " + std::to_string(static_cast<int>(intrinsicSlot.Type())) +
                           ", stack size " + std::to_string(CurrentStack().Size()) + ", argsSize " +
                           std::to_string(argsSize) + ", stack" + dump + ")",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  LOG_D << "Call intrisic. argsSize: " << argsSize;

  // Intrinsic CoroBlock: coroutine entered CORO_WAITING for stdin I/O
  // Rewind PC so the intrinsic instruction re-dispatches on resume
  // parkTeardown keeps this true if a concurrent CoroUnblock already flipped
  // the state to READY (see the CallNative yield check above).
  if (E().currentCoro_ != nullptr &&
      (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
    if (std::getenv("AL_INTR_TRACE") != nullptr) {
      std::fprintf(stderr, "[INTR-TRACE] park coroId=%llu pc=%lld stack=%zu\n",
                   static_cast<unsigned long long>(E().currentCoro_->logCoroId), static_cast<long long>(E().frame_->pc),
                   CurrentStack().Size());
    }
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
    E().coroYieldRequested_ = true;
    return;
  }

  if (!E().intrinsicStackPreCleared_) {
    if (argsSize > 0) {  // Has arguments.
      // Erase all arguments.
      auto argStartIndex = CurrentStack().Size() - argsSize;
      CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
    }
    // Erase the intrinsic self.
    CurrentStack().PopBack();

    // Push intrinsic result as new slot.
    CurrentStack().EmplaceBack(std::move(resultSlot));
  }
}

// IntrWeakRef: weakref. Captures the argument without a refcount unit (see
// gc_weak.h for the protocol). The argument slot holds a real reference, so
// the target cannot die mid-construction; if it dies before the first get(),
// the registry clear has already nulled the payload and get() yields void.
Slot VM::IntrWeakRef(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_weakref: {
      if (argsSize != 1 || posCount != 1) {
        throw TypeError("weakref() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const Slot &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotObject:
        case SlotString:
        case SlotBytes:
        case SlotCoro:
        case SlotIterator:
          // GcHeader-managed heap values: the registry attaches to the
          // header; GcPtr() yields it for each of these kinds.
          resultSlot = MakeWeakRefHolder(reinterpret_cast<GcHeader *>(arg.GcPtr()));
          break;
        case SlotFunction:
        case SlotGraph:
        case SlotClass:
          // Callable values: manually refcounted, weakly held through the
          // callable side of the registry.
          resultSlot = MakeWeakCallableHolder(arg.GetCallable(), static_cast<uint8_t>(arg.Type()));
          break;
        default:
          // Slots without GC-managed storage or without user-value
          // references (native functions, intrinsics, tensors, raw
          // pointers) stay rejected: they either cannot take part in a
          // reference cycle or have nothing for the registry to attach to.
          throw TypeError("weakref() target must be an object, string, bytes, coroutine, iterator or function value",
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrWeakContainer: WeakKeyDict/WeakValueDict/WeakDict/WeakSet - empty
// containers delegating storage to an inner plain dict/set (the Object's
// weakInner child) whose weak sides are WeakRef wrappers (see
// value_types.h WeakContainerData).
Slot VM::IntrWeakContainer(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  if (argsSize != 0) {
    throw TypeError("weak container constructors take no arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  WeakContainerMode mode = WeakContainer_WeakKey;
  const char *name = "weakkeydict";
  bool setShaped = false;
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_WeakKeyDict:
      mode = WeakContainer_WeakKey;
      name = "weakkeydict";
      break;
    case intrinsic::IntrinsicType_WeakValueDict:
      mode = WeakContainer_WeakValue;
      name = "weakvaluedict";
      break;
    case intrinsic::IntrinsicType_WeakDict:
      mode = WeakContainer_WeakBoth;
      name = "weakdict";
      break;
    case intrinsic::IntrinsicType_WeakSet:
      mode = WeakContainer_WeakSet;
      name = "weakset";
      setShaped = true;
      break;
    default:
      break;
  }
  // Inner plain container: the strong storage (wrappers + strong sides),
  // held in the container object's attrs - the fully traced and released
  // storage path. The payload carries only the interned attr id and the
  // wrapper identity map (raw borrows, see value_types.h).
  Object *inner = GcNew<Object>();
  inner->className = setShaped ? "set" : "dict";
  inner->classCodeIndex = 0;
  if (setShaped) {
    inner->SetSetData(GcNew<Set>());
  } else {
    inner->SetDictData(GcNew<Dict>());
  }
  Object *c = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(c));
  GcCollector::TempRootGuard cGuard(reinterpret_cast<GcHeader *>(c));
  c->className = name;
  c->classCodeIndex = 0;
  c->weakContainerData = new WeakContainerData();
  c->weakContainerData->mode = mode;
  c->weakContainerData->innerAttrId = InternName("__weakInner");
  Slot innerSlot = Slot::MakeObject(inner);
  {
    ContainerGuard containerGuard(*this);
    c->attrs.Insert(c->weakContainerData->innerAttrId, innerSlot);
    c->NoteAttrValue(innerSlot);
  }
  resultSlot = Slot::MakeObject(c);
  GcUnref(reinterpret_cast<GcHeader *>(c));
  return resultSlot;
}

// IntrConv: bool, int, float, str, fstr, bytes, list, set, dict, tensor, void.
Slot VM::IntrConv(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_bool: {
      if (argsSize != 1) {
        throw TypeError("bool() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Bool((arg.GetInt() != 0));
          break;
        case SlotFloat:
          resultSlot = Slot::Bool((arg.GetFloat() != 0.0));
          break;
        case SlotString:
          // Carried byte length, not strlen: embedded NULs are legal.
          resultSlot = Slot::Bool((arg.GetString() != nullptr && arg.GetString()->ByteLen() > 0));
          break;
        case SlotBytes:
          resultSlot = Slot::Bool((arg.GetBytes() && arg.GetBytes()->ByteLen() > 0));
          break;
        case SlotBool:
          resultSlot = Slot::Bool(arg.GetBool());
          break;
        case SlotVoid:
          resultSlot = Slot::Bool(false);
          break;
        case SlotObject: {
          // empty containers are falsy; non-empty are truthy. The truthiness
          // read depends on the length, so it fires the "#len" read event.
          ContainerGuard containerGuard(*this);
          Object *o = arg.GetObject();
          if (o == nullptr) {
            resultSlot = Slot::Bool(false);
          } else if (o->listData != nullptr) {
            resultSlot = Slot::Bool(o->listData->Len() > 0);
            NotifyContainerLen(o);
          } else if (o->dictData != nullptr) {
            resultSlot = Slot::Bool(!o->dictData->entries.Empty());
            NotifyContainerLen(o);
          } else if (o->setData != nullptr) {
            resultSlot = Slot::Bool(!o->setData->members.Empty());
            NotifyContainerLen(o);
          } else {
            resultSlot = Slot::Bool(true);
          }
          break;
        }
        default:
          resultSlot = Slot::Bool(true);
          break;
      }
      break;
    }
    case intrinsic::IntrinsicType_int: {
      if (argsSize != 1) {
        TypeError ex("int() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Int(arg.GetInt());
          break;
        case SlotFloat: {
          const double f = arg.GetFloat();
          // The C++ float->int64 cast is UB outside the int64 range (x86
          // cvttsd2si yields INT64_MIN garbage) - NaN fails both bounds and
          // is rejected too.
          if (!(f >= -9223372036854775808.0 && f < 9223372036854775808.0)) {
            OverflowError ex("cannot convert float to int: value out of int64 range: " + ToString(arg),
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          resultSlot = Slot::Int(static_cast<ssize_t>(f));
          break;
        }
        case SlotBool:
          resultSlot = Slot::Int(arg.GetBool() ? 1 : 0);
          break;
        case SlotString: {
          // Strict parse (aligned with Python/Go): the string
          // must be one integer literal (base-0 prefixes 0x/0b/0o, otherwise
          // decimal - a leading "0" no longer implies octal), with only
          // surrounding whitespace tolerated. Trailing garbage, unknown
          // prefix shapes and invalid digits raise ValueError instead of
          // silently truncating ("12abc" -> 12, "0o17" -> 0) or misvaluing
          // ("0755" -> 493).
          const char *ws = " \t\n\r\f\v";
          std::string raw(arg.GetString()->c_str(), arg.GetString()->ByteLen());
          const size_t begin = raw.find_first_not_of(ws);
          if (begin == std::string::npos) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const size_t end = raw.find_last_not_of(ws);
          std::string body = raw.substr(begin, end - begin + 1);

          size_t pos = 0;
          bool negative = false;
          if (body[pos] == '+' || body[pos] == '-') {
            negative = body[pos] == '-';
            ++pos;
          }
          std::string digits = body.substr(pos);
          int base = 10;
          if (digits.size() >= 2 && digits[0] == '0') {
            const char p = static_cast<char>(tolower(static_cast<unsigned char>(digits[1])));
            if (p == 'x') {
              base = 16;
            } else if (p == 'b') {
              base = 2;
            } else if (p == 'o') {
              base = 8;
            }
            if (base != 10) {
              digits = digits.substr(2);
            }
          }
          if (digits.empty()) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          for (const char c : digits) {
            int v = isdigit(static_cast<unsigned char>(c)) ? c - '0' : -1;
            if (base == 16) {
              v = isxdigit(static_cast<unsigned char>(c))
                    ? (isdigit(static_cast<unsigned char>(c)) ? c - '0'
                                                              : tolower(static_cast<unsigned char>(c)) - 'a' + 10)
                    : -1;
            } else if (v >= base) {
              v = -1;
            }
            if (v < 0 || v >= base) {
              ValueError ex("cannot convert string to int: invalid digit in '" + raw + "'", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
          }
          try {
            // Runtime int() is a strict conversion, not a source-literal
            // parse: ParseInt64Literal's uint64 fallback would wrap values
            // in (INT64_MAX, 2^64] (INT64_MAX+1 became INT64_MIN with
            // rc=0), splitting overflow handling in two depending on
            // digit count. stoll's out_of_range is caught below and raised
            // as ValueError uniformly for every base -- strtol ERANGE
            // semantics.
            resultSlot = Slot::Int(std::stoll((negative ? "-" : "") + digits, nullptr, base));
          } catch (...) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          break;
        }
        default:
          throw ValueError(std::string("int() cannot convert type ") + GetSlotTypeStr(arg), GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_float: {
      if (argsSize != 1) {
        TypeError ex("float() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Float(static_cast<double>(arg.GetInt()));
          break;
        case SlotFloat:
          resultSlot = Slot::Float(arg.GetFloat());
          break;
        case SlotBool:
          resultSlot = Slot::Float(arg.GetBool() ? 1.0 : 0.0);
          break;
        case SlotString: {
          // Strict parse (mirroring the int() contract): one
          // floating literal with only surrounding whitespace tolerated.
          // Trailing garbage ("1.5x"), bare signs and empty strings raise
          // ValueError instead of silently truncating at the prefix.
          const char *fws = " \t\n\r\f\v";
          std::string raw(arg.GetString()->c_str(), arg.GetString()->ByteLen());
          const size_t fbegin = raw.find_first_not_of(fws);
          if (fbegin == std::string::npos) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const size_t fend = raw.find_last_not_of(fws);
          std::string fbody = raw.substr(fbegin, fend - fbegin + 1);

          // stod consumes the sign itself; the skip only shapes the
          // special-token (inf/nan) and digit validation windows.
          size_t fpos = 0;
          if (fbody[fpos] == '+' || fbody[fpos] == '-') {
            ++fpos;
          }
          std::string lower;
          for (char c : fbody.substr(fpos)) {
            lower += static_cast<char>(tolower(static_cast<unsigned char>(c)));
          }
          bool special = lower == "inf" || lower == "infinity" || lower == "nan";
          bool valid = special;
          if (!valid) {
            size_t i = fpos;
            bool sawDigits = false;
            while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
              ++i;
              sawDigits = true;
            }
            if (i < fbody.size() && fbody[i] == '.') {
              ++i;
              while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
                ++i;
                sawDigits = true;
              }
            }
            valid = sawDigits;
            if (valid && i < fbody.size() && (fbody[i] == 'e' || fbody[i] == 'E')) {
              ++i;
              if (i < fbody.size() && (fbody[i] == '+' || fbody[i] == '-')) {
                ++i;
              }
              bool expDigits = false;
              while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
                ++i;
                expDigits = true;
              }
              valid = expDigits;
            }
            valid = valid && i == fbody.size();
          }
          if (!valid) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          try {
            resultSlot = Slot::Float(std::stod(fbody));
          } catch (const std::out_of_range &) {
            // stod raises out_of_range for BOTH ERANGE directions, and on
            // some libc's also for in-range subnormals. Re-parse with
            // strtod and consult errno: an underflow ("1e-400", value 0.0)
            // or a subnormal ("1e-323") is representable and returns as-is
            // (strtod/Python/Go semantics; source literals underflow the
            // same way), while a true overflow ("1e309") parses to
            // HUGE_VAL with ERANGE and stays a ValueError, aligned with
            // the source-literal rule (rejects out-of-range
            // magnitudes).
            errno = 0;
            const double parsed = std::strtod(fbody.c_str(), nullptr);
            if (errno == ERANGE && (parsed == HUGE_VAL || parsed == -HUGE_VAL)) {
              ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            resultSlot = Slot::Float(parsed);
          } catch (...) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          break;
        }
        default: {
          TypeError ex(std::string("float() cannot convert type ") + GetSlotTypeStr(arg), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      }
      break;
    }
    case intrinsic::IntrinsicType_str: {
      if (argsSize != 1) {
        TypeError ex("str() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotInt) {
        // int renders as std::to_string in ToString too - keep this fast path
        // to avoid the stringstream ToString() builds on every call.
        resultSlot = Slot::String(stringPool_.StoreUnique(std::to_string(arg.GetInt())));
      } else if (arg.Type() == SlotBytes) {
        // str(b) == b.decode(): UTF-8 decode with replacement for invalid bytes.
        GcBytes *gb = arg.GetBytes();
        std::string_view raw(gb != nullptr ? gb->data.data() : "", gb != nullptr ? gb->data.size() : 0);
        GcStrData decoded;
        DecodeUtf8Bytes(raw, decoded, /*strict=*/false);
        resultSlot = Slot::String(stringPool_.StoreUnique(std::move(decoded)));
      } else {
        // str(x) renders via the built-in ToString - the same
        // formatter as print/fstr/interpolation. The old float branch used
        // std::to_string (fixed 6 decimals), so str(4.0) was "4.000000" while
        // print/fstr said "4" and str(1e20) exploded to a 26-char fixed string.
        // The string result depends on the container's whole content: a
        // tracked top-level container fires per-element read events here.
        // (Nested rendering goes through a non-member formatter, so only the
        // top level notifies - the container observation rules document the difference to repr,
        // which notifies every tracked container it renders.)
        if (arg.Type() == SlotObject) {
          NotifyContainerContentRead(static_cast<Object *>(arg.GetPtr()));
        }
        std::string strVal = ToString(arg);
        resultSlot = Slot::String(MakeDataString(std::move(strVal)));
      }
      break;
    }
    case intrinsic::IntrinsicType_fstr: {
      // f-string intrinsic: concatenate all args into result string.
      // Use direct AppendSlotStr to avoid the stringstream that ToString()
      // constructs internally on every arg.
      std::string result;
      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        size_t reserveLen = 0;
        for (size_t i = 0; i < argsSize; ++i) {
          reserveLen += GetSlotStrLen(CurrentStack()[argStartIndex + i]);
        }
        result.reserve(reserveLen);
        for (size_t i = 0; i < argsSize; ++i) {
          AppendSlotStr(CurrentStack()[argStartIndex + i], result);
        }
      }
      resultSlot = Slot::String(MakeDataString(std::move(result)));
      break;
    }
    case intrinsic::IntrinsicType_bytes: {
      if (argsSize != 1) {
        throw TypeError("bytes() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotBytes) {
        // bytes(b) returns the same object.
        resultSlot = arg;
      } else if (arg.Type() == SlotString) {
        // bytes(s): UTF-8 encode the string into raw bytes.
        GcString *gs = arg.GetString();
        auto *gb = GcNew<GcBytes>(gs != nullptr ? gs->data : GcStrData());
        resultSlot = Slot::Bytes(gb);
      } else {
        throw ValueError("bytes() cannot convert type " + std::string(GetSlotTypeStr(arg)), GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_list: {
      // The listObj below is a C++ local (not yet on the operand stack)
      // between GcNew<Object> and GcNew<List>; a mark-clear-then-sweep cycle
      // (GcMarkRoots clears marks) would free the unrooted listObj during the
      // List allocation and reuse its slot - a silent UAF. Instead of a
      // GcGuard (which defers GC for the whole intrinsic, starving the sweep
      // of chances to reclaim orphaned containers in list-heavy loops), root
      // listObj as a temporary root the moment it exists so GC may run freely.
      Object *listObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(listObj));
      GcCollector::TempRootGuard listGuard(reinterpret_cast<GcHeader *>(listObj));
      listObj->className = "list";
      listObj->classCodeIndex = 0;
      List *listData = GcNew<List>();
      listObj->SetListData(listData);

      LOG_D << "Creating list, stack size: " << CurrentStack().Size() << ", argsSize: " << argsSize;
      if (argsSize == 1) {
        // list(iterable): single iterator argument is expanded by consuming it
        // (Python semantics). This powers list(reversed(lst)),
        // list(map(f, xs)), list(filter(p, xs)), etc.
        const auto &arg = CurrentStack()[CurrentStack().Size() - 1];
        if (arg.Type() == SlotIterator) {
          listData->intMode = false;
          Iterator *it = arg.GetIterator();
          while (true) {
            // Advance the iterator directly. StopIteration on exhaustion
            // terminates the loop; other exceptions propagate.
            try {
              Slot value;
              LangSlot producedHandout;
              AdvanceIterator(it, value, &producedHandout);
              GcCollector::TempRootGuard valueGuard(HandoutHeaderOf(producedHandout));
              listData->elements.emplace_back(std::move(value));
              ConsumeIteratorProducedRef(producedHandout);
            } catch (Exception &ex) {
              if (ex.className() == "StopIteration") {
                break;
              }
              throw;
            }
          }
        }
      }
      if (listData->intMode) {
        // Not an iterator-expansion path: build the list from the args.
        // A single container argument becomes the result's element 0: the
        // wrapper read touches the container (identity), so a tracked
        // container fires one read event keyed 0 (the container observation rules).
        if (argsSize == 1) {
          const auto &wrapArg = CurrentStack()[CurrentStack().Size() - 1];
          if (wrapArg.Type() == SlotObject) {
            Object *wrapObj = static_cast<Object *>(wrapArg.GetPtr());
            if (wrapObj->listData != nullptr || wrapObj->dictData != nullptr || wrapObj->setData != nullptr) {
              NotifyContainerRead(wrapObj, Slot::Int(0));
            }
          }
        }
        if (argsSize > 0) {
          auto argStartIndex = CurrentStack().Size() - argsSize;
          bool allInt = true;
          for (size_t i = 0; i < argsSize; ++i) {
            if (!CurrentStack()[argStartIndex + i].IsInt()) {
              allInt = false;
              break;
            }
          }
          if (allInt) {
            listData->intElements.reserve(argsSize);
            for (size_t i = 0; i < argsSize; ++i) {
              listData->intElements.push_back(CurrentStack()[argStartIndex + i].GetInt());
            }
          } else {
            listData->intMode = false;
            listData->elements.reserve(argsSize);
            for (size_t i = 0; i < argsSize; ++i) {
              listData->elements.emplace_back(CurrentStack()[argStartIndex + i]);
            }
          }
        }
      }

      resultSlot = Slot::MakeObject(listObj);
      GcUnref(reinterpret_cast<GcHeader *>(listObj));
      LOG_D << "Created list object with " << listData->Len() << " elements";
      break;
    }
    case intrinsic::IntrinsicType_set: {
      // See IntrinsicType_list: root setObj immediately instead of deferring GC.
      Object *setObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(setObj));
      GcCollector::TempRootGuard setGuard(reinterpret_cast<GcHeader *>(setObj));
      setObj->className = "set";
      setObj->classCodeIndex = 0;
      Set *setData = GcNew<Set>();
      setObj->SetSetData(setData);

      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        for (size_t i = 0; i < argsSize; ++i) {
          const auto &elemSlot = CurrentStack()[argStartIndex + i];

          if (!IsLegalContainerKey(elemSlot)) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(elemSlot)),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          setData->members.Insert(elemSlot);
        }
      }

      resultSlot = Slot::MakeObject(setObj);
      GcUnref(reinterpret_cast<GcHeader *>(setObj));
      LOG_D << "Created set object with " << setData->members.Size() << " unique elements";
      break;
    }
    case intrinsic::IntrinsicType_dict: {
      // See IntrinsicType_list: root dictObj immediately instead of deferring GC.
      Object *dictObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(dictObj));
      GcCollector::TempRootGuard dictGuard(reinterpret_cast<GcHeader *>(dictObj));
      dictObj->className = "dict";
      dictObj->classCodeIndex = 0;
      Dict *dictData = GcNew<Dict>();
      dictObj->SetDictData(dictData);

      if (argsSize % 2 != 0) {
        throw TypeError("dict() requires even number of arguments (key-value pairs)", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }

      size_t numEntries = argsSize / 2;
      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        for (size_t i = 0; i < numEntries; ++i) {
          const auto &keySlot = CurrentStack()[argStartIndex + 2 * i];
          const auto &valSlot = CurrentStack()[argStartIndex + 2 * i + 1];

          if (!IsLegalContainerKey(keySlot)) {
            throw TypeError(
              "dict key must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(keySlot)),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          dictData->entries.Insert(keySlot, valSlot);
        }
      }

      resultSlot = Slot::MakeObject(dictObj);
      GcUnref(reinterpret_cast<GcHeader *>(dictObj));
      LOG_D << "Created dict object with " << numEntries << " entries";
      break;
    }
    case intrinsic::IntrinsicType_tensor: {
#ifdef SKIP_RUN_TENSOR
      throw RuntimeError("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
#else
      auto tensor = graphExecutor().AddTensor();
      resultSlot = Slot::Tensor(tensor);
#endif
      break;
    }
    case intrinsic::IntrinsicType_void: {
      resultSlot = Slot::Void();
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrPrint: print, assert, println, eprint, repr.
Slot VM::IntrPrint(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_print: {
      // print(...any) - variadic args, space-separated, no newline. Routed
      // through the cooperative stdout writer so a full output buffer can
      // never freeze the VM thread (same reasoning as InstStdCout). The
      // argument slots stay on the stack across a park; the dispatcher pops
      // them when the re-executed instruction completes.
      // Serialize with the cooperative writer's ownership: park when another
      // coroutine owns the in-flight stdout write, then re-execute (same
      // gate and park semantics as InstStdCout).
      if (StdoutOwnershipWait()) {
        break;
      }
      const size_t stackSize = CurrentStack().Size();
      StdoutWriteState *st = TakeStdoutResumeState();
      if (st == nullptr) {
        st = new StdoutWriteState();
        StdoutStateAuditAlloc(st, "print");
        for (size_t i = 0; i < argsSize; ++i) {
          if (i > 0) {
            st->data += ' ';
          }
          st->data += ToString(CurrentStack()[stackSize - argsSize + i]);
        }
      }
      if (WriteStdoutCooperative(st)) {
        StdoutStateAuditFree(st, "print-complete");
        delete st;
      }
      break;
    }
    case intrinsic::IntrinsicType_assert: {
      // assert(cond) or assert(cond, message)
      // accepts any truthy value (not just SlotBool); failure
      // throws AssertionError (Error subclass), not RuntimeError.
      if (argsSize < 1) {
        // Zero arguments would index past the argument area (the popped
        // stack slot) and read garbage as the condition - reject like the
        // other fixed-arity builtins.
        throw TypeError("assert() requires a condition", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      const size_t stackSize = CurrentStack().Size();
      const auto &condSlot = CurrentStack()[stackSize - argsSize];
      // Truthiness matches InstJumpTrue semantics (vm.cc:8027): bool/int/
      // float/string/bytes/void/ptr have direct truthiness; other types
      // (objects, arrays, exceptions) are considered true.
      bool isTrue = false;
      switch (condSlot.Type()) {
        case SlotBool:
          isTrue = condSlot.GetBool();
          break;
        case SlotInt:
          isTrue = (condSlot.GetInt() != 0);
          break;
        case SlotFloat:
          isTrue = (condSlot.GetFloat() != 0.0);
          break;
        case SlotString: {
          const auto *gs = condSlot.GetString();
          isTrue = (gs != nullptr && gs->ByteLen() > 0);
          break;
        }
        case SlotBytes: {
          const auto *bb = condSlot.GetBytes();
          isTrue = (bb != nullptr && bb->ByteLen() > 0);
          break;
        }
        case SlotVoid:
          isTrue = false;
          break;
        case SlotPtr:
          isTrue = (condSlot.GetPtr() != nullptr);
          break;
        default:
          isTrue = true;
          break;
      }
      if (!isTrue) {
        std::string msg = "assertion failed, got " + ToString(condSlot);
        if (argsSize >= 2) {
          const auto &msgSlot = CurrentStack()[stackSize - argsSize + 1];
          if (msgSlot.Type() == SlotString) {
            msg = msgSlot.GetString()->data;
          }
        }
        AssertionError ex(msg, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        ex.setFilename(GetCurrentFileName());
        throw ex;
      }
      break;
    }
    case intrinsic::IntrinsicType_println: {
      // println(...any) - variadic args, space-separated, with trailing
      // newline. Routed through the cooperative stdout writer like print:
      // a raw std::cout flush here would bypass the write-ownership
      // serialization and interleave with another coroutine's parked
      // mid-string stdout write.
      if (StdoutOwnershipWait()) {
        break;
      }
      const size_t stackSize = CurrentStack().Size();
      StdoutWriteState *st = TakeStdoutResumeState();
      if (st == nullptr) {
        st = new StdoutWriteState();
        StdoutStateAuditAlloc(st, "println");
        for (size_t i = 0; i < argsSize; ++i) {
          if (i > 0) {
            st->data += ' ';
          }
          st->data += ToString(CurrentStack()[stackSize - argsSize + i]);
        }
        st->data += '\n';
      }
      if (WriteStdoutCooperative(st)) {
        StdoutStateAuditFree(st, "println-complete");
        delete st;
      }
      break;
    }
    case intrinsic::IntrinsicType_eprint: {
      // eprint(...any) - variadic args, space-separated, to stderr, no newline.
      const size_t stackSize = CurrentStack().Size();
      for (size_t i = 0; i < argsSize; ++i) {
        if (i > 0) {
          std::cerr << ' ';
        }
        std::cerr << ToString(CurrentStack()[stackSize - argsSize + i]);
      }
      std::cerr << std::flush;
      break;
    }
    case intrinsic::IntrinsicType_repr: {
      if (argsSize != 1) {
        TypeError ex("repr() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::String(MakeDataString(ReprValue(CurrentStack()[CurrentStack().Size() - 1])));
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

Slot VM::IntrReload(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  (void)posCount;
  (void)kwPairCount;
  (void)intrinsicSlot;
  if (argsSize != 1) {
    TypeError ex("reload(name) takes exactly one module-name argument", GetCurrentFileName(), GetCurrentLineno(),
                 GetCurrentColStart(), GetCurrentColLen());
    throw ex;
  }
  const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize];
  if (nameSlot.Type() != SlotString) {
    TypeError ex("reload(name) requires a module-name string", GetCurrentFileName(), GetCurrentLineno(),
                 GetCurrentColStart(), GetCurrentColLen());
    throw ex;
  }
  std::string name(nameSlot.GetString()->c_str());
  // The argument may be a canonical module name or a .al source file path;
  // ReloadModule resolves the two forms (a name first, then a canonicalized
  // path against the loaded modules' recorded sources) under the import
  // lock. This spares downstream callers the module-name encoding rules (the
  // ".." segment encoding) when they hold the file path, e.g. the path a
  // file-change watch reports.
  // The reload's module frame returns the namespace to the caller as the
  // call's ONE result slot (same shape as an import instruction). Consume the
  // intrinsic call's operands here - arguments, then the intrinsic self - and
  // mark the stack pre-cleared so the shared epilogue neither erases nor
  // pushes. Popping before the frame is pushed also leaves the caller's
  // operand stack balanced if ReloadModule throws: the call had consumed its
  // operands and produced no result.
  const size_t argStartIndex = CurrentStack().Size() - argsSize;
  CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  CurrentStack().PopBack();
  E().intrinsicStackPreCleared_ = true;
  ReloadModule(name);
  return Slot::Void();
}

// traceback(e): render the caught exception's ALang call chain in the
// uncaught-report format. An exception value renders the chain captured when
// it first reached a handler search; a raw thrown value (throw "str" / 42 /
// container) renders the chain recorded for its exception, matched by
// identity. An empty string means no chain applies (nothing captured, or the
// value was not the exception being handled).
Slot VM::IntrTraceback(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  (void)posCount;
  (void)kwPairCount;
  (void)intrinsicSlot;
  if (argsSize != 1) {
    TypeError ex("traceback(e) takes exactly one caught-exception argument", GetCurrentFileName(), GetCurrentLineno(),
                 GetCurrentColStart(), GetCurrentColLen());
    throw ex;
  }
  const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
  if (arg.Type() == SlotVoid || arg.Type() == SlotInvalid) {
    TypeError ex("traceback(e) requires the caught exception value", GetCurrentFileName(), GetCurrentLineno(),
                 GetCurrentColStart(), GetCurrentColLen());
    throw ex;
  }
  std::string rendered;
  if (arg.Type() == SlotException) {
    auto *info = arg.GetException();
    if (info != nullptr) {
      rendered = RenderAlangStackFrames(info->stack);
    }
  } else {
    // A raw thrown value: the chain is recorded on the catching coroutine,
    // matched by value identity, and survives the coroutine's migration
    // between executors.
    HeapFrame *owner = E().currentCoro_;
    if (owner != nullptr && owner->rawExceptionStackValid && RawExceptionValueMatches(owner->rawExceptionValue, arg)) {
      rendered = RenderAlangStackFrames(owner->rawExceptionStack);
    }
  }
  return Slot::InternedString(stringPool_.Intern(rendered));
}

// IntrRead: readLine, input, feedInput, setRawMode, readRaw, open.
Slot VM::IntrRead(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_readLine: {
      // Flush stdout before reading input to ensure prompt is visible
      std::cout << std::flush;

      // SPEC form: readLine([prompt]) takes an optional string prompt,
      // printed before reading. The old signature accepted a single int
      // (a maxDisplayWidth that was parsed and then completely ignored).
      std::string prompt;
      if (argsSize >= 1) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
        if (arg.Type() != SlotString) {
          throw TypeError("readLine() prompt must be a string", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        prompt = arg.GetString()->c_str();
      }
      if (argsSize > 1) {
        throw TypeError("readLine() takes 0 or 1 arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (!prompt.empty()) {
        // Same cooperative-writer discipline as input()'s prompt: a direct
        // stdout write could interleave with another coroutine's in-flight
        // write. Both parks rewind the pc; readLinePromptDone suppresses a
        // second emission on the re-dispatch.
        if (E().currentCoro_ != nullptr && eventLoop_ != nullptr) {
          if (StdoutOwnershipWait()) {
            break;
          }
          if (!E().currentCoro_->readLinePromptDone) {
            StdoutWriteState *st = TakeStdoutResumeState();
            if (st == nullptr) {
              st = new StdoutWriteState();
              StdoutStateAuditAlloc(st, "readline-prompt");
              st->data = prompt;
            }
            if (!WriteStdoutCooperative(st)) {
              break;  // parked on a full buffer; resume continues the prompt
            }
            StdoutStateAuditFree(st, "readline-prompt-complete");
            delete st;
            E().currentCoro_->readLinePromptDone = true;
          }
        } else {
          std::cout << prompt << std::flush;
        }
      }

      // Check input queue first (for testing via feedInput). ConsumeInputQueueLine
      // accumulates single-character console keystrokes into one line until a
      // CR/LF appears; multi-character entries (feedInput, pipe chunks) are
      // complete lines. It returns kBlock when no complete line is available -
      // then the coroutine blocks below (a terminator-less keystroke fragment
      // is restored to the queue and resumed after more input).
      std::string line;
      QueueLineResult qResult = ConsumeInputQueueLine(line);
      if (E().currentCoro_ != nullptr) {
        E().currentCoro_->readLinePromptDone = false;
      }
      if (qResult == QueueLineResult::kEof) {
        // EOF contract (unified across all read paths): readLine returns
        // void -- the same sentinel readRaw maps to void. The historical
        // "" result here (pinned by the pre-reform test_feedInput) was the
        // queue-path/getline-path disagreement this unification removes.
        resultSlot = Slot::Void();
        break;
      }
      if (qResult == QueueLineResult::kLine) {
        if (E().currentCoro_ != nullptr) {
          E().currentCoro_->readLinePromptDone = false;
        }
        // Mainstream contract: strip the line terminator.
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
          line.pop_back();
        }
        resultSlot = Slot::String(MakeDataString(std::move(line)));
        break;
      }
      // kBlock: no complete line available.
      if (E().currentCoro_ != nullptr) {
#if !defined(_WIN32)
        // Sync-safe stdin (regular file / non-tty char device, e.g. the
        // per-test `< file` redirects or `< /dev/null`) is read
        // synchronously BEFORE any event registration -- event-driven
        // waiting never delivers EOF for these on macOS (kqueue accepts
        // the registration but the EOF/state edge after the buffered data
        // is consumed never arrives; see StdinReadsSync). Synchronous
        // line read with the mainstream strip-terminator contract: the
        // '\n'/'\r' terminator is stripped, a terminator-less last fragment
        // is returned bare, and EOF with no bytes maps to void.
        if (StdinReadsSync()) {
          // Strip-terminator contract on the redirected-file path: the
          // line loses its terminator, a terminator-less last fragment is
          // returned bare, and EOF with no bytes maps to void (empty result
          // here). Queued feedInput bytes are consumed first (FIFO) and the
          // stream-sourced bytes are BOM-stripped -- see the helper.
          E().currentCoro_->readLinePromptDone = false;
          std::string fline = SyncReadLineKeepTerminator();
          if (fline.empty()) {
            resultSlot = Slot::Void();
          } else {
            // Mainstream contract: strip the line terminator.
            while (!fline.empty() && (fline.back() == '\n' || fline.back() == '\r')) {
              fline.pop_back();
            }
            resultSlot = Slot::String(MakeDataString(std::move(fline)));
          }
          break;
        }
#endif
        // Register the stdin watcher for real stdin events (tty / pipe /
        // socket; regular files were handled above). Posted to the main
        // loop: parks run on worker threads in the parallel runtime.
        EnsureStdinWatcher();
        // Arm the teardown flush BEFORE the coro becomes CAS-wakeable: a
        // waker that wins the WAITING->READY transition below reads
        // parkTeardown==true and defers to the slice-end flush instead of
        // enqueueing a frame whose stack is still live in this exec.
        E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
        QueueLineResult reResult;
        std::string reLine;
        {
          // Decide, mark WAITING, and register in ONE stdinMutex_ critical
          // section: a push landing between the kBlock above and the
          // registration would otherwise queue bytes while the pusher's
          // waiter take (which ran in between) found nobody to wake - the
          // reader parks forever with data already queued. Marking WAITING
          // inside the lock before push_back also closes the registration-
          // to-park window: a pusher that takes the waiter right after the
          // unlock sees WAITING and its CAS wake succeeds, so no wake can
          // be rejected against a still-READY registration.
          std::lock_guard<std::mutex> stdinLock(stdinMutex_);
          reResult = ConsumeInputQueueLineLocked(reLine);
          if (reResult == QueueLineResult::kBlock) {
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
          }
        }
        if (reResult == QueueLineResult::kLine) {
          E().currentCoro_->readLinePromptDone = false;
          // Mainstream contract: strip the line terminator.
          while (!reLine.empty() && (reLine.back() == '\n' || reLine.back() == '\r')) {
            reLine.pop_back();
          }
          resultSlot = Slot::String(MakeDataString(std::move(reLine)));
          break;
        }
        if (reResult == QueueLineResult::kEof) {
          E().currentCoro_->readLinePromptDone = false;
          resultSlot = Slot::Void();
          break;
        }
        E().currentCoro_->retryPc = E().frame_->pc - 1;
        E().coroYieldRequested_ = true;
        resultSlot = Slot::Void();
        break;
      }
      // Non-coroutine fallback. VM::Run wraps entry code in mainCoro
      // (RunCoroUntilDone), so script execution always dispatches intrinsics
      // with E().currentCoro_ != nullptr -- this branch exists for EMBEDDERS
      // that drive the VM without that coroutine wrapper. Do NOT delete it
      // as "unreachable": the historic getline/isatty branches were removed
      // exactly that way once, and readLine then silently returned void
      // here -- indistinguishable from EOF and undebuggable. The fallback
      // must block on a real synchronous read with the SAME contract as the
      // coroutine path (the helper keeps the terminator and the caller
      // strips it, void at EOF), working for every stdin kind
      // (console / pipe / regular file) on every platform -- SyncReadByte
      // provides the platform split.
      if (E().currentCoro_ != nullptr) {
        E().currentCoro_->readLinePromptDone = false;
      }
      std::string fline = SyncReadLineKeepTerminator();
      if (fline.empty()) {
        resultSlot = Slot::Void();
      } else {
        // Mainstream contract: strip the line terminator.
        while (!fline.empty() && (fline.back() == '\n' || fline.back() == '\r')) {
          fline.pop_back();
        }
        resultSlot = Slot::String(MakeDataString(std::move(fline)));
      }
      break;
    }
    case intrinsic::IntrinsicType_input: {
      // input(prompt=void) -> str|void: reads a line and returns it as a
      // string (mainstream contract: Python 3 / JS / Java / C# / Go / Rust).
      // EOF returns void. Optional prompt must be a string; it is printed to
      // stdout before reading.
      if (argsSize > 1) {
        TypeError ex("input() takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      if (argsSize == 1) {
        const auto &promptSlot = CurrentStack()[CurrentStack().Size() - argsSize];
        if (promptSlot.Type() != SlotString) {
          TypeError ex("input() prompt must be a string", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        // Coroutine context: serialize the prompt with the cooperative
        // stdout writer (another coroutine may own an in-flight write,
        // possibly parked mid-string - a direct std::cout write here would
        // interleave and corrupt the remainder). The writer can also park
        // on a full buffer; both parks rewind the pc and the instruction
        // re-dispatches on wake, so inputPromptDone suppresses a second
        // prompt emission.
        if (E().currentCoro_ != nullptr && eventLoop_ != nullptr) {
          if (StdoutOwnershipWait()) {
            break;
          }
          if (!E().currentCoro_->inputPromptDone) {
            StdoutWriteState *st = TakeStdoutResumeState();
            if (st == nullptr) {
              st = new StdoutWriteState();
              StdoutStateAuditAlloc(st, "prompt");
              st->data = promptSlot.GetString()->c_str();
            }
            if (!WriteStdoutCooperative(st)) {
              break;  // parked on a full buffer; resume continues the prompt
            }
            StdoutStateAuditFree(st, "prompt-complete");
            delete st;
            E().currentCoro_->inputPromptDone = true;
          }
        } else {
          std::cout << promptSlot.GetString()->c_str() << std::flush;
        }
      }
      // Newline-stripped input line to string (mainstream contract: no type
      // inference -- input() always yields str; use int()/float() to parse).
      auto lineToString = [this](const std::string &line, Slot &out) -> bool {
        // Empty line is a string value (""), NOT the EOF sentinel: the old
        // void return made a read-until-void loop stop on the first empty
        // line, indistinguishable from stream end.
        out = Slot::String(MakeDataString(std::string(line)));
        return true;
      };
      // Coroutine context: no data available - CoroBlock regardless of epoll support
      bool stdinEmpty = false;
      bool inputClosed = false;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        inputClosed = inputClosed_;
        stdinEmpty = inputQueue_.empty();
      }
      if (stdinEmpty && E().currentCoro_ != nullptr) {
        if (inputClosed) {
          // Stream closed (feedInput(void) / real stdin EOF): untyped
          // input() returns void at EOF -- the primitive-family sentinel
          // (readRaw/readLine/input).
          E().currentCoro_->inputPromptDone = false;
          resultSlot = Slot::Void();
          break;
        }
#if !defined(_WIN32)
        // Sync-safe stdin: read synchronously (see StdinReadsSync --
        // the event path never delivers EOF for vnodes / EOF-less char
        // devices on macOS).
        if (StdinReadsSync()) {
          std::string str = ReadInputLine();
          // Zero bytes = EOF (void). A real empty line still carries its
          // newline here, so the raw length separates the two cases; the
          // stripping below must not run first or both collapse to "" and
          // read-until-void loops spin forever on a closed stream.
          if (str.empty()) {
            E().currentCoro_->inputPromptDone = false;
            resultSlot = Slot::Void();
            break;
          }
          // Strip trailing newline(s) - input() returns the line content
          // without the line terminator.
          while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
            str.pop_back();
          }
          lineToString(str, resultSlot);
          E().currentCoro_->inputPromptDone = false;
          break;
        }
#endif
        // Register the stdin watcher for real stdin events (tty / pipe /
        // socket; regular files were handled above). Posted to the main
        // loop: parks run on worker threads in the parallel runtime.
        EnsureStdinWatcher();
        // Arm the teardown flush before the coro becomes CAS-wakeable (see
        // the readLine park above for the ordering contract).
        E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
        bool park = false;
        {
          // Register while still holding the lock that observed the empty
          // queue: a push landing between that check and the registration
          // must either be seen here (no park) or find this registration
          // when the pusher drains the waiters - anything else loses the
          // wakeup and parks the reader with data already queued. The
          // WAITING mark happens INSIDE the lock before push_back so a
          // pusher taking the waiter right after the unlock sees WAITING
          // and its CAS wake succeeds.
          std::lock_guard<std::mutex> stdinLock(stdinMutex_);
          if (inputQueue_.empty() && !inputClosed_) {
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
            park = true;
          }
        }
        if (park) {
          E().currentCoro_->retryPc = E().frame_->pc - 1;
          E().coroYieldRequested_ = true;
          resultSlot = Slot::Void();
          break;
        }
        // Data arrived between the empty check and the registration - fall
        // through to the queue consume below.
      }
      std::string str = ReadInputLine();
      // Zero bytes = EOF (void): the empty-line "" value is a real data line
      // and still carries its newline here, so the raw length separates the
      // two cases (same contract as the stdinReadsSync path above).
      if (str.empty()) {
        if (E().currentCoro_ != nullptr) {
          E().currentCoro_->inputPromptDone = false;
        }
        resultSlot = Slot::Void();
        break;
      }
      // Strip trailing newline(s) - input() returns the line content
      // without the line terminator.
      while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
        str.pop_back();
      }
      lineToString(str, resultSlot);
      if (E().currentCoro_ != nullptr) {
        E().currentCoro_->inputPromptDone = false;
      }
      break;
    }
    case intrinsic::IntrinsicType_feedInput: {
      if (argsSize != 1) {
        throw TypeError("feedInput() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      std::vector<HeapFrame *> blocked;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        if (arg.IsVoid()) {
          // feedInput(void) CLOSES the input stream: EOF for every reader
          // (readRaw/readLine/input -- all map it to void) and EOFError for
          // typed >:x slot reads. The pushed empty entry is an internal wake
          // token only -- "" is ordinary (reader-invisible) data, never EOF.
          inputClosed_ = true;
          inputQueue_.push_back(InputChunk());
        } else {
          inputQueue_.push_back(InputChunk{ToString(arg), InputChunkKind::Record});
        }
        blocked.swap(stdinBlockedCoros_);
      }
      // Wake all coroutines blocked on stdin read (outside the lock: the wake
      // re-enqueues them into the scheduler).
      for (auto *hf : blocked) {
        CoroUnblock(hf, nullptr);
      }
      if (eventLoop_ != nullptr) {
        lang::StopEventLoop(eventLoop_);
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_setRawMode: {
      if (argsSize != 1) {
        throw TypeError("setRawMode() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotBool) {
        throw TypeError("setRawMode() requires bool argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (arg.GetBool()) {
        EnableRaw();
      } else {
        DisableRaw();
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_readRaw: {
      if (argsSize != 1) {
        throw TypeError("readRaw() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotInt) {
        throw TypeError("readRaw() requires int argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int n = std::max(1, static_cast<int>(arg.GetInt()));
      std::string buf;
      buf.reserve(n);
      // Check input queue first (for testing via feedInput). readRaw(n>1) may
      // span multiple queue entries (per-keystroke console records), so keep
      // consuming entries until n bytes are collected; an empty entry (EOF
      // sentinel) stops the read and stays queued for the next read.
      // DrainInputQueueBytes is stdinMutex_-guarded (parallel runtime: reader
      // coros and feedInput live on different threads).
      bool eofReached = false;
      {
        auto drained = DrainInputQueueBytes(static_cast<size_t>(n));
        buf = std::move(drained.first);
        eofReached = drained.second;
      }
      if (static_cast<size_t>(buf.size()) < static_cast<size_t>(n)) {
        if (eofReached) {
          // EOF sentinel reached with a partial buffer: the buffer is final.
          // Leave the sentinel queued so a subsequent read still sees EOF.
          if (buf.empty()) {
            resultSlot = Slot::Void();
          } else {
            resultSlot = Slot::String(MakeDataString(std::move(buf)));
          }
          break;
        }
        // Coroutine context: no data available - CoroBlock regardless of epoll support
        if (E().currentCoro_ != nullptr) {
#if !defined(_WIN32)
          // Sync-safe stdin (per-test `< file` redirects, `< /dev/null`)
          // is read synchronously on every POSIX platform, BEFORE any event
          // registration. A regular file carries all its data and its EOF at
          // the current offset; event-driven waiting is meaningless for it
          // and actively broken on macOS: kqueue ACCEPTS the vnode
          // registration and delivers the initial "readable" edge, but the
          // EOF/state change after the buffered data is consumed never
          // arrives -- the coroutine parked in RunEventLoop's kevent()
          // forever (stepped probe: 4 data reads OK, the EOF read hung;
          // sample stack: kevent blocked). Non-tty char devices
          // (`< /dev/null`) never deliver an EOF edge at all. Linux reaches
          // the same sync path because epoll rejects regular files outright
          // (and EOF-less char devices park there too). Windows keeps its
          // event path: WSAPoll skips STDIN, but PollStdinOnce handles
          // console/pipe/disk handles and delivers data AND the EOF sentinel
          // (verified: cmd `< file` redirect round-trips the full suite).
          if (StdinReadsSync()) {
            // FIFO ordering: queued feedInput data precedes file bytes.
            // `buf` holds any partial progress restored below; drain the
            // queue into it first (stdinMutex_-guarded), then top up from
            // the file.
            auto drained = DrainInputQueueBytes(static_cast<size_t>(n) - buf.size());
            buf += drained.first;
            LOG_D << "readRaw: SYNC-FILE loop enter n=" << n << " have=" << (int)buf.size() << CoroTag();
            while (static_cast<int>(buf.size()) < n) {
              int c = ReadByte();
              if (c == -1) {
                break;
              }
              buf += static_cast<char>(c);
            }
            LOG_D << "readRaw: SYNC-FILE loop exit n=" << n << " have=" << (int)buf.size() << CoroTag();
            if (buf.empty()) {
              resultSlot = Slot::Void();
            } else {
              resultSlot = Slot::String(MakeDataString(std::move(buf)));
            }
            break;
          }
#endif
          // Preserve partial progress across the block: the re-dispatched
          // readRaw starts with a fresh buffer, so restore what was already
          // consumed (plus any new entries) so the next pass consumes
          // everything up to n in one go.
          // Register the stdin watcher for real stdin events (tty / pipe /
          // socket; regular files were handled above). Posted to the main
          // loop: this park runs on a worker thread in the parallel runtime.
          EnsureStdinWatcher();
          // Arm the teardown flush before the coro becomes CAS-wakeable (see
          // the readLine park above for the ordering contract).
          E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
          bool park = false;
          {
            // Restore the partial progress AND decide - both under the same
            // stdinMutex_ critical section that registers the waiter. A push
            // landing between the short drain above and the registration
            // would otherwise queue bytes while the pusher's waiter take
            // (which ran in between) found nobody to wake: the reader parks
            // forever with data already queued. Re-draining under the
            // registration lock closes that window - either it completes the
            // request (no park) or the queue is empty when this reader
            // registers, so every later push sees the registration.
            std::lock_guard<std::mutex> stdinLock(stdinMutex_);
            if (!buf.empty()) {
              inputQueue_.push_front(InputChunk{std::move(buf), InputChunkKind::Stream});
              buf.clear();
            }
            auto redrained = DrainInputQueueBytesLocked(static_cast<size_t>(n));
            buf = std::move(redrained.first);
            if (static_cast<size_t>(buf.size()) < static_cast<size_t>(n) && !redrained.second) {
              if (!buf.empty()) {
                inputQueue_.push_front(InputChunk{std::move(buf), InputChunkKind::Stream});
                buf.clear();
              }
              // WAITING mark inside the lock BEFORE registration: a pusher
              // taking the waiter right after the unlock sees WAITING and
              // its CAS wake succeeds (no rejected-against-READY window).
              E().currentCoro_->ForceState(CORO_WAITING);
              stdinBlockedCoros_.push_back(E().currentCoro_);
              LOG_D << "readRaw: park-register coro state=" << static_cast<int>(E().currentCoro_->state);
              park = true;
            }
          }
          if (park) {
            E().currentCoro_->retryPc = E().frame_->pc - 1;
            E().coroYieldRequested_ = true;
            resultSlot = Slot::Void();
            break;
          }
          // The re-drain satisfied the request or reached the EOF sentinel:
          // fall through to the result mapping below.
        } else {
          // Non-coroutine context: fall back to blocking read
          LOG_D << "readRaw: BLOCKING loop enter n=" << n << " have=" << (int)buf.size() << CoroTag();
          while (static_cast<int>(buf.size()) < n) {
            int c = ReadByte();
            if (c == -1) {
              break;
            }
            buf += static_cast<char>(c);
          }
          LOG_D << "readRaw: BLOCKING loop exit n=" << n << " have=" << (int)buf.size() << CoroTag();
        }
      }
      if (buf.empty()) {
        resultSlot = Slot::Void();
      } else {
        resultSlot = Slot::String(MakeDataString(std::move(buf)));
      }
      break;
    }
    case intrinsic::IntrinsicType_open: {
      // Bare open() is no longer a builtin (file access lives
      // exclusively in the fs module); guide the caller instead of
      // dispatching a legacy alias.
      NameError ex("open() is not a builtin; import fs and use fs.open(...)", GetCurrentFileName(), GetCurrentLineno(),
                   GetCurrentColStart(), GetCurrentColLen());
      throw ex;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrEvalExec: eval, exec.
Slot VM::IntrEvalExec(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_eval:
    case intrinsic::IntrinsicType_exec: {
      if (argsSize < 1) {
        throw TypeError("" +
                          std::string(intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval ? "eval" : "exec") +
                          "() requires at least 1 argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      const size_t stackSize = CurrentStack().Size();
      const auto &codeSlot = CurrentStack()[stackSize - argsSize];
      if (codeSlot.Type() != SlotString) {
        throw TypeError("" +
                          std::string(intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval ? "eval" : "exec") +
                          "() requires a string as first argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      Object *globalDict = nullptr;
      Object *localDict = nullptr;
      if (argsSize >= 2) {
        const auto &globalSlot = CurrentStack()[stackSize - argsSize + 1];
        if (globalSlot.Type() == SlotObject && globalSlot.GetPtr() != nullptr) {
          Object *obj = static_cast<Object *>(globalSlot.GetPtr());
          if (obj->dictData != nullptr) {
            globalDict = obj;
          }
        } else if (globalSlot.Type() != SlotVoid) {
          throw TypeError("second argument must be a dict or void", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        if (argsSize >= 3) {
          if (globalSlot.Type() == SlotVoid) {
            // If globals is void, locals must also be void
            if (CurrentStack()[stackSize - argsSize + 2].Type() != SlotVoid) {
              throw TypeError("locals cannot be provided without globals", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
            }
          } else {
            const auto &localSlot = CurrentStack()[stackSize - argsSize + 2];
            if (localSlot.Type() == SlotObject && localSlot.GetPtr() != nullptr) {
              Object *obj = static_cast<Object *>(localSlot.GetPtr());
              if (obj->dictData != nullptr) {
                localDict = obj;
              }
            } else if (localSlot.Type() != SlotVoid) {
              throw TypeError("third argument must be a dict or void", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
            }
          }
        }
      }
      const bool isEval = (intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval);
      // The code text is read as a NUL-terminated string, so a NUL byte
      // inside it would silently end the code there. Reject it up front.
      if (codeSlot.GetString()->data.find('\0') != std::string::npos) {
        throw ValueError("the eval code string must not contain a NUL byte", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
      }
      Slot evalResult = EvalOrExec(codeSlot.GetString()->c_str(), globalDict, localDict, isEval);
      if (isEval) {
        resultSlot = std::move(evalResult);
      }
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrObj: type, len, range, chr, ord, abs, min, max, hash, id, hex, oct, bin, format.
Slot VM::IntrObj(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_type: {
      if (argsSize != 1) {
        throw TypeError("type() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotBool:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotBool));
          break;
        case SlotInt:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotInt));
          break;
        case SlotFloat:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFloat));
          break;
        case SlotString:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotString));
          break;
        case SlotBytes:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotBytes));
          break;
        case SlotFunction:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFunction));
          break;
        case SlotGraph:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotGraph));
          break;
        case SlotClass:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotClass));
          break;
        case SlotModule:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotModule));
          break;
        case SlotObject: {
          Object *obj = static_cast<Object *>(arg.GetPtr());
          if (obj->listData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("list"));
          } else if (obj->setData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("set"));
          } else if (obj->dictData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("dict"));
          } else if (obj->weakData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("weakref"));
          } else if (obj->weakContainerData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName(obj->className.c_str()));
          } else if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
                     codes_[obj->classCodeIndex].type == CodeClass) {
            // User-class instance: report the class's own name (mirrors the
            // native convention type(e).name == "Exception"). The interned
            // name object is cached per class code entry.
            resultSlot = Slot::MakeTypeType(CachedCodeTypeName(codes_[obj->classCodeIndex]));
          } else if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
                     codes_[obj->classCodeIndex].type == CodeModule) {
            resultSlot = Slot::MakeTypeType(SlotTypeName(SlotModule));
          } else if (obj->generatorHf != nullptr) {
            // Built-in sync/generator payloads carry their own SPEC type
            // names (13.9.1 "generator", 13.12 "channel", 13.13 lowercase
            // primitives) instead of the plain "object" fallback.
            resultSlot = Slot::MakeTypeType(CachedTypeName("generator"));
          } else if (obj->chanData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("channel"));
          } else if (obj->mutexData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("mutex"));
          } else if (obj->atomicData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("atomic"));
          } else if (obj->waitData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("waitGroup"));
          } else if (obj->scopeData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("coScope"));
          } else {
            resultSlot = Slot::MakeTypeType(CachedTypeName("object"));
          }
          break;
        }
        case SlotVoid:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotVoid));
          break;
        case SlotTensor:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotTensor));
          break;
        case SlotOps:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotOps));
          break;
        case SlotIntrinsic:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotIntrinsic));
          break;
        case SlotTypeType:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotTypeType));
          break;
        case SlotException: {
          auto *info = static_cast<ExceptionInfo *>(arg.GetPtr());
          if (info != nullptr && !info->className.empty()) {
            resultSlot = Slot::MakeTypeType(CachedTypeName(info->className.c_str()));
          } else {
            resultSlot = Slot::MakeTypeType(CachedTypeName("exception"));
          }
          break;
        }
        case SlotCoro:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotCoro));
          break;
        case SlotNativeFunc:
          // Native module functions report the same type name as ALang
          // functions - they are callable values of the same kind.
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFunction));
          break;
        case SlotIterator:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotIterator));
          break;
        default:
          resultSlot = Slot::MakeTypeType(CachedTypeName("unknown"));
          break;
      }
      break;
    }
    case intrinsic::IntrinsicType_len: {
      if (argsSize != 1) {
        throw TypeError("len() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotString:
          // strings are codepoint sequences; len(s) returns the codepoint
          // count. For byte length use
          // s.byteLen.
          resultSlot = Slot::Int(arg.GetString() ? static_cast<ssize_t>(arg.GetString()->CodepointCount()) : 0);
          break;
        case SlotBytes:
          resultSlot = Slot::Int(arg.GetBytes() ? static_cast<ssize_t>(arg.GetBytes()->ByteLen()) : 0);
          break;
        case SlotObject: {
          ContainerGuard containerGuard(*this);
          Object *obj = static_cast<Object *>(arg.GetPtr());
          const bool tracked = ContainerTracked(reinterpret_cast<GcHeader *>(obj));
          if (obj->listData) {
            if (tracked) {
              NotifyContainerLen(obj);
            }
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
          } else if (obj->dictData) {
            if (tracked) {
              NotifyContainerLen(obj);
            }
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
          } else if (obj->setData) {
            if (tracked) {
              NotifyContainerLen(obj);
            }
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
          } else if (obj->weakContainerData != nullptr) {
            WeakPruneContainer(obj);
            Slot *innerSlot = obj->attrs.Find(obj->weakContainerData->innerAttrId);
            if (innerSlot != nullptr && innerSlot->Type() == SlotObject && innerSlot->GetPtr() != nullptr) {
              Object *inner = innerSlot->GetObject();
              if (inner->dictData != nullptr) {
                resultSlot = Slot::Int(static_cast<ssize_t>(inner->dictData->entries.Size()));
              } else if (inner->setData != nullptr) {
                resultSlot = Slot::Int(static_cast<ssize_t>(inner->setData->members.Size()));
              } else {
                resultSlot = Slot::Int(0);
              }
            } else {
              resultSlot = Slot::Int(0);
            }
          } else {
            auto *lenFound = obj->attrs.Find(LenNameId());
            if (lenFound == nullptr && !obj->flatAttrs.empty() && obj->classCodeIndex > 0 &&
                obj->classCodeIndex < codes_.size()) {
              LazyPopulateAttrs(obj, codes_[obj->classCodeIndex]);
              lenFound = obj->attrs.Find(LenNameId());
            }
            if (lenFound != nullptr && lenFound->Type() == SlotInt) {
              resultSlot = Slot::Int(lenFound->GetInt());
            } else {
              throw TypeError("object has no length", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
            }
          }
          break;
        }
        default:
          throw TypeError(std::string("len() requires str, list, dict, set, or object, got ") + GetSlotTypeStr(arg),
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_range: {
      if (argsSize < 1 || argsSize > 3) {
        throw TypeError("range() requires 1-3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int64_t start = 0, end = 0, step = 1;
      auto argStart = CurrentStack().Size() - argsSize;
      if (argsSize == 1) {
        const auto &nSlot = CurrentStack()[argStart];
        if (nSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        end = nSlot.GetInt();
      } else if (argsSize == 2) {
        const auto &sSlot = CurrentStack()[argStart];
        const auto &eSlot = CurrentStack()[argStart + 1];
        if (sSlot.Type() != SlotInt || eSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        start = sSlot.GetInt();
        end = eSlot.GetInt();
      } else {
        const auto &sSlot = CurrentStack()[argStart];
        const auto &eSlot = CurrentStack()[argStart + 1];
        const auto &stSlot = CurrentStack()[argStart + 2];
        if (sSlot.Type() != SlotInt || eSlot.Type() != SlotInt || stSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        start = sSlot.GetInt();
        end = eSlot.GetInt();
        step = stSlot.GetInt();
        if (step == 0) {
          throw ValueError("range() step cannot be zero", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
        }
      }
      Object *listObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(listObj));
      auto &gc = GcCollector::instance();
      gc.AddTempRoot(reinterpret_cast<GcHeader *>(listObj));
      listObj->className = "list";
      listObj->classCodeIndex = 0;
      List *listData = GcNew<List>();
      listObj->SetListData(listData);
      // Count-driven iteration: the element count is derived in unsigned
      // arithmetic (exact for any int64 bounds pair), and each advance stays
      // inside the value sequence, so the accumulator can never wrap past
      // INT64_MAX/INT64_MIN the way `i += step` did (range(1, 5, INT64_MAX)
      // produced wrapped negatives; range(INT64_MAX-1, INT64_MAX, 2) never
      // terminated).
      static constexpr int64_t kMaxReserve = 1LL << 26;
      const auto elementCount = [](uint64_t span, int64_t stepAbs) -> uint64_t {
        const uint64_t stepU = static_cast<uint64_t>(stepAbs);
        return span / stepU + (span % stepU != 0 ? 1 : 0);
      };
      if (step > 0 && start < end) {
        const uint64_t span = static_cast<uint64_t>(end) - static_cast<uint64_t>(start);
        const uint64_t count = elementCount(span, step);
        const size_t res = count <= static_cast<uint64_t>(kMaxReserve) ? static_cast<size_t>(count) : 0;
        if (res > 0) {
          listData->intElements.reserve(res);
        }
        int64_t i = start;
        for (uint64_t n = 0; n < count; ++n) {
          listData->intElements.push_back(i);
          if (n + 1 < count) {
            i += step;
          }
        }
      } else if (step < 0 && start > end) {
        const uint64_t span = static_cast<uint64_t>(start) - static_cast<uint64_t>(end);
        const uint64_t count = elementCount(span, -step);
        const size_t res = count <= static_cast<uint64_t>(kMaxReserve) ? static_cast<size_t>(count) : 0;
        if (res > 0) {
          listData->intElements.reserve(res);
        }
        int64_t i = start;
        for (uint64_t n = 0; n < count; ++n) {
          listData->intElements.push_back(i);
          if (n + 1 < count) {
            i += step;
          }
        }
      }
      resultSlot = Slot::MakeObject(listObj);
      gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(listObj));
      GcUnref(reinterpret_cast<GcHeader *>(listObj));
      break;
    }
    case intrinsic::IntrinsicType_chr: {
      if (argsSize != 1) {
        throw TypeError("chr() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotInt) {
        throw TypeError("chr() requires int argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      char buf[5] = {};
      const int64_t v64 = arg.GetInt();
      // Full int64 arguments are now reachable via heap-boxed values; the
      // old int32 truncation silently wrapped chr(2^32 + 65) into 'A' and
      // out-of-range codes produced an empty string. Validate instead.
      if (v64 < 0 || v64 > 0x10FFFF) {
        ValueError ex("chr() argument out of Unicode range: expected 0..0x10FFFF, got: " + ToString(arg),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // Surrogate code points (D800-DFFF) have no UTF-8 encoding: the old
      // range-only check encoded them as 3-byte CESU-8 style sequences that
      // strict decoders reject and ord() read back as the replacement char.
      if (v64 >= 0xD800 && v64 <= 0xDFFF) {
        ValueError ex(
          "chr() argument is a UTF-16 surrogate code point (0xD800-0xDFFF) with no UTF-8 encoding: " + ToString(arg),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const int v = static_cast<int>(v64);
      int len = 0;
      if (v < 0x80) {
        buf[0] = static_cast<char>(v);
        len = 1;
      } else if (v < 0x800) {
        buf[0] = static_cast<char>(0xC0 | (v >> 6));
        buf[1] = static_cast<char>(0x80 | (v & 0x3F));
        len = 2;
      } else if (v < 0x10000) {
        buf[0] = static_cast<char>(0xE0 | (v >> 12));
        buf[1] = static_cast<char>(0x80 | ((v >> 6) & 0x3F));
        buf[2] = static_cast<char>(0x80 | (v & 0x3F));
        len = 3;
      } else if (v <= 0x10FFFF) {
        buf[0] = static_cast<char>(0xF0 | (v >> 18));
        buf[1] = static_cast<char>(0x80 | ((v >> 12) & 0x3F));
        buf[2] = static_cast<char>(0x80 | ((v >> 6) & 0x3F));
        buf[3] = static_cast<char>(0x80 | (v & 0x3F));
        len = 4;
      }
      // Explicit-length construction: the const char* constructor stops at the
      // first NUL byte, which turned chr(0) into an empty string - and any
      // feedInput(chr(0)) NUL-wakeup into a false EOF sentinel for readRaw.
      resultSlot = Slot::String(MakeDataString(std::string(buf, static_cast<size_t>(len))));
      break;
    }
    case intrinsic::IntrinsicType_ord: {
      if (argsSize != 1) {
        throw TypeError("ord() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotString) {
        throw TypeError("ord() requires string argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Size-based emptiness check: strlen() stops at a leading NUL byte and
      // would reject the valid 1-byte chr(0) string as "empty".
      if (arg.GetString()->ByteLen() == 0) {
        throw TypeError("ord() requires non-empty string", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Decode the first codepoint. Strings may carry raw bytes (readRaw
      // results): a byte that does not begin a complete valid sequence is
      // reported as U+FFFD (65533), matching the bytes.decode(replace)
      // policy and the len()/s[i] codepoint walk (ValidSeqLenAt). Never
      // reads past the string: the old lead-based decode dereferenced
      // c_str()[1..3] beyond a 1-byte truncated sequence (undefined
      // behavior; a lone 0xE4 read as ord 16384 = its lead nibble bits plus
      // out-of-bounds garbage).
      const GcStrData &ordStr = arg.GetString()->data;
      size_t seqLen = ValidSeqLenAt(std::string_view(ordStr.data(), ordStr.size()), 0);
      if (seqLen == 1) {
        unsigned char uc = static_cast<unsigned char>(ordStr[0]);
        if (uc < 0x80) {
          resultSlot = Slot::Int(uc);
        } else {
          resultSlot = Slot::Int(0xFFFD);
        }
      } else {
        unsigned char uc = static_cast<unsigned char>(ordStr[0]);
        if (seqLen == 2) {
          resultSlot = Slot::Int(((uc & 0x1F) << 6) | (static_cast<unsigned char>(ordStr[1]) & 0x3F));
        } else if (seqLen == 3) {
          resultSlot = Slot::Int(((uc & 0x0F) << 12) | ((static_cast<unsigned char>(ordStr[1]) & 0x3F) << 6) |
                                 (static_cast<unsigned char>(ordStr[2]) & 0x3F));
        } else {
          resultSlot = Slot::Int(((uc & 0x07) << 18) | ((static_cast<unsigned char>(ordStr[1]) & 0x3F) << 12) |
                                 ((static_cast<unsigned char>(ordStr[2]) & 0x3F) << 6) |
                                 (static_cast<unsigned char>(ordStr[3]) & 0x3F));
        }
      }
      break;
    }
    case intrinsic::IntrinsicType_abs: {
      if (argsSize != 1) {
        throw TypeError("abs() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotInt) {
        // Unsigned negate: std::abs(INT64_MIN) is UB; two's-complement wrap
        // makes abs(INT64_MIN) == INT64_MIN, matching the unary-minus
        // semantics for the same value.
        resultSlot =
          Slot::Int(arg.GetInt() < 0 ? static_cast<int64_t>(0 - static_cast<uint64_t>(arg.GetInt())) : arg.GetInt());
      } else if (arg.Type() == SlotFloat) {
        resultSlot = Slot::Float(std::fabs(arg.GetFloat()));
      } else {
        throw TypeError("abs() requires int or float argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_min:
    case intrinsic::IntrinsicType_max: {
      // min/max accept variadic numeric args or a single list.
      // int+int -> int; any float involved -> float.
      const bool wantMin = intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_min;
      if (argsSize == 0) {
        throw TypeError("min()/max() requires at least 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      bool have = false;
      bool allInt = true;
      int64_t bestInt = 0;
      double bestFloat = 0.0;
      auto consider = [&](const Slot &s) {
        if (s.Type() == SlotInt) {
          int64_t v = s.GetInt();
          if (!have) {
            have = true;
            allInt = true;
            bestInt = v;
            bestFloat = static_cast<double>(v);
            return;
          }
          if (allInt) {
            if (wantMin ? (v < bestInt) : (v > bestInt)) {
              bestInt = v;
            }
          } else {
            double d = static_cast<double>(v);
            if (wantMin ? (d < bestFloat) : (d > bestFloat)) {
              bestFloat = d;
            }
          }
        } else if (s.Type() == SlotFloat) {
          double d = s.GetFloat();
          if (!have) {
            have = true;
            allInt = false;
            bestFloat = d;
            return;
          }
          if (allInt) {
            allInt = false;
            bestFloat = wantMin ? std::min(static_cast<double>(bestInt), d) : std::max(static_cast<double>(bestInt), d);
          } else if (wantMin ? (d < bestFloat) : (d > bestFloat)) {
            bestFloat = d;
          }
        } else {
          throw TypeError("min()/max() requires int or float arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
      };
      const auto &firstArg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (argsSize == 1 && firstArg.Type() == SlotObject && firstArg.GetObject() != nullptr &&
          firstArg.GetObject()->listData != nullptr) {
        List *arr = firstArg.GetObject()->listData;
        if (arr->Len() == 0) {
          ValueError ex("min()/max() argument is an empty sequence", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        arr->FlushIntElements();
        Object *arrObj = firstArg.GetObject();
        const bool mmTracked = ContainerTracked(reinterpret_cast<GcHeader *>(arrObj));
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (mmTracked) {
            NotifyContainerRead(arrObj, Slot::Int(static_cast<ssize_t>(i)));
          }
          consider(arr->elements[i]);
        }
      } else {
        for (size_t i = 0; i < argsSize; ++i) {
          consider(CurrentStack()[CurrentStack().Size() - argsSize + i]);
        }
      }
      if (allInt) {
        resultSlot = Slot::Int(bestInt);
      } else {
        resultSlot = Slot::Float(bestFloat);
      }
      break;
    }
    case intrinsic::IntrinsicType_hash: {
      if (argsSize != 1) {
        TypeError ex("hash() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      resultSlot = Slot::Int(static_cast<int64_t>(SlotHash()(val)));
      break;
    }
    case intrinsic::IntrinsicType_id: {
      if (argsSize != 1) {
        TypeError ex("id() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // For objects, use the pointer address; for other types, use a hash
      if (val.Type() == SlotObject || val.Type() == SlotException) {
        resultSlot = Slot::Int(reinterpret_cast<int64_t>(val.GetPtr()));
      } else {
        resultSlot = Slot::Int(static_cast<int64_t>(SlotHash()(val)));
      }
      break;
    }
    case intrinsic::IntrinsicType_hex: {
      if (argsSize != 1) {
        TypeError ex("hex() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("hex() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      char buf[32];
      // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long long
      // so negative int64 renders as full 64-bit two's complement everywhere.
      snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(n));
      resultSlot = Slot::String(MakeDataString(std::string(buf)));
      break;
    }
    case intrinsic::IntrinsicType_oct: {
      if (argsSize != 1) {
        TypeError ex("oct() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("oct() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      char buf[32];
      // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long long
      // so negative int64 renders as full 64-bit two's complement everywhere.
      snprintf(buf, sizeof(buf), "0o%llo", static_cast<unsigned long long>(n));
      resultSlot = Slot::String(MakeDataString(std::string(buf)));
      break;
    }
    case intrinsic::IntrinsicType_bin: {
      if (argsSize != 1) {
        TypeError ex("bin() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("bin() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      if (n == 0) {
        resultSlot = Slot::String(MakeDataString(std::string("0b0")));
      } else {
        std::string s = "0b";
        uint64_t un = static_cast<uint64_t>(n);
        int highest = 63;
        while (highest > 0 && !(un & (1ULL << highest))) {
          --highest;
        }
        for (int i = highest; i >= 0; --i) {
          s += (un & (1ULL << i)) ? '1' : '0';
        }
        resultSlot = Slot::String(MakeDataString(std::move(s)));
      }
      break;
    }
    case intrinsic::IntrinsicType_format: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("format() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      if (argsSize == 2) {
        const auto &spec = CurrentStack()[CurrentStack().Size() - 1];
        if (spec.Type() != SlotString) {
          TypeError ex("format() spec must be a string", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
          throw ex;
        }
        const char *fmt = spec.GetString()->c_str();
        if (val.Type() == SlotInt) {
          int64_t n = val.GetInt();
          if (strcmp(fmt, "x") == 0 || strcmp(fmt, "X") == 0) {
            char buf[32];
            // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long
            // long so negative int64 renders as 64-bit two's complement.
            snprintf(buf, sizeof(buf), fmt[0] == 'X' ? "%llX" : "%llx", static_cast<unsigned long long>(n));
            resultSlot = Slot::String(MakeDataString(std::string(buf)));
            break;
          } else if (strcmp(fmt, "o") == 0) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%llo", static_cast<unsigned long long>(n));
            resultSlot = Slot::String(MakeDataString(std::string(buf)));
            break;
          } else if (strcmp(fmt, "b") == 0) {
            if (n == 0) {
              resultSlot = Slot::String(MakeDataString(std::string("0")));
            } else {
              std::string s;
              uint64_t un = static_cast<uint64_t>(n);
              int highest = 63;
              while (highest > 0 && !(un & (1ULL << highest))) {
                --highest;
              }
              for (int i = highest; i >= 0; --i) {
                s += (un & (1ULL << i)) ? '1' : '0';
              }
              resultSlot = Slot::String(MakeDataString(std::move(s)));
            }
            break;
          }
        }
        // Float formatting: "%[.<precision>]f" e.g. ".2f" -> 3.14
        if (val.Type() == SlotFloat) {
          double d = val.GetFloat();
          const char *dot = strchr(fmt, '.');
          const char *f = strchr(fmt, 'f');
          if (f != nullptr) {
            int precision = 6;
            if (dot != nullptr && dot < f && isdigit(static_cast<unsigned char>(dot[1]))) {
              precision = atoi(dot + 1);
            }
            // Size-then-render: the fixed 64-byte buffer silently truncated
            // high-precision specs (format(1.5, ".100f") lost its tail at 63
            // chars). snprintf with a null buffer measures the needed length.
            int needed = snprintf(nullptr, 0, "%.*f", precision, d);
            if (needed < 0) {
              RuntimeError ex("format() rendering failed", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            std::string out(static_cast<size_t>(needed), '\0');
            int written = snprintf(out.data(), static_cast<size_t>(needed) + 1, "%.*f", precision, d);
            if (written != needed) {
              RuntimeError ex("format() rendering failed", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            resultSlot = Slot::String(MakeDataString(std::move(out)));
            break;
          }
        }
      }
      resultSlot = Slot::String(MakeDataString(ToString(val)));
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrSeq: sorted, reversed, enumerate, zip, map, filter, sum, any, all, iter, next, callable, dir, vars.
Slot VM::IntrSeq(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_sorted: {
      // sorted(arr, key=void, reverse=false) -> new sorted list (original unchanged)
      // sorted(arr[, keyFn[, reverseBool]]); the key/reverse values may
      // also be passed as keyword arguments. A keyword argument that collides
      // with an already-filled positional slot is rejected.
      size_t totalSlots = argsSize;
      size_t sortedPosCount = posCount;
      size_t sortedKwCount = kwPairCount;
      bool reverseFlag = false;
      bool reverseFromPositional = false;
      Slot keySlot = Slot::Void();
      bool keyFromPositional = false;
      // Positional form: arg #1 is the key function, arg #2 the reverse flag.
      if (sortedPosCount >= 2) {
        const auto &posKey = CurrentStack()[CurrentStack().Size() - totalSlots + 1];
        if (posKey.Type() != SlotVoid) {
          keySlot = posKey;
          keyFromPositional = true;
        }
      }
      if (sortedPosCount >= 3) {
        const auto &posReverse = CurrentStack()[CurrentStack().Size() - totalSlots + 2];
        reverseFlag = IsTruthy(posReverse);
        reverseFromPositional = true;
      }
      if (sortedKwCount > 0) {
        // Scan kw pairs for "key"/"reverse".
        size_t kwStart = totalSlots - 2 * sortedKwCount;
        for (size_t i = 0; i < sortedKwCount; ++i) {
          const auto &nameSlot = CurrentStack()[CurrentStack().Size() - totalSlots + kwStart + 2 * i];
          const auto &valSlot = CurrentStack()[CurrentStack().Size() - totalSlots + kwStart + 2 * i + 1];
          if (nameSlot.Type() != SlotString) {
            TypeError ex("sorted() keyword argument name must be a string", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const std::string kwName = nameSlot.GetString()->c_str();
          if (kwName == "reverse") {
            if (reverseFromPositional) {
              TypeError ex("sorted() got multiple values for argument 'reverse'", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            reverseFlag = IsTruthy(valSlot);
          } else if (kwName == "key") {
            if (keyFromPositional) {
              TypeError ex("sorted() got multiple values for argument 'key'", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            keySlot = valSlot;
          } else {
            TypeError ex("sorted() got an unexpected keyword argument '" + kwName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
        }
      }
      if (sortedPosCount < 1 || sortedPosCount > 3) {
        TypeError ex("sorted() requires 1 to 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - totalSlots];
      if (val.Type() != SlotObject || val.GetObject()->listData == nullptr) {
        TypeError ex("sorted() argument must be a list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      List *src = val.GetObject()->listData;
      src->FlushIntElements();
      // sorted() reads every element to order them: fire per-element read
      // events before the copy so content dependencies stay observable.
      NotifyContainerContentRead(val.GetObject());
      Object *sortedObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(sortedObj));
      GcCollector::TempRootGuard sortedGuard(reinterpret_cast<GcHeader *>(sortedObj));
      sortedObj->className = "list";
      sortedObj->classCodeIndex = 0;
      List *sortedData = GcNew<List>();
      sortedObj->SetListData(sortedData);
      sortedData->intMode = false;
      sortedData->elements.assign(src->elements.begin(), src->elements.end());
      // key=void: compare elements directly; otherwise compare key(elem).
      if (keySlot.Type() != SlotVoid) {
        if (keySlot.Type() != SlotIntrinsic && keySlot.Type() != SlotNativeFunc && keySlot.Type() != SlotFunction) {
          TypeError ex("sorted() key must be a function", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        std::vector<Slot> keyCache;
        std::vector<GcHeader *> keyRoots;
        // The key results live in a C++ local across multiple allocations
        // (every key call can trigger a collection), so each one needs an
        // explicit temp root. The release MUST also run when the user key
        // function (or a comparator's ToString) throws - a skipped release
        // leaves a stale temp-root entry pointing at freed memory, and the
        // next collection traces that dangling registration.
        auto releaseKeyRoots = [&keyRoots]() {
          for (auto *h : keyRoots) {
            GcCollector::instance().RemoveTempRoot(h);
          }
          keyRoots.clear();
        };
        try {
          keyCache.reserve(sortedData->elements.size());
          for (size_t i = 0; i < sortedData->elements.size(); ++i) {
            std::vector<Slot> keyArgs = {sortedData->elements[i]};
            keyCache.emplace_back(CallSlotFunction(keySlot, keyArgs));
            if (auto *gc = keyCache.back().GcPtr(); gc != nullptr) {
              GcCollector::instance().AddTempRoot(gc);
              keyRoots.push_back(gc);
            }
          }
        } catch (...) {
          releaseKeyRoots();
          throw;
        }
        std::vector<size_t> order(sortedData->elements.size());
        for (size_t i = 0; i < order.size(); ++i) {
          order[i] = i;
        }
        // Key ranking (strict weak order); shared by both directions so that
        // reverse=true stays a stable sort (ties keep their original relative
        // order) instead of mirroring the ascending result.
        const bool rev = reverseFlag;
        // Same comparator as list.sort (slot_order.h): rank-first ordering,
        // replacing the old ToString string-compare fallback that ranked
        // mixed lists differently from sort().
        auto keyLess = [](const Slot &ka, const Slot &kb) { return SlotSortLess(ka, kb); };
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
          if (rev) {
            return keyLess(keyCache[b], keyCache[a]);
          }
          return keyLess(keyCache[a], keyCache[b]);
        });
        // Rebuild the list in sorted order (List::elements uses a SlabAlloc
        // allocator, so rebuild in place rather than assigning a plain vector).
        std::vector<Slot, SlabAlloc<Slot>> reordered;
        reordered.reserve(order.size());
        for (size_t idx : order) {
          reordered.emplace_back(std::move(sortedData->elements[idx]));
        }
        sortedData->elements = std::move(reordered);
        releaseKeyRoots();
      } else {
        if (reverseFlag) {
          std::stable_sort(sortedData->elements.begin(), sortedData->elements.end(),
                           [](const Slot &a, const Slot &b) { return SlotSortLess(b, a); });
        } else {
          std::stable_sort(sortedData->elements.begin(), sortedData->elements.end(),
                           [](const Slot &a, const Slot &b) { return SlotSortLess(a, b); });
        }
      }
      resultSlot = Slot::MakeObject(sortedObj);
      GcUnref(reinterpret_cast<GcHeader *>(sortedObj));
      break;
    }
    case intrinsic::IntrinsicType_reversed: {
      if (argsSize != 1) {
        TypeError ex("reversed() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotObject || val.GetObject() == nullptr || val.GetObject()->listData == nullptr) {
        TypeError ex("reversed() argument must be a list", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // reversed() returns a lazy backward iterator. The
      // source list is kept alive by GC tracing (Iterator.container), so no
      // refcount hold is needed - matching the iter() intrinsic.
      List *src = val.GetObject()->listData;
      src->FlushIntElements();
      Iterator *it = CreateIterator(IteratorReversed, reinterpret_cast<GcHeader *>(src), val.GetObject());
      GcRef(reinterpret_cast<GcHeader *>(it));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_enumerate: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("enumerate() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      int64_t start = 0;
      if (argsSize == 2) {
        const auto &startSlot = CurrentStack()[CurrentStack().Size() - 1];
        if (startSlot.Type() != SlotInt) {
          // SPEC: enumerate(arr, start) takes an int start; the old path
          // silently read a non-int slot as 0.
          TypeError ex("enumerate() start must be an int", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        start = startSlot.GetInt();
      }
      // Lazy path for every source shape (SPEC: enumerate returns an
      // iterator): lists wrap through SourceIteratorFromSlot, generators via
      // MakeGeneratorIteratorSlot, existing iterators pass through. The old
      // list path materialized the whole pair list (double memory on large
      // inputs) while iterator inputs stayed lazy.
      Iterator *sourceIt = nullptr;
      if (IsGeneratorObject(val)) {
        Slot genItSlot = MakeGeneratorIteratorSlot(static_cast<Object *>(val.GetPtr()));
        sourceIt = genItSlot.GetIterator();
      } else {
        sourceIt = SourceIteratorFromSlot(val);
        if (sourceIt == nullptr) {
          TypeError ex("enumerate() first argument must be a list, iterator or generator", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      }
      Iterator *it = CreateIterator(IteratorEnumerate, nullptr);
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->slots.push_back(Slot::MakeIterator(sourceIt));
      GcUnref(reinterpret_cast<GcHeader *>(sourceIt));
      it->slots.push_back(Slot::Int(start));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_zip: {
      if (argsSize < 2) {
        TypeError ex("zip() requires at least 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // Lazy path (SPEC: zip returns an iterator): wrap every source list /
      // iterator and let the IteratorZip advance step yield one combined
      // list per position, stopping at the shortest source (StopIteration
      // from any exhausted source propagates). The old path materialized
      // the whole result (double memory on large inputs).
      Iterator *it = GcNew<Iterator>();
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->kind = IteratorZip;
      it->index = 0;
      for (size_t i = 0; i < argsSize; ++i) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize + i];
        Iterator *srcIt = SourceIteratorFromSlot(arg);
        if (srcIt == nullptr) {
          GcUnref(reinterpret_cast<GcHeader *>(it));
          TypeError ex("zip() arguments must be lists or iterators", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        it->slots.push_back(Slot::MakeIterator(srcIt));
        GcUnref(reinterpret_cast<GcHeader *>(srcIt));
      }
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_map: {
      if (argsSize < 2) {
        TypeError ex("map() requires a function and at least one list", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &funcSlot = CurrentStack()[CurrentStack().Size() - argsSize];
      if (funcSlot.Type() != SlotIntrinsic && funcSlot.Type() != SlotNativeFunc && funcSlot.Type() != SlotFunction) {
        TypeError ex("map() first argument must be a function", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // map() returns a lazy iterator, not a materialized list.
      // The callback is stored in slots[0] and one source iterator per
      // remaining argument in slots[1..N] (SPEC: map(fn, *arrs)); the
      // IteratorMap advance step advances all sources per position and
      // stops when any of them is exhausted. Each source may be a List or
      // an existing iterator (lazy pipelines compose).
      Iterator *it = GcNew<Iterator>();
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->kind = IteratorMap;
      it->index = 0;
      it->slots.push_back(funcSlot);  // copy of stack slot; refcounted callback
      for (size_t i = 1; i < argsSize; ++i) {
        const auto &listSlot = CurrentStack()[CurrentStack().Size() - argsSize + i];
        Iterator *srcIt = SourceIteratorFromSlot(listSlot);
        if (srcIt == nullptr) {
          GcUnref(reinterpret_cast<GcHeader *>(it));
          TypeError ex("map() argument " + std::to_string(i) + " must be a list or iterator", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        it->slots.push_back(Slot::MakeIterator(srcIt));
        GcUnref(reinterpret_cast<GcHeader *>(srcIt));
      }
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_filter: {
      if (argsSize != 2) {
        TypeError ex("filter() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &funcSlot = CurrentStack()[CurrentStack().Size() - 2];
      const auto &listSlot = CurrentStack()[CurrentStack().Size() - 1];
      if (funcSlot.Type() != SlotIntrinsic && funcSlot.Type() != SlotNativeFunc && funcSlot.Type() != SlotFunction) {
        TypeError ex("filter() first argument must be a function", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // filter() returns a lazy iterator. The predicate is stored
      // in slots[0] and the source iterator in slots[1]. The source may be a
      // List or an existing iterator (lazy pipelines compose).
      Iterator *srcIt = SourceIteratorFromSlot(listSlot);
      if (srcIt == nullptr) {
        TypeError ex("filter() second argument must be a list or iterator", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      Iterator *it = GcNew<Iterator>();
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->kind = IteratorFilter;
      it->index = 0;
      it->slots.push_back(funcSlot);  // copy of stack slot; refcounted predicate
      it->slots.push_back(Slot::MakeIterator(srcIt));
      GcUnref(reinterpret_cast<GcHeader *>(srcIt));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_sum: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("sum() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      List *arr = nullptr;
      Iterator *iter = nullptr;
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        arr = val.GetObject()->listData;
      } else if (val.Type() == SlotIterator) {
        iter = val.GetIterator();
      } else {
        TypeError ex("sum() argument must be a list or iterator", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      if (arr != nullptr) {
        arr->FlushIntElements();
      }
      bool allInt = true;
      double floatSum = 0.0;
      int64_t intSum = 0;
      // Optional start value (Python semantics: sum(iterable, start)).
      if (argsSize == 2) {
        const auto &start = CurrentStack()[CurrentStack().Size() - 1];
        if (start.Type() == SlotInt) {
          intSum += start.GetInt();
        } else if (start.Type() == SlotFloat) {
          allInt = false;
          floatSum += start.GetFloat();
        } else {
          TypeError ex("sum() start value must be a number", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      }
      // Accumulate over a concrete list OR a lazy iterator (map/filter/
      // reversed/range/zip/enumerate...), matching Python's sum(iterable).
      auto accumulate = [&](const Slot &elem) {
        if (elem.Type() == SlotInt) {
          intSum += elem.GetInt();
        } else if (elem.Type() == SlotFloat) {
          allInt = false;
          floatSum += elem.GetFloat();
        } else {
          TypeError ex("sum() elements must be numbers", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
          throw ex;
        }
      };
      if (arr != nullptr) {
        Object *arrObj = val.GetObject();
        const bool sumTracked = ContainerTracked(reinterpret_cast<GcHeader *>(arrObj));
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (sumTracked) {
            NotifyContainerRead(arrObj, Slot::Int(static_cast<ssize_t>(i)));
          }
          accumulate(arr->elements[i]);
        }
      } else {
        try {
          Slot value;
          while (true) {
            LangSlot producedHandout;
            AdvanceIterator(iter, value, &producedHandout);
            GcCollector::TempRootGuard valueGuard(HandoutHeaderOf(producedHandout));
            accumulate(value);
            ConsumeIteratorProducedRef(producedHandout);
          }
        } catch (Exception &ex) {
          if (ex.className() != "StopIteration") {
            throw;
          }
        }
      }
      if (allInt) {
        resultSlot = Slot::Int(intSum);
      } else {
        resultSlot = Slot::Float(floatSum + static_cast<double>(intSum));
      }
      break;
    }
    case intrinsic::IntrinsicType_any: {
      if (argsSize != 1) {
        TypeError ex("any() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        List *arr = val.GetObject()->listData;
        arr->FlushIntElements();
        Object *arrObj = val.GetObject();
        const bool anyTracked = ContainerTracked(reinterpret_cast<GcHeader *>(arrObj));
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (anyTracked) {
            NotifyContainerRead(arrObj, Slot::Int(static_cast<ssize_t>(i)));
          }
          if (IsTruthy(arr->elements[i])) {
            resultSlot = Slot::Bool(true);
            break;
          }
        }
        if (resultSlot.Type() != SlotBool) {
          resultSlot = Slot::Bool(false);
        }
      } else {
        resultSlot = Slot::Bool(IsTruthy(val));
      }
      break;
    }
    case intrinsic::IntrinsicType_all: {
      if (argsSize != 1) {
        TypeError ex("all() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        List *arr = val.GetObject()->listData;
        arr->FlushIntElements();
        Object *arrObj = val.GetObject();
        const bool allTracked = ContainerTracked(reinterpret_cast<GcHeader *>(arrObj));
        bool allTrue = true;
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (allTracked) {
            NotifyContainerRead(arrObj, Slot::Int(static_cast<ssize_t>(i)));
          }
          if (!IsTruthy(arr->elements[i])) {
            allTrue = false;
            break;
          }
        }
        resultSlot = Slot::Bool(allTrue);
      } else {
        resultSlot = Slot::Bool(IsTruthy(val));
      }
      break;
    }
    case intrinsic::IntrinsicType_iter: {
      if (argsSize != 1) {
        TypeError ex("iter() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // iter() on an existing iterator is the identity (Python semantics).
      if (val.Type() == SlotIterator) {
        resultSlot = val;
        break;
      }
      // iter() on a generator object wraps its frame in an IteratorGenerator
      // so the iterator protocol (for-in, map/filter/zip/enumerate) can drive
      // it through AdvanceIterator.
      if (IsGeneratorObject(val)) {
        resultSlot = MakeGeneratorIteratorSlot(static_cast<Object *>(val.GetPtr()));
        break;
      }
      IteratorKind kind = IteratorInvalid;
      GcHeader *container = nullptr;
      GcHeader *snapshotRelease = nullptr;
      if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->listData != nullptr) {
          kind = IteratorList;
          container = reinterpret_cast<GcHeader *>(o->listData);
        } else if (o->dictData != nullptr) {
          kind = IteratorDict;
          container = reinterpret_cast<GcHeader *>(o->dictData);
        } else if (o->setData != nullptr) {
          kind = IteratorSet;
          container = reinterpret_cast<GcHeader *>(o->setData);
        } else if (o->weakContainerData != nullptr) {
          // Weak containers iterate a LIVE-ENTRY snapshot: prune, collect
          // the keys (or set members) into a fresh list, and iterate that -
          // the iterator owns the snapshot, so entries dying mid-loop stay
          // visible for the rest of the pass.
          List *snap = WeakContainerSnapshot(o);
          kind = IteratorList;
          container = reinterpret_cast<GcHeader *>(snap);
          snapshotRelease = reinterpret_cast<GcHeader *>(snap);
        }
      } else if (val.Type() == SlotString) {
        kind = IteratorStr;
        container = reinterpret_cast<GcHeader *>(val.GetString());
      } else if (val.Type() == SlotBytes) {
        kind = IteratorBytes;
        container = reinterpret_cast<GcHeader *>(val.GetBytes());
      }
      if (kind == IteratorInvalid) {
        TypeError ex(
          "iter() argument must be a list, dict, set, str, bytes or iterator, got: " + std::string(GetSlotTypeStr(val)),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      Object *iterOwner = nullptr;
      if (val.Type() == SlotObject) {
        iterOwner = val.GetObject();
      }
      Iterator *it = CreateIterator(kind, container, iterOwner);
      if (snapshotRelease != nullptr) {
        // The snapshot's construction bracket transfers to nothing: the
        // iterator took its own hold on the list above.
        GcUnref(snapshotRelease);
      }
      GcRef(reinterpret_cast<GcHeader *>(it));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_next: {
      if (argsSize != 1) {
        TypeError ex("next() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // next() on a generator object steps it directly (no wrapper needed).
      if (IsGeneratorObject(val)) {
        resultSlot = DriveGeneratorStep(static_cast<Object *>(val.GetPtr())->generatorHf);
        break;
      }
      if (val.Type() != SlotIterator) {
        TypeError ex("next() argument must be an iterator, got: " + std::string(GetSlotTypeStr(val)),
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      LangSlot producedHandout;
      AdvanceIterator(val.GetIterator(), resultSlot, &producedHandout);
      GcCollector::TempRootGuard valueGuard(HandoutHeaderOf(producedHandout));
      ConsumeIteratorProducedRef(producedHandout);
      break;
    }
    case intrinsic::IntrinsicType_callable: {
      if (argsSize != 1) {
        TypeError ex("callable() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      bool isCallable = (val.Type() == SlotIntrinsic || val.Type() == SlotFunction || val.Type() == SlotNativeFunc ||
                         val.Type() == SlotGraph || val.Type() == SlotClass);
      resultSlot = Slot::Bool(isCallable);
      break;
    }
    case intrinsic::IntrinsicType_dir: {
      if (argsSize != 1) {
        TypeError ex("dir() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      Object *namesObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(namesObj));
      GcCollector::TempRootGuard namesObjGuard(reinterpret_cast<GcHeader *>(namesObj));
      namesObj->className = "list";
      namesObj->classCodeIndex = 0;
      List *namesData = GcNew<List>();
      namesObj->SetListData(namesData);
      namesData->intMode = false;
      if (val.Type() == SlotException) {
        // Exception objects expose their metadata attributes plus the typed
        // extension attributes (the same surface e.<name> reads).
        auto *ex = val.GetException();
        if (ex != nullptr) {
          static const char *const kExceptionAttrs[] = {"message", "filename",  "lineno", "colStart",
                                                        "colLen",  "className", "stack"};
          for (const char *name : kExceptionAttrs) {
            namesData->elements.push_back(Slot::InternedString(stringPool_.Intern(name)));
          }
          for (const auto &attr : ex->extAttrs) {
            namesData->elements.push_back(Slot::InternedString(stringPool_.Intern(attr.first)));
          }
        }
      } else if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          LazyPopulateAttrs(o, codes_[o->classCodeIndex]);
        }
        // private member names are stripped from the
        // enumeration for external callers (same ownership rule as getattr).
        const bool hidePrivate = !IsInternalObjectAccess(o);
        auto it = o->attrs.begin();
        auto itEnd = o->attrs.end();
        for (; it != itEnd; ++it) {
          if (it.Value().Type() == SlotInvalid) {
            continue;
          }
          const std::string &name = NameFromId(it.Key());
          if (hidePrivate && !name.empty() && name[0] == '_') {
            continue;
          }
          namesData->elements.push_back(Slot::InternedString(stringPool_.Intern(name)));
        }
        // Method surface: runtime-linked inherited methods resolve through
        // the flat method table (same-module methods are cloned into the
        // instance slots at construction and were enumerated above). Entries
        // already visible in the attrs hash are skipped, and external
        // enumeration keeps stripping `_` private names - the same rule the
        // attribute read applies.
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          ContainerGuard containerGuard(*this);
          const auto &flatMethods = codes_[o->classCodeIndex].methodTableFlat;
          for (auto mit = flatMethods.begin(); mit != flatMethods.end(); ++mit) {
            const std::string &methodName = NameFromId(mit.Key());
            if (hidePrivate && !methodName.empty() && methodName[0] == '_') {
              continue;
            }
            if (o->attrs.Find(mit.Key()) != nullptr) {
              continue;
            }
            namesData->elements.push_back(Slot::InternedString(stringPool_.Intern(methodName)));
          }
        }
      }
      resultSlot = Slot::MakeObject(namesObj);
      GcUnref(reinterpret_cast<GcHeader *>(namesObj));
      break;
    }
    case intrinsic::IntrinsicType_vars: {
      if (argsSize != 1) {
        TypeError ex("vars() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      Object *dictObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(dictObj));
      GcCollector::TempRootGuard dictObjGuard(reinterpret_cast<GcHeader *>(dictObj));
      dictObj->className = "dict";
      dictObj->classCodeIndex = 0;
      Dict *dictData = GcNew<Dict>();
      dictObj->SetDictData(dictData);
      if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          LazyPopulateAttrs(o, codes_[o->classCodeIndex]);
        }
        // private member names are stripped from the
        // enumeration for external callers (same ownership rule as getattr).
        const bool hidePrivate = !IsInternalObjectAccess(o);
        auto it = o->attrs.begin();
        auto itEnd = o->attrs.end();
        for (; it != itEnd; ++it) {
          if (it.Value().Type() == SlotInvalid) {
            continue;
          }
          const std::string &name = NameFromId(it.Key());
          if (hidePrivate && !name.empty() && name[0] == '_') {
            continue;
          }
          // Snapshot values resolve weak-declared fields to their targets
          // like getattr does - gated on the class's weak declaration, so a
          // user-built weakref in an ordinary attribute snapshots the holder
          // itself; the entry copy owns its own reference and the upgraded
          // slot's unit releases with this local.
          Slot entryVal = WeakAttrOn(o, it.Key()) ? WeakAttrUnwrap(it.Value()) : it.Value();
          dictData->entries.Insert(Slot::InternedString(stringPool_.Intern(name)), entryVal);
        }
        // Method surface: runtime-linked inherited methods resolve through
        // the flat method table (same-module methods are cloned into the
        // instance slots at construction and were enumerated above) and
        // snapshot as the unbound function value the dot read hands out.
        // Entries already visible in the attrs hash are skipped, and
        // external enumeration keeps stripping `_` private names.
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          ContainerGuard containerGuard(*this);
          const auto &flatMethods = codes_[o->classCodeIndex].methodTableFlat;
          for (auto mit = flatMethods.begin(); mit != flatMethods.end(); ++mit) {
            const std::string &methodName = NameFromId(mit.Key());
            if (hidePrivate && !methodName.empty() && methodName[0] == '_') {
              continue;
            }
            if (o->attrs.Find(mit.Key()) != nullptr) {
              continue;
            }
            Slot methodValue;
            if (FindClassMethodValue(o, mit.Key(), methodValue)) {
              dictData->entries.Insert(Slot::InternedString(stringPool_.Intern(methodName)), methodValue);
            }
          }
        }
      }
      resultSlot = Slot::MakeObject(dictObj);
      GcUnref(reinterpret_cast<GcHeader *>(dictObj));
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrLifecycle: exit, registerExitHandler.
Slot VM::IntrLifecycle(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_exit: {
      // exit(code) throws SystemExit carrying .code (mirrors
      // sys.exit). Uncaught SystemExit terminates the process with `code`.
      if (argsSize > 1) {
        throw TypeError("exit() takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int code = 0;
      if (argsSize == 1) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
        // SPEC: exit(code) takes an int. The old path silently accepted a
        // float (1.9 -> 1) and turned bool/string arguments into exit code
        // 0, which read as a clean exit.
        if (arg.Type() != SlotInt) {
          throw TypeError("exit() code must be an int, got: " + std::string(GetSlotTypeStr(arg)), GetCurrentFileName(),
                          GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        code = static_cast<int>(arg.GetInt());
      }
      EmitEvent("exit_forced", "{\"code\":" + std::to_string(code) + ",\"file\":\"" + JsonEscape(GetCurrentFileName()) +
                                 "\",\"line\":" + std::to_string(GetCurrentLineno()) + "}");
      SystemExit err("SystemExit", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      err.setExtAttr("code", ExceptionAttrValue::FromInt(code));
      // Gated mode: exit() is the host's termination handle and cannot be
      // intercepted by script catch blocks (finally blocks still run, matching
      // the panic unwind semantics, but the uncaught path stays the SystemExit
      // flow so the .code exit-code contract is preserved).
      if (CapabilityGateEnabled()) {
        err.setUncatchable(true);
      }
      throw err;
    }
    case intrinsic::IntrinsicType_registerExitHandler: {
      // registerExitHandler(fn) registers a function to run at process exit
      // (normal return, SystemExit from exit(), or unhandled exception), before
      // GC release. Handlers run in LIFO order as fresh coroutines so they may
      // await; the result is discarded and an exception in one handler does not
      // prevent later handlers from running.
      if (argsSize != 1) {
        TypeError ex("registerExitHandler() takes exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotFunction) {
        TypeError ex("registerExitHandler() expects a function, got: " + std::string(GetSlotTypeStr(arg)),
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // Tag the registration with the module body that is executing: the
      // innermost CodeModule frame's namespace. A reload re-runs that body
      // and revokes the previous generation's body-level handlers, so the
      // re-executed registerExitHandler replaces rather than accumulates.
      Object *ownerNs = nullptr;
      for (auto fit = E().frameStack_.rbegin(); fit != E().frameStack_.rend(); ++fit) {
        if (fit->type == CodeModule) {
          ownerNs = fit->moduleObject;
          break;
        }
      }
      uint64_t nsGen = 0;
      if (ownerNs != nullptr) {
        auto genIt = exitHandlerGenByNs_.find(ownerNs);
        nsGen = genIt != exitHandlerGenByNs_.end() ? genIt->second : 0;
      }
      exitHandlers_.push_back(ExitHandlerEntry{arg, ownerNs, nsGen});
      resultSlot = Slot::Void();
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrSync: waitGroup, waitAll, waitAny, channel, channelSelect, panic, recover, mutex, atomic, coScope, coroutines.
Slot VM::IntrSync(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_waitGroup: {
      Object *wgObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(wgObj));
      wgObj->className = "waitGroup";
      wgObj->classCodeIndex = 0;
      wgObj->waitData = new WaitGroupData();
      RegisterSyncPayload(wgObj);
      resultSlot = Slot::MakeObject(wgObj);
      GcUnref(reinterpret_cast<GcHeader *>(wgObj));
      break;
    }
    case intrinsic::IntrinsicType_waitAll: {
      resultSlot = IntrinsicWaitAll(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_waitAny: {
      resultSlot = IntrinsicWaitAny(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_channel: {
      if (argsSize > 1) {
        throw TypeError("channel([cap]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int64_t cap = 0;
      if (argsSize == 1) {
        const Slot &capSlot = CurrentStack().Back();
        if (!capSlot.IsInt()) {
          throw TypeError("cap must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                          GetCurrentColLen());
        }
        cap = capSlot.GetInt();
        if (cap < 0) {
          throw ValueError("cap must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
        }
      }
      ChannelData *data = new ChannelData();
      data->cap = static_cast<size_t>(cap);
      Object *chanObj = GcNew<Object>();
      RegisterSyncPayload(chanObj);
      GcRef(reinterpret_cast<GcHeader *>(chanObj));
      chanObj->className = "channel";
      chanObj->classCodeIndex = 0;
      chanObj->chanData = data;
      resultSlot = Slot::MakeObject(chanObj);
      GcUnref(reinterpret_cast<GcHeader *>(chanObj));
      break;
    }
    case intrinsic::IntrinsicType_channelSelect: {
      resultSlot = IntrinsicChannelSelect(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_panic: {
      if (argsSize != 1) {
        throw TypeError("panic(value) requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      IntrinsicPanic(CurrentStack().Back());
      break;
    }
    case intrinsic::IntrinsicType_recover: {
      if (argsSize != 0) {
        throw TypeError("recover() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      resultSlot = IntrinsicRecover();
      break;
    }
    case intrinsic::IntrinsicType_mutex: {
      if (argsSize != 0) {
        throw TypeError("mutex() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      {
        Object *m = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(m));
        m->className = "mutex";
        m->classCodeIndex = 0;
        m->mutexData = new MutexData();
        RegisterSyncPayload(m);
        resultSlot = Slot::MakeObject(m);
        GcUnref(reinterpret_cast<GcHeader *>(m));
      }
      break;
    }
    case intrinsic::IntrinsicType_atomic: {
      int64_t init = 0;
      if (argsSize > 1) {
        throw TypeError("atomic([v]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (argsSize == 1) {
        const Slot &v = CurrentStack().Back();
        if (!v.IsInt()) {
          throw TypeError("atomic initial value must be an int", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        init = v.GetInt();
      }
      {
        Object *a = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(a));
        a->className = "atomic";
        a->classCodeIndex = 0;
        a->atomicData = new AtomicData();
        RegisterSyncPayload(a);
        a->atomicData->value.store(init, std::memory_order_release);
        resultSlot = Slot::MakeObject(a);
        GcUnref(reinterpret_cast<GcHeader *>(a));
      }
      break;
    }
    case intrinsic::IntrinsicType_coScope: {
      if (argsSize != 0) {
        throw TypeError("coScope() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      {
        Object *sc = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(sc));
        sc->className = "coScope";
        sc->classCodeIndex = 0;
        sc->scopeData = new ScopeData();
        RegisterSyncPayload(sc);
        resultSlot = Slot::MakeObject(sc);
        GcUnref(reinterpret_cast<GcHeader *>(sc));
      }
      break;
    }
    case intrinsic::IntrinsicType_coroutines: {
      if (argsSize != 0) {
        throw TypeError("coroutines() takes no arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      {
        List *out = GcNew<List>();
        GcCollector::TempRootGuard outGuard(reinterpret_cast<GcHeader *>(out));
        out->intMode = false;
        Object *outObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(outObj));
        outObj->className = "list";
        outObj->classCodeIndex = 0;
        outObj->SetListData(out);
        DrainPendingWakes();
        std::vector<HeapFrame *> seen;
        auto pushCoro = [&](HeapFrame *hf) {
          if (hf == nullptr || hf == mainCoro_ || hf->isGenerator) {
            return;
          }
          if (hf->state == CORO_DONE) {
            return;
          }
          for (HeapFrame *s : seen) {
            if (s == hf) {
              return;
            }
          }
          seen.push_back(hf);
          out->elements.push_back(Slot::Coro(hf));
        };
        for (HeapFrame *hf : readyQueue_) {
          pushCoro(hf);
        }
        // Parallel runtime: scheduler-owned runnable coroutines live in the
        // scheduler queue, not readyQueue_; merge them (snapshot under the
        // scheduler lock). Completed coroutines are not tracked.
        if (sched_ != nullptr) {
          std::vector<HeapFrame *> snapshot;
          {
            std::lock_guard<std::mutex> lock(sched_->mu_);
            snapshot.assign(sched_->globalQueue_.begin(), sched_->globalQueue_.end());
            for (const auto &dq : sched_->localQueues_) {
              snapshot.insert(snapshot.end(), dq.begin(), dq.end());
            }
          }
          for (HeapFrame *hf : snapshot) {
            pushCoro(hf);
          }
        }
        // Parked coroutines: every CoroBlock park registers in
        // nativeParkedCoros_ (channel/mutex/waitGroup/select/sleep waits,
        // native module I/O, stdin/stdout blocking). Without this registry
        // the WAITING side of the coroutine population is invisible - a
        // leaked coroutine parked forever on a primitive never shows up in
        // a runnable-only snapshot (Go's NumGoroutine counts blocked
        // goroutines; issue-class gap found by the coro audit).
        {
          std::lock_guard<std::mutex> lock(parkedCorosMutex_);
          for (HeapFrame *hf : nativeParkedCoros_) {
            pushCoro(hf);
          }
        }
        // Observers parked on a result wait (MnParkForResult) register only
        // in their target's resultWaiters: harvest them transitively from
        // the already-collected frames. Waiter lists mutate under the
        // scheduler lock in the parallel runtime.
        if (sched_ != nullptr) {
          std::vector<HeapFrame *> frontier(seen);
          for (size_t depth = 0; depth < 8 && !frontier.empty(); ++depth) {
            std::vector<HeapFrame *> next;
            {
              std::lock_guard<std::mutex> lock(sched_->mu_);
              for (HeapFrame *hf : frontier) {
                for (HeapFrame *w : hf->resultWaiters) {
                  if (w == nullptr || w == mainCoro_ || w->state == CORO_DONE || w->isGenerator) {
                    continue;
                  }
                  bool known = false;
                  for (HeapFrame *s : seen) {
                    if (s == w) {
                      known = true;
                      break;
                    }
                  }
                  if (!known) {
                    seen.push_back(w);
                    out->elements.push_back(Slot::Coro(w));
                    next.push_back(w);
                  }
                }
              }
            }
            frontier = std::move(next);
          }
        }
        Slot r = Slot::MakeObject(outObj);
        GcUnref(reinterpret_cast<GcHeader *>(outObj));
        resultSlot = r;
      }
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// IntrAttr: isinstance, hasattr, getattr, setattr, delattr.
Slot VM::IntrAttr(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot) {
  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_isinstance: {
      if (argsSize != 2) {
        TypeError ex("isinstance() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &typeSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      const char *objType = GetSlotTypeStr(obj);
      bool match = false;
      const char *typeName = nullptr;
      if (typeSlot.Type() == SlotString) {
        TypeError ex("isinstance() second argument must be a type descriptor", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      } else if (typeSlot.Type() == SlotTypeType) {
        // The descriptor wraps the interned type-name object; c_str() reads
        // it without building a temporary std::string.
        typeName = typeSlot.GetString() != nullptr ? typeSlot.GetString()->c_str() : nullptr;
      } else if (typeSlot.Type() == SlotClass) {
        // Class-object argument (isinstance(d, Dog)): the class object and
        // the instance both carry class code indexes, so exact and inherited
        // matches resolve by index without building type-name strings. The
        // name-based resolution below stays as the fallback for values that
        // have no class code entry of their own.
        size_t typeCodeIdx =
          typeSlot.GetCallable() != nullptr ? static_cast<size_t>(typeSlot.GetCallable()->codeIndex) : 0;
        if (typeCodeIdx > 0 && typeCodeIdx < codes_.size() && codes_[typeCodeIdx].type == CodeClass) {
          if (obj.Type() == SlotObject) {
            Object *o = obj.GetObject();
            if (o->classCodeIndex == typeCodeIdx) {
              match = true;
            } else if (o->className == codes_[typeCodeIdx].name) {
              // Same-name records without their own class code entry (the
              // native container/weak shapes carry a literal class name).
              match = true;
            } else if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size() &&
                       codes_[o->classCodeIndex].type == CodeClass) {
              // Subclass walk: a class instance passes isinstance of any
              // ancestor (SPEC builtin table: "t or one of its subclasses").
              // Walk resolved code indexes; the chain resolver is cross-module
              // aware (base bindings live in the defining module's namespace
              // attrs).
              std::vector<size_t> toSearch{o->classCodeIndex};
              std::set<size_t> visited;
              while (!match && !toSearch.empty()) {
                size_t cur = toSearch.back();
                toSearch.pop_back();
                if (!visited.insert(cur).second) {
                  continue;
                }
                if (cur == typeCodeIdx) {
                  match = true;
                  break;
                }
                for (const auto &baseName : codes_[cur].baseClassNames) {
                  size_t baseIdx = FindBaseClassCodeIndex(cur, baseName);
                  if (baseIdx != SIZE_MAX) {
                    toSearch.push_back(baseIdx);
                  }
                }
              }
            }
          } else {
            typeName = codes_[typeCodeIdx].name.c_str();
          }
        }
      } else if (typeSlot.Type() == SlotIntrinsic) {
        // Map intrinsic type enum to type name string
        intrinsic::IntrinsicType itype = typeSlot.GetIntrinsic();
        switch (itype) {
          case intrinsic::IntrinsicType_bool:
            typeName = "bool";
            break;
          case intrinsic::IntrinsicType_int:
            typeName = "int";
            break;
          case intrinsic::IntrinsicType_float:
            typeName = "float";
            break;
          case intrinsic::IntrinsicType_str:
            typeName = "str";
            break;
          case intrinsic::IntrinsicType_bytes:
            typeName = "bytes";
            break;
          case intrinsic::IntrinsicType_list:
            typeName = "list";
            break;
          case intrinsic::IntrinsicType_set:
            typeName = "set";
            break;
          case intrinsic::IntrinsicType_dict:
            typeName = "dict";
            break;
          case intrinsic::IntrinsicType_tensor:
            typeName = "tensor";
            break;
          case intrinsic::IntrinsicType_void:
            typeName = "void";
            break;
          case intrinsic::IntrinsicType_type:
            typeName = "type";
            break;
          default:
            typeName = "intrinsic";
            break;
        }
      }
      if (typeName != nullptr) {
        match = (strcmp(objType, typeName) == 0);
        if (!match && obj.Type() == SlotObject) {
          Object *o = obj.GetObject();
          match = (o->className == typeName);
          // Subclass walk: a class instance passes isinstance of any ancestor
          // (SPEC builtin table: "t or one of its subclasses"). The chain is
          // resolved cross-module aware (base bindings live in the defining
          // module's namespace attrs).
          if (!match && o->classCodeIndex > 0 && o->classCodeIndex < codes_.size() &&
              codes_[o->classCodeIndex].type == CodeClass) {
            std::vector<size_t> toSearch{o->classCodeIndex};
            std::set<size_t> visited;
            while (!match && !toSearch.empty()) {
              size_t cur = toSearch.back();
              toSearch.pop_back();
              if (!visited.insert(cur).second) {
                continue;
              }
              if (codes_[cur].name == typeName) {
                match = true;
                break;
              }
              for (const auto &baseName : codes_[cur].baseClassNames) {
                size_t baseIdx = FindBaseClassCodeIndex(cur, baseName);
                if (baseIdx != SIZE_MAX) {
                  toSearch.push_back(baseIdx);
                }
              }
            }
          }
        }
        if (!match && obj.Type() == SlotException) {
          match = IsExceptionSubclassOf(obj.GetException()->className, typeName);
        }
      }
      resultSlot = Slot::Bool(match);
      break;
    }
    case intrinsic::IntrinsicType_hasattr: {
      if (argsSize != 2) {
        TypeError ex("hasattr() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("hasattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      bool found = false;
      if (obj.Type() == SlotException) {
        // Exception objects expose their metadata attributes plus the typed
        // extension attributes (the same surface e.<name> reads).
        auto *ex = obj.GetException();
        if (ex != nullptr) {
          static const char *const kExceptionAttrs[] = {"message", "filename",  "lineno", "colStart",
                                                        "colLen",  "className", "stack"};
          for (const char *name : kExceptionAttrs) {
            if (std::strcmp(attrName, name) == 0) {
              found = true;
              break;
            }
          }
          if (!found) {
            found = ex->extAttrs.count(attrName) > 0;
          }
        }
      } else if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // private members are outside the reflection
        // surface for external callers. The boolean probe reports them as
        // absent so existence itself does not leak (same soft form as
        // getattr's default).
        if (!(attrName[0] == '_' && !IsInternalObjectAccess(o))) {
          found = HasObjectAttr(o, attrName);
        }
      }
      resultSlot = Slot::Bool(found);
      break;
    }
    case intrinsic::IntrinsicType_getattr: {
      // getattr(obj, name [, default])
      if (argsSize < 2 || argsSize > 3) {
        TypeError ex("getattr() requires 2 or 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("getattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotException) {
        // Exception objects: the metadata attributes and the typed extension
        // attributes; an unknown name follows the two/three-arg contract.
        auto *ex = obj.GetException();
        std::string missing;
        bool have = true;
        if (ex != nullptr) {
          if (attrName == std::string("message")) {
            resultSlot = Slot::InternedString(stringPool_.Intern(ex->message));
          } else if (attrName == std::string("filename")) {
            resultSlot = Slot::InternedString(stringPool_.Intern(ex->filename));
          } else if (attrName == std::string("lineno")) {
            resultSlot = Slot::Int(ex->lineno);
          } else if (attrName == std::string("colStart")) {
            resultSlot = Slot::Int(ex->colStart);
          } else if (attrName == std::string("colLen")) {
            resultSlot = Slot::Int(ex->colLen);
          } else if (attrName == std::string("className")) {
            resultSlot = Slot::InternedString(
              stringPool_.Intern(ex->className.empty() ? std::string("exception") : ex->className));
          } else if (attrName == std::string("stack")) {
            resultSlot = ExceptionStackToSlots(ex->stack);
          } else {
            auto it = ex->extAttrs.find(attrName);
            if (it != ex->extAttrs.end()) {
              const ExceptionAttrValue &v = it->second;
              switch (v.kind) {
                case ExceptionAttrValue::INT:
                  resultSlot = Slot::Int(v.intVal);
                  break;
                case ExceptionAttrValue::FLOAT:
                  resultSlot = Slot::Float(v.floatVal);
                  break;
                case ExceptionAttrValue::STR:
                  resultSlot = Slot::InternedString(stringPool_.Intern(v.strVal));
                  break;
              }
            } else {
              have = false;
              missing = std::string("exception has no attribute '") + attrName + "'";
            }
          }
        } else {
          have = false;
          missing = std::string("exception has no attribute '") + attrName + "'";
        }
        if (!have) {
          if (argsSize == 3) {
            resultSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
          } else {
            AttributeError ex(missing, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
            throw ex;
          }
        }
      } else if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        Slot val;
        // private members are invisible to external
        // reflection. The default (probing) form yields the default; the
        // direct form raises like the attribute instructions do.
        if (attrName[0] == '_' && !IsInternalObjectAccess(o)) {
          if (argsSize == 3) {
            resultSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
          } else {
            CheckPrivateAccess(o, attrName);
          }
        } else if (FindObjectAttr(o, attrName, val)) {
          // Reflection reads resolve weak-declared fields to their target,
          // matching the dot-read path; a dead target reads void. The gate
          // is the class's weak declaration: a user-built weakref stored in
          // an ordinary attribute reads back the holder itself, the same
          // answer the dot read gives.
          resultSlot = WeakAttrOn(o, InternName(attrName)) ? WeakAttrUnwrap(val) : val;
        } else if (argsSize == 3) {
          resultSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
        } else {
          AttributeError ex(
            std::string("class '") + codes_[o->classCodeIndex].name + "' has no attribute '" + attrName + "'",
            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      } else {
        TypeError ex(std::string("getattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      break;
    }
    case intrinsic::IntrinsicType_setattr: {
      if (argsSize != 3) {
        TypeError ex("setattr() requires exactly 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      const auto &valSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("setattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // Same guard as the attribute store instruction: external private
        // writes are rejected instead of corrupting internal state.
        CheckPrivateAccess(o, attrName);
        SetObjectAttr(o, attrName, valSlot);
      } else {
        TypeError ex(std::string("setattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_delattr: {
      if (argsSize != 2) {
        TypeError ex("delattr() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("delattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // Same guard as the attribute instructions: external private removal
        // is rejected rather than silently succeeding on internal state.
        CheckPrivateAccess(o, attrName);
        if (!DelObjectAttr(o, attrName)) {
          AttributeError ex(
            std::string("class '") + codes_[o->classCodeIndex].name + "' has no attribute '" + attrName + "'",
            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      } else {
        TypeError ex(std::string("delattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::Void();
      break;
    }
    default:
      break;
  }
  return resultSlot;
}

// Call an ops.xxx.
void VM::IntrinsicPanic(const Slot &value) {
  // The payload rides the exception's value slot; recover() returns it via
  // the routed ExceptionInfo payload.
  RuntimeError err("panic: " + ToString(value), GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                   GetCurrentColLen(), value);
  err.setPanic(true);
  throw err;
}

Slot VM::IntrinsicRecover() {
  // Consumes the in-flight panic (E().thrownValue_ carries it during unwinding)
  // and returns its payload; void when no panic is in flight. The finally
  // landing pad's bare re-throw observes the cleared E().thrownValue_ and
  // resumes normal flow (E().panicRecovered_ gate in InstThrow).
  if (E().thrownValue_.Type() == SlotException) {
    auto *info = E().thrownValue_.GetException();
    if (info != nullptr && info->panic) {
      E().panicRecovered_ = true;
      Slot payload = info->payload;
      E().thrownValue_ = Slot();
      return payload;
    }
  }
  return Slot::Void();
}

}  // namespace vm
}  // namespace lang
