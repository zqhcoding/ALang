# Test break and continue statements

function test_break() {
    i = 0
    result = 0
    while i < 10 {
        if i == 5 {
            break
        }
        result = result + i
        i = i + 1
    }
    <: result
}

function test_continue() {
    i = 0
    result = 0
    while i < 10 {
        i = i + 1
        if i == 5 {
            continue
        }
        result = result + i
    }
    <: result
}

function test_pass() {
    if true {
        pass
    }
    <: "pass works"
}

# Run tests
test_break()
test_continue()
test_pass()