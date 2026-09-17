function Spin() {
    i = 0
    while i < 500000 {
        i = i + 1
    }
    return i
}
c1 = co Spin()
c2 = co Spin()
list = coroutines()
assert(type(list).name == "list", "coroutines returns list")
assert(list.len == 2, "two coroutines: " + str(list.len))
r1 = c1.wait(5000)
r2 = c2.wait(5000)
assert(r1 == 500000 && r2 == 500000, "results")
after = coroutines()
assert(after.len == 0, "drained: " + str(after.len))
<: "PASS coroutines"
