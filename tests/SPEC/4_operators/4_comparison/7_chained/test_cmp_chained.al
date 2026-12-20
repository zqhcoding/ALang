#!al
# 4.4.7 combined comparisons: range checks compose with &&. The chained
# relational form is a compile error (pinned by the reject test in this
# directory); this file pins the composition contract.
x = 5
assert(0 < x && x < 10)
y = 15
assert(y >= 10 && y <= 20)
<: "PASS: chained comparison\n"
