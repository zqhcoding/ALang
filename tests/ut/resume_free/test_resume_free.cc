// Unit tests for the release contract of native resume-error branches
// (pty / os / fs async contexts).
//
// Background: a native function parked via CoroBlock re-enters at its resume
// branch with the coroutine table's resume context holding an async context. When the outcome
// is an error, the branch must copy the message out, free the context, and
// only then throw -- the Throw* family unwinds as a C++ exception and bypasses
// the call-end sweep, so a throw that relies on the tail free leaks the
// context (and its malloc'd message) on every failed poll/read. These tests
// pin the contract directly: each case builds a context, drives the resume
// branch through the exported native function with a stub LangModuleApi, and
// asserts the observable result.
//
// Compiled with -fsanitize=address (extra_flags.txt): after each case the
// test asserts the context allocation was actually released via ASan's
// freed-chunk poison state (freed chunks are poisoned for their quarantine
// lifetime), so a regression that leaks the context fails the check, and any
// free-ordering mistake (use after free, double free) aborts the run.
// On Windows the linked pty_adapter.cc compiles the POSIX arm only, so the
// binary prints SKIP there (the Windows arm's identical sites are exercised
// by the pty suite on Windows host rounds).

#ifndef _WIN32

#include "../../../modules/fs/fs_adapter.h"
#include "../../../modules/fs/fs_context.h"
#include "../../../modules/os/os_adapter.h"
#include "../../../modules/os/os_context.h"
#include "../../../modules/pty/pty_adapter.h"
#include "../../../modules/pty/pty_context.h"

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define UT_HAS_ASAN 1
#include <sanitizer/asan_interface.h>
#endif
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

static int g_failures = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                               \
    }                                                             \
  } while (0)

