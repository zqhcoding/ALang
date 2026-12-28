// Crash forensics emitter - see crash_dump.h for the contract. Everything in
// this file runs in signal context unless noted otherwise: syscalls only, no
// stdio, no allocation, no locks that a crashing thread could be holding.
//
// POSIX-only implementation: the emitter hooks the POSIX signal handlers
// (SIGABRT/SIGSEGV, ucontext-based pc extraction) and the pruning walk uses
// dirent. Windows keeps its SEH reporter in cli/main.cc (timestamped .dmp
// minidump); the shared emitters in gc.cc/vm.cc/event_loop.cc still reference
// these symbols from Windows-compiled objects, so they are provided as
// no-ops there instead of leaving the TU empty.

// macOS deprecates the ucontext routines behind _XOPEN_SOURCE; the faulting
// pc extraction needs them (the handler itself does not touch the coroutine
// context - this only reads the saved instruction pointer). _DARWIN_C_SOURCE
// keeps dladdr/Dl_info visible - _XOPEN_SOURCE alone hides the non-POSIX
// dladdr surface that the in-dump pc attribution uses.
#if defined(__APPLE__) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
// dladdr (glibc) is behind _GNU_SOURCE.
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "crash_dump.h"
#include "core/io/terminal.h"

#if !defined(_WIN32)

#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <filesystem>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <system_error>
#include <time.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <cstring>
#include <crt_externs.h>
#endif
#if defined(__linux__)
#include <elf.h>
#include <link.h>
#endif
#include <unistd.h>
#include <ucontext.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#if !defined(_MSC_VER)
#include <execinfo.h>
#endif
#include <cstring>
#include <string>
#include <vector>

// ASan runtime option defaults (the runtime calls this weak hook at init,
// before main): persist the sanitizer report to a FILE instead of stderr
// only - stderr dies with the process, and the report (error type, faulting
// access, free/alloc stacks) is the single most valuable piece of once-only
// crash evidence. The file lands next to the crash dumps (<dump dir>/asan.
// <pid>) where the dump's ingest step picks it up. ASAN_OPTIONS env flags
// still override these defaults. Mirrors crash_dump.cc's ResolveDumpDir.
//
// Contract: return a static string built with pure byte copies - NO library
// calls and NO instrumentation inside this function. gcc's libsanitizer
// invokes the hook from InitializeDefaultFlags, before its interceptors and
// shadow mapping are ready: an instrumented getenv (or strlen) touches the
// not-yet-initialized shadow page through its own probe and segfaults at
// startup (observed in the light UT link shape). The environment is therefore scanned
// through the raw environ array with bounded manual compares, and the
// no_sanitize attribute keeps every access in this body uninstrumented as
// the second belt.
#if defined(__APPLE__)
extern "C" char ***_NSGetEnviron(void);
#else
extern "C" char **environ;
#endif

// The attribute must be on every function in the hook's call graph: it only
// removes instrumentation from the annotated body itself, and any instrumented
// callee (shadow-checked global/heap access) still faults at this early stage.
#if defined(__clang__)
#define LANG_NO_SANITIZE_ASAN __attribute__((no_sanitize("address")))
#else
#define LANG_NO_SANITIZE_ASAN __attribute__((no_sanitize_address))
#endif

namespace {

// Bounded environment lookup without any intercepted call: walks the process
// environment array and compares the name manually (no strlen/strncmp). The
// array reference template derives the name length at compile time - no
// hand-counted lengths.
template <size_t N>
LANG_NO_SANITIZE_ASAN const char *AsanEnvLookup(const char (&name)[N]) {
  const size_t nameLen = N - 1;
#if defined(__APPLE__)
  char **env = *_NSGetEnviron();
#else
  char **env = environ;
#endif
  if (env == nullptr) {
    return nullptr;
  }
  for (size_t i = 0; env[i] != nullptr; ++i) {
    const char *entry = env[i];
    size_t k = 0;
    while (k < nameLen && entry[k] == name[k]) {
      ++k;
    }
    if (k == nameLen && entry[k] == '=') {
      return entry + nameLen + 1;
    }
  }
  return nullptr;
}

}  // namespace

extern "C" LANG_NO_SANITIZE_ASAN const char *__asan_default_options() {
  static char opts[512];
  const char *envDir = AsanEnvLookup("AL_CRASH_DUMP_DIR");
  const char *base = envDir != nullptr && envDir[0] != '\0' ? envDir : AsanEnvLookup("TMPDIR");
  if (base == nullptr || base[0] == '\0') {
    base = "/tmp";
  }
  // Copy and trim trailing slashes (bounded by the opts buffer minus the
  // longest suffix below).
  size_t len = 0;
  while (base[len] != '\0' && len < 380) {
    ++len;
  }
  while (len > 1 && base[len - 1] == '/') {
    --len;
  }
  size_t pos = 0;
  const char *prefix = "log_path=";
  for (size_t k = 0; prefix[k] != '\0'; ++k) {
    opts[pos++] = prefix[k];
  }
  for (size_t k = 0; k < len; ++k) {
    opts[pos++] = base[k];
  }
  // envDir names the dump dir itself; the TMPDIR fallback gets the app
  // subdirectory appended (ResolveDumpDir's layout).
  const char *suffix =
    envDir != nullptr && envDir[0] != '\0' ? "/asan:abort_on_error=1" : "/alang_crash/asan:abort_on_error=1";
  for (size_t k = 0; suffix[k] != '\0'; ++k) {
    opts[pos++] = suffix[k];
  }
  opts[pos] = '\0';
  return opts;
}

