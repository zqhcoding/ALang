#!al
# allin_co.al — Covers: coroutine (co keyword), Co instruction,
#   .done/.result attributes on coroutine handle

# Basic coroutine (Co instruction)
function CoHello() {
    <: "Hello from coroutine\n"
    return 42
}

handle = co CoHello()          # Co instruction — creates coroutine handle

# .done and .result attributes (LoadAttr on coroutine)
<: handle.done                # bool: is coroutine finished?
<: "\n"
<: handle.result              # get coroutine return value (runs until done)
<: "\n"
<: handle.done                # true after completion
<: "\n"

# Coroutine with args
function CoSum(a, b) {
    <: %"Computing {a} + {b}\n"
    return a + b
}

h2 = co CoSum(10, 20)
<: h2.result                  # 30
<: "\n"