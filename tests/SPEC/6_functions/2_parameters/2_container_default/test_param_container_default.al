#!al
# SPEC 6.2.1: container-literal default values (list/set/dict) - each call
# that omits the argument observes a fresh container (per-call new value).
function Collect(acc = {}, extra = [1, 2], tags = {"x"}) {
    acc["k"] = 1
    extra.append(3)
    tags.add("y")
    return [acc, extra, tags]
}

a = Collect()
b = Collect()
assert(a[0] != b[0], "dict default must be a fresh value per call")
assert(a[1] != b[1], "list default must be a fresh value per call")
assert(a[2] != b[2], "set default must be a fresh value per call")
assert(a[1].len == 3 && b[1].len == 3)

# Explicit arguments override defaults; nested literals are allowed.
r = Collect({"z": 9}, [7], {"s"})
assert(r[0]["z"] == 9 && r[1].len == 2 && r[2].contains("s"))

function Deep(d = {"deep": [4, 5]}) {
    return d
}
n = Deep()
assert(n["deep"][1] == 5)
assert(Deep()["deep"][0] == 4)

# void default: omitted reads as void.
function Maybe(v = void) {
    return v == void
}
assert(Maybe())
assert(!Maybe(1))
<: "PASS: SPEC 6.2.1 container/void default values\n"
