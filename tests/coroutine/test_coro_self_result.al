#!al
# Test: a running coroutine must not be able to observe its own .result.
#
# .result on a non-DONE coroutine drives RunCoroUntilDone. When the handle
# is the currently RUNNING coroutine (self-reference through an attribute,
# e.g. self.h was set to co self.run()), the nested call re-enters
# RunCoroSlice for an already-running frame: the live stack is swapped out
# mid-execution and the coroutine resumes on the wrong stack - corruption.
# The access must fail with a catchable RuntimeError instead.

class SelfResult {
    function run() {
        return self.h.result
    }
}

function MainScenario() {
    s = SelfResult()
    s.h = co s.run()
    caught = false
    message = ""
    try {
        r = s.h.result
        message = "no error, result: " + str(r)
    } catch e {
        caught = true
        message = e.message
    }
    assert(caught, %"self .result access while running must raise, got: {message}")
    assert(s.h.state == "done", %"coroutine must still finish cleanly, got: {s.h.state}")
}

MainScenario()
<: "self result guard tests passed"
