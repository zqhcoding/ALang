#include "posix_compat.h"
#include "fs_watch.h"
#include "fs_adapter.h"
#include "fs_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <filesystem>
#include <system_error>
#include <unordered_set>
namespace fs = std::filesystem;
using lang::common::PathToU8;
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <sys/utime.h>
#define S_ISDIR(m) ((m) & _S_IFDIR)
#define S_ISREG(m) ((m) & _S_IFREG)
using lang::common::U8ToWide;
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <utime.h>
#include <pwd.h>
#endif
// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}
static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// NUL-terminated literal or buffer to a length-carried string slot. Lives
// outside the platform branch so the Windows branch sees it too.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, std::strlen(s)); }
// Park release callback (LangParkOpts::cleanup). VM shutdown invokes this
// for HeapFrames abandoned in WAITING state, detaching the coroutine side of
// the FsAsyncContext: the worker keeps its own reference until completion and
// the context is freed when the last reference drops.
static void FsCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  FsAsyncContextReleaseCoroRef(static_cast<FsAsyncContext *>(info->ctx));
}
// Shared onComplete for async fs work items. The completion is only posted
// while the coroutine side is alive; the work-item reference is dropped
// regardless, which frees the context once the coroutine side is gone too.
static void FsWorkerComplete(void *c) {
  auto *ac = (FsAsyncContext *)c;
  if (FsAsyncContextCoroAlive(ac)) {
    CoroCompletionHub::Instance().PostCompletion(
      [](void *c2) {
        auto *ac2 = (FsAsyncContext *)c2;
        auto *api = (LangModuleApi *)ac2->langApi;
        LangWakeOpts wakeOpts{};
        wakeOpts.structSize = sizeof(LangWakeOpts);
        wakeOpts.frame = ac2->langCoro;
        wakeOpts.ioContext = ac2;
        int delivered = LANG_WAKE_REJECTED;
        api->coro->Wake(api, &wakeOpts, &delivered);
      },
      c);
  }
  FsAsyncContextFree(ac);
}
// Park (the CoroBlockWithCleanup shape): yields the coroutine; the native
// function returns right after and re-enters through its resume branch on
// wake. A nested-native park refusal raises the pending RuntimeError at the
// call boundary - returning here lets that happen with no further VM calls.
static void FsParkAndYield(LangModuleApi *api, void *ioContext,
                           void (*cleanup)(LangModuleApi *, const LangParkInfo *)) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  opts.ioContext = ioContext;
  opts.cleanup = cleanup;
  int resumed = LANG_RESUMED;
  if (api->coro->Park(api, &opts, &resumed) != LANG_OK) {
    return;
  }
}
static FILE *PlatformFopen(const char *path, const char *mode) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  std::wstring wmode = U8ToWide(mode);
  return _wfopen(wpath.c_str(), wmode.c_str());
#else
  // A blocking FIFO open can be interrupted by a handled signal (the runtime
  // does not restart open(2) everywhere); retry EINTR so a wait-point-wrapped
  // open fails only on real errors.
  FILE *fp = nullptr;
  do {
    errno = 0;
    fp = fopen(path, mode);
  } while (fp == nullptr && errno == EINTR);
  return fp;
#endif
}
// Reject fs calls whose path arguments carry an embedded NUL byte. fs
// consumes every path as a C string, so such an argument would silently
// truncate onto the prefix path and land the operation on a target the
// caller never named (Python, Node, Go and Rust all refuse NUL paths).
// pathCount caps the judgment at the leading path slots - later non-string
// arguments (modes, flags) stay untouched. Throws ValueError and returns
// true when a NUL is found.
static bool FsPathArgsHaveNul(LangModuleApi *api, const char *fn, const LangSlot *args, int argc, int pathCount) {
  for (int i = 0; i < pathCount && i < argc; ++i) {
    const LangSlot &arg = args[i];
    if (arg.type != LANG_SLOT_STRING || arg.value.strVal == nullptr) {
      continue;
    }
    size_t len = arg.strLen != 0 ? arg.strLen : strlen(arg.value.strVal);
    if (memchr(arg.value.strVal, '\0', len) != nullptr) {
      std::string msg = std::string(fn) + ": path must not contain NUL bytes";
      RaiseErr(api, "ValueError", msg.c_str());
      return true;
    }
  }
  return false;
}
static int PlatformStat(const char *path, struct stat *st) {
#ifdef _WIN32
  struct _stat wst;
  std::wstring wpath = U8ToWide(path);
  int ret = _wstat(wpath.c_str(), &wst);
  if (ret == 0 && st != nullptr) {
    *st = {};
    st->st_mode = wst.st_mode;
    st->st_size = static_cast<off_t>(wst.st_size);
    st->st_mtime = wst.st_mtime;
  }
  return ret;
#else
  // EINTR is transient and POSIX-retryable; a delivered signal must not
  // turn a stat into a path error for the callers above.
  int ret = stat(path, st);
  int tries = 0;
  while (ret != 0 && errno == EINTR && tries < 16) {
    tries += 1;
    ret = stat(path, st);
  }
  return ret;
#endif
}
// Windows file attributes + Win32 timestamps: MSVCRT stat does not carry
// FILE_ATTRIBUTE_* and leaves st_ctime/st_atime at 0, so the platform-native
// hidden/system semantics and the creation/access/write times come from here.
// POSIX has no attribute channel (the dot prefix is an application-layer
// convention), so hidden/system stay false and the stat times stand.
struct PlatformFileInfo {
  bool hidden{false};
  bool system{false};
  bool timesValid{false};
  long long creationSec{0};
  long long creationNsec{0};
  long long accessSec{0};
  long long accessNsec{0};
  long long writeSec{0};
  long long writeNsec{0};
};
static PlatformFileInfo PlatformFileInfoOf(const char *path) {
  PlatformFileInfo info;
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  WIN32_FILE_ATTRIBUTE_DATA fad;
  if (GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &fad) != 0) {
    info.hidden = (fad.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
    info.system = (fad.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0;
    // FILETIME: 100ns units since 1601-01-01; split into Unix epoch seconds
    // plus the sub-second remainder.
    auto filetimeToUnix = [](const FILETIME &ft, long long *sec, long long *nsec) {
      long long ticks = (static_cast<long long>(ft.dwHighDateTime) << 32) | static_cast<long long>(ft.dwLowDateTime);
      ticks -= 116444736000000000LL;
      long long whole = ticks / 10000000LL;
      long long rem = ticks % 10000000LL;
      if (rem < 0) {
        rem += 10000000LL;
        whole -= 1;
      }
      *sec = whole;
      *nsec = rem * 100;
    };
    filetimeToUnix(fad.ftCreationTime, &info.creationSec, &info.creationNsec);
    filetimeToUnix(fad.ftLastAccessTime, &info.accessSec, &info.accessNsec);
    filetimeToUnix(fad.ftLastWriteTime, &info.writeSec, &info.writeNsec);
    info.timesValid = true;
  }
#endif
  return info;
}
// Write-access predicate backing fs.isWritable. POSIX answers with
// access(W_OK), which reflects the effective uid/gid (root passes even
// without w bits). Windows has no access(2) equivalent for this, so the
// read-only attribute stands in: writable iff FILE_ATTRIBUTE_READONLY is
// clear. A missing path is simply not writable -- the predicate never
// throws (same family as isDir/isFile).
static bool PlatformIsWritable(const char *path) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  DWORD attrs = GetFileAttributesW(wpath.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    return false;
  }
  return (attrs & FILE_ATTRIBUTE_READONLY) == 0;
#else
  if (access(path, W_OK) == 0) {
    return true;
  }
  // access(W_OK) fails for a 0200 directory when the search bit is missing
  // (path traversal needs x); the write intent is still readable from the
  // mode bits, which is what the predicate documents.
  struct stat st;
  if (stat(path, &st) == 0) {
    return (st.st_mode & S_IWUSR) != 0;
  }
  return false;
#endif
}
// Symlink probe on the raw path (no resolution): POSIX answers with
// lstat + S_ISLNK, Windows with the reparse-point attribute. Used by the
// removal path so deleting a link never follows it to its target.
static bool PlatformIsSymlink(const char *path) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  DWORD attrs = GetFileAttributesW(wpath.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  struct stat lst;
  return lstat(path, &lst) == 0 && S_ISLNK(lst.st_mode);
#endif
}
static void RaiseFsError(LangModuleApi *api, const char *typeName, const char *msg, const std::string &path);
static std::string ResolvePath(const char *path);
static std::string RootProbePath(const std::string &rawPath);
// Destructive tree operations (removeTree/copyTree) refuse a symbolic link
// at the path root. ResolvePath canonicalizes with weakly_canonical, which
// follows links, so an unguarded tree operation on a link root would land on
// the link's target tree: removeTree would delete it wholesale and copyTree
// would write into it, leaving the link itself behind as a dangling entry.
// POSIX tree tools refuse the same shape (Python shutil.rmtree raises on a
// symlink root); removing the link itself goes through removeFile, which
// unlinks without following. The probe judges the spelling the executor
// acts on (tilde-expanded, trailing separators and "." / ".." tail segments
// trimmed), so spelled variants of a link root cannot slip past a
// raw-spelling probe.
static bool RefuseSymlinkRoot(LangModuleApi *api, const std::string &rawPath, const char *opName) {
  std::string probePath = RootProbePath(rawPath);
  if (!PlatformIsSymlink(probePath.c_str())) {
    return false;
  }
  std::error_code ec;
  fs::path target = fs::weakly_canonical(fs::path(probePath), ec);
  std::string targetStr = ec ? probePath : target.string();
  std::string msg = std::string(opName) + ": refusing a symbolic link root (resolves to '" + targetStr +
                    "'); remove the link itself with removeFile";
  RaiseFsError(api, "OSError", msg.c_str(), rawPath);
  return true;
}
// Resolve the parent directory of a path while keeping the leaf component
// raw. rename acts on directory entries, so a symbolic link at the leaf must
// be moved as the link itself instead of being dereferenced into its target
// (rename(2) semantics; Python/Go/Node/Rust/Java all keep the link). The
// parent still resolves tilde expansion, relative segments and intermediate
// links, so the kernel sees a fully spelled-out directory plus the untouched
// leaf.
static std::string CanonicalParentKeepLeaf(const std::string &rawPath) {
  size_t leafPos;
#ifdef _WIN32
  leafPos = rawPath.find_last_of("/\\");
#else
  leafPos = rawPath.find_last_of('/');
#endif
  if (leafPos == std::string::npos) {
    std::string cwdParent = ResolvePath(".");
    if (cwdParent.empty()) {
      return rawPath;
    }
    return (cwdParent.back() == '/') ? cwdParent + rawPath : cwdParent + "/" + rawPath;
  }
  std::string parent = rawPath.substr(0, leafPos);
  std::string leaf = rawPath.substr(leafPos + 1);
  if (parent.empty()) {
    parent = "/";
  }
  std::string resolvedParent = ResolvePath(parent.c_str());
  if (resolvedParent.empty()) {
    return rawPath;
  }
  if (leaf.empty()) {
    return resolvedParent;
  }
  return (resolvedParent.back() == '/') ? resolvedParent + leaf : resolvedParent + "/" + leaf;
}
// Last Win32 error seen by a failing platform fs call (rename/remove/open
// family). The CRT collapses ERROR_SHARING_VIOLATION / ERROR_LOCK_VIOLATION
// into EACCES, but those mean "file in use" (transient - the holder's close
// releases it) rather than an ACL denial; the stored identity lets the
// errno mapping layer separate the two. Unused on POSIX.
#ifdef _WIN32
static thread_local DWORD t_lastFsWin32Error = 0;
#endif
// True when the failing call was a sharing/lock violation (Windows only).
static bool FsLastWin32SharingViolation() {
#ifdef _WIN32
  return t_lastFsWin32Error == ERROR_SHARING_VIOLATION || t_lastFsWin32Error == ERROR_LOCK_VIOLATION;
#else
  return false;
#endif
}
#ifdef _WIN32
// Win32 reports ERROR_ACCESS_DENIED both for a genuine ACL denial and for a
// path held open by another handle (the deletion/replacement block), so the
// raw error alone cannot separate "retry after the holder closes" from "fix
// the permissions". Probe the path with an exclusive open (no share bits): a
// sharing/lock violation there means something holds the file.
static bool Win32PathHeldOpen(const wchar_t *path) {
  HANDLE h = CreateFileW(path, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
    return false;
  }
  DWORD e = GetLastError();
  return e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION;
}
#endif
static int PlatformRemove(const char *path) {
#ifdef _WIN32
  std::wstring wpath = U8ToWide(path);
  // Sharing violations are transient on Windows: a concurrent holder (e.g. a
  // child process still exiting while the parent deletes its script) keeps
  // the file locked for a moment. _wremove maps ERROR_SHARING_VIOLATION and
  // ERROR_ACCESS_DENIED to EACCES, so retry briefly before surfacing the
  // error; a genuine ACL/read-only denial just fails a little slower.
  for (int attempt = 0;; ++attempt) {
    int ret = _wremove(wpath.c_str());
    if (ret == 0 || errno != EACCES || attempt >= 40) {
      if (ret != 0) {
        unsigned long dos = 0;
        if (_get_doserrno(&dos) == 0) {
          t_lastFsWin32Error = dos;
        }
        // _wremove surfaces a held-open file as EACCES/ACCESS_DENIED, not as
        // a sharing violation; re-stamp the identity when the exclusive-open
        // probe says the path is held, so the caller reports FileInUseError.
        if (errno == EACCES && Win32PathHeldOpen(wpath.c_str())) {
          t_lastFsWin32Error = ERROR_SHARING_VIOLATION;
        }
      }
      return ret;
    }
    Sleep(50);
  }
#else
  return remove(path);
#endif
}
// Update a path's mtime and atime to the current time (SPEC fs.touch).
// The target is created by the caller when it does not exist yet.
static int PlatformUtime(const char *path) {
#ifdef _WIN32
  return _utime(path, nullptr);
#else
  return utime(path, nullptr);
#endif
}
static int PlatformRename(const char *oldpath, const char *newpath) {
#ifdef _WIN32
  std::wstring wold = U8ToWide(oldpath);
  std::wstring wnew = U8ToWide(newpath);
  // _wrename (CRT rename) fails with EACCES when the destination already
  // exists, unlike POSIX rename which overwrites. MoveFileExW with
  // MOVEFILE_REPLACE_EXISTING restores the POSIX overwrite semantic.
  if (MoveFileExW(wold.c_str(), wnew.c_str(), MOVEFILE_REPLACE_EXISTING) != 0) {
    return 0;
  }
  DWORD wErr = GetLastError();
  t_lastFsWin32Error = wErr;
  // MoveFileExW replacing a destination that another handle holds open comes
  // back as ACCESS_DENIED, not SHARING_VIOLATION; re-stamp the identity when
  // the exclusive-open probe confirms the destination is held.
  if (wErr == ERROR_ACCESS_DENIED && Win32PathHeldOpen(wnew.c_str())) {
    t_lastFsWin32Error = ERROR_SHARING_VIOLATION;
  }
  if (wErr == ERROR_NOT_SAME_DEVICE) {
    errno = EXDEV;
  } else if (wErr == ERROR_FILE_NOT_FOUND || wErr == ERROR_PATH_NOT_FOUND || wErr == ERROR_INVALID_NAME) {
    errno = ENOENT;
  } else if (wErr == ERROR_ACCESS_DENIED || wErr == ERROR_ALREADY_EXISTS || wErr == ERROR_SHARING_VIOLATION) {
    errno = EACCES;
  } else {
    errno = EIO;
  }
  return -1;
#else
  return rename(oldpath, newpath);
#endif
}
// Returns file size or -1 on error. Uses 64-bit ftell on all platforms.
static long long PlatformFileSize(FILE *fp) {
#ifdef _WIN32
  return _ftelli64(fp);
#else
  return ftello(fp);
#endif
}
// 64-bit seek. MSVC's fseek takes a 32-bit long offset, which truncates file
// positions past 2 GiB; _fseeki64/fseeko keep the full 64-bit range.
static int PlatformSeek(FILE *fp, long long offset, int whence) {
#ifdef _WIN32
  return _fseeki64(fp, offset, whence);
#else
  return fseeko(fp, offset, whence);
#endif
}
// True when the stream is backed by a regular file (size can be probed with
// a seek to the end). Non-regular streams (FIFOs, pipes, character devices)
// are not seekable and must be read until EOF instead.
static bool StreamIsRegularFile(FILE *fp) {
#ifdef _WIN32
  struct _stat st;
  return (_fstat(_fileno(fp), &st) == 0 && (st.st_mode & _S_IFREG) != 0);
#else
  struct stat st;
  return (fstat(fileno(fp), &st) == 0 && S_ISREG(st.st_mode));
#endif
}
// Read the whole stream until EOF into a growing heap buffer. Used for
// non-seekable streams (FIFOs, pipes) where the seek/tell size probe fails.
// Returns a NUL-terminated buffer (*outLen excludes the NUL) or nullptr on
// allocation failure / read error.
static char *ReadWholeStreamUntilEof(FILE *fp, size_t *outLen) {
  size_t cap = 4096;
  size_t len = 0;
  char *buf = (char *)malloc(cap);
  if (buf == nullptr) {
    return nullptr;
  }
  while (true) {
    if (len + 1 >= cap) {
      size_t newCap = cap * 2;
      char *nb = (char *)realloc(buf, newCap);
      if (nb == nullptr) {
        free(buf);
        return nullptr;
      }
      buf = nb;
      cap = newCap;
    }
    size_t n = fread(buf + len, 1, cap - len - 1, fp);
    len += n;
    if (n == 0) {
      break;  // EOF or error
    }
  }
  if (ferror(fp)) {
    free(buf);
    return nullptr;
  }
  buf[len] = '\0';
  *outLen = len;
  return buf;
}
// The file object's methods are registered with the FsContext bound as
// their data pointer (NewFunction), so the context arrives per call.
static FsContext *GetFileCtx(void *data) { return static_cast<FsContext *>(data); }
// Report a typed filesystem error carrying .path (and optionally .errno)
// extension attributes; the caller returns right after the call and the
// boundary raises the typed error.
static void RaiseFsError(LangModuleApi *api, const char *typeName, const char *msg, const std::string &path) {
  LangSlot pathVal = api->MakeString(api, path.data(), path.size());
  const char *names[] = {"path"};
  RaiseErrEx(api, typeName, msg, names, &pathVal, 1);
}
static void RaiseFsErrnoError(LangModuleApi *api, const char *typeName, const char *msg, const std::string &path,
                              int err) {
  LangSlot pathVal = api->MakeString(api, path.data(), path.size());
  LangSlot errnoVal = api->MakeInt(api, err);
  const char *names[] = {"path", "errno"};
  LangSlot vals[] = {pathVal, errnoVal};
  RaiseErrEx(api, typeName, msg, names, vals, 2);
}
// Per-call fs write quota (--max-fs-bytes, runtime-narrowable through
// capability.setQuota): the fs module enforces it right before each side
// effect so the ceiling covers every content write, including the ones the
// call-boundary gate cannot size (handle writes, whole-tree copies).
// 0 = unlimited.
static int64_t FsWriteBudget(LangModuleApi *api) {
  if (api->policy->GetQuota == nullptr) {
    return 0;
  }
  return api->policy->GetQuota(api, "fs");
}
// Report the catchable BudgetExceededError (kind "fs") the quota contract
// uses; the caller must have checked the budget BEFORE any side effect and
// returns right after the call, so an over-budget write never happens.
static void RaiseFsWriteBudgetExceeded(LangModuleApi *api, const char *what) {
  std::string msg = std::string(what) + ": fs write size exceeds the budget (--max-fs-bytes)";
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
    std::string details = std::string("{\"kind\":\"fs\",\"operation\":\"") + (what != nullptr ? what : "") +
                          "\",\"limit\":" + std::to_string(FsWriteBudget(api)) + "}";
    vmApi->EmitEvent(api, "budget_exceeded", details.c_str());
  }
  LangSlot kindVal = MkStr(api, "fs");
  const char *names[] = {"kind"};
  RaiseErrEx(api, "BudgetExceededError", msg.c_str(), names, &kindVal, 1);
}
// Shared content-length quota check for the write family: budget is the
// current ceiling (0 = unlimited), len the bytes this call would write.
// Returns true when the over-budget report was raised; the caller returns
// right after, so an over-budget write never reaches the file system.
static bool FsCheckWriteBudget(LangModuleApi *api, const char *what, size_t len) {
  int64_t budget = FsWriteBudget(api);
  if (budget > 0 && static_cast<int64_t>(len) > budget) {
    RaiseFsWriteBudgetExceeded(api, what);
    return true;
  }
  return false;
}
// Report a typed error on coroutine-resume from an async fs operation's
// recorded error state (errorType/errnoVal/origPath). Frees the context
// first; the report copies the recorded strings, so the caller returns
// right after the call and the boundary raises the typed error.
static void RaiseAsyncError(LangModuleApi *api, FsAsyncContext *ctx) {
  const char *typeName = ctx->errorType != nullptr ? ctx->errorType : "OSError";
  std::string msgCopy = ctx->errorMsg != nullptr ? ctx->errorMsg : "fs operation failed";
  std::string pathCopy = ctx->origPath != nullptr ? ctx->origPath : "";
  int errVal = ctx->errnoVal;
  FsAsyncContextFree(ctx);
  if (!pathCopy.empty()) {
    RaiseFsErrnoError(api, typeName, msgCopy.c_str(), pathCopy, errVal);
  } else {
    RaiseErr(api, typeName, msgCopy.c_str());
  }
}
// Report ValueError for invalid UTF-8 content at a known byte offset,
// carrying .position
static void RaiseUtf8ValueErrorAt(LangModuleApi *api, const char *funcName, size_t pos) {
  LangSlot posVal = api->MakeInt(api, static_cast<long>(pos));
  std::string msg = std::string(funcName) + ": content contains invalid UTF-8 bytes";
  const char *names[] = {"position"};
  RaiseErrEx(api, "ValueError", msg.c_str(), names, &posVal, 1);
}
// text reads strip a leading UTF-8 BOM (EF BB BF) so a BOM'd
// file reads identically to its plain form. Returns the content pointer
// advanced past the BOM and shrinks *len accordingly; the buffer itself stays
// owned by the caller (only the view moves, never free the returned pointer).
static char *StripUtf8BomView(char *buf, size_t *len) {
  if (*len >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
    buf += 3;
    *len -= 3;
  }
  return buf;
}
// Compute .position for invalid UTF-8 content, invoke the cleanup, then
// report. Callers return right after the call; the boundary raises the
// typed error.
template <typename Cleanup>
static void RaiseUtf8ValueErrorCleanup(LangModuleApi *api, const char *funcName, const char *data, size_t len,
                                       Cleanup cleanup) {
  size_t pos = 0;
  lang::common::FindInvalidUtf8(data, len, &pos);
  cleanup();
  RaiseUtf8ValueErrorAt(api, funcName, pos);
}
// Record an open() failure in the async context for typed rethrow on resume.
static void RecordOpenFailure(FsAsyncContext *ac, const char *funcName, const char *origPath) {
  ac->errnoVal = errno;
  // The dispatch already strdup'd the user path into ac->origPath and callers
  // may pass that very pointer as |origPath| - copy into a local first, then
  // free the field, or the reassignment orphans the first copy (LSan: one
  // leaked strdup per failed-open operation).
  std::string origCopy = origPath != nullptr ? origPath : "";
  free(ac->origPath);
  ac->origPath = origCopy.empty() ? nullptr : strdup(origCopy.c_str());
  const char *type = "OSError";
  if (errno == ENOENT) {
    type = "FileNotFoundError";
  } else if (errno == EACCES || errno == EPERM) {
    type = "PermissionError";
  } else if (errno == EISDIR) {
    type = "IsADirectoryError";
  } else if (errno == EEXIST) {
    type = "FileExistsError";
  }
  std::string msg = std::string(funcName) + ": cannot open file";
  ac->errorMsg = strdup(msg.c_str());
  ac->errorType = type;
}
static LangSlot FsFileFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  FsContext *ctx = GetFileCtx(data);
  if (ctx != nullptr) {
    FsContextFree(ctx);
  }
  return api->MakeVoid(api);
}
static void FsInitCoro(LangModuleApi *api) { CoroCompletionHub::Instance().Initialize(api); }
// Expand a leading ~ or ~user prefix to the matching home directory (HOME /
// USERPROFILE, or the passwd database for ~user). Shared by the resolving
// execution path and the destructive-root probe so both see the same path
// model; a prefix that resolves to nothing stays untouched.
static void ExpandTildePrefix(std::string &path) {
  if (path.empty() || path[0] != '~') {
    return;
  }
  size_t slashPos = path.find('/');
#ifdef _WIN32
  size_t altSlash = path.find('\\');
  if (slashPos == std::string::npos || (altSlash != std::string::npos && altSlash < slashPos)) {
    slashPos = altSlash;
  }
#endif
  std::string tildePart = (slashPos == std::string::npos) ? path.substr(1) : path.substr(1, slashPos - 1);
  std::string homeDir;
  if (tildePart.empty()) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (home == nullptr) {
      home = getenv("USERPROFILE");
    }
#endif
    if (home != nullptr) {
      homeDir = home;
    }
  } else {
#ifndef _WIN32
    struct passwd pw;
    struct passwd *pwResult = nullptr;
    char buf[16384];
    if (getpwnam_r(tildePart.c_str(), &pw, buf, sizeof(buf), &pwResult) == 0 && pwResult != nullptr) {
      homeDir = pw.pw_dir;
    }
#endif
  }
  if (!homeDir.empty()) {
    path = (slashPos == std::string::npos) ? homeDir : homeDir + path.substr(slashPos);
  }
}
static std::string ResolvePath(const char *path) {
  if (path == nullptr) {
    return "";
  }
  std::string result(path);
  // An empty path must not silently resolve to the current directory:
  // weakly_canonical("") yields cwd, which made exists("")/isDir("") report
  // true and opened the cwd on open(""). Keep it empty so the platform call
  // fails naturally (exists("") is false).
  if (result.empty()) {
    return result;
  }
  // Step 1: Expand ~ and ~user to home directory
  ExpandTildePrefix(result);
  // Step 2: Normalize ., .., symlinks, and relative paths
  // On Windows the wide (UTF-16) path is used: std::filesystem::weakly_canonical
  // converts a char path through the system ANSI code page when resolving, and
  // throws std::system_error for characters with no ANSI mapping (e.g. CJK on
  // a GBK-locale machine) even with the error_code overload. Operating on the
  // wide path avoids that conversion entirely. The try/catch is a final guard so
  // no C++ exception can escape the C API boundary regardless of STL behavior.
  std::error_code ec;
#ifdef _WIN32
  fs::path widePath(U8ToWide(result.c_str()));
  try {
    auto normalized = fs::weakly_canonical(widePath, ec);
    if (!ec) {
      std::wstring wnorm = normalized.wstring();
      int len = WideCharToMultiByte(CP_UTF8, 0, wnorm.c_str(), -1, nullptr, 0, nullptr, nullptr);
      if (len > 0) {
        result.resize(static_cast<size_t>(len) - 1);
        WideCharToMultiByte(CP_UTF8, 0, wnorm.c_str(), -1, &result[0], len, nullptr, nullptr);
      }
    }
  } catch (...) {
    // Unmappable/non-normalizable path: fall back to the original input.
  }
#else
  try {
    auto normalized = fs::weakly_canonical(result, ec);
    if (!ec) {
      result = normalized.string();
    }
  } catch (...) {
    // Fall back to the original input if canonicalization throws.
  }
#endif
  return result;
}
// The spelling a destructive operation would act on: the tilde prefix
// expands, then trailing separators and trailing "." / ".." segments trim
// lexically (a trailing ".." removes the segment before it, so "link/x/.."
// names the link's root and must probe as the link). Lexical only: interior
// links stay for the resolving execution path to interpret. This keeps the
// destructive-root probe one step ahead of every spelling that would reach a
// link's target through resolution.
static std::string RootProbePath(const std::string &rawPath) {
  std::string probe = rawPath;
  ExpandTildePrefix(probe);
  const char *seps =
    "/"
#ifdef _WIN32
    "\\"
#endif
    ;
  for (;;) {
    while (probe.size() > 1 && strchr(seps, probe.back()) != nullptr) {
      probe.pop_back();
    }
    size_t slash = probe.find_last_of(seps);
    std::string leaf = (slash == std::string::npos) ? probe : probe.substr(slash + 1);
    if (leaf == "." && probe.size() > 1) {
      probe.resize(slash == std::string::npos ? 0 : slash);
      continue;
    }
    if (leaf == ".." && probe.size() > 2 && slash != std::string::npos) {
      size_t prevSlash = probe.find_last_of(seps, slash - 1);
      probe.resize(prevSlash == std::string::npos ? 0 : prevSlash);
      continue;
    }
    break;
  }
  return probe;
}
static LangSlot MakeFileObject(LangModuleApi *api, FsContext *ctx) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    // never silently return void -- surface the failure.
    RaiseErr(api, "OSError", "fs.open: failed to create file object");
    return api->MakeVoid(api);
  }
  // read: (size: int = void) -> str|bytes -- variadic with optional size
  {
    static const char *names[] = {"size"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "read", strlen("read")),
             NewFn(api, FsFileRead, ctx, 1, names), LANG_SET_PUT);
  }
  // readBytes: (size: int = void) -> bytes -- variadic with optional size
  {
    static const char *names[] = {"size"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readBytes", strlen("readBytes")),
             NewFn(api, FsFileReadBytes, ctx, 1, names), LANG_SET_PUT);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
           NewFn(api, FsFileWrite, ctx, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "writeBytes", strlen("writeBytes")),
           NewFn(api, FsFileWriteBytes, ctx, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "close", strlen("close")),
           NewFn(api, FsFileClose, ctx, 0, nullptr), LANG_SET_PUT);
  // seek: (offset: int, whence: int = 0) -> int -- variadic
  {
    static const char *names[] = {"offset", "whence"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "seek", strlen("seek")),
             NewFn(api, FsFileSeek, ctx, 2, names), LANG_SET_PUT);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "tell", strlen("tell")),
           NewFn(api, FsFileTell, ctx, 0, nullptr), LANG_SET_PUT);
  // readLine: (keepNewline: bool = true) -> str|void -- variadic
  {
    static const char *names[] = {"keepNewline"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readLine", strlen("readLine")),
             NewFn(api, FsFileReadline, ctx, 1, names), LANG_SET_PUT);
  }
  // readLines: (keepNewline: bool = true) -> list[str] -- variadic
  {
    static const char *names[] = {"keepNewline"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readLines", strlen("readLines")),
             NewFn(api, FsFileReadlines, ctx, 1, names), LANG_SET_PUT);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "flush", strlen("flush")),
           NewFn(api, FsFileFlush, ctx, 0, nullptr), LANG_SET_PUT);
  // truncate: (size: int = void) -> void -- variadic
  {
    static const char *names[] = {"size"};
    api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "truncate", strlen("truncate")),
             NewFn(api, FsFileTruncate, ctx, 1, names), LANG_SET_PUT);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "fileno", strlen("fileno")),
           NewFn(api, FsFileFileno, ctx, 0, nullptr), LANG_SET_PUT);
  // iter: () -> iterator -- lazy line iterator (file object).
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "iter", strlen("iter")),
           NewFn(api, FsFileIter, ctx, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, FsFileFinalize, ctx, 0, nullptr), LANG_SET_PUT);
  return obj;
}
// Returns true if mode string contains 'b' (binary mode)
static bool IsBinaryMode(const char *mode) {
  if (mode == nullptr) {
    return false;
  }
  for (const char *p = mode; *p != '\0'; ++p) {
    if (*p == 'b') {
      return true;
    }
  }
  return false;
}
// mode table: one of "r"/"w"/"a"/"x" followed by at most one
// '+' and at most one 'b' in any order (e.g. "r", "rb", "r+", "r+b"). Anything
// else -- unknown flags, duplicates, trailing junk -- is rejected so a bad
// mode can never drift into create/truncate behavior by fopen accident.
static bool IsValidOpenMode(const char *mode) {
  if (mode == nullptr || mode[0] == '\0') {
    return false;
  }
  if (mode[0] != 'r' && mode[0] != 'w' && mode[0] != 'a' && mode[0] != 'x') {
    return false;
  }
  bool sawPlus = false;
  bool sawBinary = false;
  for (const char *p = mode + 1; *p != '\0'; ++p) {
    if (*p == '+' && !sawPlus) {
      sawPlus = true;
    } else if (*p == 'b' && !sawBinary) {
      sawBinary = true;
    } else {
      return false;
    }
  }
  return true;
}
LangSlot FsOpen(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "open", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "open requires (path: str, mode: str)");
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::string origPath = args[0].value.strVal;
  const char *mode = args[1].value.strVal;
  // mode table: one of "r"/"w"/"a"/"x" with at most one '+'
  // and one 'b' appended in any order. Validate the WHOLE string before
  // touching the filesystem: a lax check lets modes like "xy" slip through as
  // plain "w" and silently create or truncate the target file.
  if (!IsValidOpenMode(mode)) {
    std::string msg = std::string("open: invalid mode '") + mode + "'";
    RaiseErr(api, "ValueError", msg.c_str());
    return api->MakeVoid(api);
  }
  // Explicit directory check -- POSIX fopen("dir","r") succeeds, but SPEC
  // requires IsADirectoryError regardless of fopen semantics.
  {
    struct stat st;
    if (PlatformStat(resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      RaiseFsError(api, "IsADirectoryError", "open: path is a directory", origPath);
      return api->MakeVoid(api);
    }
  }
  // Exclusive-create modes ("x", "x+", optionally with "b"): POSIX fopen has
  // no portable "x"; use open(O_EXCL) + fdopen so FileExistsError is reliable.
  bool exclusive = (mode[0] == 'x');
  FILE *fp = nullptr;
  if (exclusive) {
#ifdef _WIN32
    HANDLE h = CreateFileW(U8ToWide(resolvedPath.c_str()).c_str(), GENERIC_WRITE | GENERIC_READ, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      if (GetLastError() == ERROR_FILE_EXISTS) {
        errno = EEXIST;
      } else {
        errno = EACCES;
      }
    } else {
      int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), 0);
      fp = (fd != -1) ? _fdopen(fd, IsBinaryMode(mode) ? "w+b" : "w+") : nullptr;
    }
