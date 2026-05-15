#!al
# Test object initializer syntax: Config{ attr = value } or Config(attr = value)

function test_brace_initializer() {
  <: "Test brace initializer syntax:\n"

  class Config {
    name = ""
    debug = false
    level = 0
  }

  # Brace initializer (concise)
  cfg = Config{
    name = "production"
    debug = false
    level = 3
  }

  <: f"  name={cfg.name}, debug={cfg.debug}, level={cfg.level}\n"

  if cfg.name == "production" && cfg.debug == false && cfg.level == 3 {
    <: "  PASS: brace initializer\n"
  }
}

function test_paren_initializer() {
  <: "\nTest parenthesis initializer syntax:\n"

  class Server {
    host = "localhost"
    port = 8080
    ssl = false
  }

  # Parenthesis initializer
  srv = Server(
    host = "api.example.com"
    port = 443
    ssl = true
  )

  <: f"  host={srv.host}, port={srv.port}, ssl={srv.ssl}\n"

  if srv.host == "api.example.com" && srv.port == 443 && srv.ssl == true {
    <: "  PASS: paren initializer\n"
  }
}

function test_initializer_with_comma() {
  <: "\nTest initializer with comma separators:\n"

  class Point {
    x = 0
    y = 0
  }

  # With commas (optional)
  p1 = Point{ x = 10, y = 20 }
  p2 = Point(x = 10, y = 20)

  <: f"  p1: ({p1.x}, {p1.y})\n"
  <: f"  p2: ({p2.x}, {p2.y})\n"

  if p1.x == 10 && p1.y == 20 && p2.x == 10 && p2.y == 20 {
    <: "  PASS: initializer with commas\n"
  }
}

function test_partial_initializer() {
  <: "\nTest partial initializer (some attributes omitted):\n"

  class Settings {
    theme = "light"
    lang = "en"
    debug = false
    timeout = 30
  }

  # Only set some attributes, others keep defaults
  s = Settings{
    theme = "dark"
    lang = "zh"
  }

  <: f"  theme={s.theme}, lang={s.lang}, debug={s.debug}, timeout={s.timeout}\n"

  if s.theme == "dark" && s.lang == "zh" && s.debug == false && s.timeout == 30 {
    <: "  PASS: partial initializer preserves defaults\n"
  }
}

function test_initializer_with_expressions() {
  <: "\nTest initializer with expression values:\n"

  class Bounds {
    min = 0
    max = 100
    step = 1
  }

  base = 50
  factor = 2

  b = Bounds{
    min = base - 10
    max = base * factor
    step = 5
  }

  <: f"  min={b.min}, max={b.max}, step={b.step}\n"

  if b.min == 40 && b.max == 100 && b.step == 5 {
    <: "  PASS: initializer with expressions\n"
  }
}

function test_nested_initializer() {
  <: "\nTest nested object initializer:\n"

  class Contact {
    email = ""
    phone = ""
  }

  class User {
    name = ""
    age = 0
    contact = Contact{}
  }

  # Initialize nested object
  u = User{
    name = "Bob"
    age = 25
    contact = Contact{
      email = "bob@example.com"
      phone = "123-456"
    }
  }

  <: f"  name={u.name}, age={u.age}, email={u.contact.email}, phone={u.contact.phone}\n"

  if u.name == "Bob" && u.age == 25 && u.contact.email == "bob@example.com" && u.contact.phone == "123-456" {
    <: "  PASS: nested initializer\n"
  }
}

function test_initializer_in_function() {
  <: "\nTest initializer returned from function:\n"

  class Record {
    id = 0
    value = ""
  }

  function make_record(id, val) {
    return Record{
      id = id
      value = val
    }
  }

  r = make_record(42, "test")
  <: f"  Record(id={r.id}, value={r.value})\n"

  if r.id == 42 && r.value == "test" {
    <: "  PASS: initializer in function\n"
  }
}

<: "=== Object Initializer Tests ===\n"
test_brace_initializer()
test_paren_initializer()
test_initializer_with_comma()
test_partial_initializer()
test_initializer_with_expressions()
test_nested_initializer()
test_initializer_in_function()
<: "\n=== All Tests Completed ===\n"