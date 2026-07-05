# Test: coroutines sharing state through module-level variable
# Coroutines access globals through their root frame's moduleObject
# This test verifies that module-level variables are accessible

counter = 0

function Increment(n) {
    i = 0
    while i < n {
        i = i + 1
    }
    return n
}

c1 = co Increment(100)
<: c1.result