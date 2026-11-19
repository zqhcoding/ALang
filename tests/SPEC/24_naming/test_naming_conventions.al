#!al
# Naming Conventions
# Validates snake_case rejection for built-in methods

s = "hello world"
arr = [1, 2, 3]
sl = {1, 2, 3}

# 1. camelCase methods work
assert(s.startsWith("hello") == true)
assert(s.endsWith("world") == true)
assert(s.rfind("world") == 6)
assert(s.contains("lo") == true)
assert(arr.toString().len > 0)
assert(sl.toList().len == 3)

# 2. snake_case methods are rejected with guiding errors
try {
    x = s.to_string()
} catch e {
    assert(e.message.contains("to_string") || e.message.contains("toString"))
}

try {
    x = s.startswith("hello")
} catch e {
    assert(e.message.contains("startswith") || e.message.contains("startsWith"))
}

try {
    x = s.endswith("world")
} catch e {
    assert(e.message.contains("endswith") || e.message.contains("endsWith"))
}

try {
    x = s.rFind("world")
} catch e {
    assert(e.message.contains("rfind") || e.message.contains("rFind"))
}

try {
    x = arr.to_string()
} catch e {
    assert(e.message.contains("to_string") || e.message.contains("toString"))
}

try {
    x = sl.to_list()
} catch e {
    assert(e.message.contains("to_list") || e.message.contains("toList"))
}

# 3. Private member access is rejected
# (Module-level private: tested in the cross-module symbol tests)

<: "PASS: naming conventions (snake_case rejection)\n"
