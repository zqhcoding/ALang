#!al
# Guard: the lifecycle and weak-reference builtin arity and type matrix.
# exit rejects a non-int code and a second argument without terminating
# (the typed error is raised instead of exiting), registerExitHandler takes
# exactly one function, weakref takes exactly one object/string/bytes
# target, the weak container constructors take no arguments, and eval/exec
# validate their globals and locals dictionary shapes.
failures = ""

# Arm 1: exit argument validation (never terminating in this guard).
for bad : ["x", true, 1.5] {
    raised = false
    try {
        exit(bad)
    } catch e : TypeError {
        raised = str(e).contains("must be an int")
    }
    if !raised {
        failures += "exit(" + str(bad) + ") must reject a non-int code; "
    }
}
raised = false
try {
    exit(1, 2)
} catch e : TypeError {
    raised = str(e).contains("at most 1")
}
if !raised {
    failures += "exit with two arguments must reject the arity; "
}

# Arm 2: registerExitHandler takes exactly one function.
raised = false
try {
    registerExitHandler()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "registerExitHandler() must reject the zero-arg arity; "
}
raised = false
try {
    registerExitHandler(function() {
    }, 2)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "registerExitHandler with two arguments must reject the arity; "
}
raised = false
try {
    registerExitHandler(42)
} catch e : TypeError {
    raised = str(e).contains("function")
}
if !raised {
    failures += "registerExitHandler(42) must reject a non-function; "
}

# Arm 3: weakref takes exactly one acceptable target.
raised = false
try {
    weakref()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "weakref() must reject the zero-arg arity; "
}
raised = false
try {
    weakref("a", "b")
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "weakref with two arguments must reject the arity; "
}
for bad : [42, 1.5] {
    raised = false
    try {
        weakref(bad)
    } catch e : TypeError {
        raised = str(e).contains("object, string, bytes, coroutine, iterator or function value")
    }
    if !raised {
        failures += "weakref(" + str(bad) + ") must reject the target type; "
    }
}

# Arm 4: the weak container constructors take no arguments.
for ctor : ["WeakKeyDict", "WeakValueDict", "WeakDict", "WeakSet"] {
    raised = false
    try {
        if ctor == "WeakKeyDict" {
            WeakKeyDict(1)
        } else if ctor == "WeakValueDict" {
            WeakValueDict(1)
        } else if ctor == "WeakDict" {
            WeakDict(1)
        } else {
            WeakSet(1)
        }
    } catch e : TypeError {
        raised = str(e).contains("no arguments")
    }
    if !raised {
        failures += ctor + "(1) must reject arguments; "
    }
}

# Arm 5: eval/exec globals and locals shapes.
raised = false
try {
    eval("1", 42)
} catch e : TypeError {
    raised = str(e).contains("second argument")
}
if !raised {
    failures += "eval with a non-dict globals must raise TypeError; "
}
raised = false
try {
    exec("1", {}, 42)
} catch e : TypeError {
    raised = str(e).contains("third argument")
}
if !raised {
    failures += "exec with a non-dict locals must raise TypeError; "
}
raised = false
try {
    eval("1", void, {})
} catch e : TypeError {
    raised = str(e).contains("without globals")
}
if !raised {
    failures += "eval locals without globals must raise TypeError; "
}

assert(failures == "", failures)
<: "test_builtin_lifecycle_arity: PASS"
