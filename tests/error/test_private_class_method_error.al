#!al
# Error test: calling private class method from outside
# __doubleUnderscore method is also private

class Secret {
  function _internal() {
    return "secret"
  }
  function __deep_internal() {
    return 42
  }

  function reveal() {
    return this._internal()
  }
}

s = Secret()
<: s.__deep_internal()