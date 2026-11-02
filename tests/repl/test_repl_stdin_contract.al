#!al
# Guard: the REPL loop must consume readLine() per the SPEC 15.2 contract.
#
# Current behavior (RED): repl/repl_core/core.al treats the readLine() result
# as a bare line, but readLine() keeps the line terminator (\n / \r\n) and
# maps EOF to void. Observed consequences:
#   - command dispatch (IsReplCommand, repl/repl_core/commands.al:
#     exact-match against "/quit" & co) never matches a terminated line, so
#     every command falls through to eval(inputStr) at core.al:84 and dies
#     on the Div token;
#   - the empty-line check inputStr.len == 0 (core.al:72) never fires (an
#     empty line arrives as "\n") and eval("\n") displays "=> <unknown>";
#   - at EOF readLine() returns void and inputStr.len throws TypeError, so
#     the REPL crashes on stdin exhaustion instead of exiting gracefully.
#
# Expected after fix: /quit dispatches as a command and the loop exits with
# the Goodbye message; an empty line followed by EOF ends the loop without a
# crash and without eval'ing the terminator-kept line.
import os
import fs
import sys
import time

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

tmpRoot = os.getEnv("TMPDIR")
if tmpRoot == void || tmpRoot == "" {
    tmpRoot = os.getEnv("TEMP")
    if tmpRoot == void || tmpRoot == "" {
        tmpRoot = "/tmp"
    }
}
inputPath = tmpRoot + "/al_repl_stdin_contract_" + str(time.timeMs()) + ".txt"

# Case 1: /quit must dispatch as a command and exit gracefully.
fs.writeFile(inputPath, "/quit\n")
out = os.popen("\"" + ALBIN + "\" repl/repl.al < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(out.contains("Goodbye from ALang REPL!"),
       "REPL /quit did not dispatch as a command (fell through to eval); output:\n" + out)

# Case 2: an empty line plus EOF must end the loop without a crash and
# without eval'ing the terminator-kept line.
fs.writeFile(inputPath, "\n")
out2 = os.popen("\"" + ALBIN + "\" repl/repl.al < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(!out2.contains("TypeError"),
       "REPL crashed on empty input / EOF (readLine void hit .len); output:\n" + out2)
assert(!out2.contains("can not handle token"),
       "REPL eval'd the terminator-kept empty line; output:\n" + out2)

<: "test_repl_stdin_contract: PASS\n"
