#!al
# Mirror of the SPEC 20.12 inherited policy channel: the broker address
# travels with the baseline, and a grant whose path contains whitespace is
# quoted in the channel and read back as one option by the nested run.
import gov_util
import os

bin = gov_util.SysExec()
guard = gov_util.EntryDir() + "/../../../cli/test_cli_inherit_quoted_grant.al"
out = os.popen("\"" + bin + "\" \"" + guard + "\" 2>&1")
assert(out.find("PASS cli inherited channel quoted grant") >= 0, "inherited channel guard failed: " + out)
print("PASS: verification inherited channel")
