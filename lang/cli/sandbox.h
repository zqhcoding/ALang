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

}  // namespace cli
}  // namespace lang

#endif  // AL_CLI_SANDBOX_H_