#else
    int fd = open(resolvedPath.c_str(), O_EXCL | O_CREAT | O_RDWR, 0644);
    if (fd == -1) {
      // errno is already set by open(2): EEXIST -> FileExistsError
    } else {
      fp = fdopen(fd, IsBinaryMode(mode) ? "w+b" : "w+");
    }
#endif
  } else {
#ifdef _WIN32
    // On Windows, text mode (no 'b') causes ftell to return unreliable
    // positions due to \r\n translation, even for files written in binary
    // mode. Since fs.writeFile/writeBytes always use binary mode (no \r\n
    // in files), open in binary mode internally. The original mode string
    // is stored in FsContext for return type detection (str vs bytes).
    std::string binMode(mode);
    if (!IsBinaryMode(mode)) {
      binMode += 'b';
    }
    api->vm->BeginNativeWait(api);
    fp = PlatformFopen(resolvedPath.c_str(), binMode.c_str());
    api->vm->EndNativeWait(api);
#else
    // fopen(2) on a FIFO blocks until a writer opens the other end - a wait
    // point keeps the executor quiesced for the safepoint quorum meanwhile.
    api->vm->BeginNativeWait(api);
    fp = PlatformFopen(resolvedPath.c_str(), mode);
    api->vm->EndNativeWait(api);
#endif
  }
  if (fp == nullptr) {
    // .path carries the path as passed by the user (not resolved)
    // Determine error type from errno
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "open: file not found", origPath, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "open: permission denied", origPath, errno);
    } else if (errno == EISDIR) {
      RaiseFsErrnoError(api, "IsADirectoryError", "open: path is a directory", origPath, errno);
    } else if (errno == EEXIST) {
      RaiseFsErrnoError(api, "FileExistsError", "open: file already exists (x mode)", origPath, errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "open: failed to open file", origPath, errno);
    }
    return api->MakeVoid(api);
  }
  FsContext *ctx = FsContextNew(resolvedPath.c_str(), mode);
  if (ctx == nullptr) {
    fclose(fp);
    RaiseErr(api, "OSError", "open: failed to allocate context");
    return api->MakeVoid(api);
  }
  ctx->fileHandle = fp;
  ctx->isOpen = 1;
  LangSlot obj = MakeFileObject(api, ctx);
  return obj;
}
LangSlot FsFileClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  FsContext *ctx = GetFileCtx(data);
  if (ctx != nullptr && ctx->isOpen) {
    // Close the handle now; the context block itself stays owned by the
    // __finalize method (its bound data), which frees it exactly once.
    // Methods on a closed file keep reading the live struct and report
    // "file is not open" through the isOpen flag.
    ctx->isOpen = 0;
    fclose(ctx->fileHandle);
    ctx->fileHandle = nullptr;
  }
  return api->MakeVoid(api);
}
LangSlot FsFileReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.readBytes: file is not open");
    return api->MakeBytes(api, "", 0);
  }
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_INT) {
    // size must be an int when provided.
    RaiseErr(api, "TypeError", "file.readBytes: size must be an int");
    return api->MakeBytes(api, "", 0);
  }
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    int64_t count = args[0].value.intVal;
    if (count <= 0) {
      RaiseErr(api, "ValueError", "file.readBytes: size must be positive");
      return api->MakeBytes(api, "", 0);
    }
    char *buf = (char *)malloc(static_cast<size_t>(count));
    if (buf == nullptr) {
      RaiseErr(api, "OSError", "file.readBytes: out of memory");
      return api->MakeBytes(api, "", 0);
    }
    // A blocking handle (FIFO/pipe/tty) makes fread wait for data - hold a
    // native wait point across the syscall; errors are classified after End.
    api->vm->BeginNativeWait(api);
    size_t nRead = fread(buf, 1, static_cast<size_t>(count), ctx->fileHandle);
    api->vm->EndNativeWait(api);
    if (nRead < static_cast<size_t>(count) && ferror(ctx->fileHandle)) {
      clearerr(ctx->fileHandle);
      free(buf);
      RaiseErr(api, "OSError", "file.readBytes: read failed");
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result = api->MakeBytes(api, buf, nRead);
    free(buf);
    return result;
  }
  // Read from current position to EOF
  long long curPos = PlatformFileSize(ctx->fileHandle);
  curPos = ftell(ctx->fileHandle);
  if (!StreamIsRegularFile(ctx->fileHandle)) {
    // FIFO/pipe: read to EOF instead of probing the size with a seek.
    size_t nRead = 0;
    char *buf = ReadWholeStreamUntilEof(ctx->fileHandle, &nRead);
    if (buf == nullptr) {
      RaiseErr(api, "OSError", "file.readBytes: read failed");
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result = api->MakeBytes(api, buf, nRead);
    free(buf);
    return result;
  }
  if (fseek(ctx->fileHandle, 0, SEEK_END) != 0) {
    RaiseErr(api, "OSError", "file.readBytes: seek failed");
    return api->MakeBytes(api, "", 0);
  }
  long long endPos = PlatformFileSize(ctx->fileHandle);
  long long remaining = endPos - curPos;
  if (remaining <= 0) {
    PlatformSeek(ctx->fileHandle, curPos, SEEK_SET);
    return api->MakeBytes(api, "", 0);
  }
  PlatformSeek(ctx->fileHandle, curPos, SEEK_SET);
  char *buf = (char *)malloc(static_cast<size_t>(remaining));
  if (buf == nullptr) {
    RaiseErr(api, "OSError", "file.readBytes: out of memory");
    return api->MakeBytes(api, "", 0);
  }
  api->vm->BeginNativeWait(api);
  size_t nRead = fread(buf, 1, static_cast<size_t>(remaining), ctx->fileHandle);
  api->vm->EndNativeWait(api);
  if (nRead < static_cast<size_t>(remaining) && ferror(ctx->fileHandle)) {
    clearerr(ctx->fileHandle);
    free(buf);
    RaiseErr(api, "OSError", "file.readBytes: read failed");
    return api->MakeBytes(api, "", 0);
  }
  LangSlot result = api->MakeBytes(api, buf, nRead);
  free(buf);
  return result;
}
LangSlot FsFileRead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local (glibc validates internal state).
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.read: file is not open");
    return api->MakeString(api, "", 0);
  }
  bool binary = IsBinaryMode(ctx->mode);
  // Helper to validate UTF-8 and return string, or bytes in binary mode
  auto makeResult = [&](char *buf, size_t nRead) -> LangSlot {
    if (binary) {
      LangSlot result = api->MakeBytes(api, buf, nRead);
      free(buf);
      return result;
    }
    // Text mode: validate UTF-8
    if (!lang::common::IsValidUtf8(buf, nRead)) {
      RaiseUtf8ValueErrorCleanup(api, "file.read", buf, nRead, [buf]() { free(buf); });
      return api->MakeString(api, "", 0);
    }
    buf[nRead] = '\0';
    LangSlot result = MkStr(api, buf);
    free(buf);
    return result;
  };
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_INT) {
    // size must be an int when provided.
    RaiseErr(api, "TypeError", "file.read: size must be an int");
    return api->MakeString(api, "", 0);
  }
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    int64_t count = args[0].value.intVal;
    if (count <= 0) {
      RaiseErr(api, "ValueError", "file.read: size must be positive");
      return api->MakeString(api, "", 0);
    }
    char *buf = (char *)malloc(static_cast<size_t>(count) + 1);
    if (buf == nullptr) {
      RaiseErr(api, "OSError", "file.read: out of memory");
      return api->MakeString(api, "", 0);
    }
    api->vm->BeginNativeWait(api);
    size_t nRead = fread(buf, 1, static_cast<size_t>(count), ctx->fileHandle);
    api->vm->EndNativeWait(api);
    if (nRead < static_cast<size_t>(count) && ferror(ctx->fileHandle)) {
      clearerr(ctx->fileHandle);
      free(buf);
      RaiseErr(api, "OSError", "file.read: read failed");
      return api->MakeString(api, "", 0);
    }
    return makeResult(buf, nRead);
  }
  // Read from CURRENT position to EOF (fix bug: was resetting to 0)
  long long curPos = ftell(ctx->fileHandle);
  if (!StreamIsRegularFile(ctx->fileHandle)) {
    // FIFO/pipe: read to EOF instead of probing the size with a seek.
    size_t nRead = 0;
    char *buf = ReadWholeStreamUntilEof(ctx->fileHandle, &nRead);
    if (buf == nullptr) {
      RaiseErr(api, "OSError", "file.read: read failed");
      return api->MakeString(api, "", 0);
    }
    char *content = StripUtf8BomView(buf, &nRead);
    LangSlot result = makeResult(content, nRead);
    free(buf);
    return result;
  }
  if (fseek(ctx->fileHandle, 0, SEEK_END) != 0) {
    RaiseErr(api, "OSError", "file.read: seek failed");
    return api->MakeString(api, "", 0);
  }
  long long endPos = PlatformFileSize(ctx->fileHandle);
  long long remaining = endPos - curPos;
  if (remaining <= 0) {
    PlatformSeek(ctx->fileHandle, curPos, SEEK_SET);
    return binary ? api->MakeBytes(api, "", 0) : api->MakeString(api, "", 0);
  }
  PlatformSeek(ctx->fileHandle, curPos, SEEK_SET);
  char *buf = (char *)malloc(static_cast<size_t>(remaining) + 1);
  if (buf == nullptr) {
    RaiseErr(api, "OSError", "file.read: out of memory");
    return api->MakeString(api, "", 0);
  }
  api->vm->BeginNativeWait(api);
  size_t nRead = fread(buf, 1, static_cast<size_t>(remaining), ctx->fileHandle);
  api->vm->EndNativeWait(api);
  if (nRead < static_cast<size_t>(remaining) && ferror(ctx->fileHandle)) {
    clearerr(ctx->fileHandle);
    free(buf);
    RaiseErr(api, "OSError", "file.read: read failed");
    return api->MakeString(api, "", 0);
  }
  return makeResult(buf, nRead);
}
LangSlot FsFileWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.writeBytes: file is not open");
    return api->MakeInt(api, 0);
  }
  if (argc < 1) {
    RaiseErr(api, "TypeError", "file.writeBytes requires (data: bytes)");
    return api->MakeInt(api, 0);
  }
  const char *payload = nullptr;
  size_t dataLen = 0;
  if (args[0].type == LANG_SLOT_BYTES) {
    payload = ((LangBytesBuffer *)args[0].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[0].value.ptrVal)->len;
  } else if (args[0].type == LANG_SLOT_STRING) {
    payload = args[0].value.strVal;
    dataLen = LangSlotStrLen(&args[0]);
  } else {
    RaiseErr(api, "TypeError", "file.writeBytes: payload must be bytes or str");
    return api->MakeInt(api, 0);
  }
  // Handle writes carry no capability metadata of their own (authorization
  // happened at open time), but the per-call write quota still applies.
  if (FsCheckWriteBudget(api, "file.writeBytes", dataLen)) {
    return api->MakeVoid(api);
  }
  size_t written = 0;
  // A full pipe buffer blocks fwrite/fflush for an unbounded time - hold a
  // native wait point across the syscalls; errors are classified after End.
  int flushFailed = 0;
  api->vm->BeginNativeWait(api);
  written = fwrite(payload, 1, dataLen, ctx->fileHandle);
  flushFailed = fflush(ctx->fileHandle) != 0 ? 1 : 0;
  api->vm->EndNativeWait(api);
  if ((written < dataLen && ferror(ctx->fileHandle)) || flushFailed) {
    clearerr(ctx->fileHandle);
    RaiseErr(api, "OSError", "file.writeBytes: write failed");
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long>(written));
}
LangSlot FsFileWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local, fwrite is buffered and fast.
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.write: file is not open");
    return api->MakeInt(api, 0);
  }
  if (argc < 1) {
    RaiseErr(api, "TypeError", "file.write requires (payload: str|bytes)");
    return api->MakeInt(api, 0);
  }
  bool binary = IsBinaryMode(ctx->mode);
  const char *payload = nullptr;
  size_t dataLen = 0;
  if (args[0].type == LANG_SLOT_STRING) {
    payload = args[0].value.strVal;
    dataLen = LangSlotStrLen(&args[0]);
  } else if (args[0].type == LANG_SLOT_BYTES) {
    if (!binary) {
      // text mode write accepts str only; bytes require writeBytes
      RaiseErr(api, "TypeError", "file.write: text mode does not accept bytes, use writeBytes");
      return api->MakeInt(api, 0);
    }
    payload = ((LangBytesBuffer *)args[0].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[0].value.ptrVal)->len;
  } else {
    RaiseErr(api, "TypeError", "file.write: payload must be str or bytes");
    return api->MakeInt(api, 0);
  }
  // Handle writes carry no capability metadata of their own (authorization
  // happened at open time), but the per-call write quota still applies.
  if (FsCheckWriteBudget(api, "file.write", dataLen)) {
    return api->MakeVoid(api);
  }
  size_t written = 0;
  int flushFailed = 0;
  api->vm->BeginNativeWait(api);
  written = fwrite(payload, 1, dataLen, ctx->fileHandle);
  flushFailed = fflush(ctx->fileHandle) != 0 ? 1 : 0;
  api->vm->EndNativeWait(api);
  if ((written < dataLen && ferror(ctx->fileHandle)) || flushFailed) {
    clearerr(ctx->fileHandle);
    RaiseErr(api, "OSError", "file.write: write failed");
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long>(written));
}
LangSlot FsFileSeek(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - seek is fast (kernel metadata op). No async needed.
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.seek: file is not open");
    return api->MakeInt(api, -1);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "file.seek requires (offset: int[, whence: int])");
    return api->MakeInt(api, -1);
  }
  int64_t offset = args[0].value.intVal;
  int whence = SEEK_SET;
  if (argc >= 2) {
    if (args[1].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "file.seek: whence must be int");
      return api->MakeInt(api, -1);
    }
    whence = static_cast<int>(args[1].value.intVal);
    if (whence != 0 && whence != 1 && whence != 2) {
      RaiseErr(api, "ValueError", "file.seek: whence must be 0 (SEEK_SET), 1 (SEEK_CUR), or 2 (SEEK_END)");
      return api->MakeInt(api, -1);
    }
  }
  // Negative offset only valid for SEEK_CUR (1) and SEEK_END (2)
  if (whence == SEEK_SET && offset < 0) {
    RaiseErr(api, "ValueError", "file.seek: offset must be non-negative for SEEK_SET");
    return api->MakeInt(api, -1);
  }
  if (PlatformSeek(ctx->fileHandle, offset, whence) != 0) {
    RaiseErr(api, "OSError", "file.seek: seek failed");
    return api->MakeInt(api, -1);
  }
  // Return new position (seek returns new position)
  return api->MakeInt(api, PlatformFileSize(ctx->fileHandle));
}
LangSlot FsFileTell(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - tell is fast. No async needed.
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.tell: file is not open");
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, PlatformFileSize(ctx->fileHandle));
}
LangSlot FsFileReadline(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local, fgets is buffered.
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.readLine: file is not open");
    return api->MakeVoid(api);
  }
  bool keepNewline = true;
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_BOOL) {
    RaiseErr(api, "TypeError", "file.readLine: keepNewline must be a bool");
    return api->MakeVoid(api);
  }
  if (argc >= 1 && args[0].type == LANG_SLOT_BOOL) {
    keepNewline = args[0].value.boolVal != 0;
  }
  // Read line into dynamically growing buffer (lines can exceed 4KB)
  std::string line;
  char buf[4096];
  bool gotNewline = false;
  while (!gotNewline) {
    // Each fgets can wait indefinitely on a pipe/FIFO handle - hold a native
    // wait point per call; error classification stays outside the region.
    api->vm->BeginNativeWait(api);
    char *got = fgets(buf, sizeof(buf), ctx->fileHandle);
    api->vm->EndNativeWait(api);
    if (got == nullptr) {
      // EOF or error
      if (ferror(ctx->fileHandle)) {
        RaiseErr(api, "OSError", "file.readLine: read error");
        return api->MakeVoid(api);
      }
      // EOF: if we have partial data, return it; otherwise return void
      if (line.empty()) {
        return api->MakeVoid(api);
      }
      break;
    }
    size_t len = strlen(buf);
    line.append(buf, len);
    if (len > 0 && buf[len - 1] == '\n') {
      gotNewline = true;
    }
    // If buffer not full, we reached EOF or newline
    if (len < sizeof(buf) - 1) {
      break;
    }
  }
  // Validate UTF-8
  if (!lang::common::IsValidUtf8(line.data(), line.size())) {
    RaiseErr(api, "ValueError", "file.readLine: line contains invalid UTF-8 bytes");
    return api->MakeVoid(api);
  }
  if (!keepNewline) {
    // Strip trailing \n or \r\n
    if (!line.empty()) {
      if (line.back() == '\n') {
        line.pop_back();
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
      } else if (line.back() == '\r') {
        line.pop_back();
      }
    }
  }
  return api->MakeString(api, line.data(), line.size());
}
LangSlot FsFileReadlines(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // NOTE: Synchronous - FILE* is thread-local, fgets is buffered.
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.readLines: file is not open");
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  bool keepNewline = true;
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_BOOL) {
    RaiseErr(api, "TypeError", "file.readLines: keepNewline must be a bool");
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  if (argc >= 1 && args[0].type == LANG_SLOT_BOOL) {
    keepNewline = args[0].value.boolVal != 0;
  }
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  char buf[4096];
  std::string line;
  while (true) {
    // Per-call wait point: fgets blocks on pipe/FIFO handles until data or
    // EOF arrives; the api calls between iterations stay outside the region.
    api->vm->BeginNativeWait(api);
    char *got = fgets(buf, sizeof(buf), ctx->fileHandle);
    api->vm->EndNativeWait(api);
    if (got == nullptr) {
      // Flush any remaining partial line (no trailing newline)
      if (!line.empty()) {
        if (!keepNewline && !line.empty()) {
          if (line.back() == '\n') {
            line.pop_back();
            if (!line.empty() && line.back() == '\r') {
              line.pop_back();
            }
          } else if (line.back() == '\r') {
            line.pop_back();
          }
        }
        if (!lang::common::IsValidUtf8(line.data(), line.size())) {
          RaiseErr(api, "ValueError", "file.readLines: line contains invalid UTF-8 bytes");
          return api->NewContainer(api, LANG_CONTAINER_LIST);
        }
        api->Set(api, list, api->MakeVoid(api), api->MakeString(api, line.data(), line.size()), LANG_SET_APPEND);
      }
      break;
    }
    size_t len = strlen(buf);
    line.append(buf, len);
    if (len > 0 && buf[len - 1] == '\n') {
      // Complete line
      if (!keepNewline) {
        if (line.back() == '\n') {
          line.pop_back();
          if (!line.empty() && line.back() == '\r') {
            line.pop_back();
          }
        } else if (line.back() == '\r') {
          line.pop_back();
        }
      }
      if (!lang::common::IsValidUtf8(line.data(), line.size())) {
        RaiseErr(api, "ValueError", "file.readLines: line contains invalid UTF-8 bytes");
        return api->NewContainer(api, LANG_CONTAINER_LIST);
      }
      api->Set(api, list, api->MakeVoid(api), api->MakeString(api, line.data(), line.size()), LANG_SET_APPEND);
      line.clear();
    }
  }
  return list;
}
LangSlot FsReadFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "readFile", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  // Resume: fread completed, return string (strict UTF-8 validated)
  if (api->coro->ResumeContext(api) != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->errorMsg != nullptr) {
      RaiseAsyncError(api, ctx);  // frees ctx, then reports
      return api->MakeString(api, "", 0);
    }
    LangSlot result;
    if (ctx->content != nullptr) {
      size_t contentLen = strlen(ctx->content);
      char *content = StripUtf8BomView(ctx->content, &contentLen);
      if (!lang::common::IsValidUtf8(content, contentLen)) {
        RaiseUtf8ValueErrorCleanup(api, "readFile", content, contentLen, [ctx]() { FsAsyncContextFree(ctx); });
        return api->MakeString(api, "", 0);
      }
      result = MkStr(api, content);
    } else {
      result = api->MakeString(api, "", 0);
    }
    FsAsyncContextFree(ctx);
    return result;
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "readFile requires a string path");
    return api->MakeString(api, "", 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Not in coroutine context - synchronous fallback
  if (api->coro->Frame(api) == nullptr) {
    // Explicit directory check -- POSIX fopen("dir","rb") succeeds but reads fail
    std::string origPath = args[0].value.strVal;
    {
      struct stat st;
      if (PlatformStat(resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        RaiseFsError(api, "IsADirectoryError", "readFile: path is a directory", origPath);
        return api->MakeString(api, "", 0);
      }
    }
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "rb");
    if (fp == nullptr) {
      if (errno == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "readFile: file not found", origPath, errno);
      } else if (errno == EACCES) {
        RaiseFsErrnoError(api, "PermissionError", "readFile: permission denied", origPath, errno);
      } else if (errno == EISDIR) {
        RaiseFsErrnoError(api, "IsADirectoryError", "readFile: path is a directory", origPath, errno);
      } else {
        RaiseFsErrnoError(api, "OSError", "readFile: cannot open file", origPath, errno);
      }
      return api->MakeString(api, "", 0);
    }
    if (!StreamIsRegularFile(fp)) {
      // Non-seekable stream (FIFO, pipe): read until EOF instead of probing
      // the size with a seek (which would fail on these files).
      size_t nRead = 0;
      char *buf = ReadWholeStreamUntilEof(fp, &nRead);
      fclose(fp);
      if (buf == nullptr) {
        RaiseFsErrnoError(api, "OSError", "readFile: read failed", origPath, errno);
        return api->MakeString(api, "", 0);
      }
      // BOM strip before validation so .position offsets match the returned
      // string; buf itself stays the free() base.
      char *content = StripUtf8BomView(buf, &nRead);
      if (!lang::common::IsValidUtf8(content, nRead)) {
        RaiseUtf8ValueErrorCleanup(api, "readFile", content, nRead, [buf]() { free(buf); });
        return api->MakeString(api, "", 0);
      }
      LangSlot result = MkStr(api, content);
      free(buf);
      return result;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
      fclose(fp);
      RaiseFsErrnoError(api, "OSError", "readFile: seek failed", origPath, errno);
      return api->MakeString(api, "", 0);
    }
    long long fileSize = PlatformFileSize(fp);
    if (fileSize < 0) {
      fclose(fp);
      RaiseFsErrnoError(api, "OSError", "readFile: cannot determine file size", origPath, errno);
      return api->MakeString(api, "", 0);
    }
    if (fileSize == 0) {
      fclose(fp);
      return api->MakeString(api, "", 0);
    }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc(static_cast<size_t>(fileSize) + 1);
    if (buf == nullptr) {
      fclose(fp);
      RaiseFsErrnoError(api, "OSError", "readFile: out of memory", origPath, ENOMEM);
      return api->MakeString(api, "", 0);
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
    buf[nRead] = '\0';
    fclose(fp);
    // BOM strip before validation so .position offsets match the returned
    // string; buf itself stays the free() base.
    char *content = StripUtf8BomView(buf, &nRead);
    if (!lang::common::IsValidUtf8(content, nRead)) {
      RaiseUtf8ValueErrorCleanup(api, "readFile", content, nRead, [buf]() { free(buf); });
      return api->MakeString(api, "", 0);
    }
    LangSlot result = MkStr(api, content);
    free(buf);
    return result;
  }
  // First call: dispatch readFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->coro->Frame(api);
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());
  actx->origPath = strdup(args[0].value.strVal);
  FsInitCoro(api);
  // The work item holds its own reference until the completion runs, so the
  // exit teardown can detach the coroutine side without freeing a context a
  // worker is still using.
  FsAsyncContextAcquire(actx);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        // Explicit directory check -- POSIX fopen("dir","rb") succeeds
        struct stat st;
        if (PlatformStat(ac->path, &st) == 0 && S_ISDIR(st.st_mode)) {
          ac->errorMsg = strdup("readFile: path is a directory");
          ac->errorType = "IsADirectoryError";
          ac->errnoVal = EISDIR;
          return;
        }
        FILE *fp = PlatformFopen(ac->path, "rb");
        if (fp == nullptr) {
          RecordOpenFailure(ac, "readFile", ac->origPath);
          return;
        }
        if (!StreamIsRegularFile(fp)) {
          // Non-seekable stream (FIFO, pipe): read until EOF instead of
          // probing the size with a seek (which would fail on these files).
          size_t n = 0;
          char *buf = ReadWholeStreamUntilEof(fp, &n);
          fclose(fp);
          if (buf == nullptr) {
            ac->errorMsg = strdup("readFile: read failed");
            ac->errorType = "OSError";
            ac->errnoVal = EIO;
            return;
          }
          ac->content = buf;
          return;
        }
        if (fseek(fp, 0, SEEK_END) != 0) {
          fclose(fp);
          ac->errorMsg = strdup("readFile: seek failed");
          ac->errorType = "OSError";
          ac->errnoVal = errno;
          return;
        }
        long long fileSize = PlatformFileSize(fp);
        if (fileSize <= 0) {
          fclose(fp);
          ac->content = nullptr;
          return;
        }
        fseek(fp, 0, SEEK_SET);
        char *buf = (char *)malloc(static_cast<size_t>(fileSize) + 1);
        if (buf == nullptr) {
          fclose(fp);
          ac->errorMsg = strdup("readFile: malloc failed");
          ac->errorType = "OSError";
          ac->errnoVal = ENOMEM;
          return;
        }
        size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
        buf[nRead] = '\0';
        fclose(fp);
        ac->content = buf;
      },
    .ctx = actx,
    .onComplete = FsWorkerComplete,
  });
  FsParkAndYield(api, actx, FsCoroContextCleanup);
  return api->MakeString(api, "", 0);
}
LangSlot FsReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "readBytes", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  // Resume: fread completed, return raw bytes (no decode)
  if (api->coro->ResumeContext(api) != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->errorMsg != nullptr) {
      RaiseAsyncError(api, ctx);  // frees ctx, then reports
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result;
    if (ctx->content != nullptr) {
      result = api->MakeBytes(api, ctx->content, static_cast<size_t>(ctx->contentLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    FsAsyncContextFree(ctx);
    return result;
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "readBytes requires a string path");
    return api->MakeBytes(api, "", 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Not in coroutine context - synchronous fallback
  if (api->coro->Frame(api) == nullptr) {
    // reading a directory is IsADirectoryError -- on POSIX
    // fopen(dir) SUCCEEDS, so an explicit S_ISDIR pre-check is required
    // (fread on a directory silently returns 0 bytes).
    struct stat st;
    if (PlatformStat(resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      RaiseFsErrnoError(api, "IsADirectoryError", "readBytes: path is a directory", args[0].value.strVal, EISDIR);
      return api->MakeBytes(api, "", 0);
    }
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "rb");
    if (fp == nullptr) {
      int err = errno;
      std::string origPath = args[0].value.strVal;
      const char *typeName = "OSError";
      const char *msg = "readBytes: cannot open file";
      if (err == ENOENT) {
        typeName = "FileNotFoundError";
        msg = "readBytes: file not found";
      } else if (err == EACCES) {
        typeName = "PermissionError";
        msg = "readBytes: permission denied";
      } else if (err == EISDIR) {
        typeName = "IsADirectoryError";
        msg = "readBytes: path is a directory";
      }
      RaiseFsErrnoError(api, typeName, msg, origPath, err);
      return api->MakeBytes(api, "", 0);
    }
    if (!StreamIsRegularFile(fp)) {
      // Non-seekable stream (FIFO, pipe): read until EOF instead of probing
      // the size with a seek (which fails on these files) -- readFile has
      // the same branch and the SPEC reads a FIFO to EOF.
      size_t nRead = 0;
      char *buf = ReadWholeStreamUntilEof(fp, &nRead);
      fclose(fp);
      if (buf == nullptr) {
        RaiseFsErrnoError(api, "OSError", "readBytes: read failed", args[0].value.strVal, errno);
        return api->MakeBytes(api, "", 0);
      }
      LangSlot result = api->MakeBytes(api, buf, nRead);
      free(buf);
      return result;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
      fclose(fp);
      RaiseFsErrnoError(api, "OSError", "readBytes: seek failed", args[0].value.strVal, errno);
      return api->MakeBytes(api, "", 0);
    }
    long long fileSize = PlatformFileSize(fp);
    if (fileSize <= 0) {
      fclose(fp);
      return api->MakeBytes(api, "", 0);
    }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc(static_cast<size_t>(fileSize));
    if (buf == nullptr) {
      fclose(fp);
      RaiseErr(api, "OSError", "readBytes: out of memory");
      return api->MakeBytes(api, "", 0);
    }
    size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
    fclose(fp);
    LangSlot result = api->MakeBytes(api, buf, nRead);
    free(buf);
    return result;
  }
  // First call: dispatch readBytes to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->coro->Frame(api);
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());
  actx->origPath = strdup(args[0].value.strVal);
  FsInitCoro(api);
  // The work item holds its own reference until the completion runs, so the
  // exit teardown can detach the coroutine side without freeing a context a
  // worker is still using.
  FsAsyncContextAcquire(actx);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        // IsADirectoryError pre-check: fopen(dir) succeeds on POSIX, and
        // fread on a directory silently returns 0 bytes.
        struct stat st;
        if (PlatformStat(ac->path, &st) == 0 && S_ISDIR(st.st_mode)) {
          // Static literal, matching the readFile worker: FsAsyncContextFree
          // does not free errorType (all other sites assign literals).
          ac->errorType = "IsADirectoryError";
          ac->errorMsg = strdup("readBytes: path is a directory");
          ac->errnoVal = EISDIR;
          return;
        }
        FILE *fp = PlatformFopen(ac->path, "rb");
        if (fp == nullptr) {
          RecordOpenFailure(ac, "readBytes", ac->origPath);
          return;
        }
        if (!StreamIsRegularFile(fp)) {
          size_t n = 0;
          char *buf = ReadWholeStreamUntilEof(fp, &n);
          fclose(fp);
          if (buf == nullptr) {
            ac->errorMsg = strdup("readBytes: read failed");
            ac->errorType = "OSError";
            ac->errnoVal = EIO;
            return;
          }
          ac->content = buf;
          ac->contentLen = static_cast<long>(n);
          return;
        }
        if (fseek(fp, 0, SEEK_END) != 0) {
          fclose(fp);
          ac->errorMsg = strdup("readBytes: seek failed");
          ac->errorType = "OSError";
          ac->errnoVal = errno;
          return;
        }
        long long fileSize = PlatformFileSize(fp);
        if (fileSize <= 0) {
          fclose(fp);
          ac->content = nullptr;
          return;
        }
        fseek(fp, 0, SEEK_SET);
        char *buf = (char *)malloc(static_cast<size_t>(fileSize));
        if (buf == nullptr) {
          fclose(fp);
          ac->errorMsg = strdup("readBytes: malloc failed");
          ac->errorType = "OSError";
          ac->errnoVal = ENOMEM;
          return;
        }
        size_t nRead = fread(buf, 1, static_cast<size_t>(fileSize), fp);
        fclose(fp);
        ac->content = buf;
        ac->contentLen = static_cast<long>(nRead);
      },
    .ctx = actx,
    .onComplete = FsWorkerComplete,
  });
  FsParkAndYield(api, actx, FsCoroContextCleanup);
  return api->MakeBytes(api, "", 0);
}
LangSlot FsWriteFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "writeFile", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  // Resume: fwrite completed
  if (api->coro->ResumeContext(api) != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->errorMsg != nullptr) {
      RaiseAsyncError(api, ctx);  // frees ctx, then reports
      return api->MakeVoid(api);
    }
    // Free the context before the failure report so no path leaks it.
    bool partialWrite = !ctx->resultBool;
    FsAsyncContextFree(ctx);
    if (partialWrite) {
      RaiseErr(api, "OSError", "writeFile: partial write");
    }
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "writeFile requires (path: str, content: str|bytes)");
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Extract data from str or bytes
  const char *payload = nullptr;
  size_t dataLen = 0;
  if (args[1].type == LANG_SLOT_STRING) {
    payload = args[1].value.strVal;
    dataLen = LangSlotStrLen(&args[1]);
  } else if (args[1].type == LANG_SLOT_BYTES) {
    payload = ((LangBytesBuffer *)args[1].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[1].value.ptrVal)->len;
  } else {
    RaiseErr(api, "TypeError", "writeFile: content must be str or bytes");
    return api->MakeVoid(api);
  }
  if (FsCheckWriteBudget(api, "writeFile", dataLen)) {
    return api->MakeVoid(api);
  }
  // Not in coroutine context - synchronous fallback
  if (api->coro->Frame(api) == nullptr) {
    std::string origPath = args[0].value.strVal;
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "wb");
    if (fp == nullptr) {
      if (errno == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "writeFile: parent directory does not exist", origPath, errno);
      } else if (errno == EACCES) {
        RaiseFsErrnoError(api, "PermissionError", "writeFile: permission denied", origPath, errno);
      } else if (errno == EISDIR) {
        RaiseFsErrnoError(api, "IsADirectoryError", "writeFile: path is a directory", origPath, errno);
      } else {
        RaiseFsErrnoError(api, "OSError", "writeFile: cannot open file for writing", origPath, errno);
      }
      return api->MakeVoid(api);
    }
    size_t written = fwrite(payload, 1, dataLen, fp);
    bool closeFailed = (std::fflush(fp) != 0) || (fclose(fp) != 0);
    if (written != dataLen || closeFailed) {
      // disk-full at flush/close time is an OSError.
      RaiseFsErrnoError(api, "OSError", "writeFile: write failed", origPath, written != dataLen ? EIO : errno);
      return api->MakeVoid(api);
    }
    return api->MakeVoid(api);
  }
  // First call: dispatch writeFile to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->coro->Frame(api);
  actx->langApi = api;
  actx->path = strdup(resolvedPath.c_str());
  actx->origPath = strdup(args[0].value.strVal);
  actx->content = (char *)malloc(dataLen);
  if (actx->content == nullptr) {
    FsAsyncContextFree(actx);
    RaiseErr(api, "OSError", "writeFile: out of memory");
    return api->MakeVoid(api);
  }
  memcpy(actx->content, payload, dataLen);
  actx->contentLen = static_cast<long>(dataLen);
  actx->resultBool = 0;
  FsInitCoro(api);
  // The work item holds its own reference until the completion runs, so the
  // exit teardown can detach the coroutine side without freeing a context a
  // worker is still using.
  FsAsyncContextAcquire(actx);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *fp = PlatformFopen(ac->path, "wb");
        if (fp == nullptr) {
          RecordOpenFailure(ac, "writeFile", ac->origPath);
          return;
        }
        size_t written = fwrite(ac->content, 1, static_cast<size_t>(ac->contentLen), fp);
        bool closeFailed = (std::fflush(fp) != 0) || (fclose(fp) != 0);
        ac->resultBool = (written == static_cast<size_t>(ac->contentLen) && !closeFailed) ? 1 : 0;
        if (!ac->resultBool) {
          ac->errnoVal = written != static_cast<size_t>(ac->contentLen) ? EIO : errno;
        }
      },
    .ctx = actx,
    .onComplete = FsWorkerComplete,
  });
  FsParkAndYield(api, actx, FsCoroContextCleanup);
  return api->MakeVoid(api);
}
// NOTE: Synchronous - metadata ops are fast (< 1ms). Convert to async if profiling shows stalls.
LangSlot FsExists(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "exists", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "exists requires a string path");
    return api->MakeBool(api, 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
#ifdef _WIN32
  // The CRT stat opens the path, and that open fails for reparse-point files
  // the CRT does not know how to open - the AF_UNIX endpoint file is one
  // (its reparse tag is not a link, and an open without
  // FILE_FLAG_OPEN_REPARSE_POINT refuses it). The attribute query needs no
  // open and sees every directory entry, so it stands in as the existence
  // answer: POSIX stat succeeds on socket inodes, and with this fallback the
  // platforms agree that an AF_UNIX endpoint exists (isFile/isDir stay false
  // on both, since neither the CRT stat nor S_ISREG/S_ISDIR can classify it).
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    std::wstring wpath = U8ToWide(resolvedPath.c_str());
    DWORD attrs = GetFileAttributesW(wpath.c_str());
    return api->MakeBool(api, attrs != INVALID_FILE_ATTRIBUTES);
  }
  return api->MakeBool(api, 1);
