# Library for inherited method cross-module test
# Defines base class with import + derived class

import fs

class Base {
    method baseMethod() {
        return fs.exists("/")
    }
    method greet() {
        return name
    }
}

class Derived(Base) {
    method derivedMethod() {
        return "derived"
    }
}

class OverrideDerived(Base) {
    method baseMethod() {
        return true
    }
}

class Middle(Base) {
    method middleMethod() {
        return "middle"
    }
}

class GrandChild(Middle) {
    method grandMethod() {
        return "grand"
    }
}
