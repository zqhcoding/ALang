#!al
# Guard: REPL-level trailing-backslash line continuation (shell-style).
#
# The rule lives in the shared statement-assembly step of the REPL loop
# (stdlib/repl/repl_core/core.al), so the piped-stdin loop exercised here and
# the interactive editor path behave identically. Contracts:
#   - a line ending in an odd backslash run in plain code context strips the
#     backslash and joins the next physical line directly (the
#     backslash-newline pair is deleted before eval), and the ...> prompt
#     shows for the continuation;
#   - a stripped line that would otherwise look complete still fetches its
#     continuation (t = "x" \ must not eval before + "y" arrives);
#   - several joins assemble one statement inside brackets;
#   - a trailing backslash inside an unclosed string is string content: no
#     strip, the string keeps spanning physical lines per the language
#     contract (backslash and newline both stay in the value).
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
inputPath = tmpRoot + "/al_repl_backslash_join_" + str(time.timeMs()) + ".txt"

function RunReplSession(script) {
    fs.writeFile(inputPath, script)
    out = os.popen("\"" + ALBIN + "\" < \"" + inputPath + "\"", "r")
    fs.removeFile(inputPath)
    return out
}

# Case 1: the backslash line joins the next line and the statement
# evaluates; the ...> continuation prompt shows for the join.
out = RunReplSession("x = 1 + \\\n2\nx\n/quit\n")
assert(out.contains("=> 3"),
       "x = 1 + \\ joined with 2 must evaluate to 3; output:\n" + out)
assert(out.contains("...>"),
       "the joined statement must move the prompt to ...>; output:\n" + out)

# Case 2: several joins assemble one statement inside brackets.
out = RunReplSession("y = [1, 2, \\\n3, \\\n4, \\\n5]\ny.len\n/quit\n")
assert(out.contains("=> 5"),
       "y = [1, 2, \\ 3, \\ 4, \\ 5] must build a 5-element list; output:\n" + out)

# Case 3: the stripped line looks complete but the explicit join must still
# fetch the next line (a bare completeness check would eval `t = "x"` first
# and then choke on `+ "y"`).
out = RunReplSession("t = \"x\" \\\n+ \"y\"\nt.len\n/quit\n")
assert(out.contains("=> 2"),
       "t = \"x\" \\ joined with + \"y\" must give a string of length 2; output:\n" + out)

# Case 4: a trailing backslash inside an unclosed string is content - no
# strip, the string keeps spanning physical lines and the value keeps the
# backslash and the newline ("a\<newline>b" has length 4).
out = RunReplSession("s = \"a\\\nb\"\ns.len\n/quit\n")
assert(out.contains("=> 4"),
       "a trailing backslash inside a string must stay content (length 4); output:\n" + out)

<: "test_repl_backslash_join: PASS\n"
