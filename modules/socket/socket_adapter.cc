#include "posix_compat.h"
#include "socket_adapter.h"
#include "socket_raw.h"
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cerrno>
#include <string>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#define SOCK_READ(fd, buf, len) recv((SOCKET)(intptr_t)(fd), (char *)(buf), (int)(len), 0)
#define SOCK_WRITE(fd, buf, len) send((SOCKET)(intptr_t)(fd), (const char *)(buf), (int)(len), 0)
#define SOCK_CLOSE(fd) closesocket((SOCKET)(intptr_t)(fd))
#define SOCK_RECVFROM(fd, buf, len, fl, addr, alen) \
  recvfrom((SOCKET)(intptr_t)(fd), (char *)(buf), (int)(len), (fl), (addr), (alen))
#define SOCK_GETSOCKOPT(fd, level, optname, optval, optlen) \
  getsockopt((SOCKET)(intptr_t)(fd), (level), (optname), (char *)(optval), (optlen))
#else
#include <arpa/inet.h>
#include <unistd.h>
#define SOCK_READ(fd, buf, len) read(fd, buf, len)
// Linux has no SO_NOSIGPIPE; MSG_NOSIGNAL on each send is the per-call
// equivalent (a write after an RST would otherwise raise SIGPIPE and kill
// the whole process). The raw layer mirrors this for its own write path.
#ifdef __linux__
#define SOCK_WRITE(fd, buf, len) send(fd, (buf), (size_t)(len), MSG_NOSIGNAL)
#else
#define SOCK_WRITE(fd, buf, len) write(fd, buf, len)
#endif
#define SOCK_CLOSE(fd) close(fd)
#define SOCK_RECVFROM(fd, buf, len, fl, addr, alen) recvfrom(fd, buf, len, fl, addr, alen)
#define SOCK_GETSOCKOPT(fd, level, optname, optval, optlen) getsockopt(fd, level, optname, optval, optlen)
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

