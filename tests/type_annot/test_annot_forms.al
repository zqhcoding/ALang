#!al
# Stage 4 positive: the four annotation forms (SPEC §3.3) in one program,
# plus function param/return annotations and duplicate bare-decl rejection
# (the latter pinned in test_annot_dup_decl.expected).

# form 1: postfix value annotation
x1 = 5 : int
assert(x1 == 5)

# form 2: prefix annotation
x2 : float = 3.14
assert(x2 == 3.14)

# form 3: bare declaration then assignment (uninitialized use is a runtime
# NameError — covered by SPEC/basic suites)
x3 : str
x3 = "hello"
assert(x3 == "hello")

# form 4: function param + return annotations
function Add(a : int, b : int) : int {
  return a + b
}
assert(Add(2, 3) == 5)

# string alias form (owner ruling D): legal, same as str
x4 : string = "alias"
assert(x4 == "alias")
function Alias() : string {
  return "ret"
}
assert(Alias() == "ret")

<: "annotation forms PASS"
