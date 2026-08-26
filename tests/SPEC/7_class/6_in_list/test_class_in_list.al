#!al
# §7.6: objects in lists
class P { x = 0 }
lst = [P(), P(x=5)]
assert(lst[0].x == 0 && lst[1].x == 5)
<: "PASS: §7.6 objects in list\n"
