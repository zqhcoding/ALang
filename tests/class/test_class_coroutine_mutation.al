# Test: coroutine class method mutation visibility
# Class instances are objects by reference, so `this` inside a coroutine
# method should reference the same object as the module-level singleton.

class CoroutineState {
    state = {"flag": false, "count": 0}
    num = 0

    method IsDone() { return state["flag"] }
    method GetCount() { return state["count"] }
    method GetNum() { return num }
    method Run() {
        state["flag"] = false
        i = 0
        while i < 5 {
            state["count"] = state["count"] + 1
            num = num + 1
            i = i + 1
        }
        state["flag"] = true
    }
}

cs = CoroutineState()
handle = co cs.Run()
handle.result

assert(cs.IsDone() == true, "coroutine should complete")
c = cs.GetCount()
assert(c == 5, "main thread should see coroutine's dict mutations: count=" + str(c))
n = cs.GetNum()
assert(n == 5, "main thread should see coroutine's primitive attr mutations: num=" + str(n))

<: "All coroutine class mutation tests passed."
