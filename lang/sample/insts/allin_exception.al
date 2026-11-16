#!al
# allin_exception.al - Covers: try/catch/throw, TryEnter/TryExit/Throw,
#   TypeCheck, DupTop, type-specific catch, bare catch, finally, bare re-throw

# --- Basic try/catch (TryEnter, TryExit, Throw) ---
try {
    throw "error message"     # Throw instruction
} catch e {
    <: e                      # catch variable
    <: "\n"
}

# --- Throw different value types ---
try {
    throw 42                  # Throw int value
} catch e {
    <: %"Caught int: {e}\n"
}

try {
    throw false               # Throw bool value
} catch e {
    <: %"Caught bool: {e}\n"
}

# --- Type-specific catch (TypeCheck, DupTop) ---
try {
    throw "string error"
} catch e : str {
    <: %"Caught string: {e}\n"
} catch e : int {
    <: %"Caught int: {e}\n"
} catch e {
    <: %"Caught fallback: {e}\n"
}

# Type-specific catch with int
try {
    throw 99
} catch e : str {
    <: %"Caught string: {e}\n"
} catch e : int {
    <: %"Caught int: {e}\n"
} catch e {
    <: %"Caught fallback: {e}\n"
}

# --- Bare catch (no variable) ---
try {
    throw "something"
} catch {
    <: "Caught with bare catch\n"
}

# --- finally block ---
try {
    <: "In try\n"
} finally {
    <: "Finally always runs\n"
}

# --- try/catch + finally ---
try {
    throw "error"
} catch e {
    <: %"Caught: {e}\n"
} finally {
    <: "Cleanup done\n"
}

# --- Runtime errors are catchable ---
try {
    result = 1 / 0           # Division by zero → runtime error
} catch e {
    <: %"Caught div error: {e}\n"
}

# --- Nested try/catch ---
try {
    try {
        throw "inner"
    } catch e {
        <: %"Inner catch: {e}\n"
        throw "outer"         # Re-throw different value
    }
} catch e {
    <: %"Outer catch: {e}\n"
}

# --- Bare re-throw ---
try {
    try {
        throw "original"
    } catch e {
        <: %"First catch: {e}\n"
        throw                 # Bare re-throw (no value)
    }
} catch e {
    <: %"Re-thrown: {e}\n"
}

# --- Exception propagation through function calls ---
function Risky() {
    throw "from Risky"
}

function SafeWrapper() {
    try {
        Risky()
    } catch e {
        return %"Wrapped: {e}"
    }
}

msg = SafeWrapper()
<: msg
<: "\n"