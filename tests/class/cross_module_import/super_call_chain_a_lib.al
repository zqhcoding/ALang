# Cross-module super-call chain helpers: module A defines the grandparent.
class Grand {
  g = 0
  function GAdd(x, y = 1) {
    this.g += x + y
    return this.g
  }
}