#else
  return api->MakeBool(api, PlatformStat(resolvedPath.c_str(), &st) == 0);
#endif
}
LangSlot FsRemove(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "removeFile", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "removeFile requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  // A symlink is removed as the link itself (POSIX unlink semantics):
  // probe the operation spelling first and never feed a link into
  // ResolvePath, whose canonical resolution makes removeFile delete the
  // link's target -- and a link-to-directory would even fail as IsADirectory.
  // The probe normalizes tilde and trailing separators / "." / ".." tails, so
  // spelled variants of a link ("~/link", "link/", "link/.") cannot slip to
  // the resolving branch; the unlink lands on the normalized link path.
  std::string probePath = RootProbePath(origPath);
  if (PlatformIsSymlink(probePath.c_str())) {
    if (PlatformRemove(probePath.c_str()) != 0) {
      if (errno == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "removeFile: file does not exist", origPath, errno);
      } else if (errno == EACCES && FsLastWin32SharingViolation()) {
        // Windows: another handle holds the file open - transient "in
        // use", not an ACL problem; a close releases it and the caller
        // may retry.
        RaiseFsErrnoError(api, "FileInUseError", "removeFile: file in use (sharing violation)", origPath, errno);
      } else if (errno == EACCES) {
        RaiseFsErrnoError(api, "PermissionError", "removeFile: permission denied", origPath, errno);
      } else {
        RaiseFsErrnoError(api, "OSError", "removeFile: failed to remove file", origPath, errno);
      }
      return api->MakeVoid(api);
    }
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Check if path is a directory -- removeFile only removes files (SPEC fix)
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
    RaiseFsError(api, "IsADirectoryError", "removeFile: path is a directory, use removeTree instead", origPath);
    return api->MakeVoid(api);
  }
  if (PlatformRemove(resolvedPath.c_str()) != 0) {
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "removeFile: file does not exist", origPath, errno);
    } else if (errno == EACCES && FsLastWin32SharingViolation()) {
      RaiseFsErrnoError(api, "FileInUseError", "removeFile: file in use (sharing violation)", origPath, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "removeFile: permission denied", origPath, errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "removeFile: failed to remove file", origPath, errno);
    }
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot FsRename(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "rename", args, argc, 2)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "rename requires (old: str, new: str)");
    return api->MakeVoid(api);
  }
  std::string origOld = args[0].value.strVal;
  // rename acts on the directory entry: keep the leaf raw (a symbolic link
  // moves as the link, never dereferenced) and resolve only the parent.
  std::string resolvedOld = CanonicalParentKeepLeaf(origOld);
  std::string resolvedNew = CanonicalParentKeepLeaf(args[1].value.strVal);
  if (PlatformRename(resolvedOld.c_str(), resolvedNew.c_str()) != 0) {
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "rename: source path does not exist", origOld, errno);
    } else if (errno == EACCES && FsLastWin32SharingViolation()) {
      // Windows: the destination (or source) is held open by another
      // handle - transient "in use", not an ACL problem; a close releases
      // it and the caller may retry.
      RaiseFsErrnoError(api, "FileInUseError", "rename: file in use (sharing violation)", origOld, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "rename: permission denied", origOld, errno);
    } else if (errno == EXDEV) {
      RaiseFsErrnoError(api, "OSError", "rename: cross-device link (EXDEV), use copyFile + removeFile instead", origOld,
                        errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "rename: failed to rename", origOld, errno);
    }
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// Combine a whole-second count and its nanosecond remainder into fractional
// Unix seconds.
static double UnixSecondsOf(long long sec, long long nsec) {
  return static_cast<double>(sec) + static_cast<double>(nsec) / 1000000000.0;
}
// Snap a struct stat's timestamps into scalar fields (nanosecond precision on
// POSIX, second precision on Windows where the shimmed struct stat carries no
// sub-second fields).
static void StatTimesToScalars(const struct stat &st, long long *atimeSec, long long *atimeNsec, long long *mtimeSec,
                               long long *mtimeNsec, long long *ctimeSec, long long *ctimeNsec) {
#ifdef _WIN32
  (void)st;
  *atimeSec = 0;
  *atimeNsec = 0;
  *mtimeSec = 0;
  *mtimeNsec = 0;
  *ctimeSec = 0;
  *ctimeNsec = 0;
#else
#ifdef __APPLE__
  *atimeSec = (long long)st.st_atimespec.tv_sec;
  *atimeNsec = (long long)st.st_atimespec.tv_nsec;
  *mtimeSec = (long long)st.st_mtimespec.tv_sec;
  *mtimeNsec = (long long)st.st_mtimespec.tv_nsec;
  *ctimeSec = (long long)st.st_ctimespec.tv_sec;
  *ctimeNsec = (long long)st.st_ctimespec.tv_nsec;
#else
  *atimeSec = (long long)st.st_atim.tv_sec;
  *atimeNsec = (long long)st.st_atim.tv_nsec;
  *mtimeSec = (long long)st.st_mtim.tv_sec;
  *mtimeNsec = (long long)st.st_mtim.tv_nsec;
  *ctimeSec = (long long)st.st_ctim.tv_sec;
  *ctimeNsec = (long long)st.st_ctim.tv_nsec;
#endif
#endif
}
// Apply the source's permission bits and timestamps to the freshly written
// destination. The core contract: mode + atime/mtime are required,
// a failure returns the errno with *errMsg set; the caller throws or records
// it). Windows skips mode (no POSIX permission bits; fs.chmod is unsupported
// there) and preserves mtime only (PlatformStat leaves st_atime at 0).
static int ApplyCopyMeta(const std::string &dstPath, unsigned int srcMode, long long atimeSec, long long atimeNsec,
                         long long mtimeSec, long long mtimeNsec, const char **errMsg) {
  const char *kModeMsg = "copyFile: cannot preserve permissions";
  const char *kTimeMsg = "copyFile: cannot preserve timestamps";
#ifdef _WIN32
  (void)srcMode;
  (void)atimeSec;
  (void)atimeNsec;
  struct __utimbuf64 tb;
  tb.actime = (time_t)mtimeSec;
  tb.modtime = (time_t)mtimeSec;
  std::wstring wdst = U8ToWide(dstPath.c_str());
  if (_wutime64(wdst.c_str(), &tb) != 0) {
    *errMsg = kTimeMsg;
    return errno;
  }
#else
  if (chmod(dstPath.c_str(), (mode_t)srcMode) != 0) {
    *errMsg = kModeMsg;
    return errno;
  }
  struct timespec times[2];
  times[0].tv_sec = (time_t)atimeSec;
  times[0].tv_nsec = (long)atimeNsec;
  times[1].tv_sec = (time_t)mtimeSec;
  times[1].tv_nsec = (long)mtimeNsec;
  if (utimensat(AT_FDCWD, dstPath.c_str(), times, 0) != 0) {
    *errMsg = kTimeMsg;
    return errno;
  }
#endif
  return 0;
}
#if !defined(_WIN32) && (defined(__APPLE__) || defined(__linux__))
// Best-effort POSIX xattr copy (Linux/macOS signatures differ). Every failure
// is silently ignored: xattrs are a bonus, the preserveMeta contract is
// mode + timestamps. Values larger than the fixed buffers are skipped.
static void CopyXattrsBestEffort(const std::string &srcPath, const std::string &dstPath) {
  char names[4096];
#ifdef __APPLE__
  ssize_t n = listxattr(srcPath.c_str(), names, sizeof(names), 0);
#else
  ssize_t n = listxattr(srcPath.c_str(), names, sizeof(names));
#endif
  if (n <= 0) {
    return;
  }
  char val[65536];
  ssize_t i = 0;
  while (i < n) {
    const char *name = names + i;
    size_t nameLen = strlen(name);
    i += (ssize_t)nameLen + 1;
    if (nameLen == 0 || nameLen > 255) {
      continue;
    }
#ifdef __APPLE__
    ssize_t vlen = getxattr(srcPath.c_str(), name, val, sizeof(val), 0, 0);
#else
    ssize_t vlen = getxattr(srcPath.c_str(), name, val, sizeof(val));
#endif
    if (vlen <= 0) {
      continue;
    }
#ifdef __APPLE__
    setxattr(dstPath.c_str(), name, val, (size_t)vlen, 0, 0);
#else
    setxattr(dstPath.c_str(), name, val, (size_t)vlen, 0);
#endif
  }
}
#else
static void CopyXattrsBestEffort(const std::string &srcPath, const std::string &dstPath) {
  (void)srcPath;
  (void)dstPath;
}
#endif
LangSlot FsCopy(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "copyFile", args, argc, 2)) {
    return api->MakeVoid(api);
  }
  // Resume: copy completed
  if (api->coro->ResumeContext(api) != nullptr) {
    FsAsyncContext *ctx = (FsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->errorMsg != nullptr) {
      RaiseAsyncError(api, ctx);  // frees ctx, then reports
      return api->MakeVoid(api);
    }
    // Free the context before the failure report so no path leaks it.
    bool ioError = !ctx->resultBool;
    std::string pathCopy = ctx->origPath != nullptr ? ctx->origPath : "";
    int errCopy = ctx->errnoVal;
    FsAsyncContextFree(ctx);
    if (ioError) {
      RaiseFsErrnoError(api, "OSError", "copyFile: I/O error during copy", pathCopy, errCopy != 0 ? errCopy : EIO);
    }
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "copyFile requires (src: str, dst: str)");
    return api->MakeVoid(api);
  }
  // preserveMeta must be a boolean (TypeError otherwise).
  // false (the default) keeps the plain-copy behavior: the destination gets
  // fresh timestamps and default permissions.
  bool preserveMeta = false;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "copyFile: preserveMeta must be a bool");
      return api->MakeVoid(api);
    }
    preserveMeta = args[2].value.boolVal;
  }
  std::string resolvedSrc = ResolvePath(args[0].value.strVal);
  std::string resolvedDst = ResolvePath(args[1].value.strVal);
  // Classify the source first so a missing or directory source reports its
  // own error type, not the same-file shape below.
  std::string origSrc = args[0].value.strVal;
  struct stat srcStat;
  if (PlatformStat(resolvedSrc.c_str(), &srcStat) != 0) {
    // classify by errno (EACCES -> PermissionError).
    int err = errno;
    const char *typeName = (err == EACCES || err == EPERM) ? "PermissionError" : "FileNotFoundError";
    RaiseFsErrnoError(api, typeName, "copyFile: cannot stat source", origSrc, err);
    return api->MakeVoid(api);
  }
  if (S_ISDIR(srcStat.st_mode)) {
    RaiseFsError(api, "IsADirectoryError", "copyFile: source is a directory, use copyTree instead", origSrc);
    return api->MakeVoid(api);
  }
  // Same file must refuse BEFORE opening the destination: the copy opens dst
  // "wb" first, which would truncate the shared file to empty through the
  // source's own handle - silent data loss. Python and GNU cp refuse the
  // same shape. Identity is the resolved path AND the (st_dev, st_ino) pair:
  // a hard link (or a bind mount / firmlink) shares the inode under a
  // different path string, and the string comparison alone copied the file
  // onto itself. Platforms without meaningful inode numbers in stat (st_ino
  // stays 0) keep the string comparison only.
  if (!resolvedSrc.empty() && resolvedSrc == resolvedDst) {
    RaiseFsErrnoError(api, "OSError", "copyFile: source and destination are the same file", origSrc, EINVAL);
    return api->MakeVoid(api);
  }
  if (srcStat.st_ino != 0) {
    struct stat dstStat;
    if (PlatformStat(resolvedDst.c_str(), &dstStat) == 0 && dstStat.st_dev == srcStat.st_dev &&
        dstStat.st_ino == srcStat.st_ino) {
      RaiseFsErrnoError(api, "OSError", "copyFile: source and destination are the same file", args[1].value.strVal,
                        EINVAL);
      return api->MakeVoid(api);
    }
  }
  // The copy writes the source's whole content at the destination: judge the
  // per-call quota on the source size before any destination side effect.
  if (FsCheckWriteBudget(api, "copyFile", static_cast<size_t>(srcStat.st_size))) {
    return api->MakeVoid(api);
  }
  // Not in coroutine context - synchronous fallback
  if (api->coro->Frame(api) == nullptr) {
    FILE *src = PlatformFopen(resolvedSrc.c_str(), "rb");
    if (src == nullptr) {
      RaiseFsErrnoError(api, "OSError", "copyFile: cannot open source file", origSrc, errno);
      return api->MakeVoid(api);
    }
    FILE *dst = PlatformFopen(resolvedDst.c_str(), "wb");
    if (dst == nullptr) {
      fclose(src);
      if (errno == EACCES) {
        RaiseFsErrnoError(api, "PermissionError", "copyFile: cannot create destination file", args[1].value.strVal,
                          errno);
      } else {
        RaiseFsErrnoError(api, "OSError", "copyFile: cannot create destination file", args[1].value.strVal, errno);
      }
      return api->MakeVoid(api);
    }
    bool ok = true;
    char buf[4096];
    while (true) {
      size_t n = fread(buf, 1, sizeof(buf), src);
      if (n == 0) {
        if (ferror(src)) {
          ok = false;
        }
        break;
      }
      if (fwrite(buf, 1, n, dst) != n) {
        ok = false;
        break;
      }
    }
    // A payload smaller than the stdio buffer only lands on disk at close
    // time: a failed close (ENOSPC, EPIPE) must fail the copy instead of
    // reporting a fake success over an empty or short destination. The
    // write family checks fflush||fclose the same way.
    int closeErr = 0;
    if (fclose(src) != 0 && closeErr == 0) {
      closeErr = errno;
    }
    if (fclose(dst) != 0 && closeErr == 0) {
      closeErr = errno;
    }
    if (!ok || closeErr != 0) {
      RaiseFsErrnoError(api, "OSError", "copyFile: I/O error during copy", origSrc, closeErr != 0 ? closeErr : EIO);
      return api->MakeVoid(api);
    }
    if (preserveMeta) {
      long long atimeSec = 0;
      long long atimeNsec = 0;
      long long mtimeSec = 0;
      long long mtimeNsec = 0;
      long long ctimeSec = 0;
      long long ctimeNsec = 0;
      StatTimesToScalars(srcStat, &atimeSec, &atimeNsec, &mtimeSec, &mtimeNsec, &ctimeSec, &ctimeNsec);
      const char *errMsg = nullptr;
      int err = ApplyCopyMeta(resolvedDst, srcStat.st_mode & 07777, atimeSec, atimeNsec, mtimeSec, mtimeNsec, &errMsg);
      if (err != 0) {
        RaiseFsErrnoError(api, "OSError", errMsg, origSrc, err);
        return api->MakeVoid(api);
      }
      CopyXattrsBestEffort(resolvedSrc, resolvedDst);
    }
    return api->MakeVoid(api);
  }
  // First call: dispatch copy to background thread, yield
  FsAsyncContext *actx = FsAsyncContextNew();
  actx->langCoro = api->coro->Frame(api);
  actx->langApi = api;
  actx->path = strdup(resolvedSrc.c_str());
  actx->destPath = strdup(resolvedDst.c_str());
  actx->origPath = strdup(args[0].value.strVal);
  actx->resultBool = 0;
  actx->preserveMeta = preserveMeta ? 1 : 0;
  if (preserveMeta) {
    actx->srcMode = srcStat.st_mode & 07777;
    long long ctimeSec = 0;
    long long ctimeNsec = 0;
    StatTimesToScalars(srcStat, &actx->srcAtimeSec, &actx->srcAtimeNsec, &actx->srcMtimeSec, &actx->srcMtimeNsec,
                       &ctimeSec, &ctimeNsec);
  }
  FsInitCoro(api);
  // The work item holds its own reference until the completion runs, so the
  // exit teardown can detach the coroutine side without freeing a context a
  // worker is still using.
  FsAsyncContextAcquire(actx);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *ac = (FsAsyncContext *)c;
        FILE *src = PlatformFopen(ac->path, "rb");
        if (src == nullptr) {
          RecordOpenFailure(ac, "copyFile", ac->origPath);
          return;
        }
        FILE *dst = PlatformFopen(ac->destPath, "wb");
        if (dst == nullptr) {
          fclose(src);
          RecordOpenFailure(ac, "copyFile", ac->destPath);
          return;
        }
        bool ok = true;
        char buf[4096];
        while (true) {
          size_t n = fread(buf, 1, sizeof(buf), src);
          if (n == 0) {
            if (ferror(src)) {
              ok = false;
            }
            break;
          }
          if (fwrite(buf, 1, n, dst) != n) {
            ok = false;
            break;
          }
        }
        int closeErr = 0;
        if (fclose(src) != 0 && closeErr == 0) {
          closeErr = errno;
        }
        if (fclose(dst) != 0 && closeErr == 0) {
          closeErr = errno;
        }
        ac->resultBool = (ok && closeErr == 0) ? 1 : 0;
        if (!ac->resultBool) {
          ac->errnoVal = closeErr != 0 ? closeErr : EIO;
        }
        if (ok && ac->preserveMeta) {
          const char *errMsg = nullptr;
          int err = ApplyCopyMeta(ac->destPath != nullptr ? ac->destPath : "", ac->srcMode, ac->srcAtimeSec,
                                  ac->srcAtimeNsec, ac->srcMtimeSec, ac->srcMtimeNsec, &errMsg);
          if (err != 0) {
            // Record for the typed report on resume (the worker thread
            // cannot touch the VM); the existing RaiseAsyncError path
            // carries the message, type, errno, and the user's source path.
            ac->errnoVal = err;
            ac->errorType = "OSError";
            ac->errorMsg = strdup(errMsg);
          } else {
            CopyXattrsBestEffort(ac->path != nullptr ? ac->path : "", ac->destPath != nullptr ? ac->destPath : "");
          }
        }
      },
    .ctx = actx,
    .onComplete = FsWorkerComplete,
  });
  FsParkAndYield(api, actx, FsCoroContextCleanup);
  return api->MakeVoid(api);
}
// NOTE: Synchronous - metadata ops are fast (< 1ms).
// Windows maps ERROR_PATH_NOT_FOUND (raised both when a component is missing
// AND when a component is a file) to std::errc::no_such_file_or_directory,
// while POSIX mkdir distinguishes ENOTDIR. The fs module requires
// NotADirectoryError when a path component is a file, so disambiguate by
// walking up to the nearest existing ancestor of the (nonexistent) target.
#ifdef _WIN32
static bool NearestExistingAncestorIsFile(const std::string &path) {
  std::filesystem::path p(path);
  p = p.parent_path();  // the target itself is known not to exist
  while (!p.empty() && p != p.root_path()) {
    std::error_code existsEc;
    if (std::filesystem::exists(p, existsEc)) {
      std::error_code dirEc;
      return !std::filesystem::is_directory(p, dirEc);
    }
    p = p.parent_path();
  }
  return false;
}
#endif  // _WIN32
// Classify a mkdir errno (full typed-error family with
// .path/.errno attrs). Kept in one place so the non-recursive and recursive
// POSIX creation paths report identically.
static void RaiseMkdirErrno(LangModuleApi *api, const std::string &origPath, int err) {
  if (err == ENOTDIR) {
    RaiseFsErrnoError(api, "NotADirectoryError", "mkDir: a path component is not a directory", origPath, ENOTDIR);
    return;
  }
  if (err == EACCES || err == EPERM) {
    RaiseFsErrnoError(api, "PermissionError", "mkDir: permission denied", origPath, EACCES);
    return;
  }
  if (err == ELOOP) {
    RaiseFsErrnoError(api, "OSError", "mkDir: too many symbolic links in path", origPath, ELOOP);
    return;
  }
  if (err == ENOSPC) {
    RaiseFsErrnoError(api, "OSError", "mkDir: no space left on device", origPath, ENOSPC);
    return;
  }
  if (err == ENAMETOOLONG) {
    RaiseFsErrnoError(api, "OSError", "mkDir: name too long", origPath, ENAMETOOLONG);
    return;
  }
  if (err == EROFS) {
    RaiseFsErrnoError(api, "OSError", "mkDir: read-only file system", origPath, EROFS);
    return;
  }
  RaiseFsErrnoError(api, "OSError", "mkDir: failed to create directory", origPath, err);
}
#ifndef _WIN32
// POSIX recursive mkdir with a caller mode: walk up to the deepest existing
// ancestor (collecting missing levels), then create every missing level
// shallowest-first, all with the same mode (every directory the call creates
// gets `mode`; umask applies per mkdir(2)).
static void MkdirAllPosix(LangModuleApi *api, const std::string &resolvedPath, const std::string &origPath,
                          unsigned int mode) {
  std::vector<std::string> missing;
  std::string cur = resolvedPath;
  while (true) {
    struct stat st;
    if (PlatformStat(cur.c_str(), &st) == 0) {
      if (!S_ISDIR(st.st_mode)) {
        RaiseFsErrnoError(api, "NotADirectoryError", "mkDir: a path component is not a directory", origPath, ENOTDIR);
        return;
      }
      break;
    }
    int statErr = errno;
    if (statErr != ENOENT) {
      RaiseMkdirErrno(api, origPath, statErr);
      return;
    }
    missing.push_back(cur);
    if (cur == "/") {
      break;  // "/" probed missing cannot happen; guard against a stray loop
    }
    size_t slash = cur.find_last_of('/');
    if (slash == std::string::npos) {
      break;  // relative single component; the cwd is its existing parent
    }
    cur = slash == 0 ? "/" : cur.substr(0, slash);
  }
  for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
    if (::mkdir(it->c_str(), (mode_t)mode) != 0) {
      int err = errno;
      if (err == EEXIST) {
        // An intermediate level created concurrently: tolerate a directory,
        // reject a file component.
        struct stat st;
        if (PlatformStat(it->c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
          continue;
        }
        RaiseFsErrnoError(api, "NotADirectoryError", "mkDir: a path component is not a directory", origPath, ENOTDIR);
        return;
      }
      RaiseMkdirErrno(api, origPath, err);
      return;
    }
  }
}
#endif  // !_WIN32
LangSlot FsMkdir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "mkDir", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "mkDir requires a string path");
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::string origPath = args[0].value.strVal;
  bool recursive = false;
  bool existOk = false;
  unsigned int mode = 0755;
  // recursive/existOk must be booleans (TypeError otherwise).
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "mkDir: recursive must be a bool");
      return api->MakeVoid(api);
    }
    recursive = args[1].value.boolVal;
  }
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "mkDir: existOk must be a bool");
      return api->MakeVoid(api);
    }
    existOk = args[2].value.boolVal;
  }
  // mode must be an int in 0..0o7777 (ValueError otherwise);
  // absent/void keeps the 0o755 default. umask applies per mkdir(2). Windows
  // ignores the parameter (no POSIX permission bits).
  if (argc >= 4 && args[3].type != LANG_SLOT_VOID) {
    if (args[3].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "mkDir: mode must be an int");
      return api->MakeVoid(api);
    }
    long long m = args[3].value.intVal;
    if (m < 0 || m > 07777) {
      RaiseErr(api, "ValueError", "mkDir: mode out of range (0..0o7777)");
      return api->MakeVoid(api);
    }
    mode = (unsigned int)m;
  }
  // Pre-check: existing path. NOTE: std::filesystem::create_directory returns
  // false WITHOUT setting ec when the directory already exists, so the
  // FileExistsError decision must be made here.
  {
    struct stat st;
    if (PlatformStat(resolvedPath.c_str(), &st) == 0) {
      if (S_ISDIR(st.st_mode)) {
        if (!existOk) {
          RaiseFsErrnoError(api, "FileExistsError", "mkDir: directory already exists", origPath, EEXIST);
        }
        return api->MakeVoid(api);
      }
      // Path exists but is not a directory (a file) -- always an error
      RaiseFsErrnoError(api, "FileExistsError", "mkDir: path exists and is not a directory", origPath, EEXIST);
      return api->MakeVoid(api);
    }
  }
