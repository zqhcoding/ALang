#!al
# Test class initializer syntax: (), named (attr=val), sequential (val1, val2)

function test_empty_initializer() {
  class Point {
    x = 0
    y = 0
  }
  p = Point()
  <: %"  Point().x = {p.x}\n"
  <: %"  Point().y = {p.y}\n"
}

function test_named_initializer() {
  class Contact {
    email = "default"
    phone = "000"
  }
  c = Contact(email="test@test.com")
  <: %"  Contact(email=...).email = {c.email}\n"
  <: %"  Contact(email=...).phone = {c.phone}\n"
}

function test_sequential_initializer() {
  class Point {
    x = 0
    y = 0
  }
  p = Point(5, 3)
  <: %"  Point(5, 3).x = {p.x}\n"
  <: %"  Point(5, 3).y = {p.y}\n"
}

function test_partial_sequential() {
  class Contact {
    email = "default"
    phone = "000"
  }
  c = Contact("partial@test.com")
  <: %"  Contact(\"...\").email = {c.email}\n"
  <: %"  Contact(\"...\").phone = {c.phone}\n"
}

function test_no_default_value() {
  class Required {
    name
    value = 0
  }
  r = Required(name="test")
  <: %"  Required(name=...).name = {r.name}\n"
  <: %"  Required(name=...).value = {r.value}\n"
}

function test_class_alias() {
  class Point {
    x = 0
    y = 0
  }
  alias = Point
  p = alias(5, 3)
  <: %"  alias(5, 3).x = {p.x}\n"
  <: %"  alias(5, 3).y = {p.y}\n"
}

function test_alias_named_initializer() {
  class Contact {
    email = "default"
    phone = "000"
  }
  alias = Contact
  c = alias(email="alias@test.com")
  <: %"  alias(email=...).email = {c.email}\n"
  <: %"  alias(email=...).phone = {c.phone}\n"
}

function test_alias_partial_sequential() {
  class Contact {
    email = "default"
    phone = "000"
  }
  alias = Contact
  c = alias("seq@test.com")
  <: %"  alias(\"...\").email = {c.email}\n"
  <: %"  alias(\"...\").phone = {c.phone}\n"
}

test_empty_initializer()
test_named_initializer()
test_sequential_initializer()
test_partial_sequential()
test_no_default_value()
test_class_alias()
test_alias_named_initializer()
test_alias_partial_sequential()