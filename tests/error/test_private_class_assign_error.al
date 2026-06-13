#!al
# Error test: assigning to private class attribute from outside

class Account {
  _balance = 0

  function get() {
    return this._balance
  }
}

acc = Account()
acc._balance = 999