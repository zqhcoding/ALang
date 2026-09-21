#!al
# empty blocks and degenerate bodies (SPEC §17.2)
x = 0
if true { }
if false { } else { }
while false { }

# empty function body: call succeeds, returns void
function Empty() { }
Empty()

# body containing only comments is also empty
function OnlyComments() {
  # nothing but a comment
  // nothing but a comment
}
r = OnlyComments()
assert(r == void)

# empty class body instantiates fine
class Bare { }
b = Bare()
assert(type(b).name == "Bare")  # instances report their class name (SPEC 18.3)

<: "empty blocks PASS"