#ifdef _WIN32
  (void)mode;  // Windows has no POSIX permission bits; the parameter is accepted and ignored
  std::error_code ec;
  bool created = false;
  if (recursive) {
    created = std::filesystem::create_directories(resolvedPath, ec);
  } else {
    created = std::filesystem::create_directory(resolvedPath, ec);
  }
  if (ec) {
    // full errno classification with .path/.errno attrs.
    if (ec == std::errc::no_such_file_or_directory) {
      // Disambiguate Windows ERROR_PATH_NOT_FOUND: a component that exists as
      // a file means the path traverses a file -> NotADirectoryError.
      if (NearestExistingAncestorIsFile(resolvedPath)) {
        RaiseFsErrnoError(api, "NotADirectoryError", "mkDir: a path component is not a directory", origPath, ENOTDIR);
        return api->MakeVoid(api);
      }
      RaiseFsErrnoError(api, "FileNotFoundError", "mkDir: parent directory does not exist", origPath, ENOENT);
      return api->MakeVoid(api);
    }
    if (ec == std::errc::not_a_directory) {
      RaiseFsErrnoError(api, "NotADirectoryError", "mkDir: a path component is not a directory", origPath, ENOTDIR);
      return api->MakeVoid(api);
    }
    if (ec == std::errc::permission_denied) {
      RaiseFsErrnoError(api, "PermissionError", "mkDir: permission denied", origPath, EACCES);
      return api->MakeVoid(api);
    }
    RaiseFsErrnoError(api, "OSError", "mkDir: failed to create directory", origPath, ec.value());
    return api->MakeVoid(api);
  }
  (void)created;
  return api->MakeVoid(api);
