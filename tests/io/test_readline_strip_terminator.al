# readLine strips the line terminator (mainstream contract, 2026-12 audit:
# Python input()/JS readline/Java/C#/Go/Rust all strip; the OLD keep-terminator
# contract is replaced). Every internal path must agree:
#   - queue path: ConsumeInputQueueLine (feedInput / event-loop delivery)
#   - std::cin path: the getline fallback for redirected regular files
# Shapes covered: normal line, CRLF pair, empty line, multi-line single feed
# (remainder requeue), terminator-less last fragment, EOF -> void.

fails = 0

function Check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        fails = fails + 1
        <: "FAIL: " + name + "\n"
    }
}

# Normal line: terminator STRIPPED.
feedInput("hello\n")
Check("normal line strips \\n", readLine() == "hello")

# CRLF pair stripped entirely.
feedInput("win\r\n")
Check("CRLF pair stripped", readLine() == "win")

# Empty line: the bare terminator strips to an empty string.
feedInput("\n")
Check("empty line strips to empty", readLine() == "")

# Multi-line in ONE feed: remainder requeued, each line stripped.
feedInput("a\nb\n")
Check("multi-line part1", readLine() == "a")
Check("multi-line part2", readLine() == "b")

# Terminator-less last fragment: returned as-is.
feedInput("tail")
Check("last fragment without terminator", readLine() == "tail")

# Queue exhausted + stream closed: readLine returns void (EOF contract,
# unified across readRaw/readLine/input).
feedInput(void)
Check("EOF -> void", readLine() == void)

<: "================ SUMMARY ================" + "\n"
<: "fails=" + str(fails) + "\n"
if fails > 0 {
    exit(1)
}
