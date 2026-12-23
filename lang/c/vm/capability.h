// Capability gate policy (execution governance for agent-run scripts,
// design/ai_safety_plan.md). The allow-side policy is host-injected at
// startup (never read from environment variables after construction) and
// consulted at the native-module call boundary plus the gated builtins.
// Script code may only NARROW the effective policy at runtime through the
// capability module (revoke, quota/timeouts ceilings); every access to the
// policy takes the VM's capability mutex so narrowing from one M:N worker
// never races a check on another.
#ifndef AL_VM_CAPABILITY_H_
#define AL_VM_CAPABILITY_H_

#include <string>
#include <vector>

namespace lang {
namespace vm {

// Capability categories. Names render into CapabilityError attributes and
// audit lines ("fs.write", "net.connect", ...).
enum class CapabilityKind {
  FsRead,
  FsWrite,
  NetConnect,
  NetListen,
  EnvRead,
  EnvWrite,
  Spawn,        // os.system/popen/spawn, pty.spawn, os.kill
  NativeLoad,   // dlopen of a native module
  Eval,         // eval/exec/reload/debug.printExpr
  Signal,       // signal.enableSignals/waitSignal
  ExitHandler,  // registerExitHandler
  Terminal,     // setRawMode/feedInput/readRaw
  GcCollect,    // gc.collect("cycle"/"full")
};

enum class CapabilityDecision { Allow, Deny, Audit };

const char *CapabilityKindName(CapabilityKind kind);

// Script-facing quota ceilings for the runtime narrowing API
// (capability.setQuota). Each maps to a --max-* startup flag; 0 means
// unlimited. Ceilings are lower-only at runtime (CAS-monotonic).
enum class RuntimeQuota { OutputBytes, FsWriteBytes, Coroutines, HeapBytes };

// Path prefix and host rules are match lists; deny entries always win.
struct CapabilityPolicy {
  bool enabled{false};    // gate mode active (--permission / --agent)
  bool auditMode{false};  // record violations instead of denying
  bool allowAll{false};   // -A escape valve: grant everything

  // Direction-split allow grants. The bare legacy flags (--allow-fs,
  // --allow-net, --allow-env) grant BOTH directions and, with no value, the
  // whole domain; the direction flags fill only their own side. Deny lists
  // are shared across directions and always win.
  bool fsAll{false};                      // bare --allow-fs: both directions, whole fs
  bool fsReadAll{false};                  // bare --allow-fs-read: whole fs readable
  bool fsWriteAll{false};                 // bare --allow-fs-write: whole fs writable
  std::vector<std::string> fsReadPaths;   // canonical dir prefixes (allow, read)
  std::vector<std::string> fsWritePaths;  // canonical dir prefixes (allow, write)
  std::vector<std::string> fsDenyPaths;   // canonical dir prefixes (deny, both)

  bool netAll{false};                        // bare --allow-net: connect+listen, all hosts
  bool netConnectAll{false};                 // bare --allow-net-connect: all hosts connectable
  bool netListenAll{false};                  // bare --allow-net-listen: all hosts listenable
  std::vector<std::string> netConnectHosts;  // exact host or ".suffix" (allow, connect)
  std::vector<std::string> netListenHosts;   // exact host or ".suffix" (allow, listen)

  bool envAll{false};                      // bare --allow-env: read+write, all variables
  bool envReadAll{false};                  // bare --allow-env-read: all variables readable
  bool envWriteAll{false};                 // bare --allow-env-write: all variables writable
  std::vector<std::string> envReadNames;   // exact variable names (allow, read)
  std::vector<std::string> envWriteNames;  // exact variable names (allow, write)

  // Revocation lists (capability.revoke): checked BEFORE the
  // enabled gate so a revoke narrows ungated runs too. Deny always wins.
  std::vector<std::string> netDenyHosts;
  std::vector<std::string> envDenyNames;
  std::vector<std::string> nativeDenyModules;  // exact module names (deny)
  std::vector<CapabilityKind> revokedToggles;

  bool spawnAllow{false};
  // Executable rules for restricted process creation: path rules match the
  // canonical resolved executable, name rules match its basename. Denies win
  // over allows; the bare --allow-run flag stays the legacy allow-all form.
  std::vector<std::string> runAllowPaths;
  std::vector<std::string> runAllowNames;
  std::vector<std::string> runDenyPaths;
  std::vector<std::string> runDenyNames;
  bool nativeAll{false};
  std::vector<std::string> nativeModules;  // exact module names (allow)
  bool evalAllow{false};
  bool signalAllow{false};
  bool exitHandlerAllow{false};
  bool terminalAllow{false};
  bool gcCollectAllow{false};
  // --no-eval solo mode: the gate is on for eval only -- the resource
  // doors (fs/net/env/spawn/native) stay open so a caller can kill the
  // dynamic-evaluation surface without adopting the full deny-by-default
  // posture.
  bool doorsOpen{false};
};

}  // namespace vm
}  // namespace lang

#endif  // AL_VM_CAPABILITY_H_
