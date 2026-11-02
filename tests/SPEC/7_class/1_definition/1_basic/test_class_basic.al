#!al
# §7.1.1: basic class definition and instance creation
class Point { }
p = Point()
assert(type(p).name == "Point")  # instances report their class name (SPEC 15.1)
<: "PASS: §7.1.1 class basic definition\n"
