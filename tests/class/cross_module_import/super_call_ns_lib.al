# Cross-module super-call helpers
class Base {
  v = 0
  function Touch() {
    this.v += 1
    return this.v
  }
}

class Other {
  w = 0
  function Mark() {
    this.w += 5
    return this.w
  }
}