// Claim a context's fd for teardown and close it exactly once. Every
// close path (tcpClose, wrap finalize, connect timeout, event-loop error
// dispatch, park abandon) funnels through here: the exchange claims the
// closed flag first, so a concurrent closer's claim fails and no second
// close can land on a fd number the kernel has already handed to a newer
// socket. The claim also owns the fd's event-loop watch handle, so the
// watcher table entry is removed by the same closer that closes the fd.
static void SocketCtxCloseFd(LangModuleApi *api, SocketContext *ctx) {
  if (ctx->closed.exchange(1, std::memory_order_acq_rel) != 0) {
    return;
  }
  void *h = ctx->handle.exchange(nullptr);
  if (h == nullptr) {
    return;
  }
  int fd = static_cast<int>(reinterpret_cast<intptr_t>(h));
  api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  RawTcpClose(fd);
}
// Revert a just-armed watch when a close claim landed while the arm was in
// flight. The arm ran against an fd the closer then closed: the kernel
// auto-deregisters on close, but the watcher table keeps the entry and
// every later watch on the recycled fd number fails on it (the connect
// cluster failure shape). Closing our fresh handle here removes the table
// entry; when the claim's own handle close already took it the exchange
// returns null and this is a no-op.
static void SocketRevertArmIfClosed(LangModuleApi *api, SocketContext *ctx) {
  if (ctx->closed.load(std::memory_order_acquire) != 0) {
    api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  }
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
static const char kClosedKey[] = "__closed__";
static const char kListenerRegistryKey[] = "__listeners__";
// Wrap tag for every SocketContext-carrying container this module creates
// (connection dicts, UDP handles, listener containers). The address of this
// file-static is unique per loaded module instance, so an Unwrap with it can
// only ever match this module's own bindings: a connection object passed to
// another module's function reports LANG_TYPE_ERROR there instead of
// handing out the pointer.
static uint64_t SocketCtxTag() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}
// Bind ctx to a container object. finalize == nullptr for containers whose
// context is torn down only by an explicit close or by the namespace
// registry sweep (listeners): a GC-collected listener must keep accepting.
static void BindSocketCtx(LangModuleApi *api, LangSlot obj, SocketContext *ctx, LangWrapFinalize finalize) {
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = ctx;
  opts.tag = SocketCtxTag();
  opts.finalize = finalize;
  api->object->Wrap(api, obj, &opts);
}
// Resolve the SocketContext wrapped on a handle object; nullptr when the
// object carries no live binding (never a handle, or closed and detached).
// Callers distinguish the two shapes through the __closed__ marker attr.
static SocketContext *UnwrapSocketCtx(LangModuleApi *api, LangSlot obj) {
  if (obj.type != LANG_SLOT_OBJECT || obj.value.ptrVal == nullptr) {
    return nullptr;
  }
  void *ctxPtr = nullptr;
  if (api->object->Unwrap(api, obj, SocketCtxTag(), &ctxPtr) != LANG_OK) {
    return nullptr;
  }
  return static_cast<SocketContext *>(ctxPtr);
}
// Defined near the timeout handler; cancels a ctx's pending event-loop
// timer. Used by the park cleanups below.
static void CancelSocketTimer(LangModuleApi *api, SocketContext *ctx);
using ParkReleaseFn = void (*)(LangModuleApi *api, const LangParkInfo *info);
// Park through the LangParkOpts table. LANG_OK with *resumed = LANG_PARKED
// (the yield happened) or LANG_RESUMED (the wait completed / synchronous
// fallback); LANG_EXCEPTION_PENDING for a nested-native park - the VM raises
// the pending RuntimeError at the call boundary, and the caller releases its
// park reference and returns MakeVoid without further VM calls.
static LangStatus SocketPark(LangModuleApi *api, void *ioContext, ParkReleaseFn cleanup, ParkReleaseFn abandon,
                             int *resumed) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  opts.ioContext = ioContext;
  opts.cleanup = cleanup;
  opts.abandon = abandon;
  return api->coro->Park(api, &opts, resumed);
}
// Wake (frame form). Returns the delivered verdict: LANG_WAKE_DELIVERED (0)
// or LANG_WAKE_REJECTED (1) - re-posting callers branch on it.
static int SocketWake(LangModuleApi *api, void *frame, void *ioContext) {
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  opts.frame = frame;
  opts.ioContext = ioContext;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &opts, &delivered);
  return delivered;
}
// Frame-free wake (close paths that stage the completion marker first; a
// not-yet-registered park observes the marker via its own post-park check).
static void SocketWakeByContext(LangModuleApi *api, void *ioContext) {
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  opts.frame = nullptr;
  opts.ioContext = ioContext;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &opts, &delivered);
}
// Park release callback (LangParkOpts::cleanup / ::abandon). VM shutdown
// invokes this for HeapFrames abandoned in CORO_WAITING state, freeing the
// SocketContext.
// Used ONLY at call sites where the ctx is freshly allocated for this call and
// owned by nobody else (TcpConnect, DnsResolve). NOT used where a container
// object owns the ctx via __finalize (TcpRead, UdpRecvfrom) - the cleanup and
// the finalizer would both free the same ctx during ReleaseAll.
// VM-shutdown teardown AND cancel-time abandon of a coroutine parked in
// Park release callback. A posted OnTcpConnectReady may still be queued: mark
// cancelled so it closes the late fd and releases instead of
// watching/unblocking the dead coroutine. The abandon additionally cancels
// the connect timeout timer and unwatches/closes an in-progress connect fd
// (the EPOLLOUT-wait state) so no late dispatch fires on the released ctx.
static void SocketCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  auto *sc = static_cast<SocketContext *>(info->ctx);
  if (sc == nullptr) {
    return;
  }
  sc->cancelled = 1;
  if (api != nullptr) {
    CancelSocketTimer(api, sc);
    if (sc->handle != nullptr) {
      SocketCtxCloseFd(api, sc);
      sc->fdHandle = nullptr;
    }
  }
  sc->langCoro = nullptr;
  SocketContextRelease(sc);
}
// Park cleanup for recv/recvfrom parks (VM shutdown AND cancel-time
// abandon). Cancels the wake sources (timeout timer, fd watcher - a late
// dispatch would otherwise wake a frame that never resumes, and after its
// sweep the stale frame pointer in langCoro would dangle), then drops the
// PARK reference - the container's __finalize owns the container reference,
// so both sides release exactly once. No ctx access after the cancel calls
// (the dispatch-wait escape may release a concurrent closer mid-cleanup).
static void SocketRecvParkCleanup(LangModuleApi *api, const LangParkInfo *info) {
  auto *sc = static_cast<SocketContext *>(info->ctx);
  if (sc == nullptr) {
    return;
  }
  sc->cancelled = 1;
  sc->recvArmed = 0;
  if (api != nullptr) {
    CancelSocketTimer(api, sc);
    if (sc->handle != nullptr) {
      // Close the watch only: the fd belongs to the conn container and
      // stays open - the next recv re-watches it (same semantics as a recv
      // timeout).
      api->loop->Close(api, sc->fdHandle);
      sc->fdHandle = nullptr;
    }
  }
  sc->langCoro = nullptr;
  SocketContextRelease(sc);
}
// Forward declarations of static callbacks
static void OnTcpConnectEvent(LangModuleApi *api, void *ctx, int fd, uint32_t events);
// Defined below the finalizers; used by them and the park cleanups to
// cancel pending timers.
static void CancelSocketTimer(LangModuleApi *api, SocketContext *ctx);
static void OnTcpReadEvent(LangModuleApi *api, void *ctx, int fd, uint32_t events);
static void OnTcpConnectReady(void *ctx, int fd, int err);
static void OnTcpAcceptEvent(LangModuleApi *api, void *ctx, int fd, uint32_t events);
static void OnUdpReadEvent(LangModuleApi *api, void *ctx, int fd, uint32_t events);
static void OnSocketTimeout(LangModuleApi *api, void *ctxVoid);
// Arm a loop fd watch and remember the handle on the owning context: every
// close path closes through the handle instead of the raw fd.
static void *SocketArmFdWatch(LangModuleApi *api, void *ctx, int fd, uint32_t events,
                              void (*cb)(LangModuleApi *, void *, int, uint32_t)) {
  LangLoopFdOpts fo;
  fo.structSize = sizeof(LangLoopFdOpts);
  fo.fd = fd;
  fo.events = events;
  fo.cb = cb;
  fo.ctx = ctx;
  return api->loop->WatchFd(api, &fo);
}
// Re-arm the context's watch: close the previous handle first. The handle
// layer keeps one listener per Open (the raw loop rebinds in place, the
// layer does not), so re-arming without closing would stack listeners and
// fire the stale callback on every event.
static void *SocketRewatchFd(LangModuleApi *api, SocketContext *ctx, int fd, uint32_t events,
                             void (*cb)(LangModuleApi *, void *, int, uint32_t)) {
  api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  return SocketArmFdWatch(api, ctx, fd, events, cb);
}
// Arm the shared operation timeout timer (see OnSocketTimeout).
static void *SocketArmTimer(LangModuleApi *api, SocketContext *ctx, uint32_t delayMs) {
  LangLoopTimerOpts to;
  to.structSize = sizeof(LangLoopTimerOpts);
  to.delayMs = delayMs;
  to.cb = OnSocketTimeout;
  to.ctx = ctx;
  return api->loop->OpenTimer(api, &to);
}
static void OnDnsResolved(void *ctx, const char *result);
// Wrap finalize for connection containers (tcpConnect / tcpAccept): the
// object was collected or VM teardown reached it without an explicit close,
// so the fd and the context are torn down here - the same work tcpClose
// does, minus the container marker writes (the object is dying, and the
// binding is dispatched-and-removed before this runs).
static void SocketTcpCtxFinalize(LangModuleApi *api, const LangWrapInfo *info) {
  auto *ctx = static_cast<SocketContext *>(info->data);
  if (ctx != nullptr) {
    // GC sweep / shutdown: a still-armed recv timeout timer would fire on
    // the freed ctx (same contract as SocketTcpClose).
    CancelSocketTimer(api, ctx);
    if (ctx->handle != nullptr) {
      SocketCtxCloseFd(api, ctx);
      ctx->fdHandle = nullptr;
    }
    SocketContextRelease(ctx);
  }
}
// Wrap finalize for UDP handles: same contract as SocketTcpCtxFinalize with
// the WSA-aware teardown path (RawUdpClose) matching udpClose exactly.
static void SocketUdpCtxFinalize(LangModuleApi *api, const LangWrapInfo *info) {
  auto *ctx = static_cast<SocketContext *>(info->data);
  if (ctx != nullptr) {
    // GC sweep / shutdown: cancel a pending udpRecvFrom timeout timer
    // before freeing (same contract as udpClose).
    CancelSocketTimer(api, ctx);
    if (ctx->handle != nullptr) {
      SocketCtxCloseFd(api, ctx);
      ctx->fdHandle = nullptr;
    }
    SocketContextRelease(ctx);
  }
}
// Listener registry. tcpListen containers carry NO finalize binding on purpose: the
// fire-and-forget pattern creates a listener as a bare
// expression and drops the handle while the listener keeps accepting in the
// background; a GC finalizer would close the fd on the first collection after
// the drop. Instead every live listener container is kept in a list stored as
// a module-namespace attr: namespace objects are GC roots and their attrs are
// traced, so registered containers stay reachable (never swept, finalizer
// never fires mid-run) for as long as the module lives. The namespace
// object's own __finalize (registered below, idempotent) sweeps the registry
// during VM shutdown (ReleaseAll -> CallFinalizer), unwatching, closing and
// freeing every still-registered listener ctx. All state lives in VM-owned
// objects - no process-static data, so sequential VMs in one process (apy
// embedding) never see stale entries.
// Free the SocketContext behind a listener container: unwatch the fd, close
// it and free the ctx, then detach the wrap binding. Idempotent (a second
// RemoveWrap reports LANG_TYPE_ERROR and the call returns). Manual listeners
// also drop their queued connections (nothing can consume them after
// teardown).
static void TearDownListenerCtx(LangModuleApi *api, void *containerObj) {
  void *ctxPtr = nullptr;
  if (api->object->RemoveWrap(api, LangSlotObject(containerObj), SocketCtxTag(), &ctxPtr) != LANG_OK) {
    return;
  }
  auto *ctx = static_cast<SocketContext *>(ctxPtr);
  if (ctx != nullptr) {
    if (ctx->handle != nullptr) {
      SocketCtxCloseFd(api, ctx);
      ctx->fdHandle = nullptr;
    }
    while (ctx->pendingCount > 0) {
      ctx->pendingCount--;
      SOCK_CLOSE(ctx->pendingFds[ctx->pendingCount]);
    }
    SocketContextRelease(ctx);
  }
}
// Namespace __finalize: VM shutdown sweep for listeners still held (or
// dropped without close) at exit. Runs during ReleaseAll's finalizer pass.
static LangSlot SocketListenersFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot reg = api->Get(api, api->Receiver(api),
                          api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)), LANG_READ_HAND_OUT);
  if (reg.type == LANG_SLOT_OBJECT) {
    LangSlot iterSlot7 = api->Iter(api, reg, LANG_READ_HAND_OUT);
    LangSlot iterKey7{};
    iterKey7.type = LANG_SLOT_VOID;
    LangSlot iterVal7{};
    iterVal7.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot7, &iterKey7, &iterVal7)) {
      if ([](LangModuleApi *apiCb, LangSlot *elem, void *userCtx) -> int {
            (void)userCtx;
            if (elem->type == LANG_SLOT_OBJECT && elem->value.ptrVal != nullptr) {
              TearDownListenerCtx(apiCb, elem->value.ptrVal);
            }
            return 0;
          }(api, &iterVal7, nullptr) != 0) {
        break;
      }
    };
  }
  api->Set(api, api->Receiver(api), api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)),
           api->MakeVoid(api), LANG_SET_PUT);
  return api->MakeVoid(api);
}
// Root a listener container in the module namespace and register the shutdown
// sweep finalizer on the namespace object. The sweep attr's presence gates
// the registration: writing the __finalize attribute again would replace the
// existing method rather than fail, so the first listener's registry
// creation is the one chance to register the sweep.
static void RegisterListenerContainer(LangModuleApi *api, LangSlot container) {
  LangSlot reg = api->Get(api, api->Receiver(api),
                          api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)), LANG_READ_HAND_OUT);
  if (reg.type != LANG_SLOT_OBJECT) {
    reg = api->NewContainer(api, LANG_CONTAINER_LIST);
    api->Set(api, api->Receiver(api), api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)), reg,
             LANG_SET_PUT);
    api->Set(api, api->Receiver(api), api->MakeString(api, "__finalize", strlen("__finalize")),
             NewFn(api, SocketListenersFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  }
  api->Set(api, reg, api->MakeVoid(api), container, LANG_SET_APPEND);
}
// Listener filter state for registry rebuild on close.
struct ListenerFilterCtx {
  void *target;
  LangSlot kept;
};
// Drop a container from the registry (udpClose path): rebuild the list
// without the closed container and store it back.
static void UnregisterListenerContainer(LangModuleApi *api, void *containerObj) {
  LangSlot reg = api->Get(api, api->Receiver(api),
                          api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)), LANG_READ_HAND_OUT);
  if (reg.type != LANG_SLOT_OBJECT) {
    return;
  }
  ListenerFilterCtx filter;
  filter.target = containerObj;
  filter.kept = api->NewContainer(api, LANG_CONTAINER_LIST);
  LangSlot iterSlot8 = api->Iter(api, reg, LANG_READ_HAND_OUT);
  LangSlot iterKey8{};
  iterKey8.type = LANG_SLOT_VOID;
  LangSlot iterVal8{};
  iterVal8.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot8, &iterKey8, &iterVal8)) {
    if (iterVal8.type == LANG_SLOT_OBJECT && iterVal8.value.ptrVal != filter.target) {
      api->Set(api, filter.kept, api->MakeVoid(api), iterVal8, LANG_SET_APPEND);
    }
  }
  api->Set(api, api->Receiver(api), api->MakeString(api, kListenerRegistryKey, strlen(kListenerRegistryKey)),
           filter.kept, LANG_SET_PUT);
}
// ========== TCP Connect ==========
// firstErrcode marker staged by tcpClose/udpClose when waking a recv parked
// on the connection they just tore down: the resume branch maps it to a
// typed "connection closed" error instead of leaving the recv parked with
// no remaining wake source (watcher and timer both went away with the fd).
#ifdef _WIN32
static const int kSockErrClosed = WSAEBADF;
#else
static const int kSockErrClosed = EBADF;
#endif
// Bound for a manual listener's pending-connection queue: connections that
// arrive while no tcpAccept is parked wait here. Overflow connections are
// closed (rejected); the kernel backlog holds the excess meanwhile.
static const int kManualPendingCap = 16;
// Per-call read cap for tcpRecvBytes: larger transfers loop over calls.
// Keeps a typo'd maxBytes from turning into one huge allocation.
static const int kRecvBytesMaxCap = 1 << 20;
// Report the typed connect/read error recorded on a coroutine-resumed ctx.
// Chooses the exception subclass from the platform socket errno and attaches
// the .peerHost/.peerPort (ConnectionError) or .timeoutSec (TimeoutError)
// extension attributes. Drops the owner-side reference BEFORE
// reporting (the caller returns right after, and the boundary raises the
// error) - the posted OnTcpConnectReady holds its own reference and, when it
// has not run yet, sees cancelled=1 and closes the late fd + releases
// instead of watching.
static void RaiseSocketCtxError(LangModuleApi *api, SocketContext *ctx) {
  int err = ctx->connectError;
  int soErr = ctx->firstErrcode;
  const char *peerHost = ctx->peerHost != nullptr ? ctx->peerHost : "";
  bool isUnix = ctx->kind == 3;
  LangSlot peerHostVal = MkStr(api, peerHost);
  LangSlot peerPortVal = api->MakeInt(api, ctx->resultPort);
  LangSlot timeoutVal = api->MakeFloat(api, ctx->timeoutSec);
  // Copy error info out first, then drop the owner reference. cancelled=1
  // also tells the still-running bg connect thread to abort its wait early.
  ctx->cancelled = 1;
  SocketContextRelease(ctx);
  if (err == SOCK_CONNECT_ERR_DNS) {
    RaiseErr(api, "DnsError", "DNS resolution failed");
    return;
  }
  // Raw platform errno as an extension attribute: the SPEC classes carry
  // their own attrs (peerHost/peerPort, timeoutSec), and the raw code is
  // what turns a generic ConnectionError into a diagnosable report.
  LangSlot errnoVal = api->MakeInt(api, soErr != 0 ? soErr : err);
  // Map the platform SO_ERROR to the correct exception subclass.
#ifdef _WIN32
  const char *typeName = "ConnectionError";
  if (soErr == WSAECONNREFUSED) {
    typeName = "ConnectionRefusedError";
  } else if (soErr == WSAETIMEDOUT) {
    typeName = "TimeoutError";
  } else if (soErr == WSAECONNRESET) {
    typeName = "ConnectionResetError";
  } else if (isUnix && soErr == ENOENT) {
    // AF_UNIX on Windows reports a missing socket path through the CRT
    // errno value, which has no WSA_ prefixed twin.
    typeName = "FileNotFoundError";
  }
#else
  const char *typeName = "ConnectionError";
  if (soErr == ECONNREFUSED) {
    typeName = "ConnectionRefusedError";
  } else if (soErr == ETIMEDOUT) {
    typeName = "TimeoutError";
  } else if (soErr == ECONNRESET) {
    typeName = "ConnectionResetError";
  } else if (isUnix && soErr == ENOENT) {
    typeName = "FileNotFoundError";
  } else if (isUnix && (soErr == EACCES || soErr == EPERM)) {
    typeName = "PermissionError";
  }
#endif
  if (strcmp(typeName, "TimeoutError") == 0) {
    if (isUnix) {
      const char *names[] = {"path", "timeoutSec", "errno"};
      LangSlot vals[] = {peerHostVal, timeoutVal, errnoVal};
      RaiseErrEx(api, typeName, "unixConnect timed out", names, vals, 3);
      return;
    }
    const char *names[] = {"timeoutSec", "errno"};
    LangSlot timeoutVals[] = {timeoutVal, errnoVal};
    RaiseErrEx(api, typeName, "socket operation timed out", names, timeoutVals, 2);
    return;
  }
  if (isUnix) {
    const char *names[] = {"path", "errno"};
    LangSlot vals[] = {peerHostVal, errnoVal};
    RaiseErrEx(api, typeName, "unix socket connection error", names, vals, 2);
    return;
  }
  const char *names[] = {"peerHost", "peerPort", "errno"};
  LangSlot vals[] = {peerHostVal, peerPortVal, errnoVal};
  RaiseErrEx(api, typeName, "socket connection error", names, vals, 3);
}
// Throw a typed socket error carrying .errno for a synchronous failure, per
// Maps the platform errno to the typed exception subclass the module
// defines (PermissionError for EACCES; everything else OSError, including
// EADDRINUSE under OSError). Frees nothing; the caller owns its context.
static void RaiseSockErrno(LangModuleApi *api, const char *msg, int err) {
  const char *typeName = "OSError";
#ifdef _WIN32
  if (err == WSAEACCES) {
    typeName = "PermissionError";
  }
#else
  if (err == EACCES || err == EPERM) {
    typeName = "PermissionError";
  }
#endif
  LangSlot errnoVal = api->MakeInt(api, err);
  const char *names[] = {"errno"};
  RaiseErrEx(api, typeName, msg, names, &errnoVal, 1);
}
// Fired by the event loop timer when a connect/recv timeout elapses.
// Ctx discipline: after the first timer/watch close below, a concurrent
// plain canceller released by the dispatch-wait escape (tcpClose /
// the connection's wrap finalize on another thread) may drop the last container reference
// and free the ctx - everything needed past that point is cached into locals
// first, and all ctx field writes happen before the cancel calls.
static void OnSocketTimeout(LangModuleApi *api, void *ctxVoid) {
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) {
    return;
  }
  void *langCoro = ctx->langCoro;
  ctx->connectError = SOCK_CONNECT_ERR_START;  // non-DNS marker; firstErrcode=ETIMEDOUT below
#ifdef _WIN32
  ctx->firstErrcode = WSAETIMEDOUT;
#else
  ctx->firstErrcode = ETIMEDOUT;
