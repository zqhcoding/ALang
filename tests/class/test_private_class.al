#!al
# Test class private access: _-prefix attributes/methods inside class methods

class BankAccount {
  _balance = 0
  _owner = "unknown"
  __id = 0

  function deposit(amount) {
    # Direct access without 'this' prefix (classAttrRefs mechanism)
    _balance = _balance + amount
  }

  function set_owner(name) {
    # Access via 'this' prefix (both work inside methods)
    this._owner = name
  }

  function withdraw(amount) {
    if amount > _balance {
      return false
    }
    _balance = _balance - amount
    return true
  }

  function get_balance() {
    return _balance
  }

  function get_owner() {
    return this._owner
  }

  function set_id(val) {
    __id = val
  }

  function get_id() {
    return __id
  }
}

acc = BankAccount()
acc.set_owner("Alice")
acc.deposit(100)
acc.withdraw(30)

<: %"owner = {acc.get_owner()}\n"
<: %"balance = {acc.get_balance()}\n"
assert(acc.get_balance() == 70)

acc.set_id(99)
<: %"id = {acc.get_id()}\n"
assert(acc.get_id() == 99)

<: "PASS: class private access (internal _prefix works)\n"