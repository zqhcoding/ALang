#!al
# Baseline: minimal allocation — measures process overhead.
# Runs long enough (50M iterations, ~300ms) that the monitor's slope analysis
# is dominated by the flat steady-state RSS rather than the one-time startup
# ramp (binary + ASan init).
i = 0
while i < 50000000 {
  i = i + 1
}
<: "done\n"
