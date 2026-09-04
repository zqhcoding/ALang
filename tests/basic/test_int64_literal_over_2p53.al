# BUG REPRO: int64 literal corruption for values >= 2^53 (double boundary)
#
# Description:
#   Decimal int64 literals at or above 2^53 (9007199254740992) are corrupted
#   at assignment time, deterministically. The addition itself stays exact
#   (b+1 adds 1 to the already-corrupted value), so the damage happens when
#   the literal is parsed/stored, not during arithmetic. 2^53 is exactly the
#   double-precision integer boundary, which suggests an int64 -> double
#   coercion in the literal path.
#
#   Production impact (agent/freeloop): msg_id.Next() builds ids from
#   time.timeNs() (~1.7e18); ids come out massively non-monotonic (~45% of
#   consecutive pairs regress, nondeterministic per value), which intermittently
#   inverts the session history replay order in the TUI.
#
# Observed output (output/bin/al and agent/freeloop .al/bin/al, 5/5 runs):
#   a (4e9)          = 4000000000            (correct; below 2^53)
#   b (1.788e18)     = 15641896297728        (corrupted)
#   b+1              = 15641896297729        (corruption + exact +1)
#   2^60             = 0                     (corrupted)
#   2^62             = 0                     (corrupted)
#   2^53+1           = 1                     (corrupted)
#   2^53             = 0                     (corrupted)
#   FAIL
#
# Expected output:
#   a (4e9)          = 4000000000
#   b (1.788e18)     = 1788507643915805952
#   b+1              = 1788507643915805953
#   2^60             = 1152921504606846976
#   2^62             = 4611686018427387904
#   2^53+1           = 9007199254740993
#   2^53             = 9007199254740992
#   PASS
#
# Self-contained: no imports.

a = 4000000000
<: "a (4e9)          = " + str(a)

b = 1788507643915805952
<: "b (1.788e18)     = " + str(b)
<: "b+1              = " + str(b + 1)

c = 1152921504606846976
<: "2^60             = " + str(c)

d = 4611686018427387904
<: "2^62             = " + str(d)

e = 9007199254740993
<: "2^53+1           = " + str(e)

f = 9007199254740992
<: "2^53             = " + str(f)

ok = b == 1788507643915805952 && c == 1152921504606846976 && d == 4611686018427387904 && e == 9007199254740993 && f == 9007199254740992
if ok {
    <: "PASS"
} else {
    <: "FAIL"
    exit(1)
}