#ifdef __APPLE__
#include <mach/mach.h>
#endif
#ifdef __linux__
#include <sys/uio.h>
#endif

namespace lang::vm {
namespace {

int gCrashFd{-1};
char gCrashPath[512] = {0};
// Dump concurrency gate: the first thread into CrashDumpBegin owns the dump;
// a second faulting thread parks (bounded) instead of dying mid-dump - with
// SA_RESETHAND its default action would truncate the primary dump file (the
// 0-byte/truncated crash logs observed in the FA trap-era wave).
std::atomic<uint32_t> gDumping{0};
sigset_t gSavedMask;

// Days/seconds to civil UTC date (Howard Hinnant's civil_from_days). Integer
// only: no TZ database read, no locks - safe where localtime() is not.
void CivilFromEpoch(int64_t epoch, int64_t *year, unsigned *mon, unsigned *day, unsigned *hh, unsigned *mm,
                    unsigned *ss) {
  if (epoch < 0) {
    epoch = 0;
  }
  int64_t days = epoch / 86400;
  int64_t secs = epoch % 86400;
  *hh = (unsigned)(secs / 3600);
  *mm = (unsigned)((secs % 3600) / 60);
  *ss = (unsigned)(secs % 60);
  days += 719468;
  int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  uint64_t doe = (uint64_t)(days - era * 146097);
  uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = (int64_t)yoe + era * 400;
  uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  uint64_t mp = (5 * doy + 2) / 153;
  uint64_t d = doy - (153 * mp + 2) / 5 + 1;
  uint64_t m = mp < 10 ? mp + 3 : mp - 9;
  y += (m <= 2 ? 1 : 0);
  *year = y;
  *mon = (unsigned)m;
  *day = (unsigned)d;
}

// Append "NAME='<value>'" (or "NAME='<unset>'") into line at pos - bounded
// and printable-only (env values are shell-controlled; the dump is a strict
// one-fact-per-line text format). Uniform quoting delimits empty-string
// values from the unset marker and keeps every value inside quotes.
// Returns the new write position.
size_t AppendCrashEnvField(char *line, size_t cap, size_t pos, const char *name) {
  const char *v = std::getenv(name);
  char val[44];
  if (v == nullptr) {
    std::snprintf(val, sizeof(val), "<unset>");
  } else {
    size_t n = 0;
    for (; v[n] != '\0' && n < 40; ++n) {
      const unsigned char c = static_cast<unsigned char>(v[n]);
      val[n] = (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
    }
    val[n] = '\0';
  }
  std::snprintf(line + pos, cap - pos, "%s%s='%s'", pos > 0 ? " " : "", name, val);
  return std::strlen(line);
}

}  // namespace

// Shared dir resolution for Begin and Prune (normal and signal context).
// TMPDIR commonly carries a trailing slash (macOS: .../T/) - strip trailing
// slashes from the base BEFORE composing, so the composed paths never
// contain '//' (the double slash sits mid-path: T//alang_crash; a trailing
// trim of the final path cannot catch it). Public: the watchdog dump uses
// the same location contract (see sysmon.cc) instead of a CWD-relative file.
void ResolveDumpDir(char *out, size_t cap) {
  const char *envDir = std::getenv("AL_CRASH_DUMP_DIR");
  const char *base = envDir != nullptr && envDir[0] != '\0' ? envDir : std::getenv("TMPDIR");
  if (base == nullptr || base[0] == '\0') {
    base = "/tmp";
  }
  char trimmed[448];
  std::snprintf(trimmed, sizeof(trimmed), "%s", base);
  size_t len = std::strlen(trimmed);
  while (len > 1 && trimmed[len - 1] == '/') {
    trimmed[--len] = '\0';
  }
  if (envDir != nullptr && envDir[0] != '\0') {
    std::snprintf(out, cap, "%s", trimmed);
  } else {
    std::snprintf(out, cap, "%s/alang_crash", trimmed);
  }
  // First-use convenience: the report and crash channels write files into
  // this directory. Create it best-effort so an AL_CRASH_DUMP_DIR pointing
  // at a fresh directory does not lose the artifact (the callers surface
  // their own write failures).
  std::error_code mkEc;
  std::filesystem::create_directories(out, mkEc);
}

// Pre-resolved dump directory: main() resolves it before any VM work, so the
// signal handlers copy the cached path instead of running getenv and
// std::filesystem inside a signal context (both allocate). The static
// default covers a crash before startup init ran - ResolveDumpDir's own
// fallback contract.
static char gPreresolvedDumpDir[448] = "/tmp";

void CrashDumpPreresolveDir() {
  ResolveDumpDir(gPreresolvedDumpDir, sizeof(gPreresolvedDumpDir));
  mkdir(gPreresolvedDumpDir, 0755);  // EEXIST is the steady state
}

// One safe qword read: the platform primitive returns an error code instead
// of raising on unmapped addresses, so the dump cannot re-fault. Declared in
// the header: the dead-object holder census walks memory around a fault with
// it and must not re-fault on a concurrently mutated heap.
bool SafeReadQword(uintptr_t addr, uint64_t *out) {
#ifdef __APPLE__
  vm_size_t readBytes = 0;
  kern_return_t kr =
    vm_read_overwrite(mach_task_self(), (vm_address_t)addr, (vm_size_t)sizeof(uint64_t), (vm_address_t)out, &readBytes);
  return kr == KERN_SUCCESS && readBytes == sizeof(uint64_t);
#elif defined(__linux__)
  struct iovec local{};
  struct iovec remote{};
  local.iov_base = out;
  local.iov_len = sizeof(uint64_t);
  remote.iov_base = (void *)addr;
  remote.iov_len = sizeof(uint64_t);
  ssize_t n = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
  return n == (ssize_t)sizeof(uint64_t);
#else
  // No safe-read primitive on this platform: report unmapped rather than
  // risk a second fault inside the handler.
  return false;
#endif
}

void CrashEmit(const char *buf, size_t len) {
  if (buf == nullptr || len == 0) {
    return;
  }
  (void)!write(STDERR_FILENO, buf, len);
  if (gCrashFd >= 0) {
    (void)!write(gCrashFd, buf, len);
  }
}

void CrashEmitStr(const char *s) {
  if (s != nullptr) {
    CrashEmit(s, std::strlen(s));
  }
}

bool CrashDumpBegin(const char *why) {
  // Single-dumper gate: a second faulting thread parks (up to ~5 s) so the
  // primary dump completes, then exits without touching the file.
  uint32_t expected = 0;
  if (!gDumping.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) {
    for (int i = 0; i < 50; ++i) {
      if (!gDumping.load(std::memory_order_relaxed)) {
        break;
      }
      struct timespec ts{0, 100 * 1000 * 1000};  // 100 ms
      nanosleep(&ts, nullptr);
    }
    std::_Exit(139);
  }
  // Block async preemption on the dumping thread (sysmon SIGURG, watchdog
  // SIGUSR1/2) for the duration of the write; restored in CrashDumpEnd so
  // the self-test path returns cleanly.
  sigset_t blockAll;
  sigfillset(&blockAll);
  pthread_sigmask(SIG_BLOCK, &blockAll, &gSavedMask);

  // Undo setRawMode before anything else: every abnormal exit funnels here,
  // and the dump lines print to a terminal the user still has to type in -
  // dying in raw mode (no echo, no line discipline) strands their shell.
  CrashRestoreTerminal();

  // Startup-preresolved path (see CrashDumpPreresolveDir): getenv and
  // std::filesystem inside a signal handler allocate and are
  // async-signal-unsafe. mkdir stays - it is a direct syscall.
  const char *dir = gPreresolvedDumpDir;
  mkdir(dir, 0755);  // EEXIST is the steady state; open below decides failure

  int64_t year = 0;
  unsigned mon = 0, day = 0, hh = 0, mm = 0, ss = 0;
  CivilFromEpoch((int64_t)time(nullptr), &year, &mon, &day, &hh, &mm, &ss);

  std::snprintf(gCrashPath, sizeof(gCrashPath), "%s/al_crash_%04lld%02u%02uT%02u%02u%02uZ_%d.log", dir, (long long)year,
                mon, day, hh, mm, ss, (int)getpid());
  gCrashFd = open(gCrashPath, O_WRONLY | O_CREAT | O_APPEND, 0644);

  char buf[640];
  CrashEmitStr("[CRASH] ========== TERMINATE ==========\n");
  std::snprintf(buf, sizeof(buf), "[CRASH] why: %s\n", why != nullptr ? why : "?");
  CrashEmitStr(buf);
  const int64_t steadyMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  std::snprintf(buf, sizeof(buf), "[CRASH] created: %04lld-%02u-%02uT%02u:%02u:%02uZ (epoch %lld, steady %lld ms)\n",
                (long long)year, mon, day, hh, mm, ss, (long long)time(nullptr), (long long)steadyMs);
  CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[CRASH] pid: %d  thread: 0x%lx\n", (int)getpid(), (unsigned long)pthread_self());
  CrashEmitStr(buf);
#if defined(__APPLE__)
  {
    // argv: which entry is this (main app / editor recorder / fixture)?
    int argcI = *_NSGetArgc();
    char **argvP = *_NSGetArgv();
    std::string argvJoin;
    for (int i = 0; i < argcI && i < 8; ++i) {
      if (argvP[i] == nullptr) {
        break;
      }
      if (!argvJoin.empty()) {
        argvJoin += ' ';
      }
      argvJoin += argvP[i];
    }
    std::snprintf(buf, sizeof(buf), "[CRASH] argv: %s\n", argvJoin.c_str());
    CrashEmitStr(buf);
  }
#endif
  {
    // Mode-defining env echo: a fail-fast abort (e.g. the GcCollectorMode
    // guiding error for an unknown AL_GC_MODE, or a collector-less build
    // requesting cycle/full) reaches the dump as a bare direct-abort - its
    // stderr message dies with the terminal, so the selector values are the
    // one fact separating a deliberate guiding abort from a real crash at
    // triage time. Echoed raw via getenv, never resolved through
    // GcCollectorMode(): an aborting static init would re-run and re-abort
    // inside the dump.
    char envLine[384];
    envLine[0] = '\0';
    size_t pos = AppendCrashEnvField(envLine, sizeof(envLine), 0, "AL_GC_MODE");
    pos = AppendCrashEnvField(envLine, sizeof(envLine), pos, "AL_CO_MN");
    pos = AppendCrashEnvField(envLine, sizeof(envLine), pos, "AL_CO_MAXPROCS");
    pos = AppendCrashEnvField(envLine, sizeof(envLine), pos, "AL_CO_SCHED_STRESS");
    // Diagnostics-token and watchdog selectors: a mis-set AL_GC_STATS
    // (unknown token, or the mutually exclusive preserve+strict pair) fails
    // fast on the first slab op as a bare direct-abort, and a watchdog
    // abort carries its own reason - both are indistinguishable from a real
    // crash without these values in the dump.
    pos = AppendCrashEnvField(envLine, sizeof(envLine), pos, "AL_GC_STATS");
    pos = AppendCrashEnvField(envLine, sizeof(envLine), pos, "AL_VM_WATCHDOG");
#if defined(ALANG_NO_COLLECTORS)
    std::snprintf(envLine + pos, sizeof(envLine) - pos, "%scollectors=stripped", pos > 0 ? " " : "");
#else
    std::snprintf(envLine + pos, sizeof(envLine) - pos, "%scollectors=built", pos > 0 ? " " : "");
#endif
    std::snprintf(buf, sizeof(buf), "[CRASH] env: %s\n", envLine);
    CrashEmitStr(buf);
  }
#if defined(__APPLE__)
  // Main-image slide: REFREC caller addresses are runtime pcs; subtracting
  // the slide yields file vmaddrs for atos/nm symbolization.
  std::snprintf(buf, sizeof(buf), "[CRASH] image slide: 0x%llx\n", (unsigned long long)_dyld_get_image_vmaddr_slide(0));
  CrashEmitStr(buf);
  // Main-image UUID (LC_UUID): the fingerprint that ties this dump to the
  // exact binary build. Offline symbolization against a rebuilt binary maps
  // pcs onto wrong functions silently - the UUID turns that failure into a
  // detectable mismatch (output/build_info.txt records uuid -> commit).
  {
    const mach_header_64 *mh = reinterpret_cast<const mach_header_64 *>(_dyld_get_image_header(0));
    bool uuidPrinted = false;
    if (mh != nullptr && mh->magic == MH_MAGIC_64) {
      const load_command *cmd =
        reinterpret_cast<const load_command *>(reinterpret_cast<const char *>(mh) + sizeof(mach_header_64));
      for (uint32_t c = 0; c < mh->ncmds; ++c) {
        if (cmd->cmd == LC_UUID) {
          const uuid_command *uc = reinterpret_cast<const uuid_command *>(cmd);
          char hex[53];
          for (int b = 0; b < 16; ++b) {
            std::snprintf(hex + b * 2, 3, "%02x", uc->uuid[b]);
          }
          hex[32] = '\0';
          std::snprintf(buf, sizeof(buf), "[CRASH] main image uuid: %s\n", hex);
          CrashEmitStr(buf);
          uuidPrinted = true;
          break;
        }
        cmd = reinterpret_cast<const load_command *>(reinterpret_cast<const char *>(cmd) + cmd->cmdsize);
      }
    }
    if (!uuidPrinted) {
      CrashEmitStr("[CRASH] main image uuid: <unavailable>\n");
    }
  }
  // Loaded-module map: backtrace frames frequently land in dlopen'd native
  // modules and the ASan runtime - without this section those pcs are
  // unattributable (the ut_app / atui-native aborts needed it). vmaddr_slide
  // is image-relative: frame pc - slide = file vmaddr for atos.
  {
    const uint32_t n = _dyld_image_count();
    for (uint32_t i = 0; i < n && i < 48; ++i) {
      const char *name = _dyld_get_image_name(i);
      std::snprintf(buf, sizeof(buf), "[CRASH] module[%u]: slide=0x%llx %s\n", i,
                    (unsigned long long)_dyld_get_image_vmaddr_slide(i), name != nullptr ? name : "?");
      CrashEmitStr(buf);
    }
  }
#endif
#if defined(__linux__)
  // Linux face of the same fingerprint section: the main image's load bias
  // (the slide equivalent for offline addr2line) and the ELF NT_GNU_BUILD_ID
  // note (the distro toolchain embeds it with --build-id, the ld default).
  // dl_iterate_phdr takes the loader lock - the same accepted risk class as
  // the _dyld calls above (the dump runs after the fatal signal settled).
  {
    struct BuildIdCapture {
      uintptr_t mainBias = 0;
      const unsigned char *buildId = nullptr;
      size_t buildIdLen = 0;
      uint32_t modules = 0;
    } cap;
    dl_iterate_phdr(
      [](struct dl_phdr_info *info, size_t, void *data) -> int {
        auto *c = static_cast<BuildIdCapture *>(data);
        if (c->mainBias == 0) {
          // The first entry is the main executable - the same image dladdr
          // reports for local pcs.
          c->mainBias = reinterpret_cast<uintptr_t>(info->dlpi_addr);
        }
        if (c->modules < 48) {
          char mbuf[512];
          std::snprintf(mbuf, sizeof(mbuf), "[CRASH] module[%u]: slide=0x%llx %s\n", c->modules,
                        (unsigned long long)reinterpret_cast<uintptr_t>(info->dlpi_addr),
                        info->dlpi_name != nullptr && info->dlpi_name[0] != '\0' ? info->dlpi_name : "<main>");
          CrashEmitStr(mbuf);
        }
        c->modules++;
        for (int p = 0; p < info->dlpi_phnum; ++p) {
          if (info->dlpi_phdr[p].p_type != PT_NOTE || c->buildId != nullptr) {
            continue;
          }
          // Walk the note records: namesz/descsz/type headers, padded to 4.
          const auto *noteBase = reinterpret_cast<const unsigned char *>(
            reinterpret_cast<const char *>(info->dlpi_addr) + info->dlpi_phdr[p].p_vaddr);
          uintptr_t end = reinterpret_cast<uintptr_t>(noteBase) + info->dlpi_phdr[p].p_memsz;
          uintptr_t cur = reinterpret_cast<uintptr_t>(noteBase);
          while (cur + 12 <= end) {
            uint32_t namesz = 0, descsz = 0, type = 0;
            std::memcpy(&namesz, reinterpret_cast<const void *>(cur), 4);
            std::memcpy(&descsz, reinterpret_cast<const void *>(cur + 4), 4);
            std::memcpy(&type, reinterpret_cast<const void *>(cur + 8), 4);
            cur += 12;
            cur += (namesz + 3) & ~uintptr_t(3);
            if (type == NT_GNU_BUILD_ID && descsz > 0 && cur + descsz <= end && descsz <= 64) {
              c->buildId = reinterpret_cast<const unsigned char *>(cur);
              c->buildIdLen = descsz;
              break;
            }
            cur += (descsz + 3) & ~uintptr_t(3);
          }
        }
        return 0;
      },
      &cap);
    char buf[600];
    std::snprintf(buf, sizeof(buf), "[CRASH] image slide: 0x%llx\n", (unsigned long long)cap.mainBias);
    CrashEmitStr(buf);
    if (cap.buildId != nullptr && cap.buildIdLen > 0) {
      char hex[2 * 64 + 1];
      for (size_t b = 0; b < cap.buildIdLen; ++b) {
        std::snprintf(hex + b * 2, 3, "%02x", cap.buildId[b]);
      }
      hex[cap.buildIdLen * 2] = '\0';
      std::snprintf(buf, sizeof(buf), "[CRASH] main image uuid: %s\n", hex);
      CrashEmitStr(buf);
    } else {
      CrashEmitStr("[CRASH] main image uuid: <unavailable - no NT_GNU_BUILD_ID note>\n");
    }
  }
#endif
  if (gCrashFd >= 0) {
    std::snprintf(buf, sizeof(buf), "[CRASH] dump file: %s\n", gCrashPath);
  } else {
    std::snprintf(buf, sizeof(buf), "[CRASH] dump file: <unavailable - stderr only>\n");
  }
  CrashEmitStr(buf);
  return gCrashFd >= 0;
}

void CrashDumpEnd() {
  if (gCrashFd >= 0) {
    CrashEmitStr("[CRASH] ========== END ==========\n");
    fsync(gCrashFd);
    close(gCrashFd);
    gCrashFd = -1;
    char buf[600];
    std::snprintf(buf, sizeof(buf), "[CRASH] dump file: %s\n", gCrashPath);
    CrashEmitStr(buf);  // file already closed: stderr only
  } else {
    CrashEmitStr("[CRASH] ========== END ==========\n");
  }
  // Release the gate and restore the pre-dump signal mask (the self-test
  // path returns to normal execution; crash paths _Exit right after).
  pthread_sigmask(SIG_SETMASK, &gSavedMask, nullptr);
  gDumping.store(0, std::memory_order_release);
}

const char *LastCrashDumpPath() {
  // Path persists after CrashDumpEnd closes the fd: the self-test (and any
  // post-dump reporting) needs the location, not the open handle.
  return gCrashPath;
}

void CrashDumpFaultAddress(uintptr_t addr, uintptr_t pc) {
  char buf[128];
  std::snprintf(buf, sizeof(buf), "[CRASH] fault addr: 0x%016llx\n", (unsigned long long)addr);
  CrashEmitStr(buf);
  if (pc != 0) {
    std::snprintf(buf, sizeof(buf), "[CRASH] fault pc: 0x%016llx\n", (unsigned long long)pc);
    CrashEmitStr(buf);
  }
  CrashEmitStr("[CRASH] mem around fault (qwords, safe-read):\n");
  const uintptr_t base = addr & ~(uintptr_t)7;
  for (int i = -8; i <= 8; ++i) {
    const uintptr_t a = base + (uintptr_t)(i * 8);
    const long off = (long)((intptr_t)a - (intptr_t)addr);
    uint64_t v = 0;
    if (SafeReadQword(a, &v)) {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %+05ld: 0x%016llx%s\n", off, (unsigned long long)v,
                    i == 0 ? "  <-- fault qword" : "");
    } else {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %+05ld: <unmapped>\n", off);
    }
    CrashEmitStr(buf);
  }
}

void CrashDumpMemory(uintptr_t addr, size_t bytes) {
  char buf[128];
  bytes &= ~(size_t)7;
  for (size_t off = 0; off < bytes; off += 8) {
    const uintptr_t a = addr + off;
    uint64_t v = 0;
    if (SafeReadQword(a, &v)) {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %04zx: 0x%016llx\n", off, (unsigned long long)v);
    } else {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %04zx: <unmapped>\n", off);
    }
    CrashEmitStr(buf);
  }
}

uintptr_t CrashDumpFaultPc(void *uctx) {
  if (uctx == nullptr) {
    return 0;
  }
  ucontext_t *uc = static_cast<ucontext_t *>(uctx);
#if defined(__APPLE__) && defined(__aarch64__)
  return (uintptr_t)uc->uc_mcontext->__ss.__pc;
#elif defined(__APPLE__) && defined(__x86_64__)
  return (uintptr_t)uc->uc_mcontext->__ss.__rip;
#elif defined(__linux__) && defined(__x86_64__)
  return (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__linux__) && defined(__aarch64__)
  return (uintptr_t)uc->uc_mcontext.pc;
#else
  return 0;
#endif
}

void CrashDumpSymbolizePc(uintptr_t pc, char *out, size_t cap) {
  Dl_info info{};
  if (dladdr(reinterpret_cast<const void *>(pc), &info) == 0 || info.dli_fname == nullptr) {
    std::snprintf(out, cap, "?");
    return;
  }
  const char *slash = std::strrchr(info.dli_fname, '/');
  const char *modBase = slash != nullptr ? slash + 1 : info.dli_fname;
  if (info.dli_sname == nullptr || info.dli_saddr == nullptr) {
    std::snprintf(out, cap, "? (in %s)", modBase);
    return;
  }
  const uintptr_t symAddr = reinterpret_cast<uintptr_t>(info.dli_saddr);
  if (pc < symAddr) {
    std::snprintf(out, cap, "%s (in %s)", info.dli_sname, modBase);
    return;
  }
  std::snprintf(out, cap, "%s+0x%llx (in %s)", info.dli_sname, (unsigned long long)(pc - symAddr), modBase);
}

void EmitAsanReportIfAny() {
  // Runs inside the crash handlers: use the startup-preresolved directory
  // (see CrashDumpPreresolveDir) - resolving here would allocate in a
  // signal context.
  const char *dir = gPreresolvedDumpDir;
  char path[512];
  std::snprintf(path, sizeof(path), "%s/asan.%d", dir, (int)getpid());
  const int fd = open(path, O_RDONLY);
  if (fd < 0) {
    CrashEmitStr("[CRASH] asan report: (none - non-ASan build or report kept on stderr)\n");
    return;
  }
  CrashEmitStr("[CRASH] --- ASan report (verbatim ingest) ---\n");
  char chunk[1024];
  size_t total = 0;
  for (;;) {
    const ssize_t n = read(fd, chunk, sizeof(chunk));
    if (n <= 0) {
      break;
    }
    if (total < 65536) {
      CrashEmit(chunk, total + (size_t)n > 65536 ? (size_t)(65536 - total) : (size_t)n);
    }
    total += (size_t)n;
  }
  close(fd);
  if (total > 65536) {
    CrashEmitStr("[CRASH] ... (ASan report truncated at 64KB)\n");
  }
  CrashEmitStr("[CRASH] --- end ASan report ---\n");
}

void PruneCrashDumps(size_t keep) {
  char dir[448];
  ResolveDumpDir(dir, sizeof(dir));
  DIR *d = opendir(dir);
  if (d == nullptr) {
    return;
  }
  std::vector<std::string> names;
  struct dirent *e = nullptr;
  while ((e = readdir(d)) != nullptr) {
    const std::string name = e->d_name;
    const bool crashLog =
      name.rfind("al_crash_", 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".log") == 0;
    const bool asanLog = name.rfind("asan.", 0) == 0 && name.size() > 5;
    if (crashLog || asanLog) {
      names.push_back(name);
    }
  }
  closedir(d);
  if (names.size() <= keep) {
    return;
  }
  std::sort(names.begin(), names.end());  // name embeds UTC time: lexical == chronological
  const size_t excess = names.size() - keep;
  for (size_t i = 0; i < excess; ++i) {
    std::string full;
    full.reserve(std::strlen(dir) + 1 + names[i].size());
    full += dir;
    full += '/';
    full += names[i];
    unlink(full.c_str());
  }
}

// ---------- Embedded-host fatal-signal forensics (AL_CRASH_FORENSICS=1) ----
//
// The CLI installs the full fatal-signal handlers in main(); embedders (apy /
// python, module hosts) never did, so a release teardown crash produced no
// in-process evidence. This opt-in hook installs a lean SIGSEGV/SIGBUS/SIGABRT
// handler that emits the fault address + native backtrace through the
// crash-dump emitters. Env-gated so embedders that install their own handlers
// keep theirs.

namespace {

void EmbeddedFatalHandler(int sig, siginfo_t *info, void *uctx) {
  // Minimal async-signal-safe evidence path: raw write(2) to stderr only -
  // no malloc, no locks, no std::string (the fault may sit inside malloc's
  // own critical section, which is exactly the teardown-free shape).
  char line[128];
  auto emit = [&](const char *str) { (void)!::write(2, str, std::strlen(str)); };
  const char *why = sig == SIGBUS ? "SIGBUS" : (sig == SIGSEGV ? "SIGSEGV" : "SIGABRT");
  emit("[CRASH] embedded fatal signal: ");
  emit(why);
  emit("\n");
  std::snprintf(line, sizeof(line), "[CRASH] addr=%p\n", info != nullptr ? info->si_addr : nullptr);
  emit(line);
#if defined(__APPLE__)
  {
    // Image slide of the faulting library: lets offline atos map the raw
    // fp-chain pcs without a crash report (ReportCrash lags and pairs badly
    // with rapid relink cycles).
    for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
      const char *name = _dyld_get_image_name(i);
      if (name == nullptr || std::strstr(name, "liblang") == nullptr) {
        continue;
      }
      std::snprintf(line, sizeof(line), "[CRASH] image=%s slide=0x%llx\n", name,
                    (unsigned long long)_dyld_get_image_vmaddr_slide(i));
      emit(line);
    }
  }
#endif
#if defined(__aarch64__) && !defined(_MSC_VER)
  void *pc = uctx != nullptr ? reinterpret_cast<void *>(CrashDumpFaultPc(uctx)) : nullptr;
  std::snprintf(line, sizeof(line), "[CRASH] faultpc=%p\n", pc);
  emit(line);
  emit("[CRASH] native fp-chain (raw pc):\n");
  void **fp = nullptr;
  if (uctx != nullptr) {
    ucontext_t *uc = reinterpret_cast<ucontext_t *>(uctx);
    fp = reinterpret_cast<void **>(uc->uc_mcontext->__ss.__fp);
  }
  for (int i = 0; i < 32 && fp != nullptr; ++i) {
    char fr[64];
    std::snprintf(fr, sizeof(fr), "[CRASH]  #%d pc=0x%011llx\n", i,
                  pc != nullptr ? (unsigned long long)reinterpret_cast<uintptr_t>(pc) : 0ULL);
    emit(fr);
    void *nextFp = *fp;
    pc = *(fp + 1);
    if (nextFp <= reinterpret_cast<void *>(fp)) {
      break;
    }
    fp = reinterpret_cast<void **>(nextFp);
  }
#endif
  std::_Exit(sig == SIGABRT ? 134 : 139);
}

}  // namespace

