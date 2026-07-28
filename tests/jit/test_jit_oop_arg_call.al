class Holder {
    val = 0
    function GetInt() { return val }
    function Set(v) {
        val = v
        return val
    }
}
h = Holder()
h.Set(5)
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + h.GetInt()
    i = i + 1
}
assert(sum == 5 * n)
h.Set(10)
sum = 0
i = 0
while i < n {
    sum = sum + h.GetInt()
    i = i + 1
}
assert(sum == 10 * n)
<: sum