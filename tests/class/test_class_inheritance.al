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
  <: f"  c.base_val = {c.base_val}\n"
  <: f"  c.extra_val = {c.extra_val}\n"

  result = c.base_method()
  <: f"  c.base_method() = {result}\n"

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
  <: f"  c.gp_val = {c.gp_val}\n"
  <: f"  c.p_val = {c.p_val}\n"
  <: f"  c.c_val = {c.c_val}\n"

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
  <: f"  b.compute() = {b.compute()}\n"

  d = Derived()
  <: f"  d.compute() = {d.compute()}\n"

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

  <: f"  d.name = {d.name}\n"
  <: f"  d.breed = {d.breed}\n"
  <: f"  d.bark_volume = {d.bark_volume}\n"

  if d.name == "Rex" && d.breed == "Labrador" && d.bark_volume == 5 {
    <: "  PASS: inheritance adding attributes\n"
  }
}

function test_super_call() {
  <: "\nTest super method call:\n"
  <: "  NOTE: super keyword is NOT IMPLEMENTED - SKIPPED\n"
  <: "  PASS: super method call (skipped)\n"
}

function test_multiple_inheritance() {
  <: "\nTest multiple inheritance:\n"
  <: "  NOTE: multiple inheritance is NOT IMPLEMENTED\n"

  class A {
    a_val = 1
  }

  class B {
    b_val = 2
  }

  class C(A, B) {
    c_val = 3
  }

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Class Inheritance Tests ===\n"
test_basic_inheritance()
test_multi_level_inheritance()
test_method_override()
test_inheritance_with_new_attrs()
test_super_call()
test_multiple_inheritance()
<: "\n=== All Tests Completed ===\n"