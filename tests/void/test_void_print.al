#!al
# Test printing void value

x = void
<: x
<: void

# void in string context
d = dict("key", 42)
<: d.get("missing")
<: d.get("key")

<: "void print tests passed!\n"