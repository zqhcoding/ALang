class Test {
    val = 10
    function test(n) {
        this.val += n
        return val
    }
}

t = Test()
r = t.test(5)
assert(r == 15)

<: "PASS: bare-name read after this. augassign works\n"
