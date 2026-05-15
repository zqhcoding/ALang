#!al
# Test object initializer syntax: Config() { .attr = value, ... }

function test_basic_initializer() {
  <: "Test basic object initializer:\n"

  class Config {
    name = ""
    debug = false
    level = 0
  }

  # Traditional way (verbose)
  cfg1 = Config()
  cfg1.name = "production"
  cfg1.debug = true
  cfg1.level = 3

  <: f"  Traditional: name={cfg1.name}, debug={cfg1.debug}, level={cfg1.level}\n"

  # Object initializer way (concise)
  cfg2 = Config() {
    .name = "staging",
    .debug = false,
    .level = 1
  }

  <: f"  Initializer: name={cfg2.name}, debug={cfg2.debug}, level={cfg2.level}\n"

  if cfg2.name == "staging" && cfg2.debug == false && cfg2.level == 1 {
    <: "  PASS: basic initializer\n"
  }
}

function test_partial_initializer() {
  <: "\nTest partial initializer (some attributes omitted):\n"

  class Server {
    host = "localhost"
    port = 8080
    ssl = false
    timeout = 30
  }

  # Only set some attributes, others keep defaults
  srv = Server() {
    .host = "api.example.com",
    .port = 443,
    .ssl = true
  }

  <: f"  host={srv.host}, port={srv.port}, ssl={srv.ssl}, timeout={srv.timeout}\n"

  if srv.host == "api.example.com" && srv.port == 443 && srv.ssl == true && srv.timeout == 30 {
    <: "  PASS: partial initializer preserves defaults\n"
  }
}

function test_initializer_with_expressions() {
  <: "\nTest initializer with expression values:\n"

  class Metrics {
    count = 0
    average = 0.0
    threshold = 100
  }

  base = 50
  factor = 2

  m = Metrics() {
    .count = base * 10,
    .average = 3.14,
    .threshold = base * factor
  }

  <: f"  count={m.count}, average={m.average}, threshold={m.threshold}\n"

  if m.count == 500 && m.average == 3.14 && m.threshold == 100 {
    <: "  PASS: initializer with expressions\n"
  }
}

function test_nested_initializer() {
  <: "\nTest nested object initializer:\n"

  class Address {
    city = ""
    country = ""
  }

  class Person {
    name = ""
    age = 0
    address = Address()
  }

  # Initialize nested object
  p = Person() {
    .name = "Alice",
    .age = 30,
    .address = Address() {
      .city = "Beijing",
      .country = "China"
    }
  }

  <: f"  name={p.name}, age={p.age}, city={p.address.city}, country={p.address.country}\n"

  if p.name == "Alice" && p.age == 30 && p.address.city == "Beijing" && p.address.country == "China" {
    <: "  PASS: nested initializer\n"
  }
}

function test_initializer_in_function() {
  <: "\nTest initializer returned from function:\n"

  class Point {
    x = 0
    y = 0
  }

  function make_point(px, py) {
    return Point() {
      .x = px,
      .y = py
    }
  }

  pt = make_point(10, 20)
  <: f"  Point({pt.x}, {pt.y})\n"

  if pt.x == 10 && pt.y == 20 {
    <: "  PASS: initializer in function\n"
  }
}

function test_initializer_chaining() {
  <: "\nTest initializer after method call:\n"

  class Builder {
    value = 0

    function add(n) {
      this.value = this.value + n
      return this
    }
  }

  # Create with initializer, then chain methods
  result = Builder() { .value = 10 }.add(5).add(3)

  <: f"  result.value = {result.value}\n"

  if result.value == 18 {
    <: "  PASS: initializer chaining\n"
  }
}

<: "=== Object Initializer Tests ===\n"
test_basic_initializer()
test_partial_initializer()
test_initializer_with_expressions()
test_nested_initializer()
test_initializer_in_function()
test_initializer_chaining()
<: "\n=== All Tests Completed ===\n"