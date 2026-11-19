// Capability gate policy (execution governance for agent-run scripts,
// design/ai_safety_plan.md). The policy is host-injected, immutable from
// script code (never read from environment variables after construction),
// and consulted at the native-module call boundary plus the gated builtins.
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
  Eval,         // eval/exec/debug.printExpr
  Signal,       // signal.enableSignals/waitSignal
  ExitHandler,  // registerExitHandler
  Terminal,     // setRawMode/feedInput/readRaw
  GcCollect,    // gc.collect("cycle"/"full")
};

enum class CapabilityDecision { Allow, Deny, Audit };

// Path prefix and host rules are match lists; deny entries always win.
struct CapabilityPolicy {
  bool enabled{false};    // gate mode active (--permission / --agent)
  bool auditMode{false};  // record violations instead of denying
  bool allowAll{false};   // -A escape valve: grant everything

  bool fsAll{false};
  std::vector<std::string> fsReadPaths;   // canonical dir prefixes (allow)
  std::vector<std::string> fsWritePaths;  // canonical dir prefixes (allow)
  std::vector<std::string> fsDenyPaths;   // canonical dir prefixes (deny)

  bool netAll{false};
  std::vector<std::string> netHosts;  // exact host or ".suffix" match

  bool envAll{false};
  std::vector<std::string> envNames;  // exact variable names

  // Revocation lists (capability.revoke; SPEC 20.9): checked BEFORE the
  // enabled gate so a revoke narrows ungated runs too. Deny always wins.
  std::vector<std::string> netDenyHosts;
  std::vector<std::string> envDenyNames;
  std::vector<CapabilityKind> revokedToggles;

  bool spawnAllow{false};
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
