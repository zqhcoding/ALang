#!al
# A class defined inside a loop body: its instances capture the current
# iteration's bindings (the attribute initializer reads the element binding
# of that iteration; method closures resolve through the instance).
objs = []
i = 0
while i < 3 {
    class Box {
        tag = i
        function Tag() {
            return tag
        }
        function TagFrom(v) {
            return %"tag={tag} v={v}"
        }
    }
    objs.append(Box())
    i = i + 1
}
assert(objs.len == 3, "one instance per iteration")
assert(objs[0].Tag() == 0, "instance 0 carries iteration 0's binding")
assert(objs[1].Tag() == 1, "instance 1 carries iteration 1's binding")
assert(objs[2].Tag() == 2, "instance 2 carries iteration 2's binding")
assert(objs[2].TagFrom("z") == "tag=2 v=z", "methods read the instance's own attribute")

# The attribute initializer of a class body resolves module bindings at
# instance-creation time; a module-level loop element is block-scoped and
# never reaches the namespace, so element-sourced initializers inside the
# class body are not visible there. Route the value through a root binding:
made = []
current = void
for label : ["a", "b"] {
    current = label
    class Named {
        name = current
        function Name() {
            return name
        }
    }
    made.append(Named())
}
assert(made[0].Name() == "a", "instance 0 froze element a")
assert(made[1].Name() == "b", "instance 1 froze element b")

<: "PASS closure capture in method loop"