#endif
  if (ctx->timerHandle != nullptr) {
    // A fired one-shot still owns its handle; free it here so a context
    // released without a further CancelSocketTimer does not leak it.
    api->loop->Close(api, ctx->timerHandle.exchange(nullptr));
  }
  if (ctx->op == 1 && ctx->handle != nullptr) {
    // Connect timeout: close the pending connect socket. Mark cancelled so
    // the bg connect callback (OnTcpConnectReady) frees ctx instead of the
    // resume path -- the bg thread may still post its callback after ctx is
    // resumed, and freeing here would be a use-after-free.
    ctx->cancelled = 1;
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
  } else if (ctx->op == 1) {
    // Connect timeout while bg DNS still in flight (handle still null): mark
    // cancelled so OnTcpConnectReady frees ctx when it finally runs.
    ctx->cancelled = 1;
  } else if (ctx->op == 2 && ctx->handle != nullptr) {
    // Recv timeout: unwatch the fd so a late OnTcpReadEvent does not fire on
    // a ctx that has already resumed (spurious wake / state corruption).
    // The fd stays open; the next tcpRecv re-watches it. Mark cancelled so a
    // stale event already in the epoll/kqueue batch is ignored by OnTcpReadEvent.
    ctx->cancelled = 1;
    ctx->recvArmed = 0;
    api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  } else if (ctx->op == 3 && ctx->handle != nullptr) {
    // UDP recvfrom timeout: same pattern as the tcp recv timeout -- unwatch so
    // a late datagram does not resume a ctx that already returned. The fd
    // stays open; datagrams arriving between calls stay buffered, and the
    // next udpRecvFrom re-watches.
    ctx->cancelled = 1;
    ctx->recvArmed = 0;
    api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  } else if (ctx->op == 4) {
    // Accept timeout: the listener stays open and keeps queueing; only this
    // parked waiter is abandoned. Do not unwatch - a late connection event
    // queues its fd for the next tcpAccept (the handler's cancelled and
    // armed gates route it around the dead park).
    ctx->cancelled = 1;
    ctx->recvArmed = 0;
  }
  // For recv (op==2) the connection stays open; a later recv may still succeed.
  SocketWake(api, langCoro, ctx);
  api->loop->Stop(api);
}
// Cancel the active timeout timer for a socket operation (if any). Call from
// the VM thread on completion; OnSocketTimeout nulls timerHandle itself.
static void CancelSocketTimer(LangModuleApi *api, SocketContext *ctx) {
  if (ctx != nullptr && ctx->timerHandle != nullptr) {
    api->loop->Close(api, ctx->timerHandle.exchange(nullptr));
  }
}
// Resolve the SocketContext behind a udp handle object (the container object
// returned by udpBind, carrying the ctx as its wrapped native data). Returns
// nullptr when there is no live context. *closed is set to 1 when the object
// was a handle that has already been closed (udpClose detaches the binding
// and sets __closed__, or the ctx is present but its fd was already torn
// down), so callers can report "closed" distinctly from "never was a
// handle".
static SocketContext *LiveUdpHandleCtx(LangModuleApi *api, const LangSlot &slot, int *closed) {
  *closed = 0;
  if (slot.type != LANG_SLOT_OBJECT) {
    return nullptr;
  }
  SocketContext *ctx = UnwrapSocketCtx(api, slot);
  if (ctx == nullptr) {
    LangSlot closedSlot = api->Get(api, LangSlotObject(slot.value.ptrVal),
                                   api->MakeString(api, kClosedKey, strlen(kClosedKey)), LANG_READ_HAND_OUT);
    if (closedSlot.type == LANG_SLOT_BOOL && closedSlot.value.boolVal != 0) {
      *closed = 1;
    }
    return nullptr;
  }
  if (ctx->handle == nullptr) {
    // Defensive: a detached ctx is treated as closed.
    *closed = 1;
    return nullptr;
  }
  return ctx;
}
// Every socket call takes the port as an int; a value outside the 16-bit
// range would wrap silently at the htons boundary (70000 dials 4464), so the
// adapter validates before any syscall. Connects and datagram targets require
// a concrete port within [1, 65535]; the bind forms (tcpListen/udpBind)
// additionally accept 0, the established ephemeral-bind contract.
static bool SocketPortValid(int port) { return port >= 1 && port <= 65535; }
static bool SocketBindPortValid(int port) { return port >= 0 && port <= 65535; }
LangSlot SocketTcpConnect(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Defensive timer cancel (same pre-arm race as the tcpRecv resume path):
    // the posted / EPOLLOUT completion can have run before this park armed
    // its connect-timeout timer, leaving the timer armed on a ctx the resume
    // is about to release.
    CancelSocketTimer(api, ctx);
    // Resume: connect completed, failed, or timed out.
    if (ctx->handle == nullptr && (ctx->connectError != 0 || ctx->firstErrcode != 0)) {
      // Connect failed (DNS, refused, timeout). Report as typed exception.
      RaiseSocketCtxError(api, ctx);
      return api->MakeVoid(api);
    }
    if (ctx->handle == nullptr) {
      // Resume without a result or a recorded error: a spurious wakeup that
      // should not happen. Report a typed failure instead of silently
      // returning void (forbids silent-failure returns).
      // Always drop the owner reference; cancelled=1 routes a still-queued
      // OnTcpConnectReady to fd-close + release instead of watch + unblock.
      ctx->cancelled = 1;
      SocketContextRelease(ctx);
      RaiseErr(api, "OSError", "tcpConnect: connection did not complete");
      return api->MakeVoid(api);
    }
    // Success: return connection dict
    LangSlot connObj = api->NewContainer(api, LANG_CONTAINER_DICT);
    BindSocketCtx(api, connObj, ctx, SocketTcpCtxFinalize);
    return connObj;
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "tcpConnect requires (host: str, port: int[, timeout: num])");
    return api->MakeVoid(api);
  }
  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  if (!SocketPortValid(port)) {
    RaiseErr(api, "TypeError", "tcpConnect port must be within [1, 65535]");
    return api->MakeVoid(api);
  }
  double timeoutSec = 0.0;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_INT && args[2].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "tcpConnect timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[2].type == LANG_SLOT_FLOAT ? args[2].value.floatVal : static_cast<double>(args[2].value.intVal);
  }
  ctx = SocketContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;
  ctx->resultPort = port;
  ctx->peerHost = strdup(host);
  ctx->op = 1;
  ctx->cancelled = 0;
  ctx->kind = 0;
  // Launch async DNS + connect in background thread. The thread ALWAYS posts
  // OnTcpConnectReady(ctx) when done - even on cancellation - so the posted
  // callback holds a reference from here until it runs on the event loop.
  // Without it, a close/teardown racing the queued post would free the ctx
  // and the dispatcher would re-register watchers on recycled memory.
  SocketContextRetain(ctx);
  SocketTcpConnectAsync(host, port, api, OnTcpConnectReady, ctx, &ctx->cancelled);
  if (timeoutSec > 0.0) {
    // Start a one-shot timeout on the event loop. delayMs is clamped to a
    // minimum of 1 so a 0<timeout<1ms host still schedules a tick.
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  int resumed = LANG_RESUMED;
  LangStatus parkStatus = SocketPark(api, ctx, SocketCoroContextCleanup, SocketCoroContextCleanup, &resumed);
  if (parkStatus == LANG_OK && resumed == LANG_RESUMED) {
    // Synchronous fallback: no coroutine context published a park (this
    // native call ran outside every coroutine frame), so the async connect
    // has no resume path and would silently orphan its ctx and fd. Cancel
    // the operation - the posted completion sees cancelled and closes the
    // late fd - release the owner reference, and report a typed failure
    // instead of silently returning void (forbids silent-failure returns).
    // The nested-native park refusal (LANG_EXCEPTION_PENDING) is not this
    // case: its pending error raises at the call boundary unchanged.
    ctx->cancelled = 1;
    CancelSocketTimer(api, ctx);
    SocketContextRelease(ctx);
    RaiseErr(api, "OSError", "tcpConnect requires a coroutine context");
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// ========== Unix Connect ==========
// Same dual-mode park/timeout machinery as the TCP connect; the connection
// object is consumed by tcpSend/tcpRecv/tcpRecvBytes/tcpClose unchanged. The
// async connect worker never produces the DNS outcome for the Unix family.
LangSlot SocketUnixConnect(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Defensive timer cancel (same pre-arm race as the TCP resume path).
    CancelSocketTimer(api, ctx);
    if (ctx->handle == nullptr && (ctx->connectError != 0 || ctx->firstErrcode != 0)) {
      // Connect failed (ENOENT, refused, timeout). Report as typed exception.
      RaiseSocketCtxError(api, ctx);
      return api->MakeVoid(api);
    }
    if (ctx->handle == nullptr) {
      // Resume without a result or a recorded error: a spurious wakeup that
      // should not happen. Report a typed failure instead of silently
      // returning void (forbids silent-failure returns).
      ctx->cancelled = 1;
      SocketContextRelease(ctx);
      RaiseErr(api, "OSError", "unixConnect: connection did not complete");
      return api->MakeVoid(api);
    }
    // Success: return connection dict
    LangSlot connObj = api->NewContainer(api, LANG_CONTAINER_DICT);
    BindSocketCtx(api, connObj, ctx, SocketTcpCtxFinalize);
    return connObj;
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    RaiseErr(api, "TypeError", "unixConnect requires (path: str[, timeout: num])");
    return api->MakeVoid(api);
  }
  int pathLen = (int)LangSlotStrLen(&args[0]);
  const char *path = args[0].value.strVal;
  if (pathLen == 0) {
    RaiseErr(api, "TypeError", "unixConnect path must not be empty");
    return api->MakeVoid(api);
  }
  if (pathLen >= SocketUnixPathLimit()) {
    RaiseSockErrno(api, "unixConnect: path too long", ENAMETOOLONG);
    return api->MakeVoid(api);
  }
  double timeoutSec = 0.0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "unixConnect timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[1].type == LANG_SLOT_FLOAT ? args[1].value.floatVal : static_cast<double>(args[1].value.intVal);
  }
  ctx = SocketContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;
  ctx->resultPort = 0;
  ctx->peerHost = (char *)malloc((size_t)pathLen + 1);
  if (ctx->peerHost == nullptr) {
    SocketContextRelease(ctx);
    RaiseErr(api, "OSError", "unixConnect: out of memory");
    return api->MakeVoid(api);
  }
  memcpy((void *)ctx->peerHost, path, (size_t)pathLen);
  ((char *)ctx->peerHost)[pathLen] = '\0';
  ctx->op = 1;
  ctx->cancelled = 0;
  ctx->kind = 3;
  // Launch the async connect in a background thread. The thread ALWAYS posts
  // OnTcpConnectReady(ctx) when done - even on cancellation - so the posted
  // callback holds a reference from here until it runs on the event loop.
  SocketContextRetain(ctx);
  SocketUnixConnectAsync(path, api, OnTcpConnectReady, ctx, &ctx->cancelled);
  if (timeoutSec > 0.0) {
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  int resumed = LANG_RESUMED;
  LangStatus parkStatus = SocketPark(api, ctx, SocketCoroContextCleanup, SocketCoroContextCleanup, &resumed);
  if (parkStatus == LANG_OK && resumed == LANG_RESUMED) {
    // Same synchronous fallback as the TCP connect: without a coroutine
    // frame the park never happened and the async connect has no resume
    // path, so cancel it, release the owner reference and report a typed
    // failure instead of silently returning void. The nested-native park
    // refusal (LANG_EXCEPTION_PENDING) raises at the call boundary.
    ctx->cancelled = 1;
    CancelSocketTimer(api, ctx);
    SocketContextRelease(ctx);
    RaiseErr(api, "OSError", "unixConnect requires a coroutine context");
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// Connect-completion dispatch (EPOLLOUT on the in-progress socket). Same ctx
// discipline as the read events: langCoro cached and field writes staged
// before the cancel calls. Mid-run nothing but the parked coroutine owns
// this ctx (no container exists yet), so this is uniformity hardening; the
// shutdown teardown path still benefits from the staging order.
static void OnTcpConnectEvent(LangModuleApi *api, void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) {
    return;
  }
  void *langCoro = ctx->langCoro;
  // Check if connect succeeded
  int err = 0;
  socklen_t errlen = sizeof(err);
  SOCK_GETSOCKOPT(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
  if (err != 0) {
    ctx->connectError = SOCK_CONNECT_ERR_START;
    ctx->firstErrcode = err;
    CancelSocketTimer(api, ctx);
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
    return;
  }
  // Connected successfully - cancel timeout and register for read events.
  // NODELAY keeps request-response round-trips out of the Nagle + delayed-ACK
  // stall window (the client function set is streaming-oriented by contract);
  // it is TCP-only and skipped for Unix-domain connections. recvArmed stays
  // 0: no recv is parked yet, so read events are inert until the first recv
  // arms its wait - an early EOF/RST waits in the kernel for the caller's
  // first read instead of delivering into a coro that already resumed from
  // the connect.
  CancelSocketTimer(api, ctx);
  if (ctx->kind != 3) {
    SocketTcpSetNoDelay(fd);
  }
  ctx->fdHandle = SocketRewatchFd(api, ctx, fd, LANG_LOOP_READ, OnTcpReadEvent);
  // A concurrent tcpClose/finalize claim may have landed while the rewatch
  // was in flight: without the revert the fresh watch would outlive the
  // closed fd as a stale watcher-table entry.
  SocketRevertArmIfClosed(api, ctx);
  // Unblock the coroutine and stop event loop so scheduler can resume it
  SocketWake(api, langCoro, ctx);
  api->loop->Stop(api);
}
// Read-ready dispatch for a parked tcpRecv. Ctx discipline: after the first
// CancelSocketTimer/watch-close call, a concurrent plain canceller released by
// dispatch-wait escape (tcpClose / the connection's wrap finalize on another
// thread) may drop the container reference - the recv's park reference plus the cached
// langCoro cover everything this callback does past that point, and all ctx
// field writes are staged before the cancel calls.
static void OnTcpReadEvent(LangModuleApi *api, void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) {
    return;
  }
  void *langCoro = ctx->langCoro;
  // If the recv was cancelled by timeout, ignore stale events that were
  // already queued before the watch close took effect.
  if (ctx->cancelled) {
    return;
  }
  // Terminal-delivery gate: once this wait's event staged its outcome, the
  // wait is over - later events on the same fd must be inert until the next
  // recv re-arms (the park sets recvArmed). Without the gate, a client that
  // sends and closes within microseconds stages a successful read and then
  // delivers the trailing EOF/RST as a second event for the same parked
  // recv: that second event frees the just-staged result under the resuming
  // coroutine (heap-use-after-free, and in non-ASan builds the resume's
  // later free aborts as a malloc double free) and re-unblocks a coroutine
  // that is already mid-resume.
  if (ctx->recvArmed == 0) {
    return;
  }
  // Ownership guard: the watch entry can outlive the fd it was armed for. A
  // tcpClose on another coroutine unwatched and closed the fd before this
  // recv's park-setup re-armed the watch (the setup's cancelled store races
  // the close's marker store), leaving a stale entry bound to a dead fd
  // value. When the kernel recycles that value for a later socket, this
  // dispatch would run against the stranger's socket, and the error branch
  // below would closesocket() it - observed as an in-flight tcpConnect dying
  // with WSAENOTSOCK. Only act while the dispatched fd is still this ctx's
  // handle; a stale entry is inert and gets rebound or unwatched by the
  // value's real owner.
  if (ctx->handle != reinterpret_cast<void *>(static_cast<intptr_t>(fd))) {
    return;
  }
  // op==5 (tcpRecvBytes) reads up to the caller's byte cap in one event;
  // the string recv reads its fixed 4096 chunk. Stack buffer for the common
  // small read, heap for a larger cap.
  int readCap = (ctx->op == 5) ? ctx->recvMax.load() : 4096;
  char stackBuf[4096];
  char *heapBuf = nullptr;
  char *readBuf = stackBuf;
  if (readCap > (int)sizeof(stackBuf)) {
    heapBuf = (char *)malloc((size_t)readCap);
    if (heapBuf == nullptr) {
      // Keep the fd ownership intact (handle stays set): the connection
      // survives this failed recv and a later close path releases the fd
      // through the normal claim.
      ctx->recvArmed = 0;
      if (ctx->resultStr != nullptr) {
        free((void *)static_cast<const char *>(ctx->resultStr));
        ctx->resultStr = nullptr;
      }
      ctx->firstErrcode = ENOMEM;
      CancelSocketTimer(api, ctx);
      SocketWake(api, langCoro, ctx);
      api->loop->Stop(api);
      return;
    }
    readBuf = heapBuf;
  }
  int n = (int)SOCK_READ(fd, readBuf, readCap);
  if (n > 0) {
    char *data = (char *)malloc((size_t)n + 1);
    if (data == nullptr) {
      // Same fd-ownership contract as the read-buffer ENOMEM branch above.
      ctx->recvArmed = 0;
      if (heapBuf != nullptr) {
        free(heapBuf);
      }
      if (ctx->resultStr != nullptr) {
        free((void *)static_cast<const char *>(ctx->resultStr));
        ctx->resultStr = nullptr;
      }
      ctx->firstErrcode = ENOMEM;
      CancelSocketTimer(api, ctx);
      SocketWake(api, langCoro, ctx);
      api->loop->Stop(api);
      return;
    }
    memcpy(data, readBuf, (size_t)n);
    data[n] = '\0';
    if (heapBuf != nullptr) {
      free(heapBuf);
    }
    if (ctx->resultStr != nullptr) {
      free((void *)static_cast<const char *>(ctx->resultStr));
    }
    ctx->resultStr = data;
    ctx->resultInt = n;
    ctx->resultType = 3;
    ctx->resultStatus = 1;
    ctx->recvArmed = 0;
    CancelSocketTimer(api, ctx);
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
  } else if (n == 0) {
    // Connection closed by peer: return an empty result to signal EOF
    if (heapBuf != nullptr) {
      free(heapBuf);
    }
    if (ctx->resultStr != nullptr) {
      free((void *)static_cast<const char *>(ctx->resultStr));
    }
    ctx->resultStr = strdup("");
    ctx->resultInt = 0;
    ctx->resultStatus = 1;
    ctx->recvArmed = 0;
    CancelSocketTimer(api, ctx);
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
  } else {
    // read() error
#ifdef _WIN32
    int err = WSAGetLastError();
    if (err == WSAEWOULDBLOCK) {
      if (heapBuf != nullptr) {
        free(heapBuf);
      }
      return;  // Keep watching
    }
    ctx->firstErrcode = err;
#else
    int err = errno;
    if (err == EAGAIN || err == EINTR) {
      if (heapBuf != nullptr) {
        free(heapBuf);
      }
      return;  // Keep watching
    }
    ctx->firstErrcode = err;
#endif
    ctx->recvArmed = 0;
    if (heapBuf != nullptr) {
      free(heapBuf);
    }
    CancelSocketTimer(api, ctx);
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
  }
}
// Called on event loop thread after async DNS + connect completes
static void OnTcpConnectReady(void *ctxVoid, int fd, int err) {
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  auto *api = static_cast<LangModuleApi *>(static_cast<void *>(ctx->langApi));
  if (ctx->cancelled) {
    // Connect was cancelled by timeout/error on resume; ctx was not freed by
    // the resume path (it deferred to us). Close the late-arriving fd and
    // free ctx. Do not watch or wake -- the coroutine already resumed.
    if (fd >= 0) {
      SOCK_CLOSE(fd);
    }
    SocketContextRelease(ctx);
    return;
  }
  if (fd < 0) {
    // Async connect failed before the completion event (DNS resolution,
    // socket(), or an immediate/real connect error). err carries either a
    // SOCK_CONNECT_ERR_* marker or the platform error code, which the resume
    // path maps to the typed exception subclass.
    CancelSocketTimer(api, ctx);
    ctx->handle = nullptr;
    if (err == SOCK_CONNECT_ERR_DNS) {
      ctx->connectError = SOCK_CONNECT_ERR_DNS;
    } else {
      ctx->connectError = SOCK_CONNECT_ERR_START;
      ctx->firstErrcode = err;
    }
    SocketWake(api, ctx->langCoro, ctx);
    api->loop->Stop(api);
    // Drop the post's reference LAST: the resumed coroutine may release (and
    // with it destroy) the ctx concurrently on its worker thread.
    SocketContextRelease(ctx);
    return;
  }
  ctx->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));
  ctx->fdHandle = SocketArmFdWatch(api, ctx, fd, LANG_LOOP_WRITE, OnTcpConnectEvent);
  if (ctx->fdHandle == nullptr) {
    CancelSocketTimer(api, ctx);
    // The watch registration was refused: close the posted fd through the
    // claim (handle was just set for it above), record the immediate typed
    // failure and wake the parked coroutine.
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
    ctx->connectError = SOCK_CONNECT_ERR_START;
    SocketWake(api, ctx->langCoro, ctx);
    api->loop->Stop(api);
    SocketContextRelease(ctx);
    return;
  }
  // Don't unblock -- wait for EPOLLOUT (connect completion) via OnTcpConnectEvent
  // Drop the post's reference; the owner side (resume/close/finalize) holds
  // the remaining one.
  SocketContextRelease(ctx);
}
// ========== TCP Send ==========
LangSlot SocketTcpSend(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT ||
      (args[1].type != LANG_SLOT_STRING && args[1].type != LANG_SLOT_BYTES)) {
    RaiseErr(api, "TypeError", "tcpSend requires (conn: obj, payload: str|bytes)");
    return api->MakeVoid(api);
  }
  SocketContext *ctx = UnwrapSocketCtx(api, args[0]);
  if (ctx == nullptr) {
    // Distinguish an already-closed connection (BrokenPipeError per the
    // typed-error mapping) from an object that never was a connection (TypeError).
    LangSlot closed = api->Get(api, LangSlotObject(args[0].value.ptrVal),
                               api->MakeString(api, kClosedKey, strlen(kClosedKey)), LANG_READ_HAND_OUT);
    if (closed.type == LANG_SLOT_BOOL && closed.value.boolVal != 0) {
      RaiseErr(api, "BrokenPipeError", "tcpSend: connection is closed");
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "tcpSend requires a connection object (from tcpConnect)");
    return api->MakeVoid(api);
  }
  if (ctx->handle == nullptr) {
    // Connection already closed: a send on a dead peer maps
    // to BrokenPipeError.
    RaiseErr(api, "BrokenPipeError", "tcpSend: connection is closed");
    return api->MakeVoid(api);
  }
  // Both payload kinds stage length-aware: str args carry their byte length
  // in the slot's strLen tail field (embedded NULs preserved, same as bytes),
  // so binary payloads survive over either type.
  const char *payload = nullptr;
  int len = 0;
  if (args[1].type == LANG_SLOT_BYTES) {
    const auto *buf = static_cast<const LangBytesBuffer *>(args[1].value.ptrVal);
    payload = buf->data;
    len = (int)buf->len;
  } else {
    payload = args[1].value.strVal;
    len = (int)LangSlotStrLen(&args[1]);
  }
  if (len == 0) {
    return api->MakeInt(api, 0);
  }
  int fd = SocketCtxFd(ctx);
  int sent = SocketTcpWrite(fd, payload, len);
  if (sent < 0) {
#ifdef _WIN32
    int err = WSAGetLastError();
    if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
      // Non-blocking send with a full buffer: 0 bytes sent this call; the
      // caller retries (SPEC partial-send semantics).
      return api->MakeInt(api, 0);
    }
    if (err == WSAECONNRESET || err == WSAESHUTDOWN || err == WSAECONNABORTED) {
      RaiseErr(api, "BrokenPipeError", "tcpSend: connection reset by peer");
      return api->MakeVoid(api);
    }
