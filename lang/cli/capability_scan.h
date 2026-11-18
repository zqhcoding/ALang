// `al --capability-scan` static capability pre-scan
// (design/ai_safety_plan.md section 7.2): walk the script's token stream (plus one
// level of sibling .al imports) and report the capability set the script
// needs, so an agent host can generate --allow-* arguments or a human can
// review before running. The scan over-approximates on purpose: a
// syntactically present module call counts as a capability requirement.

#ifndef AL_CLI_CAPABILITY_SCAN_H_
#define AL_CLI_CAPABILITY_SCAN_H_

namespace lang {
namespace cli {

// al --capability-scan <script.al> [more.al ...]: print a JSON capability
// manifest. Returns 0 on success (even when capabilities were found).
int RunCapabilityScan(int argc, char **argv);

}  // namespace cli
}  // namespace lang

#endif  // AL_CLI_CAPABILITY_SCAN_H_
