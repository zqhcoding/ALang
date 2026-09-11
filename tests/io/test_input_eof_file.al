#!al
# input() and the typed >:x slot at EOF — DETERMINISTIC feedInput-driven
# form (no .input file, no redirected-stdin pipe race).
#
# Contract (post-fix, all platforms):
#   - queued feedInput bytes are consumed normally by the typed slot read
#   - feedInput(void) CLOSES the input stream
#   - a typed >:x read at EOF raises the reserved **EOFError** (explicit
#     failure; catchable via `catch e : EOFError`) -- the same exception
#     Python's int(input()) surfaces at EOF
#   - untyped input() at EOF -> void (primitive-family sentinel)
#
# The redirected-regular-FILE typed-EOF path is exercised on POSIX by the
# run.sh stdin redirect; on Windows the run.ps1 pipe close carries a
# write/close race that is still under investigation (the broken-pipe drain
# fix covers most cases).

function TypedEofScenario() {
    feedInput("42\n")

    x : int
    >: x
    <: "x=" + str(x) + "\n"

    feedInput(void)

    v = input()
    <: "vVoid=" + str(v == void) + "\n"

    y : int
    caught = false
    errMsg = ""
    try {
        >: y
    } catch e : EOFError {
        caught = true
        errMsg = str(e)
    } catch e {
        caught = false
        errMsg = "wrong type: " + str(e)
    }
    <: "caught=" + str(caught) + "\n"

    assert(x == 42, %"the int line must be consumed normally, got {x}")
    assert(v == void, %"untyped input() at EOF must return void, got {v}")
    assert(caught == true, %"typed >: at EOF must raise EOFError, got: {errMsg}")
}

TypedEofScenario()
<: "OK\n"
