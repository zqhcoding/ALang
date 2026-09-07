#!al
#Inlined attr stores inside JIT traces : void setters whose bodies are pure
#enough to be inlined(LoadConst / LoadLocal / StoreAttr / Return), exercising the
#recorder's inlined-store obj-ref mapping for
#- int attrs and float attrs
#- small constants and Int47 - boundary(heap - boxed) constants
#- discarded void results(PopTop) and consumed void results
#(x = obj.VoidMethod() — the placeholder ref must stay valid)
#
#Regression shape : before the recorder fixes, the void - result placeholder was
#a nodeless ref whose id was reused by the next recorded node; consuming or
#storing through it produced a garbage obj register(abort or SEGV).
#The.jitoff marker runs this test a second time with-- jit = disable.

class BoxInt {
  v = 0

    function
    SetSmall(){self.v = 42}

  function SetBig(){self.v = 1788507643915805952}
}

bi = BoxInt() n = 0 : int while n < 3000 {bi.SetSmall() bi.SetBig() bi.SetSmall() n = n + 1} assert(bi.v == 42)

                                      class BoxFloat {
  f = 0.5

    function
    SetF(){self.f = 1.25}
}

bf = BoxFloat() m = 0 : int while m < 3000 {bf.SetF() m = m + 1} assert(bf.f == 1.25)
#Void result consumed by an assignment : the placeholder ref must behave.
                                        class Counter {
  hits = 0

    function
    Touch(){self.hits = self.hits + 1}
}

c = Counter() x = 0 k = 0 : int while k < 3000 {x = c.Touch() k = k + 1} assert(c.hits == 3000) assert(k == 3000)
#Consumed void result VALUE semantics : the interpreter yields Slot::Void()
#for a void method call, so the JIT must store exactly that — not an int 0
#(the old const - int placeholder made x == 0 under the JIT and void under
#the interpreter, a silent cross - mode divergence).
                                            assert(x == void) assert(type(x).name == "void")

#Two void calls interleaved with value flow(virtual - stack balance across
#placeholder pushes / pops).
                                              class Pair {
  a = 0 b = 0

    function
    SetA(v){self.a = v}

  function SetB(v) {
    self.b = v
  }
}

p = Pair()
t = 0 : int
while t < 2000 {
    p.SetA(t)
    p.SetB(t * 2)
    t = t + 1
}
assert(p.a == 1999)
assert(p.b == 3998)

<: "inline void setter tests passed"