#else
    int err = errno;
    if (err == EAGAIN || err == EWOULDBLOCK || err == EINTR) {
      // Non-blocking send with a full buffer: 0 bytes sent this call; the
      // caller retries (SPEC partial-send semantics).
      return api->MakeInt(api, 0);
    }
    if (err == EPIPE || err == ECONNRESET) {
      RaiseErr(api, "BrokenPipeError", "tcpSend: connection reset by peer");
      return api->MakeVoid(api);
    }
#endif
    RaiseSockErrno(api, "tcpSend: send failed", err);
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, sent);
}
// ========== TCP Recv ==========
LangSlot SocketTcpRecv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Defensive timer cancel: the wake raced the park-side arming (the
    // watcher/timer registration and the wake dispatch run on different
    // threads), so the waker's CancelSocketTimer can have observed a null
    // timerHandle BEFORE this park armed its own timer. Without this cancel
    // the resume frees the ctx with the timer still armed - it fires on the
    // freed (or recycled) ctx later. Idempotent when the waker did cancel.
    CancelSocketTimer(api, ctx);
    // Resume from CoroBlock: timed out, read a result, or woken by a
    // concurrent close. Copy the outcome out first: the wake stored this ctx
    // in the frame, and the park reference released below is what kept the
    // memory alive across a concurrent tcpClose dropping the container
    // reference (which may free the ctx as soon as we release).
    const int soErr = ctx->firstErrcode;
    const int resultStatus = ctx->resultStatus;
    const double secs = ctx->timeoutSec;
    const int op = ctx->op;
    const char *resultStr = ctx->resultStr;
    ctx->firstErrcode = 0;
    ctx->resultStatus = 0;
    ctx->resultStr = nullptr;
    // No recv is parked on this ctx anymore: clear the frame pointer so a
    // later close on the same connection cannot attempt a wake through it.
    ctx->langCoro = nullptr;
    SocketContextRelease(ctx);  // park reference (see the park path below)
    if (soErr != 0 && resultStatus == 0) {
      // Timed out, closed by a concurrent tcpClose, or connection reset (no
      // data produced). A staged result from a racing data event is dropped
      // here - free it.
      if (resultStr != nullptr) {
        free((void *)resultStr);
      }
      if (op == 2) {
#ifdef _WIN32
        bool isTimeout = (soErr == WSAETIMEDOUT);
        bool isReset = (soErr == WSAECONNRESET);
        bool isClosed = (soErr == WSAEBADF);
#else
        bool isTimeout = (soErr == ETIMEDOUT);
        bool isReset = (soErr == ECONNRESET);
        bool isClosed = (soErr == EBADF);
#endif
        if (isTimeout) {
          const char *names[] = {"timeoutSec"};
          LangSlot tVal = api->MakeFloat(api, secs);
          RaiseErrEx(api, "TimeoutError", "tcpRecv timed out", names, &tVal, 1);
          return api->MakeVoid(api);
        }
        if (isClosed) {
          RaiseErr(api, "ConnectionError", "connection was closed while receiving");
          return api->MakeVoid(api);
        }
        if (isReset) {
          RaiseErr(api, "ConnectionResetError", "connection reset by peer");
          return api->MakeVoid(api);
        }
        RaiseErr(api, "ConnectionError", "failed to receive data");
        return api->MakeVoid(api);
      }
    }
    if (resultStr != nullptr) {
      LangSlot result = MkStr(api, resultStr);
      free((void *)resultStr);
      return result;
    }
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "tcpRecv requires (conn: obj[, timeout: num])");
    return api->MakeVoid(api);
  }
  ctx = UnwrapSocketCtx(api, args[0]);
  if (ctx == nullptr) {
    // Either a previously closed connection (tcpClose detached the binding
    // and marked __closed__: idempotent no-op) or an object that never was
    // a connection (plain dict, listener handle, numbers): the closed mark
    // separates the two shapes.
    LangSlot closed = api->Get(api, LangSlotObject(args[0].value.ptrVal),
                               api->MakeString(api, kClosedKey, strlen(kClosedKey)), LANG_READ_HAND_OUT);
    if (closed.type == LANG_SLOT_BOOL && closed.value.boolVal != 0) {
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "tcpRecv requires a connection object (from tcpConnect or tcpAccept)");
    return api->MakeVoid(api);
  }
  if (ctx->handle == nullptr) {
    return api->MakeString(api, "", 0);
  }
  if (ctx->kind != 0 && ctx->kind != 3) {
    // A listener, UDP handle or non-connection carries a context too; recv
    // needs a connected socket. The syscall-level failure of a recv on a
    // listening fd (ENOTCONN) must not surface instead of the contract error.
    RaiseErr(api, "TypeError", "tcpRecv requires a connection object (from tcpConnect or tcpAccept)");
    return api->MakeVoid(api);
  }
  double timeoutSec = 0.0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "tcpRecv timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[1].type == LANG_SLOT_FLOAT ? args[1].value.floatVal : static_cast<double>(args[1].value.intVal);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  // A stale data event from a previous wait on this ctx may have staged a
  // result after that wait's resume already ran (the resume's
  // racing-data-event drop only frees what it copied). Free it here instead
  // of orphaning the buffer by re-nulling the field.
  if (ctx->resultStr != nullptr) {
    free((void *)static_cast<const char *>(ctx->resultStr));
  }
  ctx->resultStr = nullptr;
  ctx->resultInt = 0;
  ctx->resultStatus = 0;
  ctx->firstErrcode = 0;
  ctx->cancelled = 0;
  ctx->timeoutSec = timeoutSec;
  ctx->op = 2;
  ctx->timerHandle = nullptr;
  // Park reference: the wake stores this ctx in the parked frame (Wake
  // -> resumeContext) and the resumed call re-reads it after an arbitrary
  // scheduling delay - a concurrent tcpClose dropping the container
  // reference in that window must not free the ctx under the pending resume
  // or under a callback still staging fields (the dispatch-wait escape can
  // release the closer before the callback returns). Released by the resume
  // branch above. Acquired BEFORE the wake sources are armed.
  SocketContextRetain(ctx);
  // Re-watch the fd for read events. A previous recv timeout unwatches the
  // fd to prevent spurious OnTcpReadEvent; re-arm it for this recv. The arm
  // makes this wait the event consumer: it stages exactly one outcome, then
  // later events on the fd are inert until the next recv re-arms.
  ctx->recvArmed = 1;
  if (ctx->handle != nullptr) {
    int fd = SocketCtxFd(ctx);
    ctx->fdHandle = SocketRewatchFd(api, ctx, fd, LANG_LOOP_READ, OnTcpReadEvent);
    // A concurrent close claim may have landed while the rewatch was in
    // flight (the arm-then-close race leaves a watch registered on an fd
    // the closer then closes - a stale watcher-table entry). Revert it.
    SocketRevertArmIfClosed(api, ctx);
  }
  if (timeoutSec > 0.0) {
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  // NOTE: Park (with abandon) parks this recv: the
  // registration pins the frame for its whole park (fire-and-forget coros
  // parked in a recv are GC-safe) and lets tcpClose's context-keyed wake
  // find it. Ownership is two references - the conn object's wrap finalize
  // drops the container one, the park cleanup/resume branch drops this park
  // one - so each side releases exactly once.
  // CoroBlock's rejection paths (sync fallback / nested-native throw)
  // release the park reference here because no resume will ever come.
  int resumed = LANG_RESUMED;
  // A nested-native park refusal (LANG_EXCEPTION_PENDING) raises the pending
  // RuntimeError at the call boundary: release the park reference and return
  // without further VM calls, exactly what the old throw-through path did.
  if (SocketPark(api, ctx, SocketRecvParkCleanup, SocketRecvParkCleanup, &resumed) != LANG_OK ||
      resumed != LANG_PARKED) {
    SocketContextRelease(ctx);
    return api->MakeVoid(api);
  }
  if (ctx->cancelled) {
    // A concurrent tcpClose staged its marker but its context scan could
    // not find this frame yet (the park registration races the scan). The
    // scan's registry lock orders the marker write before this check, so
    // observing it here is authoritative: self-wake instead of parking on
    // the torn-down fd with no wake source left.
    SocketWake(api, api->coro->Frame(api), ctx);
  }
  return api->MakeVoid(api);
}
// ========== TCP RecvBytes ==========
// Byte-faithful recv: mirrors tcpRecv's park/resume/close semantics but
// stages the raw byte count and hands the payload to the VM as a bytes
// object; binary payloads with NUL bytes (e.g. wire framing) survive.
// One call reads up to maxBytes of whatever is currently available (POSIX
// recv semantics); callers loop for larger transfers.
LangSlot SocketTcpRecvBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Resume from CoroBlock: timed out, read a result, or woken by a
    // concurrent close (same outcome-copy discipline as tcpRecv).
    CancelSocketTimer(api, ctx);
    const int soErr = ctx->firstErrcode;
    const int resultStatus = ctx->resultStatus;
    const double secs = ctx->timeoutSec;
    const char *resultStr = ctx->resultStr;
    const int resultLen = ctx->resultInt;
    ctx->firstErrcode = 0;
    ctx->resultStatus = 0;
    ctx->resultStr = nullptr;
    ctx->langCoro = nullptr;
    SocketContextRelease(ctx);  // park reference
    if (soErr != 0 && resultStatus == 0) {
      if (resultStr != nullptr) {
        free((void *)resultStr);
      }
#ifdef _WIN32
      if (soErr == WSAETIMEDOUT) {
#else
      if (soErr == ETIMEDOUT) {
#endif
        const char *names[] = {"timeoutSec"};
        LangSlot tVal = api->MakeFloat(api, secs);
        RaiseErrEx(api, "TimeoutError", "tcpRecvBytes timed out", names, &tVal, 1);
        return api->MakeVoid(api);
      }
      if (soErr == kSockErrClosed) {
        RaiseErr(api, "ConnectionError", "connection was closed while receiving");
        return api->MakeVoid(api);
      }
#ifdef _WIN32
      if (soErr == WSAECONNRESET) {
#else
      if (soErr == ECONNRESET) {
#endif
        RaiseErr(api, "ConnectionResetError", "connection reset by peer");
        return api->MakeVoid(api);
      }
      RaiseErr(api, "ConnectionError", "failed to receive data");
      return api->MakeVoid(api);
    }
    if (resultStr != nullptr) {
      LangSlot result = api->MakeBytes(api, resultStr, (size_t)(resultLen > 0 ? resultLen : 0));
      free((void *)resultStr);
      return result;
    }
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "tcpRecvBytes requires (conn: obj[, maxBytes: int][, timeout: num])");
    return api->MakeVoid(api);
  }
  ctx = UnwrapSocketCtx(api, args[0]);
  if (ctx == nullptr) {
    // Closed connection (idempotent no-op) or never-a-connection object
    // (TypeError), same shape distinction as tcpRecv.
    LangSlot closed = api->Get(api, LangSlotObject(args[0].value.ptrVal),
                               api->MakeString(api, kClosedKey, strlen(kClosedKey)), LANG_READ_HAND_OUT);
    if (closed.type == LANG_SLOT_BOOL && closed.value.boolVal != 0) {
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "tcpRecvBytes requires a connection object (from tcpConnect or tcpAccept)");
    return api->MakeVoid(api);
  }
  if (ctx->handle == nullptr) {
    return api->MakeBytes(api, "", 0);
  }
  if (ctx->kind != 0 && ctx->kind != 3) {
    // Listener, UDP handle or non-connection: recv needs a connected socket
    // (see tcpRecv).
    RaiseErr(api, "TypeError", "tcpRecvBytes requires a connection object (from tcpConnect or tcpAccept)");
    return api->MakeVoid(api);
  }
  int maxBytes = 4096;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "tcpRecvBytes maxBytes must be an int");
      return api->MakeVoid(api);
    }
    if (args[1].value.intVal < 1 || args[1].value.intVal > kRecvBytesMaxCap) {
      char msg[96];
      snprintf(msg, sizeof(msg), "tcpRecvBytes maxBytes must be within [1, %d]", kRecvBytesMaxCap);
      RaiseErr(api, "TypeError", msg);
      return api->MakeVoid(api);
    }
    maxBytes = (int)args[1].value.intVal;
  }
  double timeoutSec = 0.0;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_INT && args[2].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "tcpRecvBytes timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[2].type == LANG_SLOT_FLOAT ? args[2].value.floatVal : static_cast<double>(args[2].value.intVal);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  if (ctx->resultStr != nullptr) {
    free((void *)static_cast<const char *>(ctx->resultStr));
  }
  ctx->resultStr = nullptr;
  ctx->resultInt = 0;
  ctx->resultStatus = 0;
  ctx->firstErrcode = 0;
  ctx->cancelled = 0;
  ctx->timeoutSec = timeoutSec;
  ctx->recvMax = maxBytes;
  ctx->op = 5;
  ctx->timerHandle = nullptr;
  // Park reference: same two-reference contract as tcpRecv.
  SocketContextRetain(ctx);
  // Arm the wait before the watch goes up (see tcpRecv): one outcome per
  // park, later events inert until the next recv re-arms.
  ctx->recvArmed = 1;
  if (ctx->handle != nullptr) {
    int fd = SocketCtxFd(ctx);
    ctx->fdHandle = SocketRewatchFd(api, ctx, fd, LANG_LOOP_READ, OnTcpReadEvent);
    // Same close-claim revert as the tcpRecv arm above.
    SocketRevertArmIfClosed(api, ctx);
  }
  if (timeoutSec > 0.0) {
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  // Same park contract as tcpRecv (see there).
  int resumed = LANG_RESUMED;
  // A nested-native park refusal (LANG_EXCEPTION_PENDING) raises the pending
  // RuntimeError at the call boundary: release the park reference and return
  // without further VM calls, exactly what the old throw-through path did.
  if (SocketPark(api, ctx, SocketRecvParkCleanup, SocketRecvParkCleanup, &resumed) != LANG_OK ||
      resumed != LANG_PARKED) {
    SocketContextRelease(ctx);
    return api->MakeVoid(api);
  }
  if (ctx->cancelled) {
    SocketWake(api, api->coro->Frame(api), ctx);
  }
  return api->MakeVoid(api);
}
// ========== TCP Close ==========
LangSlot SocketTcpClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "tcpClose requires (conn: obj)");
    return api->MakeVoid(api);
  }
  SocketContext *ctx = UnwrapSocketCtx(api, args[0]);
  if (ctx == nullptr) {
    // No live context: either an already-closed connection (tcpClose
    // detached the binding and sets __closed__ -- idempotent no-op) or an
    // object that never was a connection (TypeError).
    LangSlot closed = api->Get(api, LangSlotObject(args[0].value.ptrVal),
                               api->MakeString(api, kClosedKey, strlen(kClosedKey)), LANG_READ_HAND_OUT);
    if (closed.type == LANG_SLOT_BOOL && closed.value.boolVal != 0) {
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "tcpClose requires a connection object (from tcpConnect)");
    return api->MakeVoid(api);
  }
  if (ctx != nullptr) {
    // Cancel a pending recv timeout timer before freeing (same contract as
    // udpClose): an abandoned timer fires on its own after the free - the
    // event loop's dispatch guard only protects cancels that actually
    // happen. DelTimer from this worker thread waits out a callback that is
    // mid-invoke on the loop thread.
    CancelSocketTimer(api, ctx);
    ctx->recvArmed = 0;
    if (ctx->handle != nullptr) {
      SocketCtxCloseFd(api, ctx);
      ctx->fdHandle = nullptr;
    }
    // A recv (tcpRecv, op==2), an accept (op==3), or a byte recv
    // (tcpRecvBytes, op==5) parked on this ctx just lost both wake sources
    // (watcher + timer): stage the closed marker, then wake it context-keyed
    // or it parks forever. The registry scan is frame-pointer-free (a cached
    // frame pointer has no lifetime guarantee once the recv resumed and its
    // coroutine completed - a concurrent sweep frees the frame); a park the
    // scan misses (registration race) observes the marker via its own
    // post-park check. The park reference outlives the release below for the
    // in-flight resume.
    if (ctx->op == 2 || ctx->op == 3 || ctx->op == 5) {
      ctx->cancelled = 1;
      ctx->recvArmed = 0;
      ctx->firstErrcode = kSockErrClosed;
      SocketWakeByContext(api, ctx);
    }
    SocketContextRelease(ctx);
  }
  // Detach the binding (no finalize: the context is already freed) and mark
  // the container closed.
  void *detachedCtx = nullptr;
  api->object->RemoveWrap(api, args[0], SocketCtxTag(), &detachedCtx);
  api->Set(api, LangSlotObject(args[0].value.ptrVal), api->MakeString(api, kClosedKey, strlen(kClosedKey)),
           api->MakeBool(api, 1), LANG_SET_PUT);
  return api->MakeVoid(api);
}
// ========== TCP Server (Listen) ==========
// Echo handler for listener-accepted connections (tcpListen runs a minimal
// accept-and-echo service; richer servers use the http module). ctxVoid is
// the per-connection echo session: registering the LISTENER's SocketContext
// here instead made the handler dereference freed memory whenever the
// listener was closed while accepted connections were still armed
// (TearDownListenerCtx frees the listener ctx but client fd watchers stay
// registered until their fd closes). Without the unwatch-before-close
// discipline below, closed client fds would also leave stale watcher entries
// behind; the kernel reuses the fd number for a later connection and the
// stale entry's callback/ctx pair dispatches against the new owner
// (freed-ctx callbacks under M:N close races).
//
// Each session buffers the unsent tail of every read: a short write or an
// EAGAIN (send buffer full) is transient, not fatal - the watcher flips to
// WRITE readiness and the tail flushes before the connection returns to
// READ. Dropping the tail or closing on EAGAIN lost bytes under load
// (SPEC promises a byte-faithful echo). While a tail is pending the watcher
// stays armed for READ as well: pausing reads during backpressure would
// stall the whole connection once the kernel buffers fill (the peer's sends
// would never complete, so nothing drains). Reading is capped while a tail
// is pending so a client that never reads cannot grow the buffer unboundedly.
// Sessions live only on the event loop thread (accept, read, write, and
// their closes all dispatch there), so no locking is needed.
struct EchoSession {
  int fd;
  void *fdHandle{nullptr};  // active loop watch on fd, closed before the fd itself
  std::string pending;
  bool closeAfterFlush{false};
};
static const size_t kEchoReadCapWhilePending = 256 * 1024;
static void OnEchoEvent(LangModuleApi *api, void *ctxVoid, int fd, uint32_t events);
static void EchoSessionClose(LangModuleApi *api, EchoSession *s) {
  api->loop->Close(api, s->fdHandle);
  s->fdHandle = nullptr;
  SOCK_CLOSE(s->fd);
  delete s;
}
// Re-arm the watcher for the session's current state: READ when idle, READ +
// WRITE while a tail is pending (keep draining the peer during backpressure),
// WRITE only after the peer hung up (flush the tail, then close).
static void EchoSessionRearm(LangModuleApi *api, EchoSession *s) {
  api->loop->Close(api, s->fdHandle);
  s->fdHandle = nullptr;
  if (s->closeAfterFlush) {
    if (s->pending.empty()) {
      EchoSessionClose(api, s);
      return;
    }
    s->fdHandle = SocketArmFdWatch(api, s, s->fd, LANG_LOOP_WRITE, OnEchoEvent);
    return;
  }
  uint32_t mask = s->pending.empty() ? LANG_LOOP_READ : (uint32_t)(LANG_LOOP_READ | LANG_LOOP_WRITE);
  s->fdHandle = SocketArmFdWatch(api, s, s->fd, mask, OnEchoEvent);
}
static void OnEchoEvent(LangModuleApi *api, void *ctxVoid, int fd, uint32_t events) {
  auto *s = static_cast<EchoSession *>(ctxVoid);
  if (s == nullptr || s->fd != fd) {
    return;
  }
  if ((events & (uint32_t)LANG_LOOP_READ) != 0 && !s->closeAfterFlush) {
    char buf[4096];
    bool fatal = false;
    while (true) {
      int n = (int)SOCK_READ(fd, buf, sizeof(buf));
      if (n > 0) {
        s->pending.append(buf, (size_t)n);
        if (s->pending.size() >= kEchoReadCapWhilePending) {
          break;  // backpressure cap: flush first, the watcher re-fires
        }
        continue;
      }
      if (n == 0) {
        s->closeAfterFlush = true;  // peer hung up: flush the tail, then close
        break;
      }
#ifdef _WIN32
      int err = WSAGetLastError();
      if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS || err == WSAEINTR) {
        break;
      }
#else
      int err = errno;
      if (err == EAGAIN || err == EWOULDBLOCK || err == EINTR) {
        break;
      }
#endif
      fatal = true;
      break;
    }
    if (fatal) {
      EchoSessionClose(api, s);
      return;
    }
  }
  if ((events & (uint32_t)LANG_LOOP_WRITE) != 0) {
    while (!s->pending.empty()) {
      int w = (int)SOCK_WRITE(s->fd, s->pending.data(), s->pending.size());
      if (w > 0) {
        s->pending.erase(0, (size_t)w);
        continue;
      }
      if (w < 0) {
#ifdef _WIN32
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS && err != WSAEINTR) {
          EchoSessionClose(api, s);
          return;
        }
#else
        int err = errno;
        if (err != EAGAIN && err != EWOULDBLOCK && err != EINTR) {
          EchoSessionClose(api, s);
          return;
        }
#endif
      }
      break;  // send buffer full: the rearm below keeps the watcher armed
    }
  }
  EchoSessionRearm(api, s);
}
static void OnTcpAcceptEvent(LangModuleApi *api, void *ctxVoid, int listenFd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) {
    return;
  }
  int clientFd = SocketTcpAccept(listenFd);
  if (clientFd < 0) {
    return;
  }
  SocketTcpSetNoDelay(clientFd);
  if (ctx->manualAccept) {
    // Manual mode: hand the connection to a parked tcpAccept, or queue it
    // for the next one. A cancelled accept (timeout already fired, resume
    // not run yet) no longer owns a parked waiter, so the connection must
    // be queued, never delivered through the dead park. The armed gate
    // scopes that to one delivery per park: a second connection event in
    // the same kqueue batch (the resume has not cleared langCoro yet) must
    // queue too, not re-unblock the coro that is already mid-resume.
    if (ctx->recvArmed != 0 && !ctx->cancelled && ctx->op == 4 && ctx->langCoro != nullptr) {
      void *langCoro = ctx->langCoro;
      ctx->resultInt = clientFd;
      ctx->resultStatus = 1;
      ctx->recvArmed = 0;
      CancelSocketTimer(api, ctx);
      SocketWake(api, langCoro, ctx);
      api->loop->Stop(api);
      return;
    }
    if (ctx->pendingCount < kManualPendingCap) {
      ctx->pendingFds[ctx->pendingCount] = clientFd;
      ctx->pendingCount++;
    } else {
      // Queue overflow: reject the connection. The listener keeps working;
      // the kernel backlog serves the excess until the queue drains.
      SOCK_CLOSE(clientFd);
    }
    return;
  }
  // Echo mode (manualAccept == 0): the client watcher carries a per-connection
  // echo session (fd + pending tail), NOT the listener context: the listener
  // ctx dies with udpClose while accepted connections keep echoing, so any
  // listener-owned pointer here would dangle.
  auto *session = new EchoSession();
  session->fd = clientFd;
  session->fdHandle = SocketArmFdWatch(api, session, clientFd, LANG_LOOP_READ, OnEchoEvent);
  if (session->fdHandle == nullptr) {
    SOCK_CLOSE(clientFd);
    delete session;
  }
}
LangSlot SocketTcpListen(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "tcpListen requires (host: str, port: int[, manual: bool])");
    return api->MakeVoid(api);
  }
  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  if (!SocketBindPortValid(port)) {
    RaiseErr(api, "TypeError", "tcpListen port must be within [0, 65535]");
    return api->MakeVoid(api);
  }
  int manual = 0;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (args[2].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "tcpListen manual must be a bool");
      return api->MakeVoid(api);
    }
    manual = args[2].value.boolVal != 0 ? 1 : 0;
  }
  int fd = SocketTcpListen(host, port);
  if (fd == -2) {
    RaiseErr(api, "DnsError", "tcpListen: host resolution failed");
    return api->MakeVoid(api);
  }
  if (fd < 0) {
#ifdef _WIN32
    RaiseSockErrno(api, "tcpListen: bind/listen failed", WSAGetLastError());
#else
    RaiseSockErrno(api, "tcpListen: bind/listen failed", errno);
#endif
    return api->MakeVoid(api);
  }
  // Wrap the listener fd in a SocketContext so udpClose(handle) can close
  // + free it uniformly, and so the returned container carries the ctx as
  // its wrapped native data (udpClose unwraps the binding as a
  // SocketContext*).
  SocketContext *ctx = SocketContextNew();
  ctx->langCoro = nullptr;
  ctx->langApi = api;
  ctx->resultStr = nullptr;
  ctx->peerHost = nullptr;
  ctx->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));
  ctx->manualAccept = manual;
  ctx->kind = 1;
  ctx->fdHandle = SocketArmFdWatch(api, ctx, fd, LANG_LOOP_READ, OnTcpAcceptEvent);
  if (ctx->fdHandle == nullptr) {
    SOCK_CLOSE(fd);
    SocketContextRelease(ctx);
    RaiseErr(api, "OSError", "tcpListen: failed to watch listener socket");
    return api->MakeVoid(api);
  }
  // Return a GC-tracked container object (not a bare ptr). The container
  // carries NO __finalize: the fire-and-forget pattern drops
  // the handle while the listener keeps accepting, so closing must never be
  // tied to collection. Instead the container is rooted in the module
  // namespace's listener registry (RegisterListenerContainer) and torn down
  // either by an explicit udpClose or by the namespace __finalize sweep at VM
  // shutdown - a listener held to exit no longer leaks its ctx and fd.
  LangSlot handleObj = api->NewContainer(api, LANG_CONTAINER_DICT);
  BindSocketCtx(api, handleObj, ctx, nullptr);
  RegisterListenerContainer(api, handleObj);
  return handleObj;
}
// ========== TCP Accept (manual listener) ==========
// Build the connection container for an accepted fd (the same shape
// tcpConnect returns: a wrapped SocketContext with a finalize binding).
static LangSlot MakeConnObject(LangModuleApi *api, int fd) {
  SocketContext *conn = SocketContextNew();
  conn->langCoro = nullptr;
  conn->langApi = api;
  conn->resultStr = nullptr;
  conn->peerHost = nullptr;
  conn->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));
  conn->kind = 0;
  LangSlot connObj = api->NewContainer(api, LANG_CONTAINER_DICT);
  BindSocketCtx(api, connObj, conn, SocketTcpCtxFinalize);
  return connObj;
}
LangSlot SocketTcpAccept(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Resume from CoroBlock: a connection arrived, the listener closed, or
    // the accept timed out. Same outcome-copy discipline as the tcpRecv
    // resume branch (the park reference released below is what kept the
    // memory alive across a concurrent close dropping the container ref).
    CancelSocketTimer(api, ctx);
    const int soErr = ctx->firstErrcode;
    const int resultStatus = ctx->resultStatus;
    const double secs = ctx->timeoutSec;
    const int fd = ctx->resultInt;
    ctx->firstErrcode = 0;
    ctx->resultStatus = 0;
    ctx->resultInt = 0;
    ctx->langCoro = nullptr;
    ctx->recvArmed = 0;
    SocketContextRelease(ctx);  // park reference
    if (soErr != 0 && resultStatus == 0) {
#ifdef _WIN32
      if (soErr == WSAETIMEDOUT) {
#else
      if (soErr == ETIMEDOUT) {
#endif
        const char *names[] = {"timeoutSec"};
        LangSlot tVal = api->MakeFloat(api, secs);
        RaiseErrEx(api, "TimeoutError", "tcpAccept timed out", names, &tVal, 1);
        return api->MakeVoid(api);
      }
      if (soErr == kSockErrClosed) {
        RaiseErr(api, "ConnectionError", "listener was closed while accepting");
        return api->MakeVoid(api);
      }
      RaiseErr(api, "ConnectionError", "failed to accept connection");
      return api->MakeVoid(api);
    }
    if (resultStatus == 1 && fd >= 0) {
      return MakeConnObject(api, fd);
    }
    // Resume without a result or a recorded error: a spurious wakeup that
    // should not happen. Report a typed failure instead of silently
    // returning void (forbids silent-failure returns).
    RaiseErr(api, "OSError", "tcpAccept: accept did not complete");
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "tcpAccept requires (listener: obj[, timeout: num])");
    return api->MakeVoid(api);
  }
  int closed = 0;
  ctx = LiveUdpHandleCtx(api, args[0], &closed);
  if (ctx == nullptr) {
    if (closed) {
      RaiseErr(api, "ConnectionError", "tcpAccept: listener is closed");
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "tcpAccept requires a listener object (from tcpListen)");
    return api->MakeVoid(api);
  }
  if (!ctx->manualAccept) {
    RaiseErr(api, "TypeError", "tcpAccept requires a manual-mode listener (tcpListen manual=true)");
    return api->MakeVoid(api);
  }
  // Drain the pending queue first: connections that arrived while no
  // tcpAccept was parked are handed out before parking on new ones.
  if (ctx->pendingCount > 0) {
    int fd = ctx->pendingFds[0];
    for (int i = 1; i < ctx->pendingCount; ++i) {
      ctx->pendingFds[i - 1] = ctx->pendingFds[i];
    }
    ctx->pendingCount--;
    return MakeConnObject(api, fd);
  }
  double timeoutSec = 0.0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "tcpAccept timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[1].type == LANG_SLOT_FLOAT ? args[1].value.floatVal : static_cast<double>(args[1].value.intVal);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->resultInt = 0;
  ctx->resultStatus = 0;
  ctx->firstErrcode = 0;
  ctx->cancelled = 0;
  ctx->timeoutSec = timeoutSec;
  ctx->op = 4;
  ctx->timerHandle = nullptr;
  // Park reference: same two-reference contract as tcpRecv (released by the
  // resume branch or the park cleanup; the listener container owns the other).
  SocketContextRetain(ctx);
  // Arm the accept wait (same one-outcome-per-park contract as the recv
  // gate): a batch of queued connection events must deliver exactly once -
  // later events in the same kqueue batch fall through to the pending queue
  // instead of re-unblocking the parked coro mid-resume.
  ctx->recvArmed = 1;
  // Re-arm the accept watcher for this park (same replace semantics tcpRecv
  // relies on; the timeout path leaves the watcher armed, so this only
  // refreshes the callback binding).
  int listenFd = SocketCtxFd(ctx);
  ctx->fdHandle = SocketRewatchFd(api, ctx, listenFd, LANG_LOOP_READ, OnTcpAcceptEvent);
  // Same close-claim revert as the recv arms: a concurrent listener teardown
  // claim landing during the rewatch must not leave a watch on the closed
  // listener fd as a stale watcher-table entry.
  SocketRevertArmIfClosed(api, ctx);
  if (timeoutSec > 0.0) {
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  // Same park contract as tcpRecv (see there): the park with abandon pins
  // the frame and lets udpClose's context-keyed wake find it; rejection
  // paths release the park reference here because no resume will ever come.
  int resumed = LANG_RESUMED;
  // A nested-native park refusal (LANG_EXCEPTION_PENDING) raises the pending
  // RuntimeError at the call boundary: release the park reference and return
  // without further VM calls, exactly what the old throw-through path did.
  if (SocketPark(api, ctx, SocketRecvParkCleanup, SocketRecvParkCleanup, &resumed) != LANG_OK ||
      resumed != LANG_PARKED) {
    SocketContextRelease(ctx);
    return api->MakeVoid(api);
  }
  if (ctx->cancelled) {
    // A concurrent udpClose staged its marker but its context scan could
    // not find this frame yet (the park registration races the scan). The
    // scan's registry lock orders the marker write before this check, so
    // observing it here is authoritative: self-wake instead of parking on
    // the torn-down listener with no wake source left.
    SocketWake(api, api->coro->Frame(api), ctx);
  }
  return api->MakeVoid(api);
}
// ========== UDP ==========
// Read-ready dispatch for a parked udpRecvFrom. Same ctx discipline as
// OnTcpReadEvent: langCoro cached and field writes staged before the
// CancelSocketTimer/watch-close calls (the dispatch-wait escape may release a
// concurrent closer mid-callback; the park reference plus the cache cover
// the remainder).
static void OnUdpReadEvent(LangModuleApi *api, void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) {
    return;
  }
  void *langCoro = ctx->langCoro;
  // Ignore stale events queued before a timeout unwatched this fd (the ctx
  // already resumed; the next udpRecvFrom re-arms the watch).
  if (ctx->cancelled) {
    return;
  }
  // Terminal-delivery gate: same contract as OnTcpReadEvent - a datagram or
  // error staged by one event ends the wait; later events are inert until
  // the next udpRecvFrom re-arms. Two queued datagrams for one parked
  // recvfrom would otherwise free/restage the result under the resuming
  // coroutine.
  if (ctx->recvArmed == 0) {
    return;
  }
  // Ownership guard (same contract as OnTcpReadEvent): a stale watch entry
  // that outlived its ctx's fd must never recvfrom - or on error unwatch -
  // a stranger's socket after the kernel recycled the fd value.
  if (ctx->handle != reinterpret_cast<void *>(static_cast<intptr_t>(fd))) {
    return;
  }
  struct sockaddr_in peerAddr;
  socklen_t addrlen = sizeof(peerAddr);
  char buf[65535];
  int n = (int)SOCK_RECVFROM(fd, buf, sizeof(buf), 0, (struct sockaddr *)&peerAddr, &addrlen);
  if (n < 0) {
#ifdef _WIN32
    int err = WSAGetLastError();
    if (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS) {
      return;  // Keep watching
    }
#else
    int err = errno;
    if (err == EAGAIN || err == EWOULDBLOCK || err == EINTR) {
      return;  // Keep watching
    }
#endif
    // Real recv error: surface it on resume instead of hanging forever.
    ctx->firstErrcode = err;
    ctx->recvArmed = 0;
    CancelSocketTimer(api, ctx);
    api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
    return;
  }
  char *dataCopy = (char *)malloc((size_t)n + 1);
  if (dataCopy == nullptr) {
    // Out of memory: surface as an error on resume instead of a silent void.
    ctx->firstErrcode = ENOMEM;
    ctx->recvArmed = 0;
    CancelSocketTimer(api, ctx);
    api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
    SocketWake(api, langCoro, ctx);
    api->loop->Stop(api);
    return;
  }
  memcpy(dataCopy, buf, (size_t)n);
  dataCopy[n] = '\0';
  if (ctx->resultStr != nullptr) {
    free((void *)static_cast<const char *>(ctx->resultStr));
  }
  if (ctx->peerHost != nullptr) {
    free((void *)ctx->peerHost);
  }
  ctx->resultStr = dataCopy;
  ctx->resultInt = n;
  ctx->resultPort = ntohs(peerAddr.sin_port);
  char peerHost[64];
  inet_ntop(AF_INET, &peerAddr.sin_addr, peerHost, sizeof(peerHost));
  ctx->peerHost = strdup(peerHost);
  ctx->recvArmed = 0;
  CancelSocketTimer(api, ctx);
  api->loop->Close(api, ctx->fdHandle.exchange(nullptr));
  SocketWake(api, langCoro, ctx);
  api->loop->Stop(api);
}
LangSlot SocketUdpBind(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "udpBind requires (host: str, port: int)");
    return api->MakeVoid(api);
  }
  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  if (!SocketBindPortValid(port)) {
    RaiseErr(api, "TypeError", "udpBind port must be within [0, 65535]");
    return api->MakeVoid(api);
  }
  SocketContext *ctx = SocketContextNew();
  ctx->langCoro = nullptr;
  ctx->langApi = api;
  ctx->resultStr = nullptr;
  ctx->peerHost = nullptr;
  ctx->kind = 2;
  int fd = SocketUdpBind(host, port);
  if (fd == -2) {
    SocketContextRelease(ctx);
    RaiseErr(api, "DnsError", "udpBind: host resolution failed");
    return api->MakeVoid(api);
  }
  if (fd < 0) {
    SocketContextRelease(ctx);
#ifdef _WIN32
    RaiseSockErrno(api, "udpBind: bind failed", WSAGetLastError());
#else
    RaiseSockErrno(api, "udpBind: bind failed", errno);
#endif
    return api->MakeVoid(api);
  }
  ctx->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));
  // No persistent watch here: udpRecvFrom watches the fd for the duration of
  // each call (same on-demand pattern as tcpRecv), so datagrams that arrive
  // between calls stay buffered in the socket.
  // Return a GC-tracked container object (not a bare ptr): the wrapped
  // context's finalize (SocketUdpCtxFinalize) unwatch/closes the fd and
  // frees the ctx when the handle is still alive at VM shutdown or is
  // collected after its last reference is dropped, so a handle held to exit
  // without udpClose no longer leaks. udpSendTo/udpRecvFrom/udpClose unwrap
  // the same binding.
  LangSlot handleObj = api->NewContainer(api, LANG_CONTAINER_DICT);
  BindSocketCtx(api, handleObj, ctx, SocketUdpCtxFinalize);
  return handleObj;
}
LangSlot SocketUdpSendto(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 4 || args[0].type != LANG_SLOT_OBJECT || args[1].type != LANG_SLOT_STRING ||
      args[2].type != LANG_SLOT_STRING || args[3].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "udpSendTo requires (handle: obj, payload: str, host: str, port: int)");
    return api->MakeVoid(api);
  }
  int closed = 0;
  SocketContext *ctx = LiveUdpHandleCtx(api, args[0], &closed);
  if (ctx == nullptr) {
    if (closed) {
      RaiseErr(api, "OSError", "udpSendTo: handle is closed");
    } else {
      RaiseErr(api, "TypeError", "udpSendTo requires a handle object (from udpBind)");
    }
    return api->MakeVoid(api);
  }
  if (ctx->kind != 2) {
    // A connection or listener object carries a context of the wrong
    // family: datagram sends need the udpBind handle.
    RaiseErr(api, "TypeError", "udpSendTo requires a handle object (from udpBind)");
    return api->MakeVoid(api);
  }
  const char *payload = args[1].value.strVal;
  int len = (int)strlen(payload);
  const char *host = args[2].value.strVal;
  int port = (int)args[3].value.intVal;
  if (!SocketPortValid(port)) {
    RaiseErr(api, "TypeError", "udpSendTo port must be within [1, 65535]");
    return api->MakeVoid(api);
  }
  int fd = SocketCtxFd(ctx);
  // A hostname target resolves inline (getaddrinfo can block for seconds on
  // a slow resolver) - hold a native wait point across resolve+send; the
  // send itself is non-blocking on the udp handle. The error classification
  // below stays outside the region.
  api->vm->BeginNativeWait(api);
  int sent = SocketUdpSendto(fd, payload, len, host, port);
  api->vm->EndNativeWait(api);
  if (sent == -2) {
    // Name resolution failure, distinguished from a send() error by the raw
    // layer (DnsError).
    RaiseErr(api, "DnsError", "udpSendTo: host resolution failed");
    return api->MakeVoid(api);
  }
  if (sent < 0) {
#ifdef _WIN32
    RaiseSockErrno(api, "udpSendTo: send failed", WSAGetLastError());
#else
    RaiseSockErrno(api, "udpSendTo: send failed", errno);
#endif
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, sent);
}
LangSlot SocketUdpRecvfrom(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    // Defensive timer cancel (same pre-arm race as the tcpRecv resume path).
    CancelSocketTimer(api, ctx);
    // Resume: datagram received, error, timeout, or woken by a concurrent
    // close. Copy the outcome out and release the park reference first (a
    // concurrent udpClose may free the ctx as soon as we release - see the
    // park path below).
    const int soErr = ctx->firstErrcode;
    const double secs = ctx->timeoutSec;
    const char *resultStr = ctx->resultStr;
    const char *peerHost = ctx->peerHost;
    const int resultPort = ctx->resultPort;
    ctx->firstErrcode = 0;
    ctx->resultStr = nullptr;
    ctx->peerHost = nullptr;
    // No recvfrom is parked on this ctx anymore: a later close on the same
    // handle must not attempt a wake through the stale frame pointer.
    ctx->langCoro = nullptr;
    SocketContextRelease(ctx);  // park reference (see the park path below)
    if (resultStr == nullptr && soErr != 0) {
      if (soErr == kSockErrClosed) {
        RaiseErr(api, "ConnectionError", "handle was closed while receiving");
        return api->MakeVoid(api);
      }
#ifdef _WIN32
      if (soErr == WSAETIMEDOUT) {
#else
      if (soErr == ETIMEDOUT) {
#endif
        const char *names[] = {"timeoutSec"};
        LangSlot tVal = api->MakeFloat(api, secs);
        RaiseErrEx(api, "TimeoutError", "udpRecvFrom timed out", names, &tVal, 1);
        return api->MakeVoid(api);
      }
      RaiseSockErrno(api, "udpRecvFrom: receive failed", soErr);
      return api->MakeVoid(api);
    }
    if (resultStr != nullptr) {
      // dict {data, host, port}.
      LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
      api->Set(api, dict, MkStr(api, "data"), MkStr(api, resultStr), LANG_SET_PUT);
      api->Set(api, dict, MkStr(api, "host"), MkStr(api, peerHost != nullptr ? peerHost : ""), LANG_SET_PUT);
      api->Set(api, dict, MkStr(api, "port"), api->MakeInt(api, resultPort), LANG_SET_PUT);
      free((void *)resultStr);
      if (peerHost != nullptr) {
        free((void *)peerHost);
      }
      return dict;
    }
    // No result and no error: a spurious resume that should not happen  --
    // report a typed failure instead of silently returning void.
    RaiseErr(api, "OSError", "udpRecvFrom: no datagram received");
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "udpRecvFrom requires (handle: obj[, timeout: num])");
    return api->MakeVoid(api);
  }
  int closed = 0;
  ctx = LiveUdpHandleCtx(api, args[0], &closed);
  if (ctx == nullptr) {
    RaiseErr(api, "TypeError", "udpRecvFrom requires a valid UDP handle");
    return api->MakeVoid(api);
  }
  if (ctx->kind != 2) {
    // A connection or listener object: datagram receives need the udpBind
    // handle (same family check as udpSendTo).
    RaiseErr(api, "TypeError", "udpRecvFrom requires a valid UDP handle");
    return api->MakeVoid(api);
  }
  double timeoutSec = 0.0;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT) {
      RaiseErr(api, "TypeError", "udpRecvFrom timeout must be a number");
      return api->MakeVoid(api);
    }
    timeoutSec = args[1].type == LANG_SLOT_FLOAT ? args[1].value.floatVal : static_cast<double>(args[1].value.intVal);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  // Same stale-result free as tcpRecv: a queued data event from a previous
  // wait may have staged a buffer after that wait's resume ran.
  if (ctx->resultStr != nullptr) {
    free((void *)static_cast<const char *>(ctx->resultStr));
  }
  ctx->resultStr = nullptr;
  ctx->resultInt = 0;
  ctx->resultPort = 0;
  ctx->firstErrcode = 0;
  ctx->cancelled = 0;
  ctx->timeoutSec = timeoutSec;
  ctx->op = 3;
  ctx->timerHandle = nullptr;
  // Park reference (same contract as tcpRecv): keeps the ctx alive across a
  // concurrent udpClose between the wake and the resume read. Released by
  // the resume branch above. Acquired BEFORE the wake sources are armed.
  SocketContextRetain(ctx);
  // Watch the fd for this call only; datagrams arriving between calls stay
  // buffered in the socket (same on-demand pattern as tcpRecv). Arm the wait
  // with the watch: one outcome per park, later events inert until the next
  // udpRecvFrom re-arms.
  ctx->recvArmed = 1;
  int fd = SocketCtxFd(ctx);
  ctx->fdHandle = SocketRewatchFd(api, ctx, fd, LANG_LOOP_READ, OnUdpReadEvent);
  // Same close-claim revert as the recv arms (see tcpRecv).
  SocketRevertArmIfClosed(api, ctx);
  if (timeoutSec > 0.0) {
    uint32_t delayMs = static_cast<uint32_t>(timeoutSec * 1000.0);
    if (delayMs < 1) {
      delayMs = 1;
    }
    ctx->timerHandle = SocketArmTimer(api, ctx, delayMs);
  }
  // NOTE: Park (with abandon) parks this recvfrom:
  // the registration pins the frame for its whole park and lets udpClose's
  // context-keyed wake find it (see the tcpRecv park path). Ownership is two
  // references - the handle container's wrap finalize drops the container
  // one, the park cleanup/resume branch drops this park one.
  // CoroBlock's rejection paths (sync fallback / nested-native throw)
  // release the park reference here because no resume will ever come.
  int resumed = LANG_RESUMED;
  // A nested-native park refusal (LANG_EXCEPTION_PENDING) raises the pending
  // RuntimeError at the call boundary: release the park reference and return
  // without further VM calls, exactly what the old throw-through path did.
  if (SocketPark(api, ctx, SocketRecvParkCleanup, SocketRecvParkCleanup, &resumed) != LANG_OK ||
      resumed != LANG_PARKED) {
    SocketContextRelease(ctx);
    return api->MakeVoid(api);
  }
  if (ctx->cancelled) {
    // A concurrent udpClose staged its marker but its context scan could
    // not find this frame yet - self-wake (see the tcpRecv park path).
    SocketWake(api, api->coro->Frame(api), ctx);
  }
  return api->MakeVoid(api);
}
LangSlot SocketUdpClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "udpClose requires (handle: obj)");
    return api->MakeVoid(api);
  }
  int closed = 0;
  SocketContext *ctx = LiveUdpHandleCtx(api, args[0], &closed);
  if (ctx == nullptr) {
    if (closed) {
      // Already closed (a previous udpClose detached the binding): idempotent
      // no-op - the container keeps the __closed__ marker.
      return api->MakeVoid(api);
    }
    RaiseErr(api, "TypeError", "udpClose requires a handle object (from udpBind or tcpListen)");
    return api->MakeVoid(api);
  }
  // Cancel a pending recv timeout timer before freeing: OnSocketTimeout would
  // otherwise fire on freed ctx memory.
  CancelSocketTimer(api, ctx);
  if (ctx->handle != nullptr) {
    SocketCtxCloseFd(api, ctx);
    ctx->fdHandle = nullptr;
  }
  // A recv parked on this ctx just lost both wake sources: stage the
  // closed marker, then wake context-keyed (same contract as tcpClose - no
  // raw frame pointer, see there). op==4 is a tcpAccept parked on a manual
  // listener: same wake contract, and the queued connections die with the
  // listener fd (nothing can consume them after teardown). op==5
  // (tcpRecvBytes) parked on the same container shape gets the identical
  // wake: without it a cross-coroutine udpClose parks that waiter forever.
  if (ctx->op == 2 || ctx->op == 3 || ctx->op == 4 || ctx->op == 5) {
    ctx->cancelled = 1;
    ctx->recvArmed = 0;
    ctx->firstErrcode = kSockErrClosed;
    SocketWakeByContext(api, ctx);
  }
  if (ctx->manualAccept) {
    while (ctx->pendingCount > 0) {
      ctx->pendingCount--;
      SOCK_CLOSE(ctx->pendingFds[ctx->pendingCount]);
    }
  }
  SocketContextRelease(ctx);
  // Detach the binding (no finalize: the context is already freed) and mark
  // the container closed.
  void *detachedCtx = nullptr;
  api->object->RemoveWrap(api, args[0], SocketCtxTag(), &detachedCtx);
  api->Set(api, LangSlotObject(args[0].value.ptrVal), api->MakeString(api, kClosedKey, strlen(kClosedKey)),
           api->MakeBool(api, 1), LANG_SET_PUT);
  // Listeners are additionally rooted in the namespace registry; drop them
  // from it (no-op for udp handles, which are not registered).
  UnregisterListenerContainer(api, args[0].value.ptrVal);
  return api->MakeVoid(api);
}
// ========== DNS ==========
static void OnDnsResolved(void *ctxPtr, const char *result) {
  SocketContext *ctx = static_cast<SocketContext *>(ctxPtr);
  if (ctx == nullptr) {
    return;
  }
  auto *api = static_cast<LangModuleApi *>(static_cast<void *>(ctx->langApi));
  if (result != nullptr) {
    // Defensive: a re-delivered completion on a reused ctx must not orphan
    // a previously staged result string.
    if (ctx->resultStr != nullptr) {
      free((void *)static_cast<const char *>(ctx->resultStr));
    }
    ctx->resultStr = strdup(result);
  } else {
    ctx->resultStr = nullptr;
  }
  SocketWake(api, ctx->langCoro, ctx);
  api->loop->Stop(api);
  // Resolver-thread reference (see the park path): the resume branch (or,
  // for an abandoned park, the release bookkeeping) drops the other one.
  SocketContextRelease(ctx);
}
LangSlot SocketDnsResolve(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->coro->ResumeContext(api));
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = MkStr(api, ctx->resultStr);
      free((void *)static_cast<const char *>(ctx->resultStr));
      ctx->resultStr = nullptr;
      SocketContextRelease(ctx);
      return result;
    }
    SocketContextRelease(ctx);
    RaiseErr(api, "DnsError", "DNS resolution failed");
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "dnsResolve requires a hostname string");
    return api->MakeVoid(api);
  }
  const char *hostname = args[0].value.strVal;
  ctx = SocketContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->resultStr = nullptr;
  // The detached resolver thread outlives the park: it holds its own
  // reference (same discipline as tcpConnect), so a cancel-time abandon
  // releases only the park reference and the late OnDnsResolved still
  // owns a live context.
  SocketContextRetain(ctx);
  SocketDnsResolve(hostname, api, OnDnsResolved, ctx);
  int resumed = LANG_RESUMED;
  LangStatus parkStatus = SocketPark(api, ctx, SocketCoroContextCleanup, SocketCoroContextCleanup, &resumed);
  if (parkStatus == LANG_OK && resumed == LANG_RESUMED) {
    // Synchronous fallback: no coroutine context published a park, so the
    // resolver's completion has no resume path. Cancel it (the late
    // OnDnsResolved stages into a dead ctx and releases its own reference)
    // and report a typed failure instead of silently returning void.
    // The nested-native park refusal is not this case: its pending error
    // raises at the call boundary unchanged.
    ctx->cancelled = 1;
    SocketContextRelease(ctx);
    RaiseErr(api, "OSError", "dnsResolve requires a coroutine context");
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
