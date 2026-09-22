# Cross-module super-call chain helpers: module B defines Base, inheriting
# from A's Grand across the module boundary.
import super_call_chain_a_lib.Grand as Grand

class Base(Grand) {
  b = 0
  function Touch() {
    this.b += 1
    return this.b
  }
}