#else
  if (!recursive) {
    if (::mkdir(resolvedPath.c_str(), (mode_t)mode) != 0) {
      int err = errno;
      if (err == EEXIST) {
        // Lost a race with a concurrent creator: same verdicts as the
        // pre-check above.
        struct stat st;
        if (PlatformStat(resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
          if (!existOk) {
            RaiseFsErrnoError(api, "FileExistsError", "mkDir: directory already exists", origPath, EEXIST);
          }
          return api->MakeVoid(api);
        }
        RaiseFsErrnoError(api, "FileExistsError", "mkDir: path exists and is not a directory", origPath, EEXIST);
        return api->MakeVoid(api);
      }
      if (err == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "mkDir: parent directory does not exist", origPath, ENOENT);
        return api->MakeVoid(api);
      }
      RaiseMkdirErrno(api, origPath, err);
      return api->MakeVoid(api);
    }
    return api->MakeVoid(api);
  }
  MkdirAllPosix(api, resolvedPath, origPath, mode);
  return api->MakeVoid(api);
#endif
}
LangSlot FsRmdir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "removeDir", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "removeDir requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  // A symbolic link root must fail like rmdir(2), which does not accept a
  // link: resolving the path first would rmdir the LINKED directory through
  // the link and leave the caller believing it removed the link itself.
  // Removing the link entry goes through removeFile. The probe normalizes
  // tilde and trailing separators / "." / ".." tails, so spelled variants of
  // a link ("~/link", "link/", "link/.") cannot slip to the resolving path.
  std::string probePath = RootProbePath(origPath);
  if (PlatformIsSymlink(probePath.c_str())) {
    RaiseFsError(api, "NotADirectoryError",
                 "removeDir: refusing a symbolic link path (POSIX rmdir does not accept links); remove the link "
                 "itself with removeFile",
                 origPath);
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
#ifdef _WIN32
  std::wstring wpath = U8ToWide(resolvedPath.c_str());
  // Windows never reports ENOTDIR from _wrmdir (it returns EACCES for a file
  // path), so detect the not-a-directory case explicitly to keep the SPEC
  // NotADirectoryError semantic.
  struct _stat64 st;
  if (_wstat64(wpath.c_str(), &st) == 0 && (st.st_mode & _S_IFDIR) == 0) {
    RaiseFsError(api, "NotADirectoryError", "removeDir: path is not a directory", origPath);
    return api->MakeVoid(api);
  }
  int rmResult = _wrmdir(wpath.c_str());
#else
  int rmResult = rmdir(resolvedPath.c_str());
#endif
  if (rmResult != 0) {
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "removeDir: directory does not exist", origPath, errno);
    } else if (errno == ENOTEMPTY || errno == EEXIST) {
      RaiseFsErrnoError(api, "OSError", "removeDir: directory not empty", origPath, errno);
    } else if (errno == ENOTDIR) {
      RaiseFsErrnoError(api, "NotADirectoryError", "removeDir: path is not a directory", origPath, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "removeDir: permission denied", origPath, errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "removeDir: failed to remove directory", origPath, errno);
    }
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot FsListdir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "listDir", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "listDir requires a string path");
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Check path type first
  std::string origPath = args[0].value.strVal;
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "listDir: directory does not exist", origPath, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "listDir: permission denied", origPath, errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "listDir: cannot stat path", origPath, errno);
    }
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  if (!S_ISDIR(st.st_mode)) {
    RaiseFsErrnoError(api, "NotADirectoryError", "listDir: path is not a directory", origPath, ENOTDIR);
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
#ifdef _WIN32
  // Build the search pattern from the UTF-8 path via the wide API. Constructing
  // std::filesystem::path from a const char* would interpret it as ANSI codepage
  // on Windows, so convert with U8ToWide first.
  std::wstring wpath = U8ToWide(resolvedPath.c_str());
  std::wstring searchPath = (std::filesystem::path(wpath) / L"*").wstring();
  WIN32_FIND_DATAW findData;
  HANDLE hFind = FindFirstFileW(searchPath.c_str(), &findData);
  if (hFind == INVALID_HANDLE_VALUE) {
    RaiseFsErrnoError(api, "OSError", "listDir: FindFirstFileW failed", origPath, GetLastError());
    return list;
  }
  do {
    if (wcscmp(findData.cFileName, L".") == 0 || wcscmp(findData.cFileName, L"..") == 0) {
      continue;
    }
    // A wide file name can expand up to 4x when encoded as UTF-8 (e.g. CJK
    // glyphs). Use a dynamic buffer sized for the worst case. Both the sizing
    // call and the conversion count the terminating null, so a successful
    // conversion returns len == bufLen; 0 signals failure.
    int bufLen = WideCharToMultiByte(CP_UTF8, 0, findData.cFileName, -1, nullptr, 0, nullptr, nullptr);
    if (bufLen > 0) {
      std::string name(static_cast<size_t>(bufLen) - 1, '\0');
      int len = WideCharToMultiByte(CP_UTF8, 0, findData.cFileName, -1, &name[0], bufLen, nullptr, nullptr);
      if (len > 0) {
        api->Set(api, list, api->MakeVoid(api), api->MakeString(api, name.data(), name.size()), LANG_SET_APPEND);
      }
    }
  } while (FindNextFileW(hFind, &findData));
  FindClose(hFind);
#else
  DIR *dir = nullptr;
  // EINTR on open: transient, POSIX-retryable (see FsScanDir).
  int openEintr = 0;
  while (true) {
    dir = opendir(resolvedPath.c_str());
    if (dir != nullptr || errno != EINTR) {
      break;
    }
    openEintr += 1;
    if (openEintr >= 16) {
      break;  // pathological signal storm: report through the taxonomy below
    }
  }
  if (dir == nullptr) {
    int err = errno;
    if (err == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "listDir: permission denied", origPath, err);
    } else {
      RaiseFsErrnoError(api, "OSError", "listDir: cannot open directory", origPath, err);
    }
    return list;
  }
  struct dirent *entry;
  // readdir returning nullptr with errno != 0 signals an I/O error, not EOF
  // -- fail loudly instead of silently returning a partial listing. EINTR is
  // transient and retryable (same handling as the opendir loop above): a
  // signal landing mid-read of a large directory must not fail the call.
  int readErr = 0;
  int eintrRetries = 0;
  while (true) {
    errno = 0;
    entry = readdir(dir);
    if (entry != nullptr) {
      eintrRetries = 0;
      const char *name = entry->d_name;
      if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        continue;
      }
      api->Set(api, list, api->MakeVoid(api), MkStr(api, name), LANG_SET_APPEND);
      continue;
    }
    readErr = errno;
    if (readErr == EINTR && eintrRetries < 16) {
      eintrRetries += 1;
      continue;  // retry the interrupted read
    }
    break;  // EOF or a non-retryable error
  }
  closedir(dir);
  if (readErr != 0) {
    RaiseFsErrnoError(api, "OSError", "listDir: directory read failed", origPath, readErr);
    return list;
  }
