# Large file test for cache performance

function Helper1(x) { return x + 1 }
function Helper2(x) { return x * 2 }
function Helper3(x) { return x - 3 }
function Helper4(x) { return x / 4 }
function Helper5(x) { return x % 5 }

function Process(val) {
    a = Helper1(val)
    b = Helper2(a)
    c = Helper3(b)
    d = Helper4(c)
    e = Helper5(d)
    return e
}

# Main test
result = Process(100)
<: %"Result: {result}\n"
