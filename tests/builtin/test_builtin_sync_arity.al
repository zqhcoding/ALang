#!al
# Guard: the synchronization builtin arity and type matrix. The channel
# constructor rejects a non-int capacity, a negative capacity, and a second
# argument; mutex, coScope, and coroutines take no arguments; atomic takes
# at most one int and rejects float and bool initial values; panic requires
# exactly one argument (only the arity faces - a value panic is uncatchable
# and must not be raised here); recover takes no arguments even inside a
# finally; waitAll and waitAny require a list of coroutine handles with an
# optional timeout.
failures = ""

# Arm 1: channel constructor validation.
for bad : ["x", 1.5] {
    raised = false
    try {
        channel(bad)
    } catch e : TypeError {
        raised = str(e).contains("int")
    }
    if !raised {
        failures += "channel(" + str(bad) + ") must reject a non-int capacity; "
    }
}
raised = false
try {
    channel(-1)
} catch e : ValueError {
    raised = str(e).contains(">= 0")
}
if !raised {
    failures += "channel(-1) must raise ValueError; "
}
raised = false
try {
    channel(1, 2)
} catch e : TypeError {
    raised = str(e).contains("at most 1")
}
if !raised {
    failures += "channel with two arguments must reject the arity; "
}

# Arm 2: mutex, coScope, coroutines take no arguments.
for bad : [1, "x"] {
    raised = false
    try {
        mutex(bad)
    } catch e : TypeError {
        raised = str(e).contains("no arguments")
    }
    if !raised {
        failures += "mutex(" + str(bad) + ") must reject arguments; "
    }
    raised = false
    try {
        coScope(bad)
    } catch e : TypeError {
        raised = str(e).contains("no arguments")
    }
    if !raised {
        failures += "coScope(" + str(bad) + ") must reject arguments; "
    }
    raised = false
    try {
        coroutines(bad)
    } catch e : TypeError {
        raised = str(e).contains("no arguments")
    }
    if !raised {
        failures += "coroutines(" + str(bad) + ") must reject arguments; "
    }
}

# Arm 3: atomic takes at most one int.
for bad : [1.5, true] {
    raised = false
    try {
        atomic(bad)
    } catch e : TypeError {
        raised = str(e).contains("int")
    }
    if !raised {
        failures += "atomic(" + str(bad) + ") must reject a non-int initial value; "
    }
}
raised = false
try {
    atomic(1, 2)
} catch e : TypeError {
    raised = str(e).contains("at most 1")
}
if !raised {
    failures += "atomic with two arguments must reject the arity; "
}
a = atomic(5)
if a.get() != 5 {
    failures += "atomic(5) must initialize the counter; "
}

# Arm 4: panic arity (value panics are uncatchable and never raised here).
raised = false
try {
    panic()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "panic() must reject the zero-arg arity; "
}
raised = false
try {
    panic(1, 2)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "panic with two arguments must reject the arity; "
}

# Arm 5: recover takes no arguments, checked inside a finally (the
# compile-time placement rule requires the finally wrapper).
raised = false
try {
    try {
        pass
    } finally {
        try {
            recover(1)
        } catch e : TypeError {
            raised = str(e).contains("no arguments")
        } catch e {
        }
    }
} catch e {
    failures += "the recover arity probe must not escape the finally; "
}
if !raised {
    failures += "recover(1) must reject arguments; "
}

# Arm 6: waitAll and waitAny need a handle list.
for fn : ["waitAll", "waitAny"] {
    raised = false
    try {
        if fn == "waitAll" {
            waitAll()
        } else {
            waitAny()
        }
    } catch e : TypeError {
        raised = str(e).contains("1 or 2")
    }
    if !raised {
        failures += fn + "() must reject the zero-arg arity; "
    }
    raised = false
    try {
        if fn == "waitAll" {
            waitAll(42)
        } else {
            waitAny(42)
        }
    } catch e : TypeError {
        raised = str(e).contains("list")
    }
    if !raised {
        failures += fn + " with a scalar must reject the argument type; "
    }
}

assert(failures == "", failures)
<: "test_builtin_sync_arity: PASS"