#endif
  return list;
}
LangSlot FsIsdir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "isDir", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isDir requires a string path");
    return api->MakeBool(api, 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    return api->MakeBool(api, 0);
  }
  return api->MakeBool(api, S_ISDIR(st.st_mode));
}
LangSlot FsIsfile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "isFile", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isFile requires a string path");
    return api->MakeBool(api, 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    return api->MakeBool(api, 0);
  }
  return api->MakeBool(api, S_ISREG(st.st_mode));
}
LangSlot FsSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "size", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "size requires a string path");
    return api->MakeInt(api, -1);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::string origPath = args[0].value.strVal;
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    if (errno == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "size: file does not exist", origPath, errno);
    } else if (errno == EACCES) {
      RaiseFsErrnoError(api, "PermissionError", "size: permission denied", origPath, errno);
    } else {
      RaiseFsErrnoError(api, "OSError", "size: cannot stat file", origPath, errno);
    }
    return api->MakeInt(api, -1);
  }
  // Directory returns -1 (impl-defined)
  if (S_ISDIR(st.st_mode)) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<long>(st.st_size));
}
LangSlot FsRealpath(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "realpath", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "realpath requires a string argument");
    return api->MakeVoid(api);
  }
  const std::string &input = args[0].value.strVal;
  // realpath no longer expands ~ (path.expandUser handles that).
  // Do lexical normalization + symlink resolution and always return an absolute
  // path; relative inputs resolve against the current directory. On Windows the
  // wide path is used so CJK names survive the ANSI code page conversion the
  // narrower overload would perform (see ResolvePath).
  std::error_code ec;
#ifdef _WIN32
  fs::path abs(U8ToWide(input.c_str()));
#else
  fs::path abs(input);
#endif
  if (!abs.is_absolute()) {
    abs = fs::current_path(ec) / abs;
    if (ec) {
      abs = fs::path(input);
    }
  }
  abs = fs::weakly_canonical(abs, ec);
#ifdef _WIN32
  std::wstring wconv = (ec ? abs.lexically_normal() : abs).wstring();
  int len = WideCharToMultiByte(CP_UTF8, 0, wconv.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string result;
  if (len > 0) {
    result.resize(static_cast<size_t>(len) - 1);
    WideCharToMultiByte(CP_UTF8, 0, wconv.c_str(), -1, &result[0], len, nullptr, nullptr);
  }
#else
  std::string result = (ec ? abs.lexically_normal() : abs).string();
#endif
  if (result.empty()) {
    result = input;
  }
  return api->MakeString(api, result.data(), result.size());
}
// ========== New function implementations ==========
LangSlot FsWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "writeBytes", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_BYTES) {
    RaiseErr(api, "TypeError", "writeBytes requires (path: str, data: bytes)");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Validate BEFORE opening (a failed call must not truncate/create the
  // target file). data is bytes-only.
  const char *payload = ((LangBytesBuffer *)args[1].value.ptrVal)->data;
  size_t dataLen = ((LangBytesBuffer *)args[1].value.ptrVal)->len;
  if (FsCheckWriteBudget(api, "writeBytes", dataLen)) {
    return api->MakeVoid(api);
  }
  FILE *fp = PlatformFopen(resolvedPath.c_str(), "wb");
  if (fp == nullptr) {
    int err = errno;
    const char *typeName = "OSError";
    const char *msg = "writeBytes: cannot open file for writing";
    if (err == ENOENT) {
      typeName = "FileNotFoundError";
      msg = "writeBytes: parent directory does not exist";
    } else if (err == EACCES || err == EPERM) {
      typeName = "PermissionError";
      msg = "writeBytes: permission denied";
    } else if (err == EISDIR) {
      typeName = "IsADirectoryError";
      msg = "writeBytes: path is a directory";
    }
    RaiseFsErrnoError(api, typeName, msg, origPath, err);
    return api->MakeVoid(api);
  }
  size_t written = fwrite(payload, 1, dataLen, fp);
  bool closeFailed = (std::fflush(fp) != 0) || (fclose(fp) != 0);
  if (written != dataLen || closeFailed) {
    RaiseFsErrnoError(api, "OSError", "writeBytes: write failed", origPath, written != dataLen ? EIO : errno);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot FsAppendFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "appendFile", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "appendFile requires (path: str, content: str|bytes)");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // Validate content type BEFORE opening (no side effects on type errors).
  const char *payload = nullptr;
  size_t dataLen = 0;
  if (args[1].type == LANG_SLOT_STRING) {
    payload = args[1].value.strVal;
    dataLen = LangSlotStrLen(&args[1]);
  } else if (args[1].type == LANG_SLOT_BYTES) {
    payload = ((LangBytesBuffer *)args[1].value.ptrVal)->data;
    dataLen = ((LangBytesBuffer *)args[1].value.ptrVal)->len;
  } else {
    RaiseErr(api, "TypeError", "appendFile: content must be str or bytes");
    return api->MakeVoid(api);
  }
  if (FsCheckWriteBudget(api, "appendFile", dataLen)) {
    return api->MakeVoid(api);
  }
  FILE *fp = PlatformFopen(resolvedPath.c_str(), "ab");
  if (fp == nullptr) {
    int err = errno;
    const char *typeName = "OSError";
    const char *msg = "appendFile: cannot open file for appending";
    if (err == ENOENT) {
      typeName = "FileNotFoundError";
      msg = "appendFile: parent directory does not exist";
    } else if (err == EACCES || err == EPERM) {
      typeName = "PermissionError";
      msg = "appendFile: permission denied";
    } else if (err == EISDIR) {
      typeName = "IsADirectoryError";
      msg = "appendFile: path is a directory";
    }
    RaiseFsErrnoError(api, typeName, msg, origPath, err);
    return api->MakeVoid(api);
  }
  size_t written = fwrite(payload, 1, dataLen, fp);
  bool closeFailed = (std::fflush(fp) != 0) || (fclose(fp) != 0);
  if (written != dataLen || closeFailed) {
    RaiseFsErrnoError(api, "OSError", "appendFile: write failed", origPath, written != dataLen ? EIO : errno);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot FsRemoveTree(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "removeTree", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "removeTree requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  if (RefuseSymlinkRoot(api, origPath, "removeTree")) {
    return api->MakeVoid(api);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  std::error_code ec;
  if (!std::filesystem::exists(resolvedPath, ec)) {
    if (ec) {
      RaiseFsErrnoError(api, "OSError", "removeTree: cannot inspect path", origPath, ec.value());
      return api->MakeVoid(api);
    }
    RaiseFsErrnoError(api, "FileNotFoundError", "removeTree: path does not exist", origPath, ENOENT);
    return api->MakeVoid(api);
  }
  std::filesystem::remove_all(resolvedPath, ec);
  if (ec) {
    RaiseFsErrnoError(api, "OSError", "removeTree: failed to remove path", origPath, ec.value());
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// ========== copyTree: controlled recursive copy ==========
// State shared by the copyTree walker: the original (user-spelled) source
// path for error reporting, whether interior symlinks are followed, and the
// per-traversal canonical stacks that refuse link cycles when following.
// Cycle refusal is scoped to the current recursion path (entered on descent,
// left on return): two links to one directory each expand, while a link back
// to a directory already on the stack is a real loop. The quota pre-pass and
// the copy walk the tree with separate stacks, so the pre-pass can never
// poison the copy's bookkeeping.
struct CopyTreeState {
  LangModuleApi *api;
  const std::string *origSrc;
  bool followLinks;
  std::unordered_set<std::string> walkStack;
  std::unordered_set<std::string> measureStack;
};
// Plain-string form of a path (its u8 bytes), used for canonical stack keys
// and for error paths.
static std::string CopyTreePathKey(const std::filesystem::path &p) {
  auto bytes = p.u8string();
  return std::string(bytes.begin(), bytes.end());
}
// Report the OSError variant the tree operations use, carrying the
// user-spelled source path and the mapped errno.
static void RaiseCopyTreeError(LangModuleApi *api, const std::string &origSrc, const char *msg, int err) {
  RaiseFsErrnoError(api, "OSError", msg, origSrc, err);
}
// Copy one regular file. Uses copy_file so the copy carries the source's
// permissions (the previous std::filesystem::copy recursive behavior).
// Failures attribute the destination path: the write side is where tree
// copies fail in practice. Returns false when the failure report was
// raised; the walker stops and every frame propagates it up to the
// exported call, which returns and lets the boundary raise the error.
static bool CopyTreeFile(CopyTreeState &st, const std::filesystem::path &from, const std::filesystem::path &to) {
  std::error_code ec;
  std::filesystem::copy_file(from, to, std::filesystem::copy_options::none, ec);
  if (ec) {
    RaiseFsErrnoError(st.api, "OSError", "copyTree: failed to copy a file", CopyTreePathKey(to), ec.value());
    return false;
  }
  return true;
}
// Resolve a symlink entry to its follow target, refusing dangling links: a
// follow-mode copy cannot materialize an absent target, and silently
// dropping the entry would hide the broken reference. Returns false when
// the failure report was raised; on success the target lands in out.
static bool CopyTreeFollowTarget(CopyTreeState &st, const std::filesystem::path &from, std::filesystem::path &out) {
  std::error_code resEc;
  auto target = std::filesystem::weakly_canonical(from, resEc);
  if (resEc) {
    RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot resolve a symlink target", resEc.value());
    return false;
  }
  std::error_code existsEc;
  if (existsEc || !std::filesystem::exists(target, existsEc)) {
    RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot follow a dangling symlink", ENOENT);
    return false;
  }
  out = target;
  return true;
}
// Recursively copy a directory tree. Interior symlinks are copied AS links
// by default (the same default as cp -R / rsync -a / Node fs.cp / Go
// os.CopyFS): the link text is recreated at the destination and nothing
// outside the source tree is read, which also makes link cycles impossible.
// With followLinks set, directory links are dereferenced and expanded (with
// a canonical-visited set refusing cycles) and file links copy their
// target's content. Returns false when a failure report was raised; the
// walk stops there (a symlink loop refused once must not recurse forever).
static bool CopyTreeWalk(CopyTreeState &st, const std::filesystem::path &src, const std::filesystem::path &dst) {
  std::error_code itEc;
  std::filesystem::directory_iterator it(src, itEc);
  if (itEc) {
    RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot iterate a directory", itEc.value());
    return false;
  }
  for (const auto &entry : it) {
    std::error_code entryEc;
    std::filesystem::path from = entry.path();
    std::filesystem::path to = dst / from.filename();
    bool isLink = entry.is_symlink(entryEc);
    if (entryEc) {
      RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot inspect an entry", entryEc.value());
      return false;
    }
    if (isLink && !st.followLinks) {
      // Recreate the link text at the destination (dangling links included).
      std::error_code linkEc;
      std::filesystem::copy_symlink(from, to, linkEc);
      if (linkEc) {
        RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: failed to copy a symlink", linkEc.value());
        return false;
      }
      continue;
    }
    if (isLink && st.followLinks) {
      // Dereference: decide by the TARGET's kind. A directory link expands
      // into a real directory; cycle refusal keeps a self-referencing tree
      // from recursing forever.
      std::filesystem::path target;
      if (!CopyTreeFollowTarget(st, from, target)) {
        return false;
      }
      std::error_code kindEc;
      bool targetIsDir = std::filesystem::is_directory(target, kindEc);
      if (kindEc) {
        RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot inspect a symlink target", kindEc.value());
        return false;
      }
      if (targetIsDir) {
        std::string key = CopyTreePathKey(target);
        if (!st.walkStack.insert(key).second) {
          RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: symlink loop detected while following links", ELOOP);
          return false;
        }
        std::error_code mkEc;
        std::filesystem::create_directory(to, target, mkEc);
        if (mkEc) {
          RaiseFsErrnoError(st.api, "OSError", "copyTree: failed to create a directory", CopyTreePathKey(to),
                            mkEc.value());
          return false;
        }
        if (!CopyTreeWalk(st, target, to)) {
          return false;
        }
        st.walkStack.erase(key);
        continue;
      }
      if (!CopyTreeFile(st, target, to)) {
        return false;
      }
      continue;
    }
    std::error_code kindEc;
    bool isDir = entry.is_directory(kindEc);
    if (kindEc) {
      RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot inspect an entry", kindEc.value());
      return false;
    }
    if (isDir) {
      std::error_code mkEc;
      // Attributes copied from the source directory (the recursive std
      // copy behavior this walker replaces).
      std::filesystem::create_directory(to, from, mkEc);
      if (mkEc) {
        // Target-side attribution: the destination directory is where the
        // creation failed (read-only parent, existing non-directory), the
        // same rule the file-copy and symlink-create paths follow.
        RaiseFsErrnoError(st.api, "OSError", "copyTree: failed to create a directory", CopyTreePathKey(to),
                          mkEc.value());
        return false;
      }
      if (!CopyTreeWalk(st, from, to)) {
        return false;
      }
      continue;
    }
    if (entry.is_regular_file(kindEc)) {
      if (!CopyTreeFile(st, from, to)) {
        return false;
      }
      continue;
    }
    // Other entry kinds (fifos, sockets, devices) are skipped: the previous
    // recursive copy had no meaningful behavior for them either, and
    // silently skipping keeps tree copies portable.
  }
  return true;
}
// Sum the byte total a copy would write, walking the source with the same
// link policy as the copy itself. Runs BEFORE any destination side effect so
// a quota rejection leaves the destination untouched. Returns false when a
// failure report was raised; the walk stops and the caller gives up.
static bool CopyTreeMeasure(CopyTreeState &st, const std::filesystem::path &src, long long &out) {
  std::error_code itEc;
  std::filesystem::directory_iterator it(src, itEc);
  if (itEc) {
    RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot iterate a directory", itEc.value());
    return false;
  }
  long long total = 0;
  for (const auto &entry : it) {
    std::error_code entryEc;
    bool isLink = entry.is_symlink(entryEc);
    if (entryEc) {
      RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: cannot inspect an entry", entryEc.value());
      return false;
    }
    if (isLink && !st.followLinks) {
      continue;  // a recreated link writes no content bytes
    }
    std::filesystem::path from = entry.path();
    if (isLink && st.followLinks) {
      std::filesystem::path target;
      if (!CopyTreeFollowTarget(st, from, target)) {
        return false;
      }
      std::error_code kindEc;
      if (std::filesystem::is_directory(target, kindEc)) {
        // The pre-pass counts a diamond (two links to one target) twice: the
        // copy expands it twice too, so the estimate matches the bytes the
        // copy actually writes.
        std::string key = CopyTreePathKey(target);
        if (!st.measureStack.insert(key).second) {
          RaiseCopyTreeError(st.api, *st.origSrc, "copyTree: symlink loop detected while following links", ELOOP);
          return false;
        }
        long long subTotal = 0;
        if (!CopyTreeMeasure(st, target, subTotal)) {
          return false;
        }
        total += subTotal;
        st.measureStack.erase(key);
        continue;
      }
      std::error_code sizeEc;
      auto size = std::filesystem::file_size(target, sizeEc);
      if (!sizeEc) {
        total += static_cast<long long>(size);
      }
      continue;
    }
    std::error_code kindEc;
    if (entry.is_directory(kindEc)) {
      long long subTotal = 0;
      if (!CopyTreeMeasure(st, from, subTotal)) {
        return false;
      }
      total += subTotal;
      continue;
    }
    if (entry.is_regular_file(kindEc)) {
      std::error_code sizeEc;
      auto size = std::filesystem::file_size(from, sizeEc);
      if (!sizeEc) {
        total += static_cast<long long>(size);
      }
    }
  }
  out = total;
  return true;
}
LangSlot FsCopyTree(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "copyTree", args, argc, 2)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "copyTree requires (src: str, dst: str)");
    return api->MakeVoid(api);
  }
  bool followLinks = false;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "copyTree: followLinks must be a bool");
      return api->MakeVoid(api);
    }
    followLinks = args[2].value.boolVal;
  }
  std::string origSrc = args[0].value.strVal;
  std::string origDst = args[1].value.strVal;
  if (RefuseSymlinkRoot(api, origSrc, "copyTree") || RefuseSymlinkRoot(api, origDst, "copyTree")) {
    return api->MakeVoid(api);
  }
  std::string srcPath = ResolvePath(args[0].value.strVal);
  std::string dstPath = ResolvePath(args[1].value.strVal);
  std::error_code ec;
  if (!std::filesystem::exists(srcPath, ec)) {
    if (ec) {
      RaiseFsErrnoError(api, "OSError", "copyTree: cannot inspect source", origSrc, ec.value());
      return api->MakeVoid(api);
    }
    RaiseFsErrnoError(api, "FileNotFoundError", "copyTree: source does not exist", origSrc, ENOENT);
    return api->MakeVoid(api);
  }
  if (!std::filesystem::is_directory(srcPath, ec)) {
    // A file source would fail mid-walk with ENOTDIR AFTER the destination
    // root was already created; refuse before any destination side effect.
    RaiseFsErrnoError(api, "NotADirectoryError", "copyTree: source is not a directory (use copyFile)", origSrc,
                      ENOTDIR);
    return api->MakeVoid(api);
  }
  if (std::filesystem::exists(dstPath, ec) && !std::filesystem::is_empty(dstPath, ec)) {
    RaiseFsErrnoError(api, "FileExistsError", "copyTree: destination exists and is not empty", args[1].value.strVal,
                      EEXIST);
    return api->MakeVoid(api);
  }
  // A destination inside the source would recurse into itself while copying.
  std::error_code srcCanonEc;
  std::filesystem::path srcCanon = std::filesystem::weakly_canonical(std::filesystem::u8path(srcPath), srcCanonEc);
  std::error_code dstCanonEc;
  std::filesystem::path dstCanon = std::filesystem::weakly_canonical(std::filesystem::u8path(dstPath), dstCanonEc);
  if (srcCanonEc || dstCanonEc) {
    RaiseFsErrnoError(api, "OSError", "copyTree: cannot canonicalize src/dst", origSrc,
                      (srcCanonEc ? srcCanonEc : dstCanonEc).value());
    return api->MakeVoid(api);
  }
  auto srcBytes = srcCanon.u8string();
  auto dstBytes = dstCanon.u8string();
  std::string srcStr(srcBytes.begin(), srcBytes.end());
  std::string dstStr(dstBytes.begin(), dstBytes.end());
  if (dstStr == srcStr ||
      (dstStr.size() > srcStr.size() && dstStr.compare(0, srcStr.size(), srcStr) == 0 &&
       (dstStr[srcStr.size()] == '/' || dstStr[srcStr.size()] == std::filesystem::path::preferred_separator))) {
    RaiseFsErrnoError(api, "OSError", "copyTree: destination is inside the source tree", origSrc, EINVAL);
    return api->MakeVoid(api);
  }
  CopyTreeState st;
  st.api = api;
  st.origSrc = &origSrc;
  st.followLinks = followLinks;
  // The source root stays on both stacks for the whole call: a link that
  // points back at the root is a cycle (expanding it would re-walk the tree).
  st.walkStack.insert(srcStr);
  st.measureStack.insert(srcStr);
  // Quota first: --max-fs-bytes (and its runtime narrowings) covers the
  // whole tree write, checked before any destination side effect.
  int64_t budget = 0;
  if (api->policy->GetQuota != nullptr) {
    budget = api->policy->GetQuota(api, "fs");
  }
  if (budget > 0) {
    long long total = 0;
    if (!CopyTreeMeasure(st, std::filesystem::u8path(srcPath), total)) {
      return api->MakeVoid(api);
    }
    if (total > budget) {
      RaiseFsWriteBudgetExceeded(api, "copyTree");
      return api->MakeVoid(api);
    }
  }
  std::error_code mkRootEc;
  if (!std::filesystem::exists(dstPath, mkRootEc)) {
    std::filesystem::create_directory(dstPath, std::filesystem::u8path(srcPath), mkRootEc);
    if (mkRootEc) {
      RaiseFsErrnoError(api, "OSError", "copyTree: failed to create the destination", origDst, mkRootEc.value());
      return api->MakeVoid(api);
    }
  }
  // A mid-walk failure report is raised at the boundary after this returns;
  // the walker stops at the first failure, so no further side effects run.
  CopyTreeWalk(st, std::filesystem::u8path(srcPath), std::filesystem::u8path(dstPath));
  return api->MakeVoid(api);
}
LangSlot FsIslink(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "isLink", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isLink requires a string path");
    return api->MakeBool(api, 0);
  }
  // Expand the tilde prefix like every other fs probe, but do NOT resolve:
  // ResolvePath's weakly_canonical follows symlinks, so is_symlink on the
  // resolved (canonical) path always returns false for valid symlinks.
  std::string origPath = args[0].value.strVal;
  ExpandTildePrefix(origPath);
  std::error_code ec;
  return api->MakeBool(api, std::filesystem::is_symlink(origPath, ec) ? 1 : 0);
}
LangSlot FsStat(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "stat", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "stat requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  struct stat st;
  if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
    // classify by errno (EACCES -> PermissionError).
    int err = errno;
    const char *typeName = (err == EACCES || err == EPERM) ? "PermissionError" : "FileNotFoundError";
    RaiseFsErrnoError(api, typeName, "stat: cannot stat path", origPath, err);
    return api->MakeVoid(api);
  }
  // Determine whether the ORIGINAL path is a symlink (stat follows symlinks,
  // so st_mode from PlatformStat reflects the target, not the link). The
  // tilde prefix expands like every other fs probe; the rest stays raw.
  bool isLink = false;
  {
    std::string linkPath = origPath;
    ExpandTildePrefix(linkPath);
    std::error_code linkEc;
    isLink = std::filesystem::is_symlink(linkPath, linkEc);
  }
  // stat returns a dict.
  // Platform-native file attributes: Windows exposes hidden/system from
  // GetFileAttributesExW and fills the timestamps from the Win32 file times
  // (MSVCRT stat leaves ctime/atime at 0 and only carries whole seconds);
  // POSIX reports hidden/system as false (the dot prefix is an
  // application-layer convention) and reads the stat(2) times. Every time
  // field keeps the sub-second part.
  PlatformFileInfo fileInfo = PlatformFileInfoOf(resolvedPath.c_str());
  double mtime = 0.0;
  double ctime = 0.0;
  double atime = 0.0;
