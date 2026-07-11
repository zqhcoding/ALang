#!al
# Test: default param values work for explicit parent class method calls
# (BaseClass.method() syntax inside a method body, InstCallMethodExplicit path)
# Bug: InstCallMethodExplicit only copies passed args but never fills default
# values for omitted parameters, causing 'used before initialization' errors.

class Base {
    function greet(name = "World") {
        return "Hello, " + name
    }
    function add(x, y = 0) {
        return x + y
    }
    function toggle(active = false) {
        return active
    }
}

class Child(Base) {
    function greet(name = "Planet") {
        return "Hi, " + name
    }

    # Call parent method with default params omitted
    function CallParentGreetDefault() {
        return Base.greet()
    }

    # Call parent method with int default omitted
    function CallParentAddOne(x) {
        return Base.add(x)
    }

    # Call parent method with all args provided (no defaults needed)
    function CallParentAddFull(x, y) {
        return Base.add(x, y)
    }

    # Call parent method with bool default omitted
    function CallParentToggleDefault() {
        return Base.toggle()
    }
}

c = Child()

# Child's own method
assert(c.greet() == "Hi, Planet")

# Parent method with default param omitted — the core bug scenario
assert(c.CallParentGreetDefault() == "Hello, World")

# Parent method with int default omitted
assert(c.CallParentAddOne(5) == 5)

# Parent method with all args provided
assert(c.CallParentAddFull(5, 3) == 8)

# Parent method with bool default omitted
assert(c.CallParentToggleDefault() == false)

<: "All explicit parent method default param tests passed\n"
