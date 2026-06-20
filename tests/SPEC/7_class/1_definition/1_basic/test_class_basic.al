#!al
# §7.1.1: basic class definition and instance creation
class Point { }
p = Point()
# TODO: mismatch — impl returns "object", spec says "class"
assert(type(p).name == "class")
<: "PASS: §7.1.1 class basic definition\n"
