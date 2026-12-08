#!al
# Guard: the constructor and sequence builtin arity and type matrix. The
# scalar converters take exactly one argument, bytes rejects wrong arity and
# non-convertible elements, the set constructor rejects container elements
# and the dict constructor rejects odd argument counts and container keys,
# oct and bin take exactly one int, min and max reject non-numeric
# sequences and empty sequences, and the sequence family pins its arity and
# type faces: sorted positional key validation plus unknown keywords,
# reversed list-only, enumerate start typing, map/filter shapes, sum start
# typing, iter/next arity, and the format spec type.
failures = ""

# Arm 1: scalar converters take exactly one argument.
for name : ["bool", "int", "float", "str"] {
    raised = false
    try {
        if name == "bool" {
            bool()
        } else if name == "int" {
            int()
        } else if name == "float" {
            float()
        } else {
            str()
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + "() must reject the zero-arg arity; "
    }
    raised = false
    try {
        if name == "bool" {
            bool(1, 2)
        } else if name == "int" {
            int(1, 2)
        } else if name == "float" {
            float(1, 2)
        } else {
            str(1, 2)
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + " with two arguments must reject the arity; "
    }
}

# Arm 2: bytes constructor arity and element conversion.
raised = false
try {
    bytes()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "bytes() must reject the zero-arg arity; "
}
raised = false
try {
    bytes(1, 2)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "bytes with two arguments must reject the arity; "
}
raised = false
try {
    bytes([1])
} catch e : ValueError {
    raised = str(e).contains("cannot convert")
}
if !raised {
    failures += "bytes([1]) must raise ValueError; "
}

# Arm 3: set and dict constructor element rules.
raised = false
try {
    set([1])
} catch e : TypeError {
    raised = str(e).contains("hashable")
}
if !raised {
    failures += "set([1]) must reject a container element; "
}
raised = false
try {
    dict(1, 2, 3)
} catch e : TypeError {
    raised = str(e).contains("even")
}
if !raised {
    failures += "dict with an odd argument count must raise TypeError; "
}
raised = false
try {
    dict([1], 2)
} catch e : TypeError {
    raised = str(e).contains("hashable")
}
if !raised {
    failures += "dict with a container key must raise TypeError; "
}

# Arm 4: oct and bin take exactly one int.
for name : ["oct", "bin"] {
    raised = false
    try {
        if name == "oct" {
            oct()
        } else {
            bin()
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + "() must reject the zero-arg arity; "
    }
    raised = false
    try {
        if name == "oct" {
            oct(1, 2)
        } else {
            bin(1, 2)
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + " with two arguments must reject the arity; "
    }
}

# Arm 5: min and max sequence faces.
raised = false
try {
    min("a")
} catch e : TypeError {
    raised = str(e).contains("int or float")
}
if !raised {
    failures += "min('a') must reject a non-numeric sequence; "
}
raised = false
try {
    max([])
} catch e : ValueError {
    raised = str(e).contains("empty")
}
if !raised {
    failures += "max([]) must raise ValueError; "
}
if min([3, 1, 2]) != 1 || max([3, 1, 2]) != 3 {
    failures += "the sequence form of min/max broke; "
}

# Arm 6: sorted arity, positional key, and keyword validation.
raised = false
try {
    sorted()
} catch e : TypeError {
    raised = str(e).contains("1 to 3")
}
if !raised {
    failures += "sorted() must reject the zero-arg arity; "
}
for shape : [1, 2, 3] {
    raised = false
    try {
        if shape == 1 {
            sorted([1], 2)
        } else if shape == 2 {
            sorted([1], 3, 4)
        } else {
            sorted([1], "x")
        }
    } catch e : TypeError {
        raised = str(e).contains("key must be a function")
    }
    if !raised {
        failures += "sorted positional key shape " + str(shape) + " must reject; "
    }
}
raised = false
try {
    sorted([1], bogus = 1)
} catch e : TypeError {
    raised = str(e).contains("unexpected keyword")
}
if !raised {
    failures += "sorted with an unknown keyword must reject; "
}

# Arm 7: reversed is list-only with exact arity.
raised = false
try {
    reversed()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "reversed() must reject the zero-arg arity; "
}
raised = false
try {
    reversed("ab")
} catch e : TypeError {
    raised = str(e).contains("must be a list")
}
if !raised {
    failures += "reversed('ab') must reject a string; "
}

# Arm 8: enumerate arity and start typing.
raised = false
try {
    enumerate()
} catch e : TypeError {
    raised = str(e).contains("1 or 2")
}
if !raised {
    failures += "enumerate() must reject the zero-arg arity; "
}
raised = false
try {
    enumerate([1], "x")
} catch e : TypeError {
    raised = str(e).contains("int")
}
if !raised {
    failures += "enumerate with a non-int start must reject; "
}

# Arm 9: map and filter shapes.
raised = false
try {
    map()
} catch e : TypeError {
    raised = str(e).contains("function")
}
if !raised {
    failures += "map() must reject the zero-arg arity; "
}
raised = false
try {
    map(function(x) {
        return x
    }, 1)
} catch e : TypeError {
    raised = str(e).contains("list or iterator")
}
if !raised {
    failures += "map with a scalar sequence must reject; "
}
for shape : [1, 2] {
    raised = false
    try {
        if shape == 1 {
            filter()
        } else {
            filter(function(x) {
                return x
            })
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 2")
    }
    if !raised {
        failures += "filter arity shape " + str(shape) + " must reject; "
    }
}

# Arm 10: sum arity and start typing.
raised = false
try {
    sum()
} catch e : TypeError {
    raised = str(e).contains("1 or 2")
}
if !raised {
    failures += "sum() must reject the zero-arg arity; "
}
raised = false
try {
    sum(1, 2)
} catch e : TypeError {
    raised = str(e).contains("list or iterator")
}
if !raised {
    failures += "sum with a scalar must reject; "
}
raised = false
try {
    sum([1], "x")
} catch e : TypeError {
    raised = str(e).contains("number")
}
if !raised {
    failures += "sum with a non-numeric start must reject; "
}

# Arm 11: iter and next take exactly one acceptable argument.
for name : ["iter", "next"] {
    raised = false
    try {
        if name == "iter" {
            iter()
        } else {
            next()
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + "() must reject the zero-arg arity; "
    }
    raised = false
    try {
        if name == "iter" {
            iter(1, 2)
        } else {
            next(1, 2)
        }
    } catch e : TypeError {
        raised = str(e).contains("exactly 1")
    }
    if !raised {
        failures += name + " with two arguments must reject the arity; "
    }
}

# Arm 12: format spec typing and attr-name typing.
raised = false
try {
    format(1, 2)
} catch e : TypeError {
    raised = str(e).contains("spec")
}
if !raised {
    failures += "format with a non-string spec must reject; "
}
raised = false
try {
    hasattr(1, 2)
} catch e : TypeError {
    raised = str(e).contains("string")
}
if !raised {
    failures += "hasattr with a non-string name must reject; "
}
raised = false
try {
    getattr(1, 2)
} catch e : TypeError {
    raised = str(e).contains("string")
}
if !raised {
    failures += "getattr with a non-string name must reject; "
}
raised = false
try {
    setattr(1, "x")
} catch e : TypeError {
    raised = str(e).contains("exactly 3")
}
if !raised {
    failures += "setattr with two arguments must reject the arity; "
}
raised = false
try {
    delattr(1)
} catch e : TypeError {
    raised = str(e).contains("exactly 2")
}
if !raised {
    failures += "delattr with one argument must reject the arity; "
}

assert(failures == "", failures)
<: "test_builtin_ctor_seq_arity: PASS"
