#!al
# Guard: the REPL loop must consume readLine() per the contract.
#
# readLine() keeps the line terminator and maps EOF to void, so the REPL core
# must strip the terminator before dispatch. Before the fix the raw line
# broke everything downstream:
#   - command dispatch (IsReplCommand, repl/repl_core/commands.al:
#     exact-match against "/quit" & co) never matches a terminated line, so
# every command fell through to eval(inputStr) at core.al:84 and died
#     on the Div token;
# - the empty-line check inputStr.len == 0 (core.al:72) never fired (an
# empty line arrives as "\n") and eval("\n") displayed "=> <unknown>";
# - at EOF readLine() returns void and inputStr.len threw TypeError, so
# the REPL crashed on stdin exhaustion instead of exiting gracefully.
#
# The contract: /quit dispatches as a command and the loop exits with
# the Goodbye message; an empty line followed by EOF ends the loop without a
# crash and without eval'ing the terminator-kept line.
# The REPL is spawned through the shipped entry (`al` with no script argument
# resolves the stdlib module bin/../lib/repl; the piped-stdin shape covers the
# non-tty fallback the interactive tty editor must preserve).
import os
import fs
import sys
import time

ALBIN = void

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
out = os.popen("\"" + ALBIN + "\" < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(out.contains("Goodbye from ALang REPL!"),
       "REPL /quit did not dispatch as a command (fell through to eval); output:\n" + out)

# Case 2: an empty line plus EOF must end the loop without a crash and
# without eval'ing the terminator-kept line.
fs.writeFile(inputPath, "\n")
out2 = os.popen("\"" + ALBIN + "\" < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(!out2.contains("TypeError"),
       "REPL crashed on empty input / EOF (readLine void hit .len); output:\n" + out2)
assert(!out2.contains("can not handle token"),
       "REPL eval'd the terminator-kept empty line; output:\n" + out2)

<: "test_repl_stdin_contract: PASS\n"
