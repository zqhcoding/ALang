#!al
# Test: input(prompt) emits the prompt exactly once across a park, and the
# prompt write respects the cooperative stdout serialization.
#
# Spawns test_co_input_prompt_once_child.al with a live pipe on stdin (sleep 5
# keeps the pipe open without delivering data), so the child's input() call
# parks on the stdin watcher and is woken by its own feeder coroutine via
# feedInput. Before the fix the prompt was written straight to std::cout
# and the instruction re-dispatched from its rewound pc printed it again
# on every wake-retry; the captured output must contain exactly one "P>".
#
# POSIX only: the child's stdin is built with a shell pipeline. Windows
# keeps the console input path and skips this scenario.

import os
import sys

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (pipe stdin via shell pipeline)\n"
    exit(0)
}

selfPath = sys.argv[0]
parts = selfPath.split("/")
parts.pop(parts.len - 1)
childPath = parts.join("/") + "/test_co_input_prompt_once_child.al"

out = os.popen("sleep 5 | " + sys.executable + " " + childPath + " fed", "r")

assert(out.find("GOT:hello") >= 0, %"child did not read the fed line, got: {out}")
promptCount = out.split("P>").len - 1
assert(promptCount == 1, %"prompt must be emitted exactly once, got {promptCount} in: {out}")

<: "input prompt once tests passed\n"
