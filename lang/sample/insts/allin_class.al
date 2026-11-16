#!al
# allin_class.al - Covers: class definition, inheritance, multiple inheritance,
#   parent method calls, NewObject, LoadAttr, StoreAttr, CallMethod,
#   CallMethodExplicit, nested classes, object()

# --- Basic class (DefineClass, NewObject, LoadAttr, StoreAttr) ---
class Animal {
    name = "unnamed"
    function SetName(n) {
        this.name = n          # StoreAttr
        return this            # method chaining
    }
    function Speak() {
        <: %"I am {this.name}\n"  # LoadAttr
    }
}

a = Animal()                   # NewObject
a.SetName("Dog")               # CallMethod
a.Speak()
a2 = Animal()
a2.SetName("Cat").Speak()      # CallMethod chaining

# --- Single inheritance ---
class Dog(Animal) {
    breed = "unknown"
    function SetBreed(b) {
        this.breed = b
        return this
    }
    function Speak() {
        <: %"I am {this.name}, a {this.breed}\n"
    }
}

d = Dog()
d.SetName("Buddy").SetBreed("Golden").Speak()

# --- Multiple inheritance (DefineClass with baseClassNames) ---
class Base1 {
    function Method1() {
        <: "Base1.Method1\n"
    }
}
class Base2 {
    function Method2() {
        <: "Base2.Method2\n"
    }
}
class Derived(Base1, Base2) {
    function Method1() {
        <: "Derived.Method1\n"
    }
    function AllMethods() {
        this.Method1()
        this.Method2()
    }
}

obj = Derived()
obj.Method1()                  # Derived's override (leftmost wins)
obj.Method2()                  # Inherited from Base2
obj.AllMethods()

# --- Explicit parent method call (CallMethodExplicit) ---
class Parent {
    function Hello() {
        <: "Parent.Hello\n"
    }
}
class Child(Parent) {
    function Hello() {
        <: "Child.Hello\n"
    }
    function CallParent() {
        Parent.Hello()         # CallMethodExplicit
    }
}

c = Child()
c.Hello()                     # Child's method
c.CallParent()                # Calls Parent.Hello via explicit parent call

# --- Nested class (class inside class) ---
class Outer {
    x = 10
    class Inner {
        y = 20
        function GetValue() {
            return this.y
        }
    }
    function MakeInner() {
        return Inner()
    }
}

o = Outer()
inner = o.MakeInner()
<: inner.GetValue()
<: "\n"

# --- Dynamic object via empty class (StoreAttr / LoadAttr) ---
class DynObj {}
dynObj = DynObj()             # NewObject
dynObj.attr1 = "hello"         # StoreAttr
dynObj.attr2 = 42              # StoreAttr
<: dynObj.attr1                # LoadAttr
<: "\n"
<: dynObj.attr2
<: "\n"

# --- Class with initializer (constructor-like) ---
class Point {
    x = 0
    y = 0
    function Init(px, py) {
        this.x = px
        this.y = py
        return this
    }
    function ToString() {
        return %"({this.x},{this.y})"
    }
}

p = Point().Init(3, 4)
<: p.ToString()
<: "\n"