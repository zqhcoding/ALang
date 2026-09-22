# Cross-module super-call matrix: parent class defined in this module,
# child imports it and calls ParentName.Method() with various shapes.
# SPEC 7.9.4: this keeps pointing at the current object in every form.
class Grand {
  g = 0
  function GTouch() {
    this.g += 1
    return this.g
  }
  function Pure() { return 7 }
}

class Base(Grand) {
  v = 0
  function Touch() {
    this.v += 1
    return this.v
  }
  function Add(a, b) {
    this.v += a + b
    return this.v
  }
  function AddKw(a, b = 10) {
    this.v += a + b
    return this.v
  }
  function Dispatch() {
    this.v += 100
    return this.Touch()
  }
}

# Same-module control: qualified parent call inside the defining module.
class BaseCtl(Grand) {
  function Run() { return Grand.GTouch() }
}
