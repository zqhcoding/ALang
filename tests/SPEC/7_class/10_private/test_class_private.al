#!al
# §7.10: private attributes with _ prefix
class C {
  _secret = 42
  function getSecret() { return this._secret }
}
c = C()
assert(c.getSecret() == 42)
<: "PASS: §7.10 private attributes\n"
