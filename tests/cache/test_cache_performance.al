# Large file test for cache performance

function helper1(x) { return x + 1 }
function helper2(x) { return x * 2 }
function helper3(x) { return x - 3 }
function helper4(x) { return x / 4 }
function helper5(x) { return x % 5 }

function process(val) {
    a = helper1(val)
    b = helper2(a)
    c = helper3(b)
    d = helper4(c)
    e = helper5(d)
    return e
}

# Main test
result = process(100)
<: f"Result: {result}\n"
