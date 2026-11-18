#!al
# Child fixture: one eval call so a gated parent run can observe the eval
# capability decision.
print(eval("1 + 1"))
