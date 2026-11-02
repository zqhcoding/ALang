#!al
# SPEC 8.3: Built-in Exception Catalog
# Validates common RuntimeError messages and Exception native class

# 1. Division by zero
try {
    x = 1 / 0
} catch e {
    assert(e.message.contains("division by zero") || e.message.contains("div"))
}

# 2. Modulo by zero
try {
    x = 1 % 0
} catch e {
    assert(e.message.contains("modulo") || e.message.contains("zero") || e.message.contains("div"))
}

# 3. Undefined variable (compile error, not catchable — skip)

# 4. Index out of range
try {
    arr = [1, 2, 3]
    x = arr[10]
} catch e {
    assert(e.message.contains("index") || e.message.contains("range") || e.message.contains("out"))
}

# 5. Array is empty (pop on empty)
try {
    arr = []
    x = arr.pop()
} catch e {
    assert(e.message.contains("empty") || e.message.contains("pop"))
}

# 6. Object has no attribute
try {
    obj = Exception("test")
    x = obj.nonExistentAttr
} catch e {
    assert(e.message.contains("attribute") || e.message.contains("no"))
}

# 7. Unknown string method
s = "hello"
try {
    x = s.nonExistentMethod()
} catch e {
    assert(e.message.contains("unknown") || e.message.contains("method"))
}

# 8. Exception native class type
e = Exception("msg")
assert(type(e).name == "Exception")
assert(e.message == "msg")

# 9. type() of RuntimeError caught value
try {
    x = 1 / 0
} catch e {
    # RuntimeError message is a string
    assert(type(e.message).name == "str")
}

<: "PASS: §8.3 exception catalog\n"
