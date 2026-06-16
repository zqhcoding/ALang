# Test 5: throw statement inside coroutine
function Test() {
    throw "my err msg"
}

c = co Test()
<: c.result
