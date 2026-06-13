#!al
# Error test: accessing private class attribute from outside

class Secret {
  _data = "hidden"

  function get() {
    return this._data
  }
}

s = Secret()
<: s._data