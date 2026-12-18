#ifndef __ARRAY_ADAPTER_H__
#define __ARRAY_ADAPTER_H__

#include "lang_module.h"

// Module-level constructors
LangSlot ArrayNdarray(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayZeros(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayOnes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayEye(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayArange(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayZerosLike(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayOnesLike(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayLinspace(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayDiag(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayFull(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayIdentity(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ArrayFromBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// ndarray object methods
LangSlot NdArrayToList(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayMatmul(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayDot(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayTranspose(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayInverse(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayDet(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayAdd(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArraySub(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayMul(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayDiv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArraySum(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayMean(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayMax(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayMin(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayAbs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArraySqrt(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayReshape(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayNorm(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayFill(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayFlatten(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayCopy(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayAt(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArraySet(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayRow(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayCol(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayApply(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot NdArrayFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __ARRAY_ADAPTER_H__
