# Test registerExitHandler - runs functions at process exit (normal return path)
#
# Verifies:
#   - handlers registered via registerExitHandler run AFTER main completes
#   - handlers run in LIFO order (reverse registration order)
#   - handlers can read module-scope globals (global vars live in the main
#     module frame, which exit handlers replicate)
#   - an exception in one handler does not prevent remaining handlers
#   - registerExitHandler rejects non-function arguments
#   - the process still exits with code 0 after handlers run

order = []
mainDone = false

function H_A() {
    order.push("A")
    if len(order) != 3 {
        throw "exit handler order len corrupted: " + str(len(order))
    }
    if order[0] != "C" || order[1] != "B" || order[2] != "A" {
        throw "exit handlers not LIFO: " + repr(order)
    }
    if mainDone != true {
        throw "exit handler ran before main completed"
    }
    print("exit-handlers-ok")
}

function H_B() {
    order.push("B")
    throw "boom from exit handler"
}

function H_C() {
    order.push("C")
}

# Exception isolation: H_B's failure must not prevent H_A from running.
registerExitHandler(H_A)
registerExitHandler(H_B)
registerExitHandler(H_C)

# Non-function argument must be rejected.
try {
    registerExitHandler(42)
    throw "registerExitHandler(42) should have failed but did not"
} catch err {
    if err == "registerExitHandler(42) should have failed but did not" {
        throw "registerExitHandler accepted a non-function argument"
    }
}

# Last statement of main: handlers must observe this as true.
mainDone = true
print("main-done")