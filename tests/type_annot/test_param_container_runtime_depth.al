#!al
# Parameter annotation runtime depth guard.
#
# The runtime callee-entry check validates scalar params (no numeric
# promotion), user-class params (MRO-strict), and - since the container
# contract was deepened - also the ELEMENTS of parameterized container
# params: list/set members and dict keys+values walk their annotation
# recursively, class elements resolve through the MRO walk, and the
# compact all-int list representation counts as ints. A list[int] param
# receiving ["a"] is rejected at the call boundary with a TypeError.
# Unparameterized container params (plain list/set/dict) stay shape-only.
#
# Contract reference: the parameter-annotation constraint section of the
# language spec (every argument is checked against its annotation at the
# callee entry).

func G(xs : list[int]) {
    return xs.len
}

func D(d : dict[str, int]) {
    return d.len
}

func N(xs : list) {
    return xs.len
}

func S(s : set[int]) {
    return s.len
}

func W(xs : list[*]) {
    return xs.len
}

results = ""

# Scalar and MRO faces stay enforced.
try {
    func Fd(x : float) { return x }
    Fd(1)
    results += "float-promote=ALLOWED "
} catch e : TypeError {
    results += "float-promote=deny "
}

# Container elements: a str element violates list[int].
try {
    G(["a"])
    results += "container-elem=ALLOWED "
} catch e : TypeError {
    results += "container-elem=deny "
}

# Dict values: a str value violates dict[str, int].
try {
    D({"a": 1})
    results += "dict-ok "
} catch e : TypeError {
    results += "dict-false-deny " + e.message + " "
}
try {
    D({"a": "x"})
    results += "dict-elem=ALLOWED "
} catch e : TypeError {
    results += "dict-elem=deny "
}

# Unparameterized list stays shape-only (mixed content allowed).
try {
    N(["a", 1])
    results += "plain-list-ok "
} catch e : TypeError {
    results += "plain-list-false-deny " + e.message + " "
}

# Set elements walk too.
try {
    S({1, 2})
    results += "set-ok "
} catch e : TypeError {
    results += "set-false-deny " + e.message + " "
}
try {
    S({1, "a"})
    results += "set-elem=ALLOWED "
} catch e : TypeError {
    results += "set-elem=deny "
}

# Wildcard accepts anything.
try {
    W([1, "a", [2]])
    results += "wildcard-ok "
} catch e : TypeError {
    results += "wildcard-false-deny " + e.message + " "
}

# Class annotations satisfy through the chain: a subclass instance passes
# its parent's annotation (MRO), a sibling class does not.
class Animal {
    function Name() {
        return "animal"
    }
}
class Puppy(Animal) {
}
class Robot {
    function Name() {
        return "robot"
    }
}
func Speak(pet : Animal) {
    return pet.Name()
}
try {
    Speak(Animal())
    results += "class-direct-ok "
} catch e : TypeError {
    results += "class-direct-false-deny " + e.message + " "
}
try {
    Speak(Puppy())
    results += "class-subclass-ok "
} catch e : TypeError {
    results += "class-subclass-false-deny " + e.message + " "
}
try {
    Speak(Robot())
    results += "class-sibling=ALLOWED"
} catch e : TypeError {
    results += "class-sibling=deny"
}

<: results
assert(results.startsWith("float-promote=deny"), "float no-promotion regressed")
assert(results.contains("container-elem=deny"), "list[int] must reject a str element")
assert(results.contains("dict-ok"), "dict[str,int] must accept matching values")
assert(results.contains("dict-elem=deny"), "dict[str,int] must reject a str value")
assert(results.contains("plain-list-ok"), "plain list must stay shape-only")
assert(results.contains("set-ok"), "set[int] must accept matching members")
assert(results.contains("set-elem=deny"), "set[int] must reject a str member")
assert(results.contains("wildcard-ok "), "list[*] must accept mixed content")
assert(results.contains("class-direct-ok"), "direct class instance must pass")
assert(results.contains("class-subclass-ok"), "subclass instance must pass the parent annotation")
assert(results.endsWith("class-sibling=deny"), "an unrelated class must fail the annotation")
