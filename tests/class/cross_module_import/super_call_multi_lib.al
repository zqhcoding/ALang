# Cross-module multiple-inheritance helpers
class BaseA {
  a = 0
  function Mark() {
    this.a += 1
    return this.a
  }
}

class BaseB {
  b = 0
  function Mark() {
    this.b += 1
    return this.b
  }
}
