#pragma once

// Crash forensics emitter: one write path that mirrors every crash-time trace
// to stderr AND a timestamped file under the system temp dir, so a downstream
// app (TUI or embedded host) that does not redirect stderr still leaves the
// full report on disk for offline triage. The file name carries the UTC
// creation moment (al_crash_<YYYYMMDD_HHMMSS>_<pid>.log) and the header
// repeats it with the epoch value and steady-clock ms - timestamps are pure
// integer civil-date math because localtime()/strftime() are not
// async-signal-safe.
//
// Everything here tolerates signal context: open/mkdir/write/fsync/close
// syscalls only, no stdio, no allocation, no locks. Emissions mirror to both
// sinks; when the file cannot be created the stderr path still works
// (best-effort, like the rest of the forensics chain). Windows keeps its SEH
// reporter (timestamped .dmp minidump, cli/main.cc) as the file evidence.
//
// Self-test: AL_CRASH_DUMP_SELFTEST=1 runs the full emitter chain non-fatally
// at startup (orchestrated in cli/main.cc) so the plumbing is assertable from
// tests without crashing a process.

#include <cstddef>
#include <cstdint>

namespace lang::vm {

// Mirrors buf to stderr and the open crash file (if any). write(2) only.
void CrashEmit(const char *buf, size_t len);
void CrashEmitStr(const char *s);

// One safe qword read: the platform primitive returns an error code instead
// of raising on unmapped addresses. Exported for forensics that walk memory
// around a fault (the dead-object holder census): the walk may touch a
// concurrently mutated heap and must not re-fault.
bool SafeReadQword(uintptr_t addr, uint64_t *out);

// Creates the crash dump file (dir = AL_CRASH_DUMP_DIR | TMPDIR | /tmp, leaf
// "alang_crash") and emits the report header (why, UTC creation moment, pid,
// thread). Returns false when the file could not be created; emissions keep
// flowing to stderr either way.
bool CrashDumpBegin(const char *why);

// Closes the crash file and prints its path to stderr (the file itself
// carries the path in its header line).
void CrashDumpEnd();

// Fault-address forensics: the faulting virtual address, the faulting pc when
// the platform exposes it from the signal ucontext, and a safe-read qword
// dump around the address (8 before, the fault qword, 8 after). Words that
// cannot be read print as <unmapped> instead of faulting a second time - the
// safe read uses vm_read_overwrite (macOS) / process_vm_readv (Linux), which
// return errors rather than raising.
void CrashDumpFaultAddress(uintptr_t addr, uintptr_t pc);

// Embedded-host opt-in fatal-signal forensics (AL_CRASH_FORENSICS=1): the
// CLI installs its own handlers in main(); embedders (apy, module hosts) can
// call this at teardown entry to get the same in-process evidence chain.
void InstallEmbeddedForensics();

// Installs a std::new_handler that captures the failing allocation's native
// call stack (symbolized) on the failing thread BEFORE the bad_alloc object
// exists - the one moment the throw site is still on the stack. The dump
// then clears the handler so operator new throws std::bad_alloc exactly as
// before: capture-only, allocation semantics unchanged.
void InstallAllocFailureHandler();

// Linear safe-read dump of `bytes` qword-aligned memory at addr - used by the
// forensic bust paths to print a whole poisoned slot (and its neighbors) in
// one block. Unreadable qwords print as <unmapped>.
void CrashDumpMemory(uintptr_t addr, size_t bytes);

// Extracts the faulting instruction pointer from a signal ucontext (0 when
// the platform combination is not covered).
uintptr_t CrashDumpFaultPc(void *uctx);

// Startup pruning: keeps the newest `keep` crash dump files in the dump dir
// and deletes older ones. Runs at process start (NOT async-signal-safe) so a
// long-lived installation cannot accumulate dumps without bound.
void PruneCrashDumps(size_t keep);

// Directory contract for crash AND watchdog dumps: AL_CRASH_DUMP_DIR verbatim
// when set, else <TMPDIR|TEMP|/tmp>/alang_crash. Shared so the watchdog dump
// lands in the same out-of-tree location instead of a CWD-relative file.
void ResolveDumpDir(char *out, size_t cap);

// Resolves the dump directory once at startup into a static buffer (and
// creates it), so the signal handlers can use the cached path without
// running getenv/std::filesystem inside a signal context - both allocate,
// and allocation inside a signal handler is async-signal-unsafe (TSan
// flags every such write as signal-unsafe and the allocation can deadlock
// against the allocator state that caused the crash).
void CrashDumpPreresolveDir();

// Path of the crash file opened by the last CrashDumpBegin ("" when none or
// already closed).
const char *LastCrashDumpPath();

// Emitters implemented next to the state they report:
//   gc.cc - the faulting thread's last slab operation, thread-cache lens and
//           bucket heads (EmitSlabCrashTrace), and the GC round ring plus
//           slab-integrity bust history (EmitGcRoundCrashTrace).
//   vm.cc - the crashing thread's active coroutine frame snapshot
//           (EmitVmFrameCrashTrace).
void EmitSlabCrashTrace();
void EmitGcRoundCrashTrace();
void EmitSweepLiveCrashTrace();
void EmitVmFrameCrashTrace();
// Full free-ring history of one node: every recorded free of `node` across
// the whole 64-entry ring (the generic replay prints only the newest 16),
// with the release path and timestamp of each occurrence - the double-free /
// premature-release classification needs the victim's COMPLETE history.
void EmitVictimFreeHistory(uint64_t node);
// In-process pc attribution via dladdr: nearest exported symbol + offset +
// module basename, resolved against the EXACT running binary. Removes the
// offline-symbolization failure mode where a rebuilt binary silently maps
// old dump pcs onto wrong functions. Signal-context tolerant (dladdr takes
// the dyld lock; the other dump steps already assume a quiesced heap).
void CrashDumpSymbolizePc(uintptr_t pc, char *out, size_t cap);
// Ingests the ASan runtime report of THIS process (<dump dir>/asan.<pid>,
// produced by the binary's __asan_default_options log_path default) into the
// dump, verbatim between markers, capped at 64 KB. The report carries the
// error type, the faulting access and the full free/alloc stacks - evidence
// that dies with stderr otherwise. Prints a "(none)" line when absent.
void EmitAsanReportIfAny();
// Cycle-collector island verdict ring replay (always-on breadcrumbs recorded
// by RecordCycleIsland): every recent trial-deletion round that selected a
// non-empty island, with member count, reclamation verdict and up to three
// module-namespace members' exact liveness-math inputs (rc, internal edges,
// claimed flag). A wrongful reclamation of a live module graph is visible in
// the dump directly - no reproduction, no env flag.
void EmitCycleIslandCrashTrace();

}  // namespace lang::vm
