class Multi {
    x = 0
    y = 0
    function AddA() {
        x += 1
        return x
    }
    function AddB() {
        y += 2
        return y
    }
    function Sum() { return x + y }
}
m = Multi()
n = 1500 : int
i = 0 : int
while i < n {
    a = m.AddA()
    b = m.AddB()
    i = i + 1
}
assert(m.Sum() == 1500 + 3000)
<: m.Sum()