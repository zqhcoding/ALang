# Test: co keyword with class instance methods.
#
# Previously (Bug): co inst.Method() failed with "object has no attribute 'Method'".
# Root cause: CompileCo compiled the method name as an attribute lookup
# (Inst_LoadAttr), which only searches attrs map, not method table.
# Fix: CompileCo detects ExprType_Attribute and emits [obj, "MethodName", args...]
# + Inst_Co. InstCo resolves SlotString via methodTable and binds 'this'.

class CoTestClass {
    state = {"done": false, "count": 0}
    method Run() {
        state["done"] = false
        i = 0
        while i < 5 {
            state["count"] = state["count"] + 1
            i = i + 1
        }
        state["done"] = true
    }
    method IsDone() { return state["done"] }
    method GetCount() { return state["count"] }
}

_inst = CoTestClass()

# Test 1: co on instance method
h = co _inst.Run()
h.result
assert(_inst.IsDone() == true, "co instance method should complete")
assert(_inst.GetCount() == 5, "co instance method should mutate state")
<: "PASS: co instance.Method() works"

# Test 2: co on module-level wrapper (works as before)
function WrapperRun() {
    extern _inst
    _inst.Run()
}

_inst.state = {"done": false, "count": 0}
h2 = co WrapperRun()
h2.result
assert(_inst.IsDone() == true, "module wrapper coroutine should complete")
assert(_inst.GetCount() == 5, "module wrapper coroutine should mutate state")
<: "PASS: co on module-level wrapper works"
