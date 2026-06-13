#!al
# Error test: calling private class method from outside

class Secret {
  function _internal() {
    return "secret"
  }

  function reveal() {
    return this._internal()
  }
}

s = Secret()
<: s._internal()