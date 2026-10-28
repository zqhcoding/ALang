#!al
# Coroutine root-shell completion: a spawned coroutine whose entry function
# returns immediately leaves only the zero-instruction CodeModule root shell
# on the frame stack. Every completion judgment must treat that shell as
# exhausted - the coroutine reaches DONE with its result instead of being
# re-driven through a zero-instruction redispatch loop (the frame-invariant
# bust family under scheduler stress). This guard pins the contract
# deterministically; the stress rounds amplify the scheduling window.

function payload(n) {
    return n * 2
}

results = []
i = 0
while i < 64 {
    results.append(co payload(i))
    i += 1
}

# Drain: every spawned coroutine must reach DONE with the correct result.
i = 0
while i < 64 {
    r = results[i].result
    assert(r == i * 2, "spawned coroutine " + str(i) + " result mismatch: " + str(r))
    assert(results[i].state == "done", "spawned coroutine " + str(i) + " must reach DONE, got: " + str(results[i].state))
    i += 1
}

# Immediate-return chains: nested spawn whose body spawns nothing else and
# returns void - the shell must complete without a result capture.
function voidBody() {
    return
}
v = co voidBody()
assert(v.result == void, "void-bodied spawn completes with void")
assert(v.state == "done", "void-bodied spawn reaches DONE")

print("test_co_root_shell_complete: PASS")
