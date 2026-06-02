#!al
# Baseline: minimal allocation — measures process overhead
i = 0
while i < 100000 {
  i = i + 1
}
<: "done\n"