#ifdef _WIN32
  mtime = fileInfo.timesValid ? UnixSecondsOf(fileInfo.writeSec, fileInfo.writeNsec) : static_cast<double>(st.st_mtime);
  ctime = UnixSecondsOf(fileInfo.creationSec, fileInfo.creationNsec);
  atime = UnixSecondsOf(fileInfo.accessSec, fileInfo.accessNsec);
#else
  long long atimeSec = 0;
  long long atimeNsec = 0;
  long long mtimeSec = 0;
  long long mtimeNsec = 0;
  long long ctimeSec = 0;
  long long ctimeNsec = 0;
  StatTimesToScalars(st, &atimeSec, &atimeNsec, &mtimeSec, &mtimeNsec, &ctimeSec, &ctimeNsec);
  mtime = UnixSecondsOf(mtimeSec, mtimeNsec);
  ctime = UnixSecondsOf(ctimeSec, ctimeNsec);
  atime = UnixSecondsOf(atimeSec, atimeNsec);
#endif
  LangSlot result = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, result, MkStr(api, "size"), api->MakeInt(api, S_ISDIR(st.st_mode) ? -1 : static_cast<long>(st.st_size)),
           LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "isDir"), api->MakeBool(api, S_ISDIR(st.st_mode) ? 1 : 0), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "isFile"), api->MakeBool(api, S_ISREG(st.st_mode) ? 1 : 0), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "isLink"), api->MakeBool(api, isLink ? 1 : 0), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "hidden"), api->MakeBool(api, fileInfo.hidden ? 1 : 0), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "system"), api->MakeBool(api, fileInfo.system ? 1 : 0), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "mode"), api->MakeInt(api, static_cast<long>(st.st_mode)), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "mtime"), api->MakeFloat(api, mtime), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "ctime"), api->MakeFloat(api, ctime), LANG_SET_PUT);
  api->Set(api, result, MkStr(api, "atime"), api->MakeFloat(api, atime), LANG_SET_PUT);
  return result;
}
LangSlot FsChmod(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "chmod", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "chmod requires (path: str, mode: int)");
    return api->MakeVoid(api);
  }
  if (args[1].value.intVal < 0 || args[1].value.intVal > 07777) {
    RaiseErr(api, "ValueError", "chmod: mode out of range (0..07777)");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
#ifdef _WIN32
  RaiseErr(api, "OSError", "chmod is not supported on Windows");
  return api->MakeVoid(api);
#else
  if (chmod(resolvedPath.c_str(), static_cast<mode_t>(args[1].value.intVal)) != 0) {
    // ENOENT -> FileNotFoundError, EACCES -> PermissionError.
    int err = errno;
    const char *typeName = "OSError";
    const char *msg = "chmod: failed to change permissions";
    if (err == ENOENT) {
      typeName = "FileNotFoundError";
      msg = "chmod: path does not exist";
    } else if (err == EACCES || err == EPERM) {
      typeName = "PermissionError";
      msg = "chmod: permission denied";
    }
    RaiseFsErrnoError(api, typeName, msg, origPath, err);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
#endif
}
LangSlot FsTouch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "touch", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "touch requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  // an existing file gets its mtime/atime updated. utime(2)
  // does exactly that (also for directories); only when nothing exists yet
  // fall back to creating it via fopen "a", which stamps fresh times itself.
  if (PlatformUtime(resolvedPath.c_str()) == 0) {
    return api->MakeVoid(api);
  }
  int err = errno;
  if (err == ENOENT) {
    FILE *fp = PlatformFopen(resolvedPath.c_str(), "a");
    if (fp == nullptr) {
      // EACCES -> PermissionError.
      err = errno;
      const char *typeName = (err == EACCES || err == EPERM) ? "PermissionError" : "OSError";
      RaiseFsErrnoError(api, typeName, "touch: cannot create file", origPath, err);
      return api->MakeVoid(api);
    }
    fclose(fp);
    return api->MakeVoid(api);
  }
  const char *typeName = (err == EACCES || err == EPERM) ? "PermissionError" : "OSError";
  RaiseFsErrnoError(api, typeName, "touch: cannot update file times", origPath, err);
  return api->MakeVoid(api);
}
LangSlot FsIsWritable(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "isWritable", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isWritable requires a string path");
    return api->MakeBool(api, 0);
  }
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  return api->MakeBool(api, PlatformIsWritable(resolvedPath.c_str()) ? 1 : 0);
}
LangSlot FsScanDir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "scanDir", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "scanDir requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  {
    // distinguish missing (ENOENT) from not-a-directory
    // (ENOTDIR) from permission problems (EACCES). PlatformStat + errno:
    // libc++ sets ec even for ENOENT, so the error_code form cannot
    // distinguish missing from other failures portably.
    struct stat st;
    if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
      int err = errno;
      if (err == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "scanDir: directory does not exist", origPath, err);
      } else if (err == ENOTDIR) {
        RaiseFsErrnoError(api, "NotADirectoryError", "scanDir: path is not a directory", origPath, err);
      } else if (err == EACCES || err == EPERM) {
        RaiseFsErrnoError(api, "PermissionError", "scanDir: permission denied", origPath, err);
      } else {
        RaiseFsErrnoError(api, "OSError", "scanDir: cannot inspect path", origPath, err);
      }
      return api->NewContainer(api, LANG_CONTAINER_LIST);
    }
    if (!S_ISDIR(st.st_mode)) {
      RaiseFsErrnoError(api, "NotADirectoryError", "scanDir: path is not a directory", origPath, ENOTDIR);
      return api->NewContainer(api, LANG_CONTAINER_LIST);
    }
  }
  std::error_code ec;
  // EINTR (a signal delivered mid-open) is transient and POSIX marks the
  // call retryable: a caught signal with no SA_RESTART coverage: a debugger,
  // profiler, external SIGWINCH source, must not fail the listing, let
  // alone surface as a user-visible scan error. Bounded immediate retries.
  // POSIX-only: on Windows the error_code carries Win32 codes where a
  // value of 4 means ERROR_TOO_MANY_OPEN_FILES, not an interruption.
  std::filesystem::directory_iterator dirIt;
  int eintrTries = 0;
  while (true) {
    ec.clear();
#ifdef _WIN32
    // Construct from the wide form: the narrow constructor would interpret
    // the UTF-8 path with the ANSI codepage and garble non-ASCII names.
    dirIt = std::filesystem::directory_iterator(std::filesystem::path(U8ToWide(resolvedPath.c_str())), ec);
#else
    dirIt = std::filesystem::directory_iterator(resolvedPath, ec);
#endif
#ifndef _WIN32
    if (!ec || ec.value() != EINTR) {
      break;
    }
    eintrTries += 1;
    if (eintrTries >= 16) {
      break;  // pathological signal storm: report through the taxonomy below
    }
#else
    (void)eintrTries;
    break;
#endif
  }
  if (ec) {
    // the pre-check above only stats the directory itself
    // (needs no read permission on the target). The open/iterate step is
    // where EACCES (mode bits, platform permission frameworks) and other
    // iteration failures surface, and it must surface as an error like
    // every other error path instead of returning an empty list that
    // mimics "genuinely empty".
    int err = ec.value();
    if (err == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "scanDir: directory does not exist", origPath, err);
    } else if (err == ENOTDIR) {
      RaiseFsErrnoError(api, "NotADirectoryError", "scanDir: path is not a directory", origPath, err);
    } else if (err == EACCES || err == EPERM) {
      RaiseFsErrnoError(api, "PermissionError", "scanDir: permission denied", origPath, err);
    } else {
      RaiseFsErrnoError(api, "OSError", "scanDir: cannot list path", origPath, err);
    }
    return api->NewContainer(api, LANG_CONTAINER_LIST);
  }
  LangSlot result = api->NewContainer(api, LANG_CONTAINER_LIST);
  // Explicit advance loop: operator++ throws on failure (including EINTR),
  // while increment(ec) lets a transient interruption retry the same
  // advance (the stream position is unchanged on EINTR).
  std::filesystem::directory_iterator it = dirIt;
  std::filesystem::directory_iterator end;
  int incEintr = 0;
  while (it != end) {
    const std::filesystem::directory_entry &entry = *it;
    LangSlot item = api->NewContainer(api, LANG_CONTAINER_DICT);
    std::string name = PathToU8(entry.path().filename());
    api->Set(api, item, MkStr(api, "name"), api->MakeString(api, name.data(), name.size()), LANG_SET_PUT);
    api->Set(api, item, MkStr(api, "isDir"), api->MakeBool(api, entry.is_directory(ec) ? 1 : 0), LANG_SET_PUT);
    api->Set(api, item, MkStr(api, "isFile"), api->MakeBool(api, entry.is_regular_file(ec) ? 1 : 0), LANG_SET_PUT);
    api->Set(api, item, MkStr(api, "isLink"), api->MakeBool(api, entry.is_symlink(ec) ? 1 : 0), LANG_SET_PUT);
    // Per-entry hidden attribute (Windows: GetFileAttributesW; POSIX: false,
    // mirroring fs.stat so downstreams do not need per-entry stat calls).
    PlatformFileInfo entryInfo = PlatformFileInfoOf(PathToU8(entry.path()).c_str());
    api->Set(api, item, MkStr(api, "hidden"), api->MakeBool(api, entryInfo.hidden ? 1 : 0), LANG_SET_PUT);
    auto fsize = entry.file_size(ec);
    // directories report size -1.
    long sizeVal;
    if (entry.is_directory(ec)) {
      sizeVal = -1;
    } else {
      sizeVal = fsize != static_cast<uintmax_t>(-1) ? static_cast<long>(fsize) : -1;
    }
    api->Set(api, item, MkStr(api, "size"), api->MakeInt(api, sizeVal), LANG_SET_PUT);
    api->Set(api, result, api->MakeVoid(api), item, LANG_SET_APPEND);
    ec.clear();
    it.increment(ec);
    if (ec) {
#ifndef _WIN32
      if (ec.value() == EINTR && incEintr < 16) {
        incEintr += 1;
        continue;
      }
#endif
      RaiseFsErrnoError(api, "OSError", "scanDir: cannot list path", origPath, ec.value());
      return result;
    }
    incEintr = 0;
  }
  return result;
}
// ========== fs.walk: lazy iterator ==========
// Native state for the walk generator. Holds the recursive directory
// iterator by value (moved in). No GC references are held across next calls:
// paths are std::string, and each produced tuple transfers its creation
// reference to the VM value (the intermediate lists are pinned and released
// inside the build step).
struct FsWalkCtx {
  LangModuleApi *api{nullptr};
  std::filesystem::recursive_directory_iterator it;
  std::string rootPath;
  bool rootPending{true};
  bool atEnd{false};
};
// Build [dirPath, dirs[], files[]] for one directory. The intermediate
// dirs/files lists are stored into the parent list (the store takes its own
// reference under the borrow model); the produced tuple itself
// keeps only its NewContainer creation reference, which transfers to the VM
// value through the iterator next-result conversion (same handoff as
// NewContainer results through CallNative).
static void FsWalkBuildEntry(LangModuleApi *api, LangSlot *out, const std::filesystem::path &dir) {
  LangSlot item = api->NewContainer(api, LANG_CONTAINER_LIST);
  LangSlot dirs = api->NewContainer(api, LANG_CONTAINER_LIST);
  LangSlot files = api->NewContainer(api, LANG_CONTAINER_LIST);
  std::error_code childEc;
  for (auto &child : std::filesystem::directory_iterator(dir, childEc)) {
    std::string childName = PathToU8(child.path().filename());
    if (child.is_directory(childEc)) {
      api->Set(api, dirs, api->MakeVoid(api), api->MakeString(api, childName.data(), childName.size()),
               LANG_SET_APPEND);
    } else {
      api->Set(api, files, api->MakeVoid(api), api->MakeString(api, childName.data(), childName.size()),
               LANG_SET_APPEND);
    }
  }
  // walk yields forward-slash paths on every platform so
  // results compose with the path module (Windows std::filesystem emits '\').
  std::string dirStr = PathToU8(dir);
#ifdef _WIN32
  std::replace(dirStr.begin(), dirStr.end(), '\\', '/');
#endif
  api->Set(api, item, api->MakeVoid(api), api->MakeString(api, dirStr.data(), dirStr.size()), LANG_SET_APPEND);
  api->Set(api, item, api->MakeVoid(api), dirs, LANG_SET_APPEND);
  api->Set(api, item, api->MakeVoid(api), files, LANG_SET_APPEND);
  // Borrow model: the stores took their own references; dirs/files stay
  // call-scope borrows released with the sweep.
  *out = item;  // item keeps its creation reference; the VM value owns it
  // (non-string objects are sweep-managed, matching how
  // NewContainer results flow through CallNative).
}
// Advance to the next directory. The root is produced first, then the
// recursive iterator descends depth-first. Non-directory entries are skipped.
// Unreadable subtrees are skipped (matching os.walk's onerror=None
// convention; the fs module documents this).
static bool FsWalkNext(LangModuleApi *api, void *userCtx, LangSlot *out) {
  auto *w = static_cast<FsWalkCtx *>(userCtx);
  std::error_code ec;
  if (w->rootPending) {
    w->rootPending = false;
#ifdef _WIN32
    FsWalkBuildEntry(api, out, std::filesystem::path(U8ToWide(w->rootPath.c_str())));
#else
    FsWalkBuildEntry(api, out, std::filesystem::path(w->rootPath));
#endif
    return true;
  }
  while (!w->atEnd) {
    if (w->it == std::filesystem::recursive_directory_iterator()) {
      w->atEnd = true;
      break;
    }
    if (!w->it->is_directory(ec)) {
      w->it.increment(ec);  // skip files; increment errors resolve on the next loop check
      continue;
    }
    FsWalkBuildEntry(api, out, w->it->path());
    w->it.increment(ec);
    return true;
  }
  return false;
}
static void FsWalkDestroy(LangModuleApi *, void *userCtx) { delete static_cast<FsWalkCtx *>(userCtx); }
LangSlot FsWalk(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (FsPathArgsHaveNul(api, "walk", args, argc, 1)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "walk requires a string path");
    return api->MakeVoid(api);
  }
  std::string origPath = args[0].value.strVal;
  std::string resolvedPath = ResolvePath(args[0].value.strVal);
  {
    // PlatformStat + errno: libc++ sets ec even for ENOENT, so the
    // std::filesystem error_code form cannot distinguish missing from
    // other failures portably.
    struct stat st;
    if (PlatformStat(resolvedPath.c_str(), &st) != 0) {
      int err = errno;
      if (err == ENOENT) {
        RaiseFsErrnoError(api, "FileNotFoundError", "walk: directory does not exist", origPath, err);
      } else if (err == ENOTDIR) {
        RaiseFsErrnoError(api, "NotADirectoryError", "walk: path is not a directory", origPath, err);
      } else if (err == EACCES || err == EPERM) {
        RaiseFsErrnoError(api, "PermissionError", "walk: permission denied", origPath, err);
      } else {
        RaiseFsErrnoError(api, "OSError", "walk: cannot inspect path", origPath, err);
      }
      return api->MakeVoid(api);
    }
    if (!S_ISDIR(st.st_mode)) {
      RaiseFsErrnoError(api, "NotADirectoryError", "walk: path is not a directory", origPath, ENOTDIR);
      return api->MakeVoid(api);
    }
#ifndef _WIN32
    // A permission-denied ROOT must be reported, not silently skipped:
    // skip_permission_denied below also swallows a denied open of the root
    // itself (the iterator just becomes end, indistinguishable from an empty
    // directory). access() yields the real errno; it succeeds when running as
    // root, so privileged environments keep working.
    if (access(resolvedPath.c_str(), R_OK | X_OK) != 0) {
      int err = errno;
      if (err == EACCES || err == EPERM) {
        RaiseFsErrnoError(api, "PermissionError", "walk: permission denied", origPath, err);
      } else {
        RaiseFsErrnoError(api, "OSError", "walk: cannot open directory", origPath, err);
      }
      return api->MakeVoid(api);
    }
#endif
  }
  auto *ctx = new FsWalkCtx();
  ctx->api = api;
  // skip_permission_denied: unreadable subtrees are skipped like Python
  // os.walk(onerror=None). The plain constructor would
  // throw a std::filesystem exception here, which terminates the whole
  // process at this native-module boundary.
  std::error_code openEc;
