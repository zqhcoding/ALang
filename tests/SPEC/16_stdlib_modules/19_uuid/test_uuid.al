#!al
# SPEC 16.19: uuid.v4 is a canonical version 4 UUID; parse and format invert
# each other.
import uuid

id = uuid.v4()
assert(id.len == 36, "canonical length")
assert(id[14] == "4", "version 4")
assert(uuid.format(uuid.parse(id)) == id, "parse and format round trip")
<: "PASS: uuid\n"
