#!al
# A module-scope function reading its own name in value position resolves to
# the module binding of that name - the same value another function reads of
# it - and forms no capture. The read works on every call path, including a
# direct call pushed from inside a function (a callee frame that carries no
# closure identity) and a native callback.

function Seed() {
    return id(Seed)
}

assert(Seed() == id(Seed), "own-name read on the entry call path is the module binding")

function CallSeed() {
    return Seed()
}
assert(CallSeed() == id(Seed), "own-name read survives a direct call from inside a function")

function ReadBinding() {
    return id(Seed)
}
assert(CallSeed() == ReadBinding(), "the read equals the binding read from another function")

function KwSeed(n) {
    return id(Seed) == id(Seed) ? n : -1
}
assert(KwSeed(n = 3) == 3, "own-name read survives a keyword-argument call")

function SeedKey(x) {
    return id(Seed) == id(Seed) ? -x : 0
}
assert(str(sorted([3, 1, 2], SeedKey)) == "[3, 2, 1]", "own-name read survives a native callback")

<: "PASS: module scope self name\n"
