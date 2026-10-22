#!al
# Parked-stack residue guard (AL_DEPTH_TRACE audit): a coroutine that parks
# right after an exception unwind must not freeze dead frames into hf->stack.
# PopFrame rewinds frameDepth_ without clearing the vector entries above it
# (frame reuse design), so an unwind that jumped several frames leaves their
# vars/slots in place; parking at the shallower depth would freeze that
# residue into the parked stack - the mark walk then pins those references
# every cycle and the resume-side stale-frame audit re-detects the same
# frames forever (downstream shape: 92% of a 29MB stderr, exit-time drain
# churning for minutes).
#
# The child reproduces the producer shape (deep throw, catch, park inside
# the handler, repeat) on the main coroutine and on 8 spawned coroutines.
# This driver runs the child under AL_DEPTH_TRACE=1 and asserts the audit
# stays silent (the park-time residue sweep clears the frames before they
# freeze) and the child's own functional asserts passed.

import os
import sys
import fs

childLines = [
    "#!al",
    "# Parked-stack residue child: deep-throw/catch with a park inside the",
    "# catch handler. Unwound frames stay above the catch depth until the",
    "# next establish reuses them - parking must sweep them, not freeze them.",
    "",
    "import time",
    "",
    "function deepThrow(n, acc) {",
    "    acc.append(n)",
    "    if n <= 0 {",
    "        d = acc.len",
    "        throw Exception(%\"boom-{d}\")",
    "    }",
    "    return deepThrow(n - 1, acc)",
    "}",
    "",
    "rounds = 0",
    "while rounds < 20 {",
    "    acc = []",
    "    caught = \"\"",
    "    try {",
    "        deepThrow(7, acc)",
    "    } catch e {",
    "        caught = e.message",
    "        time.sleep(0)",
    "    }",
    "    assert(caught == \"boom-8\", %\"round-{rounds} caught={caught}\")",
    "    assert(acc.len == 8, %\"round-{rounds} accLen={acc.len}\")",
    "    rounds += 1",
    "}",
    "",
    "wg = waitGroup()",
    "wg.add(8)",
    "ci = 0",
    "while ci < 8 {",
    "    co function() {",
    "        c = 0",
    "        while c < 10 {",
    "            a2 = []",
    "            msg = \"\"",
    "            try {",
    "                deepThrow(5, a2)",
    "            } catch e2 {",
    "                msg = e2.message",
    "                time.sleep(0)",
    "            }",
    "            assert(msg == \"boom-6\", %\"coro caught={msg}\")",
    "            assert(a2.len == 6, %\"coro accLen={a2.len}\")",
    "            c += 1",
    "        }",
    "        wg.done()",
    "    }",
    "    ci += 1",
    "}",
    "wg.wait()",
    "",
    "<: \"CHILD-PASS park-stack-residue\""
]

tmpBase = os.getEnv("TMPDIR")
if tmpBase == void || tmpBase == "" {
    tmpBase = os.getEnv("TEMP")
}
if tmpBase == void || tmpBase == "" {
    tmpBase = "/tmp"
}
childPath = tmpBase + "/al_park_stack_residue_child.al"
fs.writeFile(childPath, childLines.join("\n") + "\n")

os.setEnv("AL_DEPTH_TRACE", "1")
out = os.popen(sys.executable + " " + childPath + " 2>&1", "r")
os.unsetEnv("AL_DEPTH_TRACE")

assert(out.find("CHILD-PASS") >= 0, "child did not pass:\n" + out)
for line : out.split("\n") {
    assert(line.find("[DEPTH]") < 0, "parked-stack residue detected: " + line)
}

<: "PASS test_co_park_stack_residue"
