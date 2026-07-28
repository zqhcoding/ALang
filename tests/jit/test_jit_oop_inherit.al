class Base {
    function Get() { return 1 }
}
class Derived(Base) {
    function Get() { return 10 }
    function Only() { return 100 }
}
d = Derived()
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + d.Get() + d.Only()
    i = i + 1
}
assert(sum == (10 + 100) * n)
<: sum