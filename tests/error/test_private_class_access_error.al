#!al
# Error test: accessing private class attribute from outside
# Both _singleUnderscore and __doubleUnderscore are private

class Secret {
  _data = "hidden"
  __secret = 42

  function get() {
    return this._data
  }
}

s = Secret()
<: s._data