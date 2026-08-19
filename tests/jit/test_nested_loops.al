#!al
# JIT: nested loops. Only the outer backedge crosses kHotThreshold, so the
# trace is recorded for the outer loop and the inner loop runs interpreted
# inside it. Verifies the trace correctly re-enters the inner loop each
# outer iteration (inner counter reset, no stale state).

n = 50
m = 50
sum = 0 : int
i = 0 : int
while i < n {
    j = 0 : int
    while j < m {
        sum = sum + i * m + j
        j = j + 1
    }
    i = i + 1
}
# sum_{i,j} (i*m + j) = m^2 * sum(i,0..n-1) + n * sum(j,0..m-1)
# = m*m * n*(n-1)/2 + n * m*(m-1)/2
assert(sum == m * m * (n * (n - 1) / 2) + n * (m * (m - 1) / 2))
assert(sum == 2500 * 1225 + 50 * 1225)
assert(sum == 3123750)
<: sum