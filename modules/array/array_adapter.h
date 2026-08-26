#ifndef __ARRAY_ADAPTER_H__
#define __ARRAY_ADAPTER_H__

#include "lang_module.h"

// Module-level constructors
LangSlot ArrayNdarray(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayZeros(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayOnes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayEye(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayArange(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayZerosLike(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayOnesLike(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayLinspace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayDiag(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayFull(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayIdentity(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ArrayFromBytes(LangModuleApi *api, LangSlot *args, int argc);

// ndarray object methods
LangSlot NdArrayToList(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayMatmul(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayDot(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayTranspose(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayInverse(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayDet(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayAdd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArraySub(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayMul(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayDiv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArraySum(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayMean(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayMax(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayMin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayAbs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArraySqrt(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayReshape(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayNorm(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayTrace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayFill(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayFlatten(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayCopy(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayAt(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArraySet(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayRow(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayCol(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayApply(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NdArrayFinalize(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __ARRAY_ADAPTER_H__
