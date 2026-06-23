class Test {
    x = 0
    y = 0
    function test() {
        this.x, this.y = [10, 20]
        return x + y
    }
}

t = Test()
r = t.test()
assert(r == 30)

<: "PASS: bare-name read after multi-assign with this. targets works\n"
