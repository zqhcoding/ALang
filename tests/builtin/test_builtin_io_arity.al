#!al
# Guard: the terminal-IO builtin arity and type matrix. readLine rejects a
# non-string prompt and a second argument, input rejects a second argument
# and a non-string prompt, feedInput requires exactly one argument and
# coerces non-strings through their text form while void means EOF,
# setRawMode requires exactly one bool, and readRaw requires exactly one
# int clamped to at least one byte. The stdin-fed shapes never block and
# every fed payload is consumed before the next arm.
failures = ""

# Arm 1: readLine argument validation.
raised = false
try {
    readLine(42)
} catch e : TypeError {
    raised = str(e).contains("prompt")
}
if !raised {
    failures += "readLine(42) must reject a non-string prompt; "
}
raised = false
try {
    readLine("a", "b")
} catch e : TypeError {
    raised = str(e).contains("0 or 1")
}
if !raised {
    failures += "readLine with two arguments must reject the arity; "
}

# Arm 2: input argument validation.
raised = false
try {
    input(1, 2)
} catch e : TypeError {
    raised = str(e).contains("at most 1")
}
if !raised {
    failures += "input with two arguments must reject the arity; "
}
raised = false
try {
    input(42)
} catch e : TypeError {
    raised = str(e).contains("prompt")
}
if !raised {
    failures += "input(42) must reject a non-string prompt; "
}

# Arm 3: feedInput arity and text coercion.
raised = false
try {
    feedInput()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "feedInput() must reject the zero-arg arity; "
}
raised = false
try {
    feedInput(1, 2)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "feedInput with two arguments must reject the arity; "
}
feedInput(42)
line = readLine()
if line != "42" {
    failures += "feedInput must coerce non-strings through their text form; got: " + str(line) + "; "
}

# Arm 4: setRawMode requires exactly one bool.
for bad : [42, 1.5] {
    raised = false
    try {
        setRawMode(bad)
    } catch e : TypeError {
        raised = str(e).contains("bool")
    }
    if !raised {
        failures += "setRawMode(" + str(bad) + ") must reject a non-bool; "
    }
}
raised = false
try {
    setRawMode(true, false)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "setRawMode with two arguments must reject the arity; "
}

# Arm 5: readRaw requires exactly one int, clamped to at least one byte.
raised = false
try {
    readRaw()
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "readRaw() must reject the zero-arg arity; "
}
raised = false
try {
    readRaw(1, 2)
} catch e : TypeError {
    raised = str(e).contains("exactly 1")
}
if !raised {
    failures += "readRaw with two arguments must reject the arity; "
}
for bad : ["x", 1.5] {
    raised = false
    try {
        readRaw(bad)
    } catch e : TypeError {
        raised = str(e).contains("int")
    }
    if !raised {
        failures += "readRaw(" + str(bad) + ") must reject a non-int; "
    }
}
feedInput("ab")
first = readRaw(0)
second = readRaw(-1)
if str(first) != "a" || str(second) != "b" {
    failures += "readRaw must clamp non-positive counts to one byte; got: " + str(first) + str(second) + "; "
}

# Arm 6: feedInput(void) means EOF, after every other stdin consumer.
feedInput(void)
end = readLine()
if end != void {
    failures += "feedInput(void) must mean EOF; got: " + str(end) + "; "
}

assert(failures == "", failures)
<: "test_builtin_io_arity: PASS"
