#!al
# Test void type annotation (void = no type constraint)

# Function with :void annotation can return any type
function foo() : void {
  return 42
}
assert(foo() == 42)

# Function with :void annotation can have implicit return
function bar() : void {
}
assert(bar() == void)

# Variable with :void annotation accepts any type
x : void = 5
assert(x == 5)
x : void = "hello"
assert(x == "hello")
x : void = false
assert(x == false)

# :void annotation with dict.get missing key
d = dict("key", 42)
result : void = d.get("missing")
assert(result == void)

<: "void annotation tests passed!\n"