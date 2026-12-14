#ifndef __FS_ADAPTER_H__
#define __FS_ADAPTER_H__

#include "lang_module.h"

LangSlot FsOpen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsReadFile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsReadBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsWriteFile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsWriteBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsAppendFile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsExists(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsRemove(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsRemoveTree(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsRename(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsCopy(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsCopyTree(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsMkdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsRmdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsListdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsScanDir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsWalk(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsIsdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsIsfile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsIslink(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsSize(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsStat(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsWatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsWaitChange(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsUnwatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsRealpath(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsChmod(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsTouch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsIsWritable(LangModuleApi *api, LangSlot *args, int argc);

// File object methods
LangSlot FsFileRead(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileReadBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileWrite(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileWriteBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileClose(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileSeek(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileTell(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileReadline(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileReadlines(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileFlush(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileTruncate(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileFileno(LangModuleApi *api, LangSlot *args, int argc);
LangSlot FsFileIter(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __FS_ADAPTER_H__