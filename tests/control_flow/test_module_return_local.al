#!al
# Guard: a module-level `return <local>` stops module execution at the return
# (fused LoadLocalReturn sets pc past the end like the base ReturnVal path).
# Without the stop, statements after the mid-module return keep executing.
total = 1
return total
print("UNREACHED-AFTER-MODULE-RETURN")
