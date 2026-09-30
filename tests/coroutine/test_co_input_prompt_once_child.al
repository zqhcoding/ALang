#!al
# Helper child process for test_co_input_prompt_once.al.
#
# The main coroutine parks in input("P>"): the queue is empty at call time
# and stdin is a live pipe (sleep 5 |) so the event path is taken instead
# of the synchronous reader. A feeder coroutine then supplies the line via
# feedInput, which wakes the reader; the input instruction re-dispatches
# from its rewound pc. The prompt must be emitted exactly once - it is
# printed before the park, so re-running the whole instruction on wake
# would print it a second time.

import sys
import time

# Standalone runner guard: this script is a helper spawned by
# test_co_input_prompt_once.al with the "fed" argument. Run directly (no
# argument) it would park on real stdin, so it self-skips instead.
if sys.argv.len < 2 {
    <: "SKIP: helper child, run via test_co_input_prompt_once.al\n"
    exit(0)
}

function Feeder() {
    time.sleep(0.1)
    feedInput("hello")
}

co Feeder()
x = input("P>")
<: "GOT:" + x + "\n"
