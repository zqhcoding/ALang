// `al run` subcommand: structured execution output for agent hosts.
#ifndef AL_CLI_RUN_CMD_H_
#define AL_CLI_RUN_CMD_H_

namespace lang {
namespace cli {

// al run [--json] <script.al> [args...]: diagnostics + streams + exit code
// + duration + capability-audit events in one machine-readable envelope.
// Returns the process exit code (0 = ok).
int RunRunCommand(int argc, char **argv);

}  // namespace cli
}  // namespace lang

#endif  // AL_CLI_RUN_CMD_H_
