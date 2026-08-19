#!al
# JIT: --jit-dump produces parseable IR + hex dump without crashing.
# This test itself just runs a hot loop; the verification is done by
# the harness (run.sh) which pipes --jit-dump output and checks that:
#   1. exit code is 0 (no crash during/after trace compilation)
#   2. stdout's `<: result` line matches the interpreter's
#   3. stderr contains "Trace IR" and "JIT(" markers
# Run manually: ./output/bin/al --jit-dump tests/jit/test_jit_dump_output.al

n = 2000 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + i
    i = i + 1
}
assert(sum == 1999000)
<: sum