void InstallEmbeddedForensics() {
  const char *env = std::getenv("AL_CRASH_FORENSICS");
  if (env == nullptr || env[0] == '\0' || env[0] == '0') {
    return;
  }
  struct sigaction sa;
  sa.sa_sigaction = EmbeddedFatalHandler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_SIGINFO;
  sigaction(SIGSEGV, &sa, nullptr);
  sigaction(SIGBUS, &sa, nullptr);
  sa.sa_handler = [](int) { EmbeddedFatalHandler(SIGABRT, nullptr, nullptr); };
  sigaction(SIGABRT, &sa, nullptr);
}

void AllocFailureNewHandler() {
  // Runs on the failing thread, inside operator new, before the exception
  // object exists: the only point where the failing allocation's native call
  // stack is still on the stack. An opaque std::bad_alloc escaping a worker
  // currently dies at the scheduler's top-level fatal with no site evidence;
  // this capture names the caller chain. Capture-only: clear the handler so
  // operator new throws std::bad_alloc exactly as before.
  void *bt[48];
  const int n = backtrace(bt, 48);
  std::fprintf(stderr, "[ALLOC-FAIL] operator new failed, native stack (newest last):\n");
  for (int i = 1; i < n; ++i) {
    char sym[256];
    CrashDumpSymbolizePc(reinterpret_cast<uintptr_t>(bt[i]), sym, sizeof(sym));
    std::fprintf(stderr, "[ALLOC-FAIL]   frame[%d] %p %s\n", i, bt[i], sym);
  }
  std::fflush(stderr);
  std::set_new_handler(nullptr);
}

void InstallAllocFailureHandler() { std::set_new_handler(AllocFailureNewHandler); }

}  // namespace lang::vm

#else  // _WIN32: no-op stubs (the SEH reporter in cli/main.cc owns file evidence)

// std::getenv/std::snprintf in ResolveDumpDir below: MSVC keeps them only in
// their own headers, no other include in this branch pulls <cstdlib>/<cstdio>
// in transitively.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <io.h>
#include <system_error>
#include <windows.h>  // EXCEPTION_EXECUTE_HANDLER for the SafeReadQword SEH guard
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace lang::vm {

// The controlled forensics emitters mirror to stderr on Windows too: the bust
// instruments (slab canary, dead unref, frame invariant, constant dangle) run
// in normal context, and without this mirror their evidence never surfaces -
// a gate round then shows only an exit code. File evidence stays with the SEH
// reporter in cli/main.cc; stderr here is the whole Windows channel.
static void WinCrashWrite(const char *buf, size_t len) {
  if (buf != nullptr && len > 0) {
    // _fileno(stderr) instead of STDERR_FILENO: MSVC keeps that macro behind
    // a POSIX-name visibility gate the other includes here do not open.
    (void)!_write(_fileno(stderr), buf, static_cast<unsigned>(len));
  }
}

void CrashEmit(const char *buf, size_t len) { WinCrashWrite(buf, len); }

void CrashEmitStr(const char *s) {
  if (s != nullptr) {
    WinCrashWrite(s, strlen(s));
  }
}

// Single-dumper gate (the bust instruments can fire on several threads; the
// second one parks briefly and exits like the POSIX gate does).
std::atomic<uint32_t> gWinDumping{0};

bool CrashDumpBegin(const char *why) {
  uint32_t expected = 0;
  if (!gWinDumping.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) {
    for (int i = 0; i < 50; ++i) {
      if (!gWinDumping.load(std::memory_order_relaxed)) {
        break;
      }
      Sleep(100);
    }
    std::_Exit(139);
  }
  char buf[640];
  WinCrashWrite("[CRASH] ========== TERMINATE ==========\n", 42);
  std::snprintf(buf, sizeof(buf), "[CRASH] why: %s\n", why != nullptr ? why : "?");
  WinCrashWrite(buf, strlen(buf));
  return true;
}

void CrashDumpEnd() {
  WinCrashWrite("[CRASH] ========== END ==========\n", 34);
  gWinDumping.store(0, std::memory_order_release);
}

void CrashDumpFaultAddress(uintptr_t addr, uintptr_t pc) {
  char buf[160];
  std::snprintf(buf, sizeof(buf), "[CRASH] fault addr=0x%016llx pc=0x%016llx\n", (unsigned long long)addr,
                (unsigned long long)pc);
  WinCrashWrite(buf, strlen(buf));
}

uintptr_t CrashDumpFaultPc(void *uctx) {
  (void)uctx;
  return 0;
}

void PruneCrashDumps(size_t keep) { (void)keep; }

void CrashDumpMemory(uintptr_t addr, size_t bytes) {
  char buf[128];
  bytes &= ~(size_t)7;
  for (size_t off = 0; off < bytes; off += 8) {
    const uintptr_t a = addr + off;
    uint64_t v = 0;
    if (SafeReadQword(a, &v)) {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %04zx: 0x%016llx\n", off, (unsigned long long)v);
    } else {
      std::snprintf(buf, sizeof(buf), "[CRASH]  %04zx: <unmapped>\n", off);
    }
    WinCrashWrite(buf, strlen(buf));
  }
}

void ResolveDumpDir(char *out, size_t cap) {
  // Windows stub: same env contract as the POSIX branch, TEMP as the base.
  const char *envDir = std::getenv("AL_CRASH_DUMP_DIR");
  const char *base = envDir != nullptr && envDir[0] != '\0' ? envDir : std::getenv("TEMP");
  if (base == nullptr || base[0] == '\0') {
    base = std::getenv("TMP");
  }
  if (base == nullptr || base[0] == '\0') {
    base = ".";
  }
  if (envDir != nullptr && envDir[0] != '\0') {
    std::snprintf(out, cap, "%s", base);
  } else {
    std::snprintf(out, cap, "%s/alang_crash", base);
  }
  // First-use convenience: the report and crash channels write files into
  // this directory. Create it best-effort so the default TEMP subdirectory
  // (or a fresh AL_CRASH_DUMP_DIR target) does not lose the artifact.
  std::error_code mkEc;
  std::filesystem::create_directories(out, mkEc);
}

const char *LastCrashDumpPath() { return nullptr; }

// Safe qword read for the Windows branch: the production cycle collector's
// candidate identity validation (gc_cycle.cc) and the crash forensics call
// it cross-platform, so the stub above must not silently fail every read -
// an SEH guard gives the same "error code instead of a fault" contract the
// POSIX branches implement (vm_read_overwrite / process_vm_readv).
bool SafeReadQword(uintptr_t addr, uint64_t *out) {
  __try {
    *out = *reinterpret_cast<volatile uint64_t *>(addr);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// The SEH reporter in cli/main.cc owns Windows file evidence; the embedded
// signal forensics stay off.
void InstallEmbeddedForensics() {}

// No alloc-failure forensics on Windows: operator new throws std::bad_alloc
// and the SEH reporter owns the resulting crash evidence.
void InstallAllocFailureHandler() {}

// dbghelp symbolization for the forensic mirror: a bust's own emitters carry
// addresses only, and without a resolver the gate output names nothing. The
// initializer runs once (deferred load keeps unrelated processes clean); a
// PDB next to the binary resolves names, otherwise the module+offset form
// still identifies the image for an offline map lookup.
void CrashDumpSymbolizePc(uintptr_t pc, char *out, size_t cap) {
  if (out == nullptr || cap == 0) {
    return;
  }
  out[0] = '\0';
  // Magic static: one-shot thread-safe deferred load. A failed init means
  // no names for the process lifetime; module+offset still identifies the
  // image for an offline map lookup.
  static const bool symReady = [] {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    return SymInitialize(GetCurrentProcess(), nullptr, TRUE) != 0;
  }();
  if (!symReady) {
    return;
  }
  char buf[sizeof(SYMBOL_INFO) + 256] = {0};
  auto *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
  sym->SizeOfStruct = sizeof(SYMBOL_INFO);
  sym->MaxNameLen = 255;
  DWORD64 disp = 0;
  if (SymFromAddr(GetCurrentProcess(), static_cast<DWORD64>(pc), &disp, sym)) {
    std::snprintf(out, cap, "%s+0x%llx", sym->Name, (unsigned long long)disp);
  }
}

void EmitAsanReportIfAny() {}

}  // namespace lang::vm

#endif  // !defined(_WIN32)
