# re.split / re.findAll linearity regression test.
#
# Regression: re.split and re.findAll scanned the ENTIRE subject on every
# match iteration (pcre2_match re-validated the whole UTF-8 subject each
# call and was given PCRE2_ZERO_TERMINATED), making the match loop
# quadratic. Splitting ~3400 lines took hundreds of milliseconds and a
# 100k-line input took minutes; the linear implementation runs in
# milliseconds.
#
# The timing assertions use a generous budget (5s) that the fixed
# implementation passes with ~100x headroom on slow machines but the
# quadratic implementation exceeds by a wide margin.

import re
import time

# --- correctness: split semantics stay intact -------------------------------
parts = re.split(",", "a,b,c")
assert(parts.len == 3)
assert(parts[0] == "a" && parts[1] == "b" && parts[2] == "c")

# Captured groups are interleaved as separate elements (Python semantics).
gp = re.split("(,)", "a,b")
assert(gp.len == 3 && gp[0] == "a" && gp[1] == "," && gp[2] == "b")

# No match returns the whole text as the single element.
nm = re.split("x", "abc")
assert(nm.len == 1 && nm[0] == "abc")

# Empty matches between characters must not stall the loop (progress
# guarantee; exact partitioning of empty-pattern splits is unspecified).
em = re.split("", "ab")
assert(em.len >= 1)

# --- performance: line splitting must stay linear --------------------------
line = "code: <function 'f'> source: some/module/path.al\n"
n = 20000
linesArr = []
i = 0
while i < n {
    linesArr.append(line)
    i = i + 1
}
big = linesArr.join("")

t0 = time.monotonicMs()
lines = re.split("\n", big)
t1 = time.monotonicMs()
elapsed = t1 - t0
assert(lines.len == n + 1)
assert(lines[0] == line.slice(0, line.len - 1))
assert(lines[n] == "")
if elapsed > 5000 {
    throw "re.split regressed to quadratic: {str(n)} lines took {str(elapsed)}ms"
}

# findAll over a large text shares the same loop shape.
t2 = time.monotonicMs()
hits = re.findAll("source:", big)
t3 = time.monotonicMs()
assert(hits.len == n)
if t3 - t2 > 5000 {
    throw "re.findAll regressed to quadratic: {str(n)} hits took {str(t3 - t2)}ms"
}

<: %"test_re_split_large: OK ({str(lines.len)} parts in {str(elapsed)}ms, {str(hits.len)} hits in {str(t3 - t2)}ms)"
