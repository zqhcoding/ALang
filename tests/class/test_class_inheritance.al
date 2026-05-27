#!al
# Test class inheritance: class Child(Parent)

function test_basic_inheritance() {
  <: "Test basic inheritance:\n"

  class Parent {
    base_val = 100

    function base_method() {
      return this.base_val
    }
  }

  class Child(Parent) {
    extra_val = 50

    function combined() {
      return this.base_val + this.extra_val
    }
  }

  c = Child()
  <: %"  c.base_val = {c.base_val}\n"
  <: %"  c.extra_val = {c.extra_val}\n"

  result = c.base_method()
  <: %"  c.base_method() = {result}\n"

  assert(c.base_val == 100 && c.extra_val == 50 && result == 100)
  if c.base_val == 100 && c.extra_val == 50 && result == 100 {
    <: "  PASS: basic inheritance\n"
  }
}

function test_multi_level_inheritance() {
  <: "\nTest multi-level inheritance:\n"

  class GrandParent {
    gp_val = 10
  }

  class Parent(GrandParent) {
    p_val = 20
  }

  class Child(Parent) {
    c_val = 30
  }

  c = Child()
  <: %"  c.gp_val = {c.gp_val}\n"
  <: %"  c.p_val = {c.p_val}\n"
  <: %"  c.c_val = {c.c_val}\n"

  assert(c.gp_val == 10 && c.p_val == 20 && c.c_val == 30)
  if c.gp_val == 10 && c.p_val == 20 && c.c_val == 30 {
    <: "  PASS: multi-level inheritance\n"
  }
}

function test_method_override() {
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

function test_inheritance_with_new_attrs() {
  <: "\nTest inheritance adding attributes:\n"

  class Animal {
    name = ""
  }

  class Dog(Animal) {
    breed = ""
    bark_volume = 5
  }

  d = Dog()
  d.name = "Rex"
  d.breed = "Labrador"

  <: %"  d.name = {d.name}\n"
  <: %"  d.breed = {d.breed}\n"
  <: %"  d.bark_volume = {d.bark_volume}\n"

  assert(d.name == "Rex" && d.breed == "Labrador" && d.bark_volume == 5)
  if d.name == "Rex" && d.breed == "Labrador" && d.bark_volume == 5 {
    <: "  PASS: inheritance adding attributes\n"
  }
}

function test_parent_method_call() {
  <: "\nTest parent class method call:\n"

  class Base {
    base_val = 100

    function base_method() {
      return this.base_val + 10
    }
  }

  class Derived(Base) {
    base_val = 200  # Override parent attribute

    function base_method() {
      return this.base_val + 20  # Different implementation
    }

    function call_parent_method() {
      # Call parent's method directly - uses this's attributes
      # this.base_val is 200 (Derived's override), so result is 200 + 10 = 210
      return Base.base_method()
    }
  }

  d = Derived()
  <: %"  d.base_val = {d.base_val}\n"
  <: %"  d.base_method() = {d.base_method()}\n"
  <: %"  d.call_parent_method() = {d.call_parent_method()}\n"

  # d.base_method() uses Derived's implementation: 200 + 20 = 220
  # Base.base_method() uses Base's implementation with d's attribute: 200 + 10 = 210
  assert(d.base_val == 200 && d.base_method() == 220 && d.call_parent_method() == 210)
  if d.base_val == 200 && d.base_method() == 220 && d.call_parent_method() == 210 {
    <: "  PASS: parent method call\n"
  }
}

function test_multiple_inheritance() {
  <: "\nTest multiple inheritance:\n"

  class A {
    a_val = 1

    function method_a() {
      return this.a_val
    }

    function common() {
      return "A"
    }
  }

  class B {
    b_val = 2

    function method_b() {
      return this.b_val
    }

    function common() {
      return "B"
    }
  }

  class C(A, B) {
    c_val = 3

    function combined() {
      return this.a_val + this.b_val + this.c_val
    }
  }

  c = C()
  <: %"  c.a_val = {c.a_val}\n"
  <: %"  c.b_val = {c.b_val}\n"
  <: %"  c.c_val = {c.c_val}\n"

  <: %"  c.method_a() = {c.method_a()}\n"
  <: %"  c.method_b() = {c.method_b()}\n"

  # Method resolution: left-to-right (A first, then B)
  <: %"  c.common() = {c.common()}\n"

  <: %"  c.combined() = {c.combined()}\n"

  assert(c.a_val == 1 && c.b_val == 2 && c.c_val == 3)
  if c.a_val == 1 && c.b_val == 2 && c.c_val == 3 {
    <: "  PASS: multiple inheritance attributes\n"
  }

  assert(c.method_a() == 1 && c.method_b() == 2)
  if c.method_a() == 1 && c.method_b() == 2 {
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

function test_multiple_inheritance_parent_call() {
  <: "\nTest multiple inheritance parent method call:\n"

  class X {
    x_val = 10

    function get_x() {
      return this.x_val
    }
  }

  class Y {
    y_val = 20

    function get_y() {
      return this.y_val
    }
  }

  class Z(X, Y) {
    z_val = 30

    function get_parent_x() {
      return X.get_x()
    }

    function get_parent_y() {
      return Y.get_y()
    }
  }

  z = Z()
  <: %"  z.x_val = {z.x_val}\n"
  <: %"  z.y_val = {z.y_val}\n"
  <: %"  z.z_val = {z.z_val}\n"

  <: %"  z.get_parent_x() = {z.get_parent_x()}\n"
  <: %"  z.get_parent_y() = {z.get_parent_y()}\n"

  assert(z.x_val == 10 && z.y_val == 20 && z.z_val == 30)
  if z.x_val == 10 && z.y_val == 20 && z.z_val == 30 {
    <: "  PASS: Z inherits from X and Y\n"
  }

  assert(z.get_parent_x() == 10 && z.get_parent_y() == 20)
  if z.get_parent_x() == 10 && z.get_parent_y() == 20 {
    <: "  PASS: call specific parent methods\n"
  }
}

<: "=== Class Inheritance Tests ===\n"
test_basic_inheritance()
test_multi_level_inheritance()
test_method_override()
test_inheritance_with_new_attrs()
test_parent_method_call()
test_multiple_inheritance()
test_multiple_inheritance_parent_call()
<: "\n=== All Tests Completed ===\n"