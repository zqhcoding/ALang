#!al
# SPEC 24.7 canonical-style guarantee: every non-canonical family member
# stays LEGAL -- the compiler never rejects existing aliases.
function ViaFunction(x) {
  return x
}
def ViaDef(x) {
  return ViaFunction(x)
}
func ViaFunc(x) {
  return ViaDef(x)
}
method ViaMethod(x) {
  return ViaFunc(x)
}
assert(ViaMethod(7) == 7, "function/def/func/method definition aliases work")

class BaseViaClass {
}
cls BaseViaCls(BaseViaClass) {
}
assert(BaseViaCls != void, "cls alias and inheritance work")

if 1 > 0 {
  assert(true, "if works")
} elif 2 > 3 {
  assert(false, "unreachable")
} else {
  assert(false, "unreachable")
}
assert(!(1 > 2) == true, "! works")
assert(not (2 < 1) == true, "not works")
for i : [1, 2] {
  continue
}
d = {"k": 1}
d.put("a", 1)
d.insert("b", 2)
assert(d.contains("a") && d.has("b"), "put/insert and contains/has aliases work")
xs = [1, 2]
xs.push(3)
xs.append(4)
assert(xs.len == 4, "push/append aliases work")
assert("  x ".trim() == "x" && "  x ".strip() == "x", "trim/strip aliases work")
<: "PASS: canonical aliases all legal"
