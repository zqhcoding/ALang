#ifndef AL_CLI_SANDBOX_H_
#define AL_CLI_SANDBOX_H_

#include <string>
#include <vector>

namespace lang {
namespace cli {

struct SandboxPolicy {
  int version{1};
  std::vector<std::string> fsRead;
  std::vector<std::string> fsWrite;
  std::vector<std::string> fsDeny;
  std::vector<std::string> execAllow;
  std::string net{"none"};
  bool display{false};
};

// Parse the versioned JSON policy file. Returns false with a diagnostic on
// malformed input or unsupported constraints.
bool LoadSandboxPolicy(const std::string &path, SandboxPolicy *out, std::string *error);

// Apply the policy to the current process before any script code runs.
// Returns false when the platform cannot enforce the requested policy; the
// caller must exit instead of falling back to an unsandboxed run.
bool ApplySandboxPolicy(const SandboxPolicy &policy, std::string *error);

// Source location / event helper for startup sandbox failures.
std::string SandboxStatusJson(const char *status, const std::string &detail);

// Backend name for the running platform ("seatbelt", "landlock", ...).
std::string SandboxBackendName();

// Build the normalized sandbox summary embedded in policy_effective.
std::string SandboxSummaryJson(const SandboxPolicy &policy, const std::string &backend, const std::string &status);

// Write one schema-versioned JSONL event before a VM exists.
void WriteStartupEvent(int fd, const char *type, const std::string &errorCode, const std::string &detailsJson);

#if defined(_WIN32)
// True when this process runs inside an AppContainer token. The sandboxed
// child verifies this before running any script code: a --sandbox-os request
// without the container token is a fail-closed condition, whatever the
// environment says.
bool IsAppContainerProcess();

// Grants the policy's paths to the sandbox identity and relaunches this
// executable inside the AppContainer with the same command line (the event
// channel is handed over as an inheritable Win32 handle). Returns the child
// process exit code, or -1 with a diagnostic when the launcher cannot run
// the policy; the caller exits instead of running unsandboxed.
int RunSandboxLauncher(const std::string &policyPath, const std::string &scriptPath, int eventFd, int argc, char **argv,
                       std::string *error);
#endif

}  // namespace cli
}  // namespace lang

#endif  // AL_CLI_SANDBOX_H_
