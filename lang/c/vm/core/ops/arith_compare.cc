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

// Arithmetic and comparison instructions: binary add/sub/mul/div/mod,
// bitwise and shifts, unary ops, the shared CompareSlots and the
// generic compare instruction, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"

#include <cmath>

namespace lang {
namespace vm {

void VM::InstBinaryAdd(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary + (Add)", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.IsInt() && rhs.IsInt()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetInt();
    // Unsigned add: well-defined two's-complement wraparound (signed overflow is UB).
    auto res = static_cast<int64_t>(static_cast<uint64_t>(lhsVal) + static_cast<uint64_t>(rhsVal));
    Slot slot = Slot::Int(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsDouble() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetFloat();
    auto res = lhsVal + rhsVal;
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsInt() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetFloat();
    auto res = ((double)lhsVal) + rhsVal;
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsDouble() && rhs.IsInt()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetInt();
    auto res = lhsVal + ((double)rhsVal);
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsObject() && lhs.GetPtr() != nullptr && static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    GcGuard _g;
    Object *srcObj = static_cast<Object *>(lhs.GetPtr());
    List *srcData = srcObj->listData;
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard2(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);

    // Concatenate into a freshly reserved buffer sized to the exact result so
    // the growing buffer never reallocates (avoids copy-then-grow churn that
    // otherwise doubles capacity and throws every freed buffer at the global
    // allocator, which ASan quarantines).
    bool rhsIsList =
      rhs.IsObject() && rhs.GetPtr() != nullptr && static_cast<Object *>(rhs.GetPtr())->listData != nullptr;
    List *rhsData = rhsIsList ? static_cast<Object *>(rhs.GetPtr())->listData : nullptr;
    // The concatenation reads every element of BOTH sides to build the new
    // list: tracked containers fire per-element read events before the copy.
    srcData->FlushIntElements();
    if (ContainerTracked(reinterpret_cast<GcHeader *>(srcObj))) {
      NotifyContainerContentRead(srcObj);
    }
    if (rhsIsList && ContainerTracked(reinterpret_cast<GcHeader *>(rhs.GetPtr()))) {
      NotifyContainerContentRead(static_cast<Object *>(rhs.GetPtr()));
    }
    bool intModeResult = srcData->intMode && (!rhsIsList ? rhs.IsInt() : rhsData->intMode);
    if (intModeResult) {
      size_t total = srcData->intElements.size() + (rhsIsList ? rhsData->intElements.size() : 1);
      newData->intElements.reserve(total);
      newData->intElements.insert(newData->intElements.end(), srcData->intElements.begin(), srcData->intElements.end());
      if (rhsIsList) {
        newData->intElements.insert(newData->intElements.end(), rhsData->intElements.begin(),
                                    rhsData->intElements.end());
      } else {
        newData->intElements.push_back(rhs.GetInt());
      }
    } else {
      newData->intMode = false;
      size_t total = srcData->Len() + (rhsIsList ? rhsData->Len() : 1);
      newData->elements.reserve(total);
      if (srcData->intMode) {
        for (int64_t v : srcData->intElements) {
          newData->elements.emplace_back(Slot::Int(v));
        }
      } else {
        newData->elements.insert(newData->elements.end(), srcData->elements.begin(), srcData->elements.end());
      }
      if (rhsIsList) {
        if (rhsData->intMode) {
          for (int64_t v : rhsData->intElements) {
            newData->elements.emplace_back(Slot::Int(v));
          }
        } else {
          newData->elements.insert(newData->elements.end(), rhsData->elements.begin(), rhsData->elements.end());
        }
      } else {
        newData->elements.push_back(rhs);
      }
    }
    Slot slot = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    LOG_D << "result: list + " << ToString(rhs) << " = list[" << newData->Len() << "]";
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsBytes() && rhs.IsBytes()) {
    GcGuard _g;
    // Bytes concatenation (bytes follow Python 3 semantics).
    // Slab-routed buffer like the str fast path so looped concat reuses
    // buffers instead of churning the global allocator.
    GcBytes *lb = lhs.GetBytes();
    GcBytes *rb = rhs.GetBytes();
    GcStrData result;
    result.reserve((lb != nullptr ? lb->ByteLen() : 0) + (rb != nullptr ? rb->ByteLen() : 0));
    if (lb != nullptr) {
      result.append(lb->data.data(), lb->ByteLen());
    }
    if (rb != nullptr) {
      result.append(rb->data.data(), rb->ByteLen());
    }
    GcBytes *nb = GcNew<GcBytes>(std::move(result));
    Slot slot = Slot::Bytes(nb);
    LOG_D << "result: bytes[" << (lb != nullptr ? lb->ByteLen() : 0) << "] + bytes["
          << (rb != nullptr ? rb->ByteLen() : 0) << "]";
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsString() && rhs.IsString()) {
    GcGuard _g;
    // Direct concatenation without stringstream or interning hash lookup.
    // GcStrData routes the buffer through the slab so repeated concat in a
    // loop reuses buffers instead of churning the global allocator (which,
    // under ASan, keeps every freed buffer in its quarantine).
    const size_t lhsBytes = GetSlotStrLen(lhs);
    GcStrData result;
    result.reserve(lhsBytes + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    // Both operands are string slots: the result's codepoint count is the
    // exact sum of the operands' carried counts (valid + valid is valid, and
    // counts are additive) - skip the O(result) revalidation walk. Operands
    // carrying raw invalid bytes break additivity (their bytes can join into
    // a valid sequence across the concat boundary), so those keep the
    // validating constructor.
    GcString *gs =
      (SlotStrHasInvalidBytes(lhs) || SlotStrHasInvalidBytes(rhs))
        ? stringPool_.StoreUnique(std::move(result))
        : stringPool_.StoreUniqueTrusted(std::move(result), GetSlotCodepointCount(lhs) + GetSlotCodepointCount(rhs));
    Slot slot = Slot::String(gs);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    // Mixed str+non-str addition is a TypeError (no implicit
    // concatenation) - "1 + \"s\"" must not silently produce "1s".
    if (lhs.IsString() || rhs.IsString()) {
      throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                        "' cannot be added; use str(x) for explicit conversion",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    throw TypeError(
      "only support int, float or string "
      "binary operation[+], but got {" +
        ToString(lhs) + ", " + ToString(rhs) + "}.",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

BINARY_OP(Sub, -)  // VM::InstBinarySub
BINARY_OP(Mul, *)  // VM::InstBinaryMul
BINARY_OP(Div, /)  // VM::InstBinaryDiv

// Modulo operation - special handling for float types (requires fmod)
void VM::InstBinaryMod(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary mod", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());

  Slot slot;
  if (lhs.IsInt() && rhs.IsInt()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetInt();
    if (rhsVal == 0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    // Guard INT64_MIN % -1, which would otherwise raise SIGFPE (UB in C++).
    slot = Slot::Int((lhsVal == std::numeric_limits<int64_t>::min() && rhsVal == -1) ? 0 : lhsVal % rhsVal);
  } else if (lhs.IsDouble() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetFloat();
    if (rhsVal == 0.0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod(lhsVal, rhsVal));
  } else if (lhs.IsInt() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetFloat();
    if (rhsVal == 0.0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod((double)lhsVal, rhsVal));
  } else if (lhs.IsDouble() && rhs.IsInt()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetInt();
    if (rhsVal == 0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod(lhsVal, (double)rhsVal));
  } else {
    throw TypeError(
      "only support int or float modulo operation, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  LOG_D << "result: " << ToString(lhs) << " % " << ToString(rhs) << " = " << ToString(slot);
  CurrentStack().Back() = std::move(slot);
}

// Bitwise AND: lhs & rhs (int only)
void VM::InstBinaryBitwiseAnd(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary &", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() & rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " & " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise AND only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Bitwise OR: lhs | rhs (int only)
void VM::InstBinaryBitwiseOr(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary |", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() | rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " | " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise OR only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Bitwise XOR: lhs ^ rhs (int only)
void VM::InstBinaryBitwiseXor(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary ^", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() ^ rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " ^ " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise XOR only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Left shift: lhs << rhs (int only)
void VM::InstBinaryShiftLeft(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary <<", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    const int64_t shiftCount = rhs.GetInt();
    if (shiftCount < 0 || shiftCount > 63) {
      throw ValueError("shift count out of range for <<, expected 0..63, got: " + ToString(rhs), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Unsigned shift: left-shifting a negative value is UB in C++ (the shift
    // count is already validated above), so shift the two's-complement bits
    // and reinterpret - matching the VM's wrap-around int arithmetic.
    slot = Slot::Int(static_cast<int64_t>(static_cast<uint64_t>(lhs.GetInt()) << shiftCount));
    LOG_D << "result: " << ToString(lhs) << " << " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("left shift only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Right shift: lhs >> rhs (int only, arithmetic shift)
void VM::InstBinaryShiftRight(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary >>", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    const int64_t shiftCount = rhs.GetInt();
    if (shiftCount < 0 || shiftCount > 63) {
      throw ValueError("shift count out of range for >>, expected 0..63, got: " + ToString(rhs), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const int64_t value = lhs.GetInt();
    // Arithmetic right shift (sign-extending), implemented portably: C++
    // defines >> on negative values only as implementation-defined.
    const int64_t result = (value < 0) ? static_cast<int64_t>(~(~static_cast<uint64_t>(value) >> shiftCount))
                                       : static_cast<int64_t>(static_cast<uint64_t>(value) >> shiftCount);
    slot = Slot::Int(result);
    LOG_D << "result: " << ToString(lhs) << " >> " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("right shift only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Unary operations
UNARY_MINUS_OP()  // VM::InstUnaryMinus
UNARY_NOT_OP()    // VM::InstUnaryNot

// Call a function or graph by function/graph slot and argument slots, and
// create a new frame. The first(reverse stack) slot is function/graph object
// created by DefineFunc/DefineGraph instruction. The left slot is arguments.
void VM::InstUnaryTilde(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty for unary tilde.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot val = std::move(CurrentStack().Back());
  if (val.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(~val.GetInt());
    LOG_D << "unary tilde: ~" << ToString(val) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
    return;
  } else if (val.Type() == SlotObject && val.GetPtr() != nullptr) {
    Object *srcObj = static_cast<Object *>(val.GetPtr());
    if (srcObj->listData != nullptr) {
      List *srcData = srcObj->listData;
      if (srcData->intMode) {
        srcData->FlushIntElements();
      }
      // The reversed copy reads every element of the source: tracked
      // containers fire per-element read events.
      for (size_t revIdx = 0; revIdx < srcData->elements.size(); ++revIdx) {
        NotifyContainerRead(srcObj, Slot::Int(static_cast<ssize_t>(revIdx)));
      }
      Object *newObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(newObj));
      auto &gc = GcCollector::instance();
      gc.AddTempRoot(reinterpret_cast<GcHeader *>(newObj));
      newObj->className = "list";
      newObj->classCodeIndex = 0;
      List *newData = GcNew<List>();
      newObj->SetListData(newData);
      if (srcData->intMode) {
        newData->intElements.reserve(srcData->intElements.size());
        for (auto it = srcData->intElements.rbegin(); it != srcData->intElements.rend(); ++it) {
          newData->intElements.push_back(*it);
        }
      } else {
        newData->intMode = false;
        newData->elements.reserve(srcData->elements.size());
        for (auto it = srcData->elements.rbegin(); it != srcData->elements.rend(); ++it) {
          newData->elements.push_back(*it);
        }
      }
      Slot result = Slot::MakeObject(newObj);
      gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(newObj));
      GcUnref(reinterpret_cast<GcHeader *>(newObj));
      LOG_D << "unary tilde: ~" << ToString(val) << " = reversed list[" << newData->Len() << "]";
      CurrentStack().Back() = std::move(result);
      return;
    }
  }
  throw TypeError("unary tilde only supports int or list, got: " + ToString(val), GetCurrentFileName(),
                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

__attribute__((unused)) COMPARE_OP(==) __attribute__((unused)) COMPARE_OP(!=) __attribute__((unused))
COMPARE_OP(>)                            // NOLINT(whitespace/operators)
  __attribute__((unused)) COMPARE_OP(<)  // NOLINT(whitespace/operators)
  __attribute__((unused)) COMPARE_OP(>=) __attribute__((unused)) COMPARE_OP(<=)

    bool CompareSlots(const Slot &lhs, const Slot &rhs, ssize_t compareOp) {
  // Hot path: both operands are inline Int47 - exact single-tag test +
  // branch-free decode, no heap-box branch on the common int-int compare.
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    auto l = lhs.GetInlineInt(), r = rhs.GetInlineInt();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    auto l = lhs.GetInt(), r = rhs.GetInt();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsDouble() && rhs.IsDouble()) {
    auto l = lhs.GetFloat(), r = rhs.GetFloat();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsInt() && rhs.IsDouble()) {
    auto l = static_cast<double>(lhs.GetInt()), r = rhs.GetFloat();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsDouble() && rhs.IsInt()) {
    auto l = lhs.GetFloat(), r = static_cast<double>(rhs.GetInt());
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsBool() && rhs.IsBool()) {
    auto l = lhs.GetBool(), r = rhs.GetBool();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsString() && rhs.IsString()) {
    GcString *ls = lhs.GetString();
    GcString *rs = rhs.GetString();
    // Same immutable string object: one pointer test answers equality and
    // ordering with no byte scan. This covers interned-vs-interned compares
    // of equal literals and any aliased runtime string.
    if (ls == rs) {
      switch (compareOp) {
        case OpId_Equal:
          return true;
        case OpId_NotEqual:
          return false;
        case OpId_GreaterThan:
          return false;
        case OpId_LessThan:
          return false;
        case OpId_GreaterEqual:
          return true;
        case OpId_LessEqual:
          return true;
        default:
          return false;
      }
    }
    // NUL-safe: compare the full byte ranges. string_view over
    // c_str() truncated at the first NUL, making chr(0) == "" true.
    std::string_view l(ls->data.data(), ls->data.size());
    std::string_view r(rs->data.data(), rs->data.size());
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsPtr() && rhs.IsPtr()) {
    switch (compareOp) {
      case OpId_Equal:
        return lhs.GetPtr() == rhs.GetPtr();
      case OpId_NotEqual:
        return lhs.GetPtr() != rhs.GetPtr();
      default:
        return false;
    }
  }
  // Fallback: the Slot comparison operators carry the full per-type
  // semantics - bytes memcmp ordering, bool ordering (false < true), and
  // ordering on same-tag non-scalars returning false. Delegating the
  // ordering ops keeps the fused compare-jump forms on one semantics with
  // the expression form instead of a local shape answering false where the
  // expression form answers per type.
  switch (compareOp) {
    case OpId_Equal:
      return lhs == rhs;
    case OpId_NotEqual:
      return lhs != rhs;
    case OpId_GreaterThan:
      return lhs > rhs;
    case OpId_LessThan:
      return lhs < rhs;
    case OpId_GreaterEqual:
      return lhs >= rhs;
    case OpId_LessEqual:
      return lhs <= rhs;
    default:
      return false;
  }
}

void VM::InstCompare(ssize_t offset) {
  LOG_D << "offset: " << offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for compare", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());

  bool res;
  try {
    switch (offset) {
      case OpId_Equal: {
        res = ValuesEqual(lhs, rhs);
        break;
      }
      case OpId_NotEqual: {
        res = !ValuesEqual(lhs, rhs);
        break;
      }
      case OpId_GreaterThan: {
        res = lhs > rhs;
        break;
      }
      case OpId_LessThan: {
        res = lhs < rhs;
        break;
      }
      case OpId_GreaterEqual: {
        res = lhs >= rhs;
        break;
      }
      case OpId_LessEqual: {
        res = lhs <= rhs;
        break;
      }
      default: {
        throw TypeError(std::string("not support to do [") + lexer::ToStr((OpId)offset) + "] compare between '" +
                          GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) + "'. {" + ToString(lhs) + ", " +
                          ToString(rhs) + "}.",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  } catch (std::runtime_error &ex) {
    throw TypeError(std::string("not support to do [") + lexer::ToStr((OpId)offset) + "] compare between '" +
                      GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) + "'. {" + ToString(lhs) + ", " +
                      ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Slot slot;
  slot = Slot::Bool(res);
  LOG_D << "condition: " << res;
  CurrentStack().Back() = std::move(slot);
}

// Change the pc to offset if the condition is true.

}  // namespace vm
}  // namespace lang
