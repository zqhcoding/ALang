#ifndef __FS_ADAPTER_H__
#define __FS_ADAPTER_H__

#include "lang_module.h"

LangSlot FsOpen(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsReadFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsWriteFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsAppendFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsExists(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsRemove(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsRemoveTree(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsRename(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsCopy(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsCopyTree(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsMkdir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsRmdir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsListdir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsScanDir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsWalk(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsIsdir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsIsfile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsIslink(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsSize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsStat(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsWatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsWaitChange(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsUnwatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsRealpath(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsChmod(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsTouch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsIsWritable(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// File object methods
LangSlot FsFileRead(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileClose(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileSeek(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileTell(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileReadline(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileReadlines(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileFlush(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileTruncate(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileFileno(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot FsFileIter(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __FS_ADAPTER_H__