#!al
# readLine keeps the line terminator (pinned contract + regression pins).
#
# readLine() has TWO internal paths that must agree on the semantics:
#   - queue path: ConsumeInputQueueLine (feedInput / event-loop delivery)
#   - std::cin path: the getline fallback for redirected regular files
#     (Linux redirected files never reach the queue: epoll rejects the fd)
# A staged change broke this agreement twice:
#   1. the queue path's erase was bundled under the remainder guard, so a
#      line ENDING at the terminator kept its "\n" while Linux's getline
#      path stripped it -- same test, different result per platform;
#   2. unifying by stripping instead would have broken the pinned contract
#      below (test_readline.al / test_co_intrinsic_io.al assert the
#      terminator is KEPT -- Python sys.stdin.readline() semantics).
# This file pins the KEEP-terminator contract for every shape, on the
# feedInput path (works identically on all platforms; the redirected-file
# path is covered by tests/io/test_readline_invalid_utf8.al + .input).
#
# Shapes covered: normal line, CRLF pair, empty line ("\n"), multi-line
# single feed (remainder requeue), terminator-less last fragment.

fails = 0

function Check(name, cond) {
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        fails = fails + 1
        <: "FAIL: " + name + "\n"
    }
}

# Normal line: terminator KEPT.
feedInput("hello\n")
Check("normal line keeps \\n", readLine() == "hello\n")

# CRLF pair stays together and is kept.
feedInput("win\r\n")
Check("CRLF pair kept", readLine() == "win\r\n")

# Empty line: just the terminator.
feedInput("\n")
Check("empty line is the bare terminator", readLine() == "\n")

# Multi-line in ONE feed: remainder is requeued, each line keeps its own
# terminator (this is the requeue path -- the first read consumed through
# its terminator and pushed the rest back).
feedInput("a\nb\n")
Check("multi-line part1", readLine() == "a\n")
Check("multi-line part2", readLine() == "b\n")

# Terminator-less last fragment: returned as-is (no terminator to keep),
# matching the queue path's unterminated-fragment behavior.
feedInput("tail")
Check("last fragment without terminator", readLine() == "tail")

# Queue exhausted: the "" sentinel yields the EMPTY STRING on the readLine
# queue path -- pinned by tests/io/test_feedInput.al (feedInput("") is an
# empty LINE for readLine, distinct from readRaw's sentinel->void contract).
# A real-stdin EOF reaching readLine's non-queue paths (isatty Ctrl-D,
# Windows getline) maps to void.
feedInput("")
Check("sentinel yields empty string on the queue path", readLine() == "")

<: "================ SUMMARY ================" + "\n"
<: "fails=" + str(fails) + "\n"
if fails > 0 {
    exit(1)
}
