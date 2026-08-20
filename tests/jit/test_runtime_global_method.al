#!al
import runtime_global_helper

function TestRuntimeGlobalMethod() {
    sum = 0
    i = 0
    while i < 1500 {
        sum = sum + runtime_global_helper.AddExpanded(i, 1)
        i = i + 1
    }
    return sum
}

result = TestRuntimeGlobalMethod()
assert(result == 1305750)
<: result
