#!al
# §7.10: private attributes with _ prefix
class C {
  _secret = 42
  function GetSecret() { return this._secret }
}
c = C()
assert(c.GetSecret() == 42)
<: "PASS: §7.10 private attributes\n"