namespace {

struct ResumeThrow : std::runtime_error {
  explicit ResumeThrow(const std::string &msg) : std::runtime_error(msg) {}
};

std::vector<char *> g_stringCopies;
std::vector<LangBytesBuffer *> g_bytesBuffers;

LangSlot StubMakeString(LangModuleApi *api, const char *data, size_t len) {
  (void)api;
  char *copy = static_cast<char *>(malloc(len + 1));
  if (len > 0 && data != nullptr) {
    memcpy(copy, data, len);
  }
  copy[len] = '\0';
  g_stringCopies.push_back(copy);
  LangSlot s;
  s.type = LANG_SLOT_STRING;
  s.value.strVal = copy;
  s.strLen = len;
  return s;
}

LangSlot StubMakeInt(LangModuleApi *api, int64_t v) {
  (void)api;
  LangSlot s;
  s.type = LANG_SLOT_INT;
  s.value.intVal = v;
  return s;
}

LangSlot StubMakeVoid(LangModuleApi *api) {
  (void)api;
  LangSlot s;
  s.type = LANG_SLOT_VOID;
  return s;
}

// No-op container writer: the pty read/write resume paths deregister their
// in-flight context attributes (Set with a void key) before resuming - the
// stub has no object model, so the write is swallowed. Tolerates a null
// container.
void StubSet(LangModuleApi *api, LangSlot container, LangSlot key, LangSlot val, uint32_t flags) {
  (void)api;
  (void)container;
  (void)key;
  (void)flags;
  if (val.type == LANG_SLOT_STRING && val.value.strVal != nullptr) {
    // nothing to own: the stub's MakeString copies already live in
    // g_stringCopies and are freed at shutdown
  }
}

LangSlot StubMakeBytes(LangModuleApi *api, const char *data, size_t len) {
  (void)api;
  auto *buf = static_cast<LangBytesBuffer *>(malloc(sizeof(LangBytesBuffer) + (len > 0 ? len : 1)));
  buf->len = len;
  if (len > 0) {
    std::memcpy(buf->data, data, len);
  }
  // Track like StubMakeString does: values handed to the stub's attribute
  // writer (a pending-bytes clear, for example) are swallowed without an
  // owner, so the shutdown free is what keeps the stub leak-clean.
  g_bytesBuffers.push_back(buf);
  LangSlot s;
  s.type = LANG_SLOT_BYTES;
  s.value.ptrVal = buf;
  return s;
}

// Latest RaiseError report held by the stub (never thrown; PendingError
// reads and clears it). Declared before the stubs that use them.
std::string g_raiseErrorTypeName;
std::string g_raiseErrorMsg;

// The resume-free stub keeps the error channel record-only: RaiseError
// stores the report (never throwing), and the UT asserts on it via
// PendingError, mirroring the real boundary conversion.
void StubRaiseError(LangModuleApi *api, const LangErrorInfo *info) {
  (void)api;
  g_raiseErrorTypeName = info != nullptr && info->typeName != nullptr ? info->typeName : "";
  g_raiseErrorMsg = info != nullptr && info->msg != nullptr ? info->msg : "";
}

bool StubPendingError(LangModuleApi *api, LangErrorInfo *out) {
  (void)api;
  if (g_raiseErrorMsg.empty() && g_raiseErrorTypeName.empty()) {
    return false;
  }
  if (out != nullptr) {
    // The consumed report's strings must stay readable after the globals
    // clear: hand out copies held in static storage, alive until the next
    // PendingError call on this thread (the same stability window the VM's
    // PendingError contract gives modules).
    static std::string typeNameCopy;
    static std::string msgCopy;
    typeNameCopy = g_raiseErrorTypeName;
    msgCopy = g_raiseErrorMsg;
    out->structSize = sizeof(LangErrorInfo);
    out->typeName = typeNameCopy.c_str();
    out->msg = msgCopy.c_str();
    out->attrNames = nullptr;
    out->attrValues = nullptr;
    out->attrCount = 0;
  }
  g_raiseErrorTypeName.clear();
  g_raiseErrorMsg.clear();
  return true;
}

// The stub has no executor and no GC, so the native-wait registration pair is
// a no-op; the resume branches only require the slots to be callable.
void StubBeginNativeWait(LangModuleApi *api) { (void)api; }

void StubEndNativeWait(LangModuleApi *api) { (void)api; }

// The real VM keeps the resume context behind the api struct and hands it
// out through the coroutine table; the stub stores it in a plain global.
void *g_resumeContext = nullptr;

void *StubResumeContext(LangModuleApi *api) {
  (void)api;
  return g_resumeContext;
}

void *StubFrame(LangModuleApi *api) {
  (void)api;
  return nullptr;
}

// Coroutine table of the stub: the frame and resume-context readers the
// resume branches use; the park and wake entries stay null.
const LangCoroApi *StubCoro() {
  static const LangCoroApi kCoroApi = {
    sizeof(LangCoroApi), StubFrame, StubResumeContext, nullptr, nullptr, nullptr, nullptr,
  };
  return &kCoroApi;
}

// The stub has no object model, so there is no receiver either: the resume
// branches deregister their context attributes through it, and the stub's
// attribute writer tolerates a null object.
LangSlot StubReceiver(LangModuleApi *api) { return api->MakeVoid(api); }

// The stub has no object model, so no binding ever exists under any tag:
// Wrap accepts (the pty bind path stores through the stub's attribute
// writer), Unwrap and RemoveWrap answer the documented "no binding" status
// with a null data pointer.
LangStatus StubWrap(LangModuleApi *api, LangSlot obj, const LangWrapOpts *opts) {
  (void)api;
  (void)obj;
  (void)opts;
  return LANG_OK;
}

LangStatus StubUnwrap(LangModuleApi *api, LangSlot obj, uint64_t tag, void **out) {
  (void)api;
  (void)obj;
  (void)tag;
  if (out != nullptr) {
    *out = nullptr;
  }
  return LANG_TYPE_ERROR;
}

LangStatus StubRemoveWrap(LangModuleApi *api, LangSlot obj, uint64_t tag, void **out) {
  (void)api;
  (void)obj;
  (void)tag;
  if (out != nullptr) {
    *out = nullptr;
  }
  return LANG_TYPE_ERROR;
}

// Object table of the stub: the native-data entries; the class-binding
// entries stay null.
const LangObjectApi *StubObject() {
  static const LangObjectApi kObjectApi = {
    sizeof(LangObjectApi), StubWrap, StubUnwrap, StubRemoveWrap, nullptr, nullptr,
  };
  return &kObjectApi;
}

bool StubIsVmShuttingDown(LangModuleApi *api) {
  (void)api;
  return false;
}

// VM table of the stub: the native-wait pair and the shutdown probe.
const LangVmApi *StubVm() {
  static const LangVmApi kVmApi = {
    sizeof(LangVmApi),
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    StubBeginNativeWait,
    StubEndNativeWait,
    nullptr,
    StubIsVmShuttingDown,
    nullptr,
    nullptr,
  };
  return &kVmApi;
}

// The stub has no object model: every container read misses, so the pty
// read reassembly treats the pending UTF-8 carry-over as empty.
LangSlot StubGet(LangModuleApi *api, LangSlot container, LangSlot key, uint32_t flags) {
  (void)api;
  (void)container;
  (void)key;
  (void)flags;
  LangSlot s;
  s.type = LANG_SLOT_VOID;
  return s;
}

LangModuleApi *MakeStubApi() {
  auto *api = static_cast<LangModuleApi *>(calloc(1, sizeof(LangModuleApi)));
  api->MakeString = StubMakeString;
  api->MakeInt = StubMakeInt;
  api->MakeVoid = StubMakeVoid;
  api->MakeBytes = StubMakeBytes;
  api->Set = StubSet;
  api->Get = StubGet;
  api->RaiseError = StubRaiseError;
  api->PendingError = StubPendingError;
  api->Receiver = StubReceiver;
  api->coro = StubCoro();
  api->vm = StubVm();
  api->object = StubObject();
  return api;
}

void FreeStubApi(LangModuleApi *api) {
  free(api);
  for (char *copy : g_stringCopies) {
    free(copy);
  }
  g_stringCopies.clear();
  for (LangBytesBuffer *buf : g_bytesBuffers) {
    free(buf);
  }
  g_bytesBuffers.clear();
}

using NativeFn = LangSlot (*)(LangModuleApi *, void *, const LangSlot *, int);

// Leak gate: a context the resume branch was responsible for must be released
// by the time the call surfaces (throw or return). Under ASan a freed chunk
// stays poisoned in the quarantine, so checking the pointer's poison state
// (no dereference) tells allocated (leaked) from freed deterministically.
#ifdef UT_HAS_ASAN
bool CtxReleased(const void *p) { return __asan_address_is_poisoned(p) != 0; }
#else
bool CtxReleased(const void *p) {
  (void)p;
  return true;
}
#endif

// Resume error branch: the exception must surface carrying a copy of the
// message (surviving the context release), and the context must be gone.
void PtyResumeErrorCase(LangModuleApi *api, NativeFn fn, const char *tag) {
  auto *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  ctx->errorMsg = strdup(tag);
  g_resumeContext = ctx;
  fn(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        std::string("OSError|") + tag);
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

// Resume result branch: the payload must come back as string or bytes.
void PtyResumeResultCase(LangModuleApi *api, NativeFn fn, bool bytes, const char *payload, int len) {
  auto *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  ctx->resultStr = strdup(payload);
  ctx->resultStrLen = len;
  g_resumeContext = ctx;
  LangSlot r = fn(api, nullptr, nullptr, 0);
  if (bytes) {
    CHECK(r.type == LANG_SLOT_BYTES);
    if (r.type == LANG_SLOT_BYTES) {
      auto *b = static_cast<LangBytesBuffer *>(r.value.ptrVal);
      CHECK(b->len == static_cast<size_t>(len));
      CHECK(std::memcmp(b->data, payload, static_cast<size_t>(len)) == 0);
      // no free here: the stub tracks every MakeBytes buffer and frees them
      // at shutdown (same ownership as the MakeString copies)
    }
  } else {
    CHECK(r.type == LANG_SLOT_STRING);
    if (r.type == LANG_SLOT_STRING) {
      CHECK(std::strcmp(r.value.strVal, payload) == 0);
    }
  }
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

// Resume empty branch (neither error nor payload): empty string / bytes.
void PtyResumeEmptyCase(LangModuleApi *api, NativeFn fn, bool bytes) {
  auto *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  g_resumeContext = ctx;
  LangSlot r = fn(api, nullptr, nullptr, 0);
  if (bytes) {
    CHECK(r.type == LANG_SLOT_BYTES);
    if (r.type == LANG_SLOT_BYTES) {
      auto *b = static_cast<LangBytesBuffer *>(r.value.ptrVal);
      CHECK(b->len == 0);
      // no free here: the stub's shutdown loop owns the MakeBytes buffers
    }
  } else {
    CHECK(r.type == LANG_SLOT_STRING);
    if (r.type == LANG_SLOT_STRING) {
      CHECK(r.value.strVal[0] == '\0');
    }
  }
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void OsResumeErrorCase(LangModuleApi *api) {
  auto *ctx = OsAsyncContextNew();
  ctx->errorMsg = strdup("system: failed to run command");
  g_resumeContext = ctx;
  OsSystem(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        "RuntimeError|system: failed to run command");
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void OsResumeResultCase(LangModuleApi *api) {
  auto *ctx = OsAsyncContextNew();
  ctx->resultInt = 7;
  g_resumeContext = ctx;
  LangSlot r = OsSystem(api, nullptr, nullptr, 0);
  CHECK(r.type == LANG_SLOT_INT);
  if (r.type == LANG_SLOT_INT) {
    CHECK(r.value.intVal == 7);
  }
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

// Recorded worker error rethrown through RethrowAsyncError (typed class when
// errorType is set, plain OSError otherwise).
void FsWriteRecordedErrorCase(LangModuleApi *api, const char *errorType, const std::string &expected) {
  auto *ctx = static_cast<FsAsyncContext *>(calloc(1, sizeof(FsAsyncContext)));
  ctx->errorMsg = strdup("writeFile: device full");
  ctx->errorType = errorType;
  g_resumeContext = ctx;
  FsWriteFile(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        expected);
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

// Partial write with no recorded error: throw after the context release.
void FsWritePartialWriteCase(LangModuleApi *api) {
  auto *ctx = static_cast<FsAsyncContext *>(calloc(1, sizeof(FsAsyncContext)));
  ctx->resultBool = 0;
  g_resumeContext = ctx;
  FsWriteFile(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        "OSError|writeFile: partial write");
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void FsWriteSuccessCase(LangModuleApi *api) {
  auto *ctx = static_cast<FsAsyncContext *>(calloc(1, sizeof(FsAsyncContext)));
  ctx->resultBool = 1;
  g_resumeContext = ctx;
  bool threw = false;
  try {
    FsWriteFile(api, nullptr, nullptr, 0);
  } catch (...) {
    threw = true;
  }
  CHECK(!threw);
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void FsCopyIoErrorCase(LangModuleApi *api) {
  auto *ctx = static_cast<FsAsyncContext *>(calloc(1, sizeof(FsAsyncContext)));
  ctx->resultBool = 0;
  g_resumeContext = ctx;
  FsCopy(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        "OSError|copyFile: I/O error during copy");
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void FsCopySuccessCase(LangModuleApi *api) {
  auto *ctx = static_cast<FsAsyncContext *>(calloc(1, sizeof(FsAsyncContext)));
  ctx->resultBool = 1;
  g_resumeContext = ctx;
  bool threw = false;
  try {
    FsCopy(api, nullptr, nullptr, 0);
  } catch (...) {
    threw = true;
  }
  CHECK(!threw);
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

// os.spawn write resume branches: the identical copy-out-then-free contract
// (error carries a copy of the message past the context release; success
// surfaces nothing and still releases). The wait resume branch commits
// through a Set store and needs a fuller api stub, so only write is driven here;
// the wait arm shares the same free-before-report shape by inspection.
void OsSpawnWriteErrorCase(LangModuleApi *api) {
  auto *ctx = OsAsyncContextNew();
  ctx->errorMsg = strdup("spawn.write: broken pipe (child exited)");
  g_resumeContext = ctx;
  OsSpawnWrite(api, nullptr, nullptr, 0);
  LangErrorInfo info{};
  CHECK(api->PendingError(api, &info));
  CHECK(std::string(info.typeName != nullptr ? info.typeName : "RuntimeError") + "|" +
          (info.msg != nullptr ? info.msg : "") ==
        "OSError|spawn.write: broken pipe (child exited)");
  CHECK(!api->PendingError(api, nullptr));
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

void OsSpawnWriteSuccessCase(LangModuleApi *api) {
  auto *ctx = OsAsyncContextNew();
  g_resumeContext = ctx;
  bool threw = false;
  try {
    OsSpawnWrite(api, nullptr, nullptr, 0);
  } catch (...) {
    threw = true;
  }
  CHECK(!threw);
  CHECK(CtxReleased(ctx));
  g_resumeContext = nullptr;
}

}  // namespace

int main() {
  LangModuleApi *api = MakeStubApi();

  // pty POSIX arm: read (string) and readBytes (bytes) resume branches.
  PtyResumeErrorCase(api, PtyRead, "pty.read: poll failed");
  PtyResumeErrorCase(api, PtyReadBytes, "pty.readBytes: read failed");
  PtyResumeResultCase(api, PtyRead, false, "payload", 7);
  PtyResumeResultCase(api, PtyReadBytes, true, "payload", 7);
  PtyResumeEmptyCase(api, PtyRead, false);
  PtyResumeEmptyCase(api, PtyReadBytes, true);

  // os.system resume branches (worker failure message / exit code).
  OsResumeErrorCase(api);
  OsResumeResultCase(api);

  // os.spawn write resume branches (error copy-out / success release).
  OsSpawnWriteErrorCase(api);
  OsSpawnWriteSuccessCase(api);

  // fs writeFile / copyFile resume branches: recorded error, partial-write
  // throw, and success.
  FsWriteRecordedErrorCase(api, nullptr, "OSError|writeFile: device full");
  FsWriteRecordedErrorCase(api, "FileNotFoundError", "FileNotFoundError|writeFile: device full");
  FsWritePartialWriteCase(api);
  FsWriteSuccessCase(api);
  FsCopyIoErrorCase(api);
  FsCopySuccessCase(api);

  FreeStubApi(api);

  if (g_failures == 0) {
    std::printf("PASS: resume-path free contract (15 cases)\n");
    return 0;
  }
  std::printf("FAILED: resume-path free contract, %d check(s) failed\n", g_failures);
  return 1;
}

#else  // _WIN32

#include <cstdio>

int main() {
  std::printf("SKIP (posix-only): resume_free\n");
  return 0;
}

#endif  // _WIN32