#ifdef _WIN32
  ctx->it =
    std::filesystem::recursive_directory_iterator(std::filesystem::path(U8ToWide(resolvedPath.c_str())),
                                                  std::filesystem::directory_options::skip_permission_denied, openEc);
#else
  ctx->it = std::filesystem::recursive_directory_iterator(
    resolvedPath, std::filesystem::directory_options::skip_permission_denied, openEc);
#endif
  if (openEc) {
    delete ctx;
#ifdef _WIN32
    // Win32 ERROR_* codes are not errno values; report the generic OSError
    // with the raw code (typed denial classification is POSIX-only).
    RaiseFsErrnoError(api, "OSError", "walk: cannot open directory", origPath, openEc.value());
#else
    int err = openEc.value();
    if (err == EACCES || err == EPERM) {
      RaiseFsErrnoError(api, "PermissionError", "walk: permission denied", origPath, err);
    } else if (err == ENOENT) {
      RaiseFsErrnoError(api, "FileNotFoundError", "walk: directory does not exist", origPath, err);
    } else if (err == ENOTDIR) {
      RaiseFsErrnoError(api, "NotADirectoryError", "walk: path is not a directory", origPath, err);
    } else {
      RaiseFsErrnoError(api, "OSError", "walk: cannot open directory", origPath, err);
    }
#endif
    return api->MakeVoid(api);
  }
  ctx->rootPath = resolvedPath;
  ctx->rootPending = true;
  ctx->atEnd = false;
  // An empty directory is valid: the iterator equals end and FsWalkNext
  // yields the root entry ([root, [], []]) once before finishing.
  return api->NewIterator(api, ctx, FsWalkNext, FsWalkDestroy);
}
// ========== File object new methods ==========
LangSlot FsFileFlush(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.flush: file is not open");
    return api->MakeVoid(api);
  }
  // fflush can block on a full pipe or slow handle - hold a native wait
  // point across it; the failure throw stays outside the region.
  int flushFailed = 0;
  api->vm->BeginNativeWait(api);
  flushFailed = fflush(ctx->fileHandle) != 0 ? 1 : 0;
  api->vm->EndNativeWait(api);
  if (flushFailed) {
    // flush failure (disk full) throws OSError.
    RaiseErr(api, "OSError", "file.flush: flush failed");
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot FsFileTruncate(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.truncate: file is not open");
    return api->MakeVoid(api);
  }
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_INT) {
    // size must be an int when provided.
    RaiseErr(api, "TypeError", "file.truncate: size must be an int");
    return api->MakeVoid(api);
  }
  long newSize = -1;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    newSize = static_cast<long>(args[0].value.intVal);
  } else {
    newSize = ftell(ctx->fileHandle);
  }
  if (newSize < 0) {
    RaiseErr(api, "ValueError", "file.truncate: invalid size");
    return api->MakeVoid(api);
  }
  // A growing truncate writes (newSize - current) bytes of zeros: the growth
  // amount is the per-call write the quota ceiling covers.
  long curSize = 0;
  struct stat st;
  if (fstat(fileno(ctx->fileHandle), &st) == 0) {
    curSize = static_cast<long>(st.st_size);
  }
  if (newSize > curSize && FsCheckWriteBudget(api, "file.truncate", static_cast<size_t>(newSize - curSize))) {
    return api->MakeVoid(api);
  }
  // Flush the stdio buffer first: the ftruncate acts on the file descriptor,
  // and any buffered-but-unwritten bytes would silently vanish while a
  // buffered read position would answer stale data on the next read.
  long prePos = ftell(ctx->fileHandle);
  if (fflush(ctx->fileHandle) != 0) {
    RaiseErr(api, "OSError", "file.truncate: flush failed");
    return api->MakeVoid(api);
  }
  int rc;
#ifdef _WIN32
  rc = _chsize(fileno(ctx->fileHandle), newSize);
#else
  rc = ftruncate(fileno(ctx->fileHandle), newSize);
#endif
  if (rc != 0) {
    // truncate failure (disk full, permissions) throws OSError.
    RaiseErr(api, "OSError", "file.truncate: truncate failed");
    return api->MakeVoid(api);
  }
  // Re-clamp the stdio position to the (possibly shrunk) end so a following
  // read sees the truncated file, not the pre-truncate buffer position.
  long clamped = newSize < prePos ? newSize : prePos;
  if (ftell(ctx->fileHandle) > clamped) {
    fseek(ctx->fileHandle, clamped, SEEK_SET);
  }
  return api->MakeVoid(api);
}
// ========== file.iter(): lazy line iterator ==========
// Snapshot-based line iterator: lines are captured at call time because the
// FILE* may be closed while the iterator object is still alive (holding the
// handle would be a use-after-free). Lines keep their trailing newline,
// matching readLines(keepNewline=true) / Python's `for line in f`.
struct FsFileIterCtx {
  LangModuleApi *api{nullptr};
  std::vector<std::string> lines;
  size_t pos{0};
};
static bool FsFileIterNext(LangModuleApi *api, void *userCtx, LangSlot *out) {
  auto *c = static_cast<FsFileIterCtx *>(userCtx);
  if (c->pos >= c->lines.size()) {
    return false;
  }
  *out = MkStr(api, c->lines[c->pos].c_str());
  ++c->pos;
  return true;
}
static void FsFileIterDestroy(LangModuleApi *, void *userCtx) { delete static_cast<FsFileIterCtx *>(userCtx); }
LangSlot FsFileIter(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.iter: file is not open");
    return api->MakeVoid(api);
  }
  auto *itCtx = new FsFileIterCtx();
  itCtx->api = api;
  // Snapshot: read all remaining lines from the current position. Dynamic
  // line assembly handles lines longer than the fgets chunk.
  std::string current;
  char chunk[4096];
  errno = 0;
  for (;;) {
    // Per-call wait point: the snapshot loop reads to EOF, which waits
    // indefinitely on pipe/FIFO handles; the error throw stays outside.
    api->vm->BeginNativeWait(api);
    char *got = fgets(chunk, sizeof(chunk), ctx->fileHandle);
    api->vm->EndNativeWait(api);
    if (got == nullptr) {
      if (ferror(ctx->fileHandle)) {
        clearerr(ctx->fileHandle);
        delete itCtx;
        RaiseErr(api, "OSError", "file.iter: read failed");
        return api->MakeVoid(api);
      }
      if (!current.empty()) {
        itCtx->lines.push_back(current);
      }
      break;
    }
    current += chunk;
    if (!current.empty() && current.back() == '\n') {
      itCtx->lines.push_back(current);
      current.clear();
    }
  }
  return api->NewIterator(api, itCtx, FsFileIterNext, FsFileIterDestroy);
}
LangSlot FsFileFileno(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  FsContext *ctx = GetFileCtx(data);
  if (ctx == nullptr || !ctx->isOpen) {
    RaiseErr(api, "OSError", "file.fileno: file is not open");
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, fileno(ctx->fileHandle));
}
// ---- fs.watch / fs.waitChange / fs.unwatch (in-process file-change
// notification, coroutine form: fs.waitChange parks the calling coroutine
// and is resumed on the VM thread with the change path) ----
// Canonical key for the watch-root dedup: lexical normalization plus symlink
// resolution, lowercased on case-insensitive filesystems so a root nested in
// another root is recognized regardless of spelling.
static std::string FsWatchCanonicalKey(const std::string &input) {
  std::error_code ec;
#ifdef _WIN32
  fs::path abs(U8ToWide(input.c_str()));
#else
  fs::path abs(input);
#endif
  if (!abs.is_absolute()) {
    abs = fs::current_path(ec) / abs;
    if (ec) {
      abs = fs::path(input);
    }
  }
  abs = fs::weakly_canonical(abs, ec);
#ifdef _WIN32
  std::string key = (ec ? abs.lexically_normal() : abs).string();
  for (auto &ch : key) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return key;
#else
  return (ec ? abs.lexically_normal() : abs).string();
#endif
}
// True when `key` denotes a path strictly inside `rootKey` (equality is
// handled by the duplicate check at the call site).
static bool FsWatchKeyInside(const std::string &key, const std::string &rootKey) {
  return key.size() > rootKey.size() && key.compare(0, rootKey.size(), rootKey) == 0 &&
         (rootKey.back() == '/' || key[rootKey.size()] == '/');
}
// fs.watch(path) -> watch id (int). fs.watch([path, ...]) -> one watch id
// covering every root; a root nested inside another root of the same call is
// skipped, and one missing path leaves no watch registered. Authorization is
// the fs.read capability on every registered path, enforced at native
// dispatch by the VM's (module, function) gate list (denied:
// CapabilityError). Any number of watches may be active at the same time.
LangSlot FsWatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    RaiseErr(api, "TypeError", "watch requires a string path or a list of paths");
    return api->MakeVoid(api);
  }
  std::vector<std::string> roots;
  if (args[0].type == LANG_SLOT_STRING) {
    if (FsPathArgsHaveNul(api, "watch", args, 1, 1)) {
      return api->MakeVoid(api);
    }
    roots.emplace_back(args[0].value.strVal, args[0].strLen != 0 ? args[0].strLen : strlen(args[0].value.strVal));
  } else if (args[0].type == LANG_SLOT_OBJECT) {
    const int count = api->Len(api, args[0]);
    if (count <= 0) {
      RaiseErr(api, "TypeError", "watch requires a non-empty list of paths");
      return api->MakeVoid(api);
    }
    for (int i = 0; i < count; ++i) {
      LangSlot elem = api->Get(api, args[0], api->MakeInt(api, i), LANG_READ_HAND_OUT);
      if (elem.type != LANG_SLOT_STRING || elem.value.strVal == nullptr) {
        RaiseErr(api, "TypeError", ("watch: every path must be a string, got " + std::to_string(elem.type)).c_str());
        return api->MakeVoid(api);
      }
      const size_t len = elem.strLen != 0 ? elem.strLen : strlen(elem.value.strVal);
      if (memchr(elem.value.strVal, '\0', len) != nullptr) {
        RaiseErr(api, "ValueError", "watch: path must not contain NUL bytes");
        return api->MakeVoid(api);
      }
      roots.emplace_back(elem.value.strVal, len);
    }
  } else {
    RaiseErr(api, "TypeError", "watch requires a string path or a list of paths");
    return api->MakeVoid(api);
  }
  // Every root must exist; one missing path leaves no watch registered.
  for (const auto &root : roots) {
    struct stat st;
    if (PlatformStat(root.c_str(), &st) != 0) {
      RaiseErr(api, "FileNotFoundError", ("watch: path does not exist: " + root).c_str());
      return api->MakeVoid(api);
    }
  }
  // Dedup: keep the outermost root of every overlapping group (a root
  // nested inside another root adds no coverage of its own, and repeated
  // roots keep the first occurrence).
  std::vector<std::string> keys;
  keys.reserve(roots.size());
  for (const auto &root : roots) {
    keys.push_back(FsWatchCanonicalKey(root));
  }
  std::vector<std::string> kept;
  for (size_t i = 0; i < roots.size(); ++i) {
    bool redundant = false;
    for (size_t j = 0; j < roots.size(); ++j) {
      if (i == j) {
        continue;
      }
      if (keys[i] == keys[j] ? j < i : FsWatchKeyInside(keys[i], keys[j])) {
        redundant = true;
        break;
      }
    }
    if (!redundant) {
      kept.push_back(roots[i]);
    }
  }
  std::string errText;
  // The registry constructs and owns the entry; BackendStart's backend state
  // lands on the SAME object fs.unwatch's Take returns.
  fswatch::WatchEntry *entry = fswatch::WatchRegistry::Instance().Add(kept);
  const int rc = fswatch::BackendStart(entry, api, errText);
  if (rc != 0) {
    fswatch::WatchRegistry::Instance().Take(entry->id);
    RaiseErr(api, "OSError", ("watch failed: " + errText).c_str());
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, entry->id);
}
namespace {
// fs.waitChange park context lifecycle (see fswatch::FsWaitCtx): allocated
// on the first native call (refs=1, the park's own hold); the waiter queue
// borrows that hold, an arrival hands the borrow to the wake post (which
// adds its own in-flight hold), and the resumed call releases the park
// hold. Timeout and abandon remove the queue borrow themselves.
// fs.waitChange is NOT re-entrant for one coroutine (a nested park would
// overwrite the resume context chain) - park only from a coroutine, one
// wait at a time.
using FsWaitChangeCtx = fswatch::FsWaitCtx;
void FsWaitChangeCtxRelease(FsWaitChangeCtx *ctx) { fswatch::WaitCtxRelease(ctx); }
// Timeout timer (event loop thread): stage the marker and wake. The resumed
// FsWaitChange releases the park hold after reading the marker.
void FsWaitChangeTimeout(LangModuleApi *, void *rawCtx) {
  fswatch::WaiterTimeout(static_cast<FsWaitChangeCtx *>(rawCtx));
}
// Release a waitChange park: shutdown cleanup and cancel-time abandon both
// land here (the wait will never resume). Detach the timer and drop the park
// hold. The watcher side cannot deliver to this context anymore once dead is
// set (the arrival path stages under the registry mutex and skips dead
// contexts); the queue borrows end here too.
static void FsWaitChangeRelease(void *rawCtx) {
  auto *ctx = static_cast<FsWaitChangeCtx *>(rawCtx);
  ctx->dead.store(true, std::memory_order_release);
  if (ctx->timerHandle != nullptr) {
    ctx->api->loop->Close(ctx->api, ctx->timerHandle.exchange(nullptr));
  }
  fswatch::WaiterRemove(ctx);
  FsWaitChangeCtxRelease(ctx);
}
void FsWaitChangeCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  FsWaitChangeRelease(info->ctx);
}
void FsWaitChangeAbandon(LangModuleApi *api, const LangParkInfo *info) { FsWaitChangeCleanup(api, info); }
}  // namespace
// fs.waitChange(id | [id, ...], timeoutMs=void) -> changePath | void. Parks
// the calling coroutine until a change arrives on ANY of the watches
// (returns the change path) or the timeout elapses / one of the watches is
// unwatched (returns void). Paths that arrived while nothing was parked are
// returned immediately.
LangSlot FsWaitChange(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_OBJECT)) {
    RaiseErr(api, "TypeError", "waitChange requires the watch id (or id list) returned by watch");
    return api->MakeVoid(api);
  }
  std::vector<int> ids;
  if (args[0].type == LANG_SLOT_INT) {
    ids.push_back(static_cast<int>(args[0].value.intVal));
  } else {
    const int count = api->Len(api, args[0]);
    for (int i = 0; i < count; ++i) {
      LangSlot elem = api->Get(api, args[0], api->MakeInt(api, i), LANG_READ_HAND_OUT);
      if (elem.type != LANG_SLOT_INT) {
        RaiseErr(api, "TypeError",
                 ("waitChange: every watch id must be an int, got " + std::to_string(elem.type)).c_str());
        return api->MakeVoid(api);
      }
      const int id = static_cast<int>(elem.value.intVal);
      if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
        ids.push_back(id);
      }
    }
    if (ids.empty()) {
      RaiseErr(api, "TypeError", "waitChange requires at least one watch id");
      return api->MakeVoid(api);
    }
  }
  bool hasTimeout = false;
  int64_t timeoutMs = 0;
  if (argc >= 2 && args[1].type == LANG_SLOT_INT) {
    hasTimeout = true;
    timeoutMs = args[1].value.intVal;
  }
  auto *ctx = static_cast<FsWaitChangeCtx *>(api->coro->ResumeContext(api));
  if (ctx == nullptr) {
    ctx = new FsWaitChangeCtx();
    ctx->watchIds = std::move(ids);
    ctx->api = api;
    const auto start = fswatch::WaiterStart(ctx);
    if (start == fswatch::WaitStart::UnknownWatch) {
      FsWaitChangeCtxRelease(ctx);
      RaiseErr(api, "OSError", "waitChange: unknown watch id");
      return api->MakeVoid(api);
    }
    if (start == fswatch::WaitStart::Ready) {
      std::string path = std::move(ctx->path);
      FsWaitChangeCtxRelease(ctx);
      return api->MakeString(api, path.c_str(), path.size());
    }
    if (hasTimeout) {
      LangLoopTimerOpts to;
      to.structSize = sizeof(LangLoopTimerOpts);
      to.delayMs = static_cast<uint32_t>(timeoutMs);
      to.cb = FsWaitChangeTimeout;
      to.ctx = ctx;
      ctx->timerHandle = api->loop->OpenTimer(api, &to);
    }
    {
      // A nested-native park refusal raises the pending RuntimeError at the
      // call boundary: run the release callback and return without further
      // VM calls, exactly what the old throw-through path did. On resume
      // (or the synchronous fallback) the release callback already ran.
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = FsWaitChangeCleanup;
      parkOpts.abandon = FsWaitChangeAbandon;
      int resumed = LANG_RESUMED;
      const bool needRelease = api->coro->Park(api, &parkOpts, &resumed) != LANG_OK || resumed != LANG_PARKED;
      if (needRelease) {
        FsWaitChangeRelease(ctx);
        return api->MakeVoid(api);
      }
    }
    fswatch::WaiterPublish(ctx);
    return api->MakeVoid(api);
  }
  // Resume: read the staged result, detach the timeout timer (the wait is
  // over whichever path resumed it - an arrival resume must not leave the
  // timer armed; it would later fire on the freed context), release the
  // park hold.
  if (ctx->timerHandle != nullptr) {
    ctx->api->loop->Close(ctx->api, ctx->timerHandle.exchange(nullptr));
  }
  bool timedOut = ctx->timedOut;
  bool watchGone = ctx->watchGone;
  std::string path = std::move(ctx->path);
  fswatch::WaiterRemove(ctx);
  FsWaitChangeCtxRelease(ctx);
  if (timedOut || watchGone || path.empty()) {
    return api->MakeVoid(api);
  }
  return api->MakeString(api, path.c_str(), path.size());
}
// fs.unwatch(id) -> bool. Stops the watch, releases its state and wakes
// parked waiters with void. Returns false for an unknown id.
LangSlot FsUnwatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "unwatch requires the watch id returned by watch");
    return api->MakeBool(api, 0);
  }
  const int id = static_cast<int>(args[0].value.intVal);
  auto entry = fswatch::WatchRegistry::Instance().Take(id);
  if (entry == nullptr) {
    return api->MakeBool(api, 0);
  }
  fswatch::BackendStop(entry.get());
  return api->MakeBool(api, 1);
}
