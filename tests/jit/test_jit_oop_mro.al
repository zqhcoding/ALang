class A {
    function Foo() { return 1 }
    function Bar() { return 2 }
}
class B {
    function Foo() { return 10 }
    function Baz() { return 20 }
}
class C(A, B) {
    function Only() { return 100 }
}
c = C()
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + c.Foo() + c.Bar() + c.Baz() + c.Only()
    i = i + 1
}
# A.Foo=1, A.Bar=2, B.Baz=20, C.Only=100 => total per iter = 123
assert(sum == 123 * n)
<: sum