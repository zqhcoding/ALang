#!al
# Guard: the reflection builtins must honor module/class private-member
# protection (SPEC 12.1.10: external access to `_`-prefixed members is a
# compile error AND a runtime error).
#
# Current behavior: getattr/setattr route straight to FindObjectAttr/
# SetObjectAttr (vm.cc intrinsic dispatch) and never call CheckPrivateAccess,
# so the underscore contract is fully bypassable from outside the module or
# class -- including WRITING module private state via setattr. Direct `.attr`
# syntax is properly rejected by the compiler; the reflection quartet
# (getattr/setattr/hasattr/vars/dir) is not.
#
# Expected after fix: every access below raises AttributeError (or the
# getattr default form returns the default) and module private state keeps
# its original value.

import modules/private_module

# -- 1. getattr must not read module private state ----------------------------
g = ""
try {
  g = str(getattr(private_module, "_secret"))
  assert(false, %"getattr must reject module private member, returned: {g}")
} catch e : AttributeError {
  g = "rejected"
}
assert(g == "rejected", %"getattr(_secret) must raise AttributeError, got {g}")

# -- 2. getattr default form must yield the default, not the real value -------
dflt = getattr(private_module, "_secret", "safe-default")
assert(dflt == "safe-default",
       %"getattr default form must not leak module private state, got {dflt}")

# -- 3. setattr must not write module private state ---------------------------
orig = private_module.GetSecret()
try {
  setattr(private_module, "_secret", "HACKED")
  assert(false, "setattr must reject module private member")
} catch e : AttributeError {
  assert(private_module.GetSecret() == orig,
         "module private state must keep its original value")
}

# -- 4. class instance private attributes --------------------------------------
class Vault {
  _gold = 999
  function Read() {
    return this._gold
  }
}
vault = Vault()
try {
  leaked = getattr(vault, "_gold")
  assert(false, %"getattr must reject class private member, returned: {leaked}")
} catch e : AttributeError {
  assert(vault.Read() == 999, "class private attr must be untouched")
}
try {
  setattr(vault, "_gold", 1)
  assert(false, "setattr must reject class private member")
} catch e : AttributeError {
  assert(vault.Read() == 999, "class private attr must stay 999 after rejected write")
}

<: "PASS: reflection honors private members"
