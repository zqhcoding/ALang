#!al
# Test class inheritance: class Child(Parent)

function TestBasicInheritance() {
  <: "Test basic inheritance:\n"

  class Parent {
    BaseVal = 100

    function BaseMethod() {
      return this.BaseVal
    }
  }

  class Child(Parent) {
    ExtraVal = 50

    function combined() {
      return this.BaseVal + this.ExtraVal
    }
  }

  c = Child()
  <: %"  c.base_val = {c.BaseVal}\n"
  <: %"  c.extra_val = {c.ExtraVal}\n"

  result = c.BaseMethod()
  <: %"  c.base_method() = {result}\n"

  assert(c.BaseVal == 100 && c.ExtraVal == 50 && result == 100)
  if c.BaseVal == 100 && c.ExtraVal == 50 && result == 100 {
    <: "  PASS: basic inheritance\n"
  }
}

function TestMultiLevelInheritance() {
  <: "\nTest multi-level inheritance:\n"

  class GrandParent {
    GpVal = 10
  }

  class Parent(GrandParent) {
    PVal = 20
  }

  class Child(Parent) {
    CVal = 30
  }

  c = Child()
  <: %"  c.gp_val = {c.GpVal}\n"
  <: %"  c.PVal = {c.PVal}\n"
  <: %"  c.c_val = {c.CVal}\n"

  assert(c.GpVal == 10 && c.PVal == 20 && c.CVal == 30)
  if c.GpVal == 10 && c.PVal == 20 && c.CVal == 30 {
    <: "  PASS: multi-level inheritance\n"
  }
}

function TestMethodOverride() {
  <: "\nTest method override:\n"

  class Base {
    function compute() {
      return 100
    }
  }

  class Derived(Base) {
    function compute() {
      return 200
    }
  }

  b = Base()
  <: %"  b.compute() = {b.compute()}\n"

  d = Derived()
  <: %"  d.compute() = {d.compute()}\n"

  assert(b.compute() == 100 && d.compute() == 200)
  if b.compute() == 100 && d.compute() == 200 {
    <: "  PASS: method override\n"
  }
}

function TestInheritanceWithNewAttrs() {
  <: "\nTest inheritance adding attributes:\n"

  class Animal {
    name = ""
  }

  class Dog(Animal) {
    breed = ""
    BarkVolume = 5
  }

  d = Dog()
  d.name = "Rex"
  d.breed = "Labrador"

  <: %"  d.name = {d.name}\n"
  <: %"  d.breed = {d.breed}\n"
  <: %"  d.bark_volume = {d.BarkVolume}\n"

  assert(d.name == "Rex" && d.breed == "Labrador" && d.BarkVolume == 5)
  if d.name == "Rex" && d.breed == "Labrador" && d.BarkVolume == 5 {
    <: "  PASS: inheritance adding attributes\n"
  }
}

function TestParentMethodCall() {
  <: "\nTest parent class method call:\n"

  class Base {
    BaseVal = 100

    function BaseMethod() {
      return this.BaseVal + 10
    }
  }

  class Derived(Base) {
    BaseVal = 200  # Override parent attribute

    function BaseMethod() {
      return this.BaseVal + 20  # Different implementation
    }

    function CallParentMethod() {
      # Call parent's method directly - uses this's attributes
      # this.BaseVal is 200 (Derived's override), so result is 200 + 10 = 210
      return Base.BaseMethod()
    }
  }

  d = Derived()
  <: %"  d.base_val = {d.BaseVal}\n"
  <: %"  d.base_method() = {d.BaseMethod()}\n"
  <: %"  d.call_parent_method() = {d.CallParentMethod()}\n"

  # d.BaseMethod() uses Derived's implementation: 200 + 20 = 220
  # Base.BaseMethod() uses Base's implementation with d's attribute: 200 + 10 = 210
  assert(d.BaseVal == 200 && d.BaseMethod() == 220 && d.CallParentMethod() == 210)
  if d.BaseVal == 200 && d.BaseMethod() == 220 && d.CallParentMethod() == 210 {
    <: "  PASS: parent method call\n"
  }
}

function TestMultipleInheritance() {
  <: "\nTest multiple inheritance:\n"

  class A {
    AVal = 1

    function MethodA() {
      return this.AVal
    }

    function common() {
      return "A"
    }
  }

  class B {
    BVal = 2

    function MethodB() {
      return this.BVal
    }

    function common() {
      return "B"
    }
  }

  class C(A, B) {
    CVal = 3

    function combined() {
      return this.AVal + this.BVal + this.CVal
    }
  }

  c = C()
  <: %"  c.a_val = {c.AVal}\n"
  <: %"  c.b_val = {c.BVal}\n"
  <: %"  c.c_val = {c.CVal}\n"

  <: %"  c.method_a() = {c.MethodA()}\n"
  <: %"  c.method_b() = {c.MethodB()}\n"

  # Method resolution: left-to-right (A first, then B)
  <: %"  c.common() = {c.common()}\n"

  <: %"  c.combined() = {c.combined()}\n"

  assert(c.AVal == 1 && c.BVal == 2 && c.CVal == 3)
  if c.AVal == 1 && c.BVal == 2 && c.CVal == 3 {
    <: "  PASS: multiple inheritance attributes\n"
  }

  assert(c.MethodA() == 1 && c.MethodB() == 2)
  if c.MethodA() == 1 && c.MethodB() == 2 {
    <: "  PASS: multiple inheritance methods\n"
  }

  assert(c.common() == "A")
  if c.common() == "A" {
    <: "  PASS: MRO left-to-right (A.common wins)\n"
  }

  assert(c.combined() == 6)
  if c.combined() == 6 {
    <: "  PASS: combined method\n"
  }
}

function TestMultipleInheritanceParentCall() {
  <: "\nTest multiple inheritance parent method call:\n"

  class X {
    XVal = 10

    function GetX() {
      return this.XVal
    }
  }

  class Y {
    YVal = 20

    function GetY() {
      return this.YVal
    }
  }

  class Z(X, Y) {
    ZVal = 30

    function GetParentX() {
      return X.GetX()
    }

    function GetParentY() {
      return Y.GetY()
    }
  }

  z = Z()
  <: %"  z.x_val = {z.XVal}\n"
  <: %"  z.y_val = {z.YVal}\n"
  <: %"  z.z_val = {z.ZVal}\n"

  <: %"  z.get_parent_x() = {z.GetParentX()}\n"
  <: %"  z.get_parent_y() = {z.GetParentY()}\n"

  assert(z.XVal == 10 && z.YVal == 20 && z.ZVal == 30)
  if z.XVal == 10 && z.YVal == 20 && z.ZVal == 30 {
    <: "  PASS: Z inherits from X and Y\n"
  }

  assert(z.GetParentX() == 10 && z.GetParentY() == 20)
  if z.GetParentX() == 10 && z.GetParentY() == 20 {
    <: "  PASS: call specific parent methods\n"
  }
}

<: "=== Class Inheritance Tests ===\n"
TestBasicInheritance()
TestMultiLevelInheritance()
TestMethodOverride()
TestInheritanceWithNewAttrs()
TestParentMethodCall()
TestMultipleInheritance()
TestMultipleInheritanceParentCall()
<: "\n=== All Tests Completed ===\n